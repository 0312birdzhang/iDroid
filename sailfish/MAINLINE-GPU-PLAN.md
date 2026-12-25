# Native Sailfish GPU implementation plan

Updated: 2026-12-12. Target: user-authorized Xiaomi Pad 5
(nabu), Sailfish OS 5.3.0.23, Linux 7.3.6-0-sm8150, Adreno 640.

## Confirmed starting point

- Installed panel: `harbour-guest-panel-0.5.0-7.aarch64`.
- The Android GPU host requires `/system/bin/linker64`, which is absent. The
  panel logs `CPU fallback: No such file or directory` before Vulkan starts.
- The GPU is bound to the mainline `adreno` driver; MSM DRM render nodes exist.
- Lipstick loads native Mesa 25.2.8 EGL/Gallium from
  `/usr/lib/sailfish-native`; no Vulkan loader or ICD was found in the inspected
  system/native library and configuration directories.
- The current host and direct display implementation use Android native window,
  AHardwareBuffer and libhybris. The Android Turnip build selects KGSL, whereas
  this target needs MSM DRM.

## Steps and acceptance gates

1. [x] Establish an isolated native Vulkan stack.
   - Record the device's libc and native Mesa build identity.
   - Build/stage a compatible Vulkan loader and Turnip with MSM DRM support,
     including licenses, in a private development directory.
   - Query the real GPU, features, extensions and memory types. Execute a small
     compute/readback workload. Do not substitute software Vulkan for success.
2. [x] Build the graphics runtime for Linux arm64/glibc.
   - Fetch the pinned reims-vgpu/metal2vulkan sources and apply the repository
     patch series. Preserve Android support.
   - Build the native runtime and compile helper; implement a native GPU host
     path without Android window dependencies.
   - Run the runtime device acceptance check and retain any precise floor
     rejection. Solve only deficiencies demonstrated by the target.
3. [ ] Validate guest Metal with copied frame output.
   - Run isolated Metal device, triangle/compute and IOSurface tests beside the
     running system using a separate scratch arena and socket.
   - Integrate native backend selection in the launcher and package the needed
     native components in an installable aarch64 RPM.
   - Boot iOS with the GPU; verify host connection, command completion and frame
     delivery. Report UI acceptance separately from logs and test readbacks.
4. [ ] Add native Wayland presentation.
   - Use a supported native surface or DMA-BUF transport, preserving input and
     copied output fallback. Check compositor protocol and buffer capabilities
     before selecting an implementation.
   - Verify frame delivery and synchronization; measure throughput separately
     from guest render time.
5. [ ] Deliver and document.
   - Verify RPM contents, build time, SHA-256, installed version and runtime.
   - Update build instructions and this checklist with results and remaining
     limitations.

## Execution boundaries

- Keep firmware and third-party build outputs under ignored `work/` or `build/`.
- Keep upstream GPU changes as signed-off commits on their `idroid` branches and
  export through `scripts/gpu-sources.sh save` into `gpu/patches/`.
- Preserve existing unrelated working changes. Do not flash or reboot the device.
- Start with isolated runtime probes. Preserve logs before a controlled panel
  restart needed for the authorized GPU installation and verification.
- Track and remove only files created by this investigation; leave unexpected
  or modified content untouched. Keep a rollback path for installed changes.

## Progress

- Native Mesa's `MESA-BUILD.json` explicitly sets `vulkan-drivers=[]` and
  `freedreno-kmds=msm`. Device libc is glibc 2.41.
- Isolated probe passed using Ubuntu's arm64 Vulkan loader 1.4.304 and Mesa
  25.2.8 Turnip. GPU identity: `Turnip Adreno (TM) 640`, Vulkan 1.3.318,
  vendor `0x5143`, device `0x6040001`. The probe created a real compute pipeline,
  dispatched 256 writes, waited on a fence and read back 256 correct values.
- Reported: shaderInt64, logicOp, dualSrcBlend, shaderOutputLayer,
  shaderOutputViewportIndex, bufferDeviceAddress and descriptorIndexing.
  Attachment feedback loops, rasterization ordering and robustness2 extensions
  are present. This is not yet the complete metal2vulkan floor acceptance test.
- Probe source: `sailfish/vulkan-probe.c`, `sailfish/vulkan-probe.comp`.
  Local artifacts and complete extension log: `build/mainline-gpu/` (ignored).
  Its `device-directory.txt` and `device-files.json` track the isolated device
  files for verification and cleanup; no system graphics libraries were changed.
