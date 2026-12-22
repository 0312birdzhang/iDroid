# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
import hashlib
import io
from pathlib import Path
from urllib.request import urlopen
import zipfile


RELEASE_TAG = "beta"
REVISION = "acd809bf9ee2161396c22546826d8165d5453495"
RELEASE = f"https://github.com/tiann/iDroid/releases/download/{RELEASE_TAG}/iDroid-{RELEASE_TAG}.apk"
RELEASE_SHA256 = "f6e5e173c630cc5269b39f7f78aa49a18b9b0a04f61ae7658ae39f9ca70bb625"
UPSTREAM = {
    "reims-vgpu": "e343e4c18365b9e0fcd17b6f6b4bdc8f9fa9fbf1",
    "metal2vulkan": "e57bd01c3643bb89bf70814d7563ec0b1d899fa2",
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
                 for name in ("libgpuhost.so", "libreims_vgpu.so", "libreims_vgpu_compile.so")}
        files["idroid-dns"] = apk.read("assets/daemons/idroid-dns")
        files["idroid-installd"] = apk.read("assets/daemons/idroid-installd")
        files["ISP.mediacapture"] = apk.read("assets/camera/ISP.mediacapture")
        for name in ("reims-graphics", "Info.plist", "wire-version-3", "_CodeSignature/CodeResources"):
            path = f"{bundle}/{name}"
            files[path] = apk.read("assets/gpu/" + path)
            files["watch/" + path] = apk.read("assets/gpu-watch/" + path)

    source_links = [f"https://github.com/tiann/iDroid/tree/{REVISION}"]
    for project, revision in UPSTREAM.items():
        source_links.append(f"https://github.com/steelbrain/{project}/tree/{revision}")
        files[f"licenses/{project}.txt"] = download(
            f"https://raw.githubusercontent.com/steelbrain/{project}/{revision}/LICENSE")
    files["licenses/sources.txt"] = ("\n".join(source_links) + "\n").encode("utf-8")

    output = Path(__file__).resolve().parents[1] / "build/sailfish-gpu"
    for name, data in files.items():
        destination = output / name
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_bytes(data)
    print(f"Staged the verified {RELEASE_TAG} GPU runtime and guest components in {output}")


if __name__ == "__main__":
    main()
