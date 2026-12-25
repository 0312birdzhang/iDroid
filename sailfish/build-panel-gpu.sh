#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Keep Git and Cargo on the WSL filesystem. Both hosts use the same patched headers.
set -euo pipefail
cd "$(dirname "$0")/.."
cache=${XDG_CACHE_HOME:-$HOME/.cache}/idroid-panel-gpu
export IDROID_GPU_SRC=${IDROID_GPU_SRC:-$cache/src}
export CARGO_TARGET_DIR=${CARGO_TARGET_DIR:-$cache/cargo}
export PATH="$HOME/.cargo/bin:$PATH"
# The panel links the C API and has no dependency on the QEMU frontend.
GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=submodule.vendor/qemu.update GIT_CONFIG_VALUE_0=none \
    bash scripts/gpu-sources.sh reims-vgpu metal2vulkan
bash sailfish/build-native-gpu.sh
headers=$PWD/build/sailfish-gpu-headers
mkdir -p "$headers"
cd "$IDROID_GPU_SRC/reims-vgpu"
rsync -aR crates/reims-vgpu-c/include crates/reims-vgpu-graphics/include guest/kext/src "$headers/"
