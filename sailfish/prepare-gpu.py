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
        files["idroid-daemon"] = apk.read("assets/daemons/idroid-daemon")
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
