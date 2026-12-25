#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Run after scripts/gpu-sources.sh has prepared the patched idroid branches.
set -euo pipefail
cd "$(dirname "$0")/.."
repo=$PWD
python3 "$repo/sailfish/prepare-native-vulkan.py"
out=$repo/build/mainline-gpu
mkdir -p "$out/native" "$out/dma"
rvg=${IDROID_GPU_SRC:-$repo/work/src}/reims-vgpu
export CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$out/cargo}"
export CMAKE_TOOLCHAIN_FILE="$repo/sailfish/native-gpu.cmake"
cd "$rvg"
export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=aarch64-linux-gnu-gcc
export CC_aarch64_unknown_linux_gnu=aarch64-linux-gnu-gcc
export CXX_aarch64_unknown_linux_gnu=aarch64-linux-gnu-g++
export AR_aarch64_unknown_linux_gnu=aarch64-linux-gnu-ar
export CARGO_BUILD_JOBS="${JOBS:-6}"
export RVG_COMMITTED_METALLIBS=1
export IDROID_HEADLESS_PANEL=1
cargo +nightly-2026-11-03 rustc --release --target aarch64-unknown-linux-gnu -p reims-vgpu-c \
    --no-default-features --features vulkan -- -C link-arg=-Wl,-soname,libreims_vgpu.so \
    > "$out/runtime-build.log" 2>&1
cargo +nightly-2026-11-03 build --release --target aarch64-unknown-linux-gnu \
    -p reims-vgpu-c -p reims-vgpu-vulkan --no-default-features \
    --features reims-vgpu-c/vulkan --bin reims-vgpu-compile \
    >> "$out/runtime-build.log" 2>&1
cd "$repo"
aarch64-linux-gnu-g++ -std=c++17 -O2 -g -Wall -Wextra -Werror -Wno-unused-parameter \
    -I "$rvg/crates/reims-vgpu-c/include" -I "$rvg/crates/reims-vgpu-graphics/include" \
    -I "$rvg/guest/kext/src" -I "$PWD/kernel" -c gpu/host/gpu-host.cpp \
    -o "$out/native/gpu-host.o"
cp "$CARGO_TARGET_DIR"/aarch64-unknown-linux-gnu/release/libreims_vgpu_c.so "$out/native/libreims_vgpu.so"
aarch64-linux-gnu-g++ "$out/native/gpu-host.o" -o "$out/native/gpu-host" \
    -L "$out/native" -lreims_vgpu -ldl -pthread -Wl,-rpath,'$ORIGIN'
cp "$CARGO_TARGET_DIR"/aarch64-unknown-linux-gnu/release/reims-vgpu-compile "$out/native/"

# The package takes private copies only. The sysroot is a pair of extracted
# arm64 Debian packages, including their copyright notices.
cd "$out"
for f in gpu-host libreims_vgpu.so reims-vgpu-compile; do
    aarch64-linux-gnu-strip -o "dma/$f" "native/$f"
done
lib=sysroot/usr/lib/aarch64-linux-gnu
cp "$lib/libvulkan.so.1.4.304" dma/libvulkan.so.1
cp "$lib/libvulkan_freedreno.so" dma/
for n in libvulkan1 mesa-vulkan-drivers; do
    cp "sysroot/usr/share/doc/$n/copyright" "dma/$n.txt"
done