- The pinned upstream sources and repository patch series are prepared in
  `work/src/{reims-vgpu,metal2vulkan}`. Native arm64/glibc runtime, compile helper
  and GPU host built successfully. The initial Linux host supports copied
  output only; its direct-display entry refuses the Android-only path.
- The first runtime acceptance check refused missing `storageBuffer16BitAccess`
  and `storageBuffer8BitAccess`. A candidate general patch enables these only
  where queried; otherwise it uses the translator's existing word-based narrow
  accesses. All 48 runtime floor unit tests pass, including all four combinations
  of these optional features; all 21 translator access tests now pass too.
  The signed-off upstream `idroid` commit is `350cd61`, exported through
  `scripts/gpu-sources.sh save` as
  `gpu/patches/metal2vulkan/0033-Make-native-narrow-buffer-storage-optional-at-the-ru.patch`.
  Full upstream CI has not been run.
- With this candidate, the native host initializes on Adreno 640 and listens on
  a private socket. The isolated guest `tests/guest/native-metal-probe.c` creates
  a Metal device, renders a triangle and copies its texture into a shared buffer:
  3,782 pixels checked, zero wrong, guest exit 0. Evidence:
  `build/mainline-gpu/render-{host,guest}.log`.
- The probe's address-based compute test fails: the GPU reads unmapped address
  `0x400000000000` (the guest context VA base), and MSM recovers the GPU. The
  region-backed buffer advertises a guest-picked address while the runtime uses
  a different Vulkan device address (`rt-gpu-address-unpinned`). This is a second
  integration blocker, not evidence that triangle rendering failed. Evidence:
  `build/mainline-gpu/address-fault-host.log` and
  `build/mainline-gpu/address-fault-metal-guest.log`.
  Resolve this contract before enabling the native backend for the full system.
- Tests used distinct scratch arenas and sockets beside the existing CPU iOS
  session. No panel restart, RPM install, reboot or global graphics replacement
  has been performed. Native Wayland presentation remains unimplemented.
- The WSL `HCS_E_CONNECTION_TIMEOUT` is no longer reproducible; its cause has
  not been established. All subsequent work uses `Ubuntu-22.04`, verified as
  Ubuntu 22.04.3 LTS, per user instruction. LLVM/Clang/LLD 20 are installed in
  that distribution. SPIRV-Tools 2025.3 (SDK tag `vulkan-sdk-1.4.321.0`) was
  built there: the system validator and the earlier SDK 1.4.304 validator lack
  `--allow-offset-texture-operand`, so their argument errors are tooling failures.
  The updated translator expectation and full access rerun pass with the new
  validator. Evidence: `build/mainline-gpu/narrow-tests.log`.
- A native Vulkan address-chasing probe now passes on the device: the shader
  reads two GPU pointers from a buffer, uses them to read 256 source words and
  write 256 computed results, with zero wrong values. This directly checks the
  physical-pointer operation the failing guest needs, independently of its
  address contract. Sources: `sailfish/vulkan-probe.c` (address mode) and
  `sailfish/vulkan-address-probe.comp`; evidence:
  `build/mainline-gpu/vulkan-address-probe.log`. The private ICD's advertised
  API was corrected to the actual 1.3.318; no system ICD was installed.
- `gpu-host` now negotiates `PRIVATE_BLOCKS` and bridges PrivateTake/PrivateGive
  using the existing protocol, including host answer validation. No wire change,
  guest bundle rebuild, or fabricated feature is needed. The isolated guest's
  `private-address` mode copies input into a Private buffer, follows its real
  GPU address in Metal compute, then copies its changes back for checking.
  It passes compute address read/write and the 3,782-pixel triangle, exit 0.
  One measured Private address is `0x104bb0000`. Evidence:
  `build/mainline-gpu/private-{host,guest}.log`.
- Shared region buffers still advertise guest-picked addresses. Do not enable
  full-system GPU acceleration yet: complete Shared pool/import address support
  next, respecting memory ownership, mapping lifetime and context cleanup.
  The host's existing pool callbacks and the guest's existing PoolTake/PoolGive
  ABI are the first implementation path to examine; do not silently expand the
  pages-only address query or rewrite arbitrary pointer values in shader data.
- During the latest check the panel service is already inactive and no iOS
  process is listed; this investigation did not stop or restart that service.
  Only isolated test hosts were started and stopped. The guest probe and its
  two shader files were hash-checked and removed after the new test. Private
  development libraries, scratch and diagnostic logs remain under the tracked
  cache directory for continuation. No RPM installation or reboot has occurred.

