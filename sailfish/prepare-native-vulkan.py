# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify and extract the private arm64 Vulkan packages used by the native build."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


PACKAGES = {
    "libvulkan1_1.4.304.0-1_arm64.deb":
        "3babcabc0a1fd6ee3a3ff5ebefbfa19c9e7c6924c5411a2edacd62b79d43bd41",
    "mesa-vulkan-drivers_25.2.8-0ubuntu0.24.04.5_arm64.deb":
        "2aa2245c5fde71ce777686b74fc96a494ade4d8ec1866d70b963abaa1b46fb78",
}


def main():
    repo = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--packages", type=Path,
                        default=repo / "build/mainline-gpu/packages")
    args = parser.parse_args()
    packages = []
    for name, expected in PACKAGES.items():
        package = args.packages / name
        actual = hashlib.sha256(package.read_bytes()).hexdigest()
        if actual != expected:
            parser.error(f"SHA-256 mismatch: {package}")
        packages.append((package, actual))
    destination = repo / "build/mainline-gpu/sysroot"
    destination.mkdir(parents=True, exist_ok=True)
    for package, _ in packages:
        subprocess.run(["dpkg-deb", "-x", str(package), str(destination)], check=True)
    manifest = {package.name: digest for package, digest in packages}
    (destination / "packages.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Verified and extracted {len(packages)} arm64 packages into {destination}")


if __name__ == "__main__":
    main()
