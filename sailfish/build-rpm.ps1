# SPDX-License-Identifier: GPL-3.0-or-later
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path $PSScriptRoot)
try {
    wsl.exe -d Ubuntu-22.04 -u pc -- bash sailfish/build-panel-gpu.sh
    if ($LASTEXITCODE) { throw 'Native GPU build failed. Check build/mainline-gpu/runtime-build.log' }
    & "$PSScriptRoot/build-gpu-host.ps1"
    wsl.exe -d Ubuntu-22.04 -u pc -- bash sailfish/stage-rpm.sh
    if ($LASTEXITCODE) { throw 'Staging failed' }
    $stage = Get-Content build/sailfish-panel/stage.txt
    if ($stage -cnotmatch '^/home/pc/code/idroid-rpm\.[a-zA-Z0-9]+$') { throw 'Unexpected staging path' }
    wsl.exe -d Ubuntu-22.04 -u root -- timeout 900 /srv/sailfishos/sdks/sfossdk/sdk-chroot -u pc -m all -- bash -lc "source /home/pc/.hadk.env && cd $stage && mb2 -t SailfishOS-latest-aarch64 -s sailfish/rpm/harbour-guest-panel.spec build"
    if ($LASTEXITCODE) { throw 'mb2 failed' }
    wsl.exe -d Ubuntu-22.04 -u pc -- bash -c "set -e; rpm -K $stage/RPMS/harbour-guest-panel-*.aarch64.rpm; cp $stage/RPMS/harbour-guest-panel-*.aarch64.rpm build/sailfish-panel/; sha256sum $stage/RPMS/harbour-guest-panel-*.aarch64.rpm"
    if ($LASTEXITCODE) { throw 'RPM verification or export failed' }
} finally {
    Pop-Location
}