## Continuation after the Shared pool implementation

The progress entries above describe earlier stages. The following supersedes
their pending Shared pool and installation status, while retaining the evidence.

- The intervening implementation added dedicated Shared DMA-BUF allocations,
  host PoolTake/PoolGive forwarding with SCM_RIGHTS, and guest CPU mappings in
  `kernel/gpu.cpp`. Exported patches are metal2vulkan `0034` and reims-vgpu
  `0021`. Their broader allocation/coherence/lifetime review and full upstream
  test suites remain outstanding; basic success does not establish every path.
- Resumed an isolated apps-only boot with missing-call diagnostics and retained
  thread stacks. SpringBoard and backboardd remained alive; the panel stream
  advanced through frame sequence 13 with different frame checksums. The host
  completed actual application work, including icon services and widget rendering.
  This does not prove a particular visible screen or continuous animation FPS.
  Logs: `build/mainline-gpu/resume-boot-{guest,host,frames}.log`.
- Installed the already-built `harbour-guest-panel-0.5.0-9.aarch64.rpm` after
  preserving the previous logs and stopping only the investigation's transient
  boot. Embedded build time is Unix `1797077937`. SHA-256:
  `09ffee062a0c531c77985577ee275732732db449eea78d9f79f24209e80e774c`.
  `rpm -V harbour-guest-panel` is clean. The verified release 7 RPM is retained
  in the private development directory as a rollback package.
- Started the installed panel service. `/proc` confirms the running host is
  `/usr/libexec/harbour-guest-panel/native-gpu/gpu-host`, loading its packaged
  Vulkan loader, Turnip and `libreims_vgpu.so`. launchd, SpringBoard and
  backboardd run the installed `/usr/libexec/harbour-guest-panel/ikernel`.
  Actual MercuryPosterExtension calls continue in the installed host log.
- Repeated both guest tests using the installed RPM binaries and libraries,
  separate sockets and scratch: Shared source address `0x105bc1000`, Private
  source address `0x104bd0000`; both compute read/write PASS, both triangle
  readbacks check 3,782 pixels with zero wrong, exit 0. Each test's executable
  and shaders were hash-checked and removed. Logs:
  `build/mainline-gpu/installed-{shared,private-address}-{host,guest}.log`.
- Current default is applications on Metal with CPU system compositing and
  copied frame output. Full Metal system compositing, native Wayland GPU buffer
  presentation and user visual/input acceptance remain open. No reboot or
  global graphics replacement was performed. The installed panel is left running.
- Some widget extension processes ended with host signal 9 during the installed
  boot; the cause is unverified. Kernel journal queries returned no entries, so
  that query is not sufficient evidence that no GPU or memory fault occurred.
  RPM build lint also reports existing/static-binary and CRLF metadata issues;
  these must be addressed or explained before calling the packaging lint clean.

## Descriptor validation and release 10

- Reconfirmed Ubuntu-22.04 reports Ubuntu 22.04.3 LTS. The existing panel,
  native host, SpringBoard and backboardd remained alive. Current `dmesg` has
  no OOM, GPU fault or recovery messages; this does not establish the earlier
  widget signal-9 cause. Evidence: `build/mainline-gpu/continuation-kernel.log`.
- Hardened `kernel/gpu.cpp` reply descriptor reception through `gpu_fds.h`:
  reject truncated ancillary data and multiple descriptors, closing every
  received descriptor on rejection. Previously only the first descriptor was
  extracted and `MSG_CTRUNC` was ignored. A real SOCK_SEQPACKET regression test
  covers normal, missing, multiple, ancillary-truncated and data-truncated
  replies, repeated 100 times with descriptor counts. All 600 transfers pass
  under ASan/UBSan on WSL and as arm64 code on the device. The temporary device
  executable was hash-checked and removed. Evidence: `fd-device-test.log`.
- Added `sailfish/prepare-native-vulkan.py` to verify the two pinned arm64
  package hashes before extraction; `build-native-gpu.sh` calls it. Documented
  the native build inputs and SDK staging. Converted the build scripts,
  desktop/service metadata and spec to LF. Desktop lint and changelog-version
  warnings are resolved. Other lint findings remain, including CRLF in the
  staged license, static executables and the private loader RPATH.
