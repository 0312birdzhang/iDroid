# SPDX-License-Identifier: GPL-3.0-or-later
$ErrorActionPreference = 'Stop'
$ndk = $env:ANDROID_NDK
if (!$ndk) { $ndk = 'D:/android_sdk/ndk/28.2.13676358' }
$clang = Join-Path $ndk 'toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe'
$r = $env:IDROID_SAILFISH_GPU_HEADERS
if (!$r) { $r = 'build/sailfish-gpu-headers' }
Push-Location (Split-Path $PSScriptRoot)
try {
    & $clang --target=aarch64-linux-android33 -std=c++17 -O2 -Wall -Wextra -Werror -Wno-unused-parameter `
        -I "$r/crates/reims-vgpu-c/include" -I "$r/crates/reims-vgpu-graphics/include" `
        -I "$r/guest/kext/src" -I kernel gpu/host/gpu-host.cpp -o build/libgpuhost.so `
        -L build/sailfish-gpu -lreims_vgpu -lmediandk -lnativewindow -landroid -static-libstdc++ `
        '-Wl,-rpath,$ORIGIN' -s
    if ($LASTEXITCODE) { throw 'GPU host compilation failed' }
} finally {
    Pop-Location
}
