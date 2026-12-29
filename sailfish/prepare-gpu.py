# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
import hashlib
import io
from pathlib import Path
from urllib.request import urlopen
import zipfile


RELEASE_TAG = "v0.13.0"
REVISION = "4303b0f16d2c339d9c2df44ad9711fa0fa5d4673"
RELEASE = f"https://github.com/tiann/iDroid/releases/download/{RELEASE_TAG}/iDroid-{RELEASE_TAG}.apk"
RELEASE_SHA256 = "15ce45c1636adc0d69777b6eaf7499c42d876cc20ae7d689790e86d81407ef68"
UPSTREAM = {
    "reims-vgpu": "3b899cbdf39314775630789ea9969b660c89e82a",
    "metal2vulkan": "2d78d33a4aeacb7a25ba39c3d42dea265a008d6a",
}


def download(url):
    with urlopen(url, timeout=45) as response:
        return response.read()


def main():
    parser = argparse.ArgumentParser(description=f"Stage the iDroid {RELEASE_TAG} GPU runtime and guest components for the Sailfish RPM.")
    parser.add_argument("--apk", type=Path, help=f"Use a local copy of the official {RELEASE_TAG} APK.")
    args = parser.parse_args()
    package = args.apk.read_bytes() if args.apk else download(RELEASE)
    if hashlib.sha256(package).hexdigest() != RELEASE_SHA256:
        parser.error(f"The APK does not match the official iDroid {RELEASE_TAG} release.")

    bundle = "reims-graphics.bundle"
    with zipfile.ZipFile(io.BytesIO(package)) as apk:
        files = {name: apk.read("lib/arm64-v8a/" + name)
                 for name in ("libgpuhost.so", "libreims_vgpu.so", "libreims_vgpu_compile.so",
                              "libidroid_vulkan.so")}
        files["licenses/android-notices.txt"] = apk.read("assets/NOTICES.txt")
        files["turnip/vulkan.adreno.so"] = apk.read("lib/arm64-v8a/libvulkan_freedreno.so")
        for name in ("idroid-daemon", "idroid-status-bar.dylib", "idroid-map-snapshot.dylib",
                     "idroid-camera-zoom.dylib", "idroid-sensors.dylib", "idroid-airdrop.dylib"):
            files[name] = apk.read("assets/daemons/" + name)
        files["ISP.mediacapture"] = apk.read("assets/camera/ISP.mediacapture")
        for device in ("phone", "watch"):
            path = f"native-clock-{device}/idroid-stopwatch.dylib"
            files[path] = apk.read("assets/" + path)
        for name in ("Info.plist", "iDroidAudio"):
            path = f"iDroidAudio.driver/{name}"
            files[path] = apk.read("assets/audio/" + path)
        for name in ("reims-graphics", "Info.plist", "wire-version-3", "_CodeSignature/CodeResources"):
            path = f"{bundle}/{name}"
            files[path] = apk.read("assets/gpu/" + path)
            files["watch/" + path] = apk.read("assets/gpu-watch/" + path)

    output = Path(__file__).resolve().parents[1] / "build/sailfish-gpu"
    source_links = [f"https://github.com/tiann/iDroid/tree/{REVISION}"]
    # LICENSE at each pinned commit. A locally supplied APK can be staged offline.
    license_hashes = {
        "reims-vgpu": "dc58aff96de47fca3e024ce8d89021e18f8a6f5b684446f0200fd824b4bd53dd",
        "metal2vulkan": "672ded943eeab6d5fdb81c68fd3cf4e2a10fc324dc52c23feb8dded444b9207b",
    }
    for project, revision in UPSTREAM.items():
        source_links.append(f"https://github.com/steelbrain/{project}/tree/{revision}")
        name = f"licenses/{project}.txt"
        cached = output / name
        notice = cached.read_bytes() if cached.is_file() else b""
        if hashlib.sha256(notice).hexdigest() != license_hashes[project]:
            notice = download(f"https://raw.githubusercontent.com/steelbrain/{project}/{revision}/LICENSE")
            if hashlib.sha256(notice).hexdigest() != license_hashes[project]:
                parser.error(f"Check the license for {project} at {revision}")
        files[name] = notice
    files["licenses/sources.txt"] = ("\n".join(source_links) + "\n").encode("utf-8")

    for name, data in files.items():
        destination = output / name
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_bytes(data)
    print(f"Staged the verified {RELEASE_TAG} GPU runtime and guest components in {output}")


if __name__ == "__main__":
    main()