- Built and installed `harbour-guest-panel-0.5.0-10.aarch64.rpm`, 22,145,900
  bytes, build epoch 1797082512, SHA-256
  `f062d8c526a742ae19a233f41ce9429e60a373ce3c4dc6f106cc9f2b8ee1932f`.
  Installed version and clean `rpm -V` verified. Shared and Private isolated
  Metal tests using the installed binaries both pass address compute and
  3,782-pixel triangle readback with zero wrong, exit 0. Guest test files were
  hash-checked and removed. Evidence: `rpm10-{shared,private}-result.log`.
- The existing user session was not restarted. Its PIDs remain 18737 (panel),
  18767 (GPU host), 18792 (launchd), 18843 (SpringBoard), 18852 (backboardd),
  so they retain release-9 executable mappings marked `(deleted)` after the
  package replacement. Release 10 has been exercised by the isolated tests;
  a complete normal boot of release 10 is still unverified. Full Metal system
  compositing, native Wayland output, and the upstream DMA-BUF coherence/API
  review remain outstanding.

## Upstream v0.6 integration

- Fetched official `v0.6`, fast-forwarded main from `40abc64` to `bb5e85d`,
  then reapplied the local Sailfish changes. The complete pre-merge state is
  retained as `stash@{0}` (`sailfish native GPU before v0.6 integration
  2026-12-12`); both upstream GPU working repositories also have
  `backup/pre-v06-20261212` branches.
- Adopted upstream network interface, routing and DNS implementation in place
  of the overlapping local implementation. Retained local camera/GNSS links,
  kqueue socket-registration fixes, native Shared/Private GPU support and the
  software-compositor selection. Shared fwprep installation retains upstream
  macOS cryptex/data handling as well as the Sailfish setup entry point.
- Verified official v0.6 APK SHA-256
  `a4b7cf4301c6d88008ebff44141356c4bcd71308b04e8a9189c143a6d7a6f31c`
  and refreshed its guest bundle, DNS/camera components and Android GPU assets.
  Reapplied the v0.6 GPU patch series; the local narrow-storage and Shared
  DMA-BUF patches are now metal2vulkan 0038/0039. Fixed the floor test count
  after upstream removed two required features, through a signed-off fixup
  squashed into the original patch and `gpu-sources.sh save`.
- Built on Ubuntu 22.04.3 LTS with verified Go 1.26.0, Rust nightly
  2026-11-03 and GNU arm64 cross tools. fwprep tests pass, all 49 runtime floor
  tests and 21 translator access tests pass, and the 600-transfer GPU descriptor
  regression passes. Native runtime/helper/host, ikernel and fwprep rebuilt.
- Packaged `harbour-guest-panel-0.6.0-1.aarch64.rpm`: 22,364,320 bytes,
  build epoch 1797083786, SHA-256
  `205e3bac4d6cd09a9e3e7f186fb7c8751db4104e88f46a33f207b54587533ac9`.
  Extracted the RPM and compared loadable binary images of ikernel, fwprep,
  native host/runtime/helper to the new inputs (RPM processing changes ELF
  debug/section metadata); guest Metal executable matches byte-for-byte.
  The package is built with `--with mainline`. Remaining RPM lint findings
  include static executables, private RPATHs and the empty wire marker; lint
  is not clean. This request produced the package without installing it or
  restarting the device session. v0.6 on-device runtime remains unverified.


## v0.6 on-device verification

- Device baseline before install: Xiaomi Pad 5 nabu, Sailfish OS 5.3.0.26,
  kernel 7.3.6-0-sm8150; installed package was 0.5.0-10.
- Uploaded and hash-verified the v0.6 RPM before privileged installation:
  `harbour-guest-panel-0.6.0-1.aarch64.rpm`, 22,364,320 bytes, SHA-256
  `205e3bac4d6cd09a9e3e7f186fb7c8751db4104e88f46a33f207b54587533ac9`.
  `rpm -Uvh` completed, the installed identity is `0.6.0-1 aarch64` with build
  epoch `1797083786`, and `rpm -V harbour-guest-panel` is clean.
- The installed native stack passed isolated Metal tests for both Shared and
  Private storage. Each test used the real Turnip Adreno (TM) 640; GPU-address
  compute read/write passed and the triangle readback checked 3,782 pixels with
  zero wrong pixels. Test payloads were hash-checked and removed afterward.
- Started the user service and reloaded its unit with `systemctl --user daemon-reload`.
  The normal 0.6 session is running with panel PID 38762, native GPU host PID
  38796, ikernel/launchd PID 38821, and SpringBoard/backboardd guest services.
  The GPU host log records ongoing SpringBoard command submissions and no GPU
  fault or recovery messages in the captured kernel log.
