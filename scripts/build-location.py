#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later

"""Build the iOS GNSS provider from source on macOS or on Linux with LLVM."""

import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile


LOCATION_INSTALL_NAME = "/usr/libexec/idroid-gps.dylib"
ARM64 = 0x0100000C
ARM64E = 2
VERSIONED_ARM64E = 0x80000002
IMPORTS = {
    "/usr/lib/libSystem.B.dylib": (
        "_open", "_read", "_close", "_poll", "_sleep", "___error", "_memcmp", "_memcpy", "_memset",
        "__dispatch_main_q", "_dispatch_async_f", "_dispatch_sync_f", "_dispatch_get_global_queue",
        "dyld_stub_binder",
    ),
    "/usr/lib/libobjc.A.dylib": (
        "_objc_getClass", "_objc_allocateClassPair", "_objc_registerClassPair", "_objc_disposeClassPair",
        "_class_addMethod", "_sel_registerName", "_objc_msgSend", "_objc_autoreleasePoolPush",
        "_objc_autoreleasePoolPop", "_objc_sync_enter", "_objc_sync_exit",
    ),
    "/System/Library/Frameworks/Foundation.framework/Foundation": (),
    "/System/Library/Frameworks/ExternalAccessory.framework/ExternalAccessory": (
        "_EAAccessoryKey", "_EAAccessoryNMEASentenceFromAccessoryKey", "_EAAccessoryDidConnectNotification",
        "_EAAccessoryDidDisconnectNotification", "_EAAccessoryDidReceiveNMEASentenceNotification",
    ),
}


def run(*args):
    subprocess.run(args, check=True)


def version_arm64e(object_file, dylib):
    _, cpu, subtype = struct.unpack_from("<3I", object_file.read_bytes())
    if (cpu, subtype & 0xFFFFFF) != (ARM64, ARM64E):
        raise ValueError("clang did not generate an arm64e object")
    contents = bytearray(dylib.read_bytes())
    magic, cpu, subtype, kind, commands = struct.unpack_from("<5I", contents)
    if (magic, cpu, kind) != (0xFEEDFACF, ARM64, 6):
        raise ValueError("linker did not generate an arm64 dylib")
    if subtype == VERSIONED_ARM64E:
        return
    if subtype not in (0, ARM64E):
        raise ValueError("unsupported arm64e ABI version")
    # Older ld64.lld writes ARM64_ALL even when it linked an arm64e object. Record
    # that ABI in our own output and refresh the linker's ad-hoc page digests.
    offset = 32
    for _ in range(commands):
        command, size = struct.unpack_from("<2I", contents, offset)
        if command == 0x1D:  # LC_CODE_SIGNATURE
            signature, = struct.unpack_from("<I", contents, offset + 8)
            blob, _, entries, entry_type, location = struct.unpack_from(">5I", contents, signature)
            if (blob, entries, entry_type) != (0xFADE0CC0, 1, 0):
                raise ValueError("expected a single ad-hoc CodeDirectory")
            directory = signature + location
            blob, _, _, flags, hashes, _, _, pages, end = struct.unpack_from(">9I", contents, directory)
            width, algorithm, _, shift = struct.unpack_from("4B", contents, directory + 36)
            page_size = 1 << shift
            if (blob, width, algorithm, end) != (0xFADE0C02, 32, 2, signature) or not (flags & 2):
                raise ValueError("expected an ad-hoc SHA-256 signature")
            if pages != (end + page_size - 1) // page_size or directory + hashes + pages * width > len(contents):
                raise ValueError("invalid CodeDirectory page table")
            struct.pack_into("<I", contents, 8, VERSIONED_ARM64E)
            for index in range(pages):
                start = index * page_size
                digest = hashlib.sha256(contents[start:min(start + page_size, end)]).digest()
                slot = directory + hashes + index * width
                contents[slot:slot + width] = digest
            dylib.write_bytes(contents)
            return
        offset += size
    raise ValueError("linker did not ad-hoc sign the provider")


def build_with_llvm(source, output, work):
    stubs = []
    for index, (install_name, symbols) in enumerate(IMPORTS.items()):
        stub = work / f"lib{index}.tbd"
        stub.write_text(
            "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64e-ios ]\n"
            f"install-name: '{install_name}'\nexports:\n  - targets: [ arm64e-ios ]\n"
            f"    symbols: [ {', '.join(symbols)} ]\n...\n",
            encoding="utf-8",
        )
        if symbols:
            stubs.append(stub)
        else:
            stubs.extend(("-needed_library", stub))
    obj = work / "provider.o"
    run(os.environ.get("CLANG", "clang"), "-target", "arm64e-apple-ios27.0", "-std=c11", "-O2",
        "-Wall", "-Wextra", "-ffreestanding", "-fno-stack-protector", "-c", source, "-o", obj)
    run(os.environ.get("LD64", "ld64.lld"), "-dylib", "-arch", "arm64e", "-platform_version", "ios",
        "27.0", "27.2", "-adhoc_codesign", "-no_data_const", "-install_name", LOCATION_INSTALL_NAME,
        "-o", output, obj, *stubs)
    version_arm64e(obj, output)


def main():
    repo = Path(__file__).resolve().parents[1]
    source = repo / "guest/location/provider.c"
    destination = repo / "build/guest-location/idroid-gps.dylib"
    with tempfile.TemporaryDirectory(prefix="idroid-gps-") as tmp:
        work = Path(tmp)
        output = work / destination.name
        if shutil.which("xcrun"):
            run("xcrun", "-sdk", "iphoneos", "clang", "-arch", "arm64e", "-miphoneos-version-min=27.0",
                "-std=c11", "-O2", "-Wall", "-dynamiclib", "-install_name", LOCATION_INSTALL_NAME,
                "-framework", "Foundation", "-framework", "ExternalAccessory", source, "-o", output)
            run("codesign", "-f", "-s", "-", output)
        else:
            build_with_llvm(source, output, work)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(output, destination)
    print(destination)


if __name__ == "__main__":
    main()
