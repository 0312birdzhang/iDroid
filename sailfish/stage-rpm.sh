#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
stage=$(mktemp -d "$HOME/code/idroid-rpm.XXXXXXXX")
echo "SDK staging directory: $stage"
rsync -aR LICENSE sailfish tools/display-relay.c kernel/panel_frames.h kernel/display_link.h kernel/avc_protocol.h build/sailfish-kernel/ikernel build/guest-location/idroid-gps.dylib build/sailfish-gpu --exclude='*.apk' --exclude='/build/sailfish-gpu/ikernel' "$stage/"
install -m755 build/libgpuhost.so "$stage/build/sailfish-gpu/libgpuhost.so"
rsync -aR build/mainline-gpu/dma/{gpu-host,reims-vgpu-compile,libreims_vgpu.so,libvulkan.so.1,libvulkan_freedreno.so,libvulkan1.txt,mesa-vulkan-drivers.txt} "$stage/"
sed -i 's/\r$//' "$stage"/LICENSE "$stage"/sailfish/*.{desktop,service} "$stage"/sailfish/rpm/*.spec
chmod 644 "$stage"/LICENSE
for ts in "$stage"/sailfish/translations/ifish_*.ts; do
    lrelease -nounfinished "$ts" -qm "${ts%.ts}.qm"
done
mkdir -p build/sailfish-panel
printf '%s\n' "$stage" >build/sailfish-panel/stage.txt