- This verifies package installation, native GPU initialization, guest Metal
  compute/address handling, and normal service boot. User-visible touch/display
  acceptance and native Wayland direct presentation remain separate checks; the
  current mode intentionally uses native Vulkan for applications and a CPU
  compositor with copied display output. The previous 0.5 RPM remains on the
  device cache for rollback.


## Upstream main update (2026-12-13)

- Merged 33 commits after v0.6 through `cf4c80a`. Package release is
  `0.6.0-2`; upstream has not published a newer release tag.
- Adopted upstream stream-socket readiness and EV_CLEAR handling, replacing
  overlapping local kqueue changes. Preserved the Sailfish setup entry point
  while adopting the faster APFS install pipeline and phase timing. Restored
  the setup/download progress record helper needed outside installFirmware.
- Sailfish fwprep now builds through upstream with-apfs.sh. The arm64 static
  binary links zlib 1.3.1 and includes its license notice.
- GPU patches replayed and exported with gpu-sources.sh save; upstream narrow
  unsigned-to-float fix is patch 0038, local optional narrow storage and Shared
  DMA-BUF changes are 0039/0040. The native library and host are rebuilt from
  these sources; the distributed guest bundle remains the verified official
  v0.6 asset (a new iOS guest bundle is not built by the Sailfish pipeline).
- Checks: fwprep/AEA tests, 49 runtime floor tests, 21 translator access tests, the new narrow integer
  conversion regression, frame-hint regression and
  600 descriptor transfers pass. RPM build/contents verification follows.
  This update does not install or restart the device session.

- Built `harbour-guest-panel-0.6.0-2.aarch64.rpm` with mainline support,
  22,413,623 bytes, SHA-256
  `d1061678f4f2f994ec340714ee0cd750adf679e64c370b33dc20ce1fa2e50373`.
  SDK lint still reports 7 errors and 5 warnings (including existing static
  executables and private RPATHs); packaging succeeds with its configured
  TreatErrorsAsWarnings. This is not a clean lint result.
- Extracted the RPM and verified all six core/native/guest loadable binary
  images match current build inputs.


## iPadOS integration (2026-12-13)

- Add Sailfish system selection for iPhone14,7 and iPad14,1, remembering the
  selected model. Normal launcher entry opens selection even when iPhone is
  already prepared; explicit `--device MODEL` can launch directly.
- iPad mini 6 uses iPadOS 27.2.1 / 24B156, Apple's upstream Device.java URL,
  11,076,975,641-byte archive and SHA-256 from the ipsw.me device API queried
  on 2026-12-13. Full download/import verification remains mandatory.
- Pass the selected device into the existing fwprep firmware map. Preserve the
  iPhone CLI default. Add device markers to setup staging/published directories,
  reject cross-device reuse, and retain legacy phone stages.
- Separate iPad installation directory, per-install kernel scratch arena, GPU
  working directory, and logs. Existing upstream registry/identity preparation
  supplies iPad display size (1488x2266), model, and iOS boot behavior.
- Validate fwprep/AEA tests, including profile rejection and stage isolation;
  build arm64 fwprep and Sailfish UI in Ubuntu-22.04 / Sailfish SDK.
- User explicitly deferred real-image boot tests. No iPad IPSW download, device
  install, existing iPhone restart, or real-image boot was performed.
- Package release: 0.6.0-3, mainline variant. macOS remains outside this change.

## 2026-12-25 unified RPM verification

- The standard PowerShell build produced `harbour-guest-panel-0.12.0-6.aarch64.rpm`
  with both hosts, a private Turnip ICD and the two Vulkan package notices.
  The GPU sources matched the pinned series. The current upstream runtime
  already handles optional 8-bit and 16-bit storage on Adreno 6xx.
- Upgraded nabu on `7.3.6-0-sm8150` from 0.12.0-5. Upload and build SHA-256
  matched and `rpm -V` reported no changes. Auto started iPhone14,7 at
  780x1688 and 60 Hz. The SDL panel reported its first presentation at 17.876 s.
- The native host mapped the packaged Freedreno driver and opened renderD128.
  MSM GPU engine time reached 71,312,016 ns. A MercuryPosterExtension sample
  recorded 18 draws and an intents_helper sample recorded three dispatches.
  Auto kept backboardd on the CPU. No full compositor or Android device test.
- Some widgets were shed under memory pressure. Stopping the transient test
  unit timed out. No guest or GPU host process remained after cleanup.
