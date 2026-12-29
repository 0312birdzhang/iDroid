# iFish for Sailfish OS

Pull down on the setup page and choose **About** for the installed version, a project introduction, source code and license links. The setup, IPA picker and Quick Share windows use a monochrome iFish cover that follows the Sailfish ambience. The interface follows the system language at launch. English, Simplified Chinese and Russian are available, with English as the fallback.

See [0.13 port status](PORT-0.13.md) for implementation and device checks. The setup page keeps Start and Import above the options. The phone can use the original iPhone 14 layout, automatic sizing or a fixed logical width, at 2× or 3×. Automatic refresh follows the host screen. You can cap it at 60 or 30 Hz. Mobile signal display, guest lock screen and background playback are opt-in. The lock screen leaves authentication to Sailfish.

iOS and iPadOS use the bundled speaker driver and PulseAudio. Enabling background playback also exposes transport controls through MPRIS. Camera focus regions, exposure and rear zoom depend on droidcamsrc capabilities. Flash requests still use a preview frame.

While iOS or iPadOS is in front, drag the floating button to move it, hold it for Home, or tap it for quick actions. The panel remembers the position. Tap outside to dismiss. The notification-layer window and restricted input region follow the design in [RooTheater-SailfishOS commit 1e1afa7](https://github.com/0312birdzhang/RooTheater-SailfishOS/commit/1e1afa71128b880aa3658ff5a0cd593f2fd0ca1c).

- Back and Switcher send the same swipes as the Android panel. Tap Controls to swipe down from the top right for Control Center. Hold it to swipe down from the top left for Notification Center. Both gestures work without the guest installer service. AssistiveTouch, Wi-Fi and Location use that service to enable AssistiveTouch or open guest settings.
- The status line shows Sailfish connectivity. Audio out requests a system-wide output preference from Sailfish and marks the actual active route. Stay awake prevents display blanking while the panel is in front. Sailfish edge gestures remain available.
- In sessions launched from the app icon, confirm Systems to stop the current guest and return to setup, or hold Restart for 1.5 seconds to reboot the guest. Release early, leave the button or dismiss the menu to cancel. Save work first. Both commands use the user service to stop the old guest processes before the next boot. They are disabled for standalone command-line sessions.
- Run the UI tests with `qmltestrunner -input sailfish/tests/tst_overlay.qml` on Sailfish with Qt Quick Test. They exercise the QML with a simulated backend and leave guest settings alone.

Install the aarch64 RPM and open **iFish** from the launcher. Choose **iPhone 14 / iOS**, **iPad mini 6 / iPadOS**, or **Apple Watch Series 9 / watchOS** in the setup window, then download, import, or start the selected system. The last selected model is remembered. **Download and start** fetches the selected 27.2.1 (24B156) or watchOS 27.2 (24S118) IPSW from Apple. iPadOS preparation and launch wiring are implemented, while watchOS is experimental. The iPhone download is about 11.4 GB, iPad about 11.1 GB, and Watch about 5.6 GB. Setup needs about 51 GB for iPhone or iPad, and 25 GB for Watch. The setup window keeps the display awake during the transfer. A paused or interrupted download resumes on the next attempt.

Use **Import IPSW** to select an existing restore file for the same version and model. The app reads the selected archive in place and needs about 39 GB of free space for iPhone or iPad, or 19 GB for Watch. Both paths verify the IPSW, prepare the system, and open the panel. The first iOS boot can take several minutes while it initializes its apps.

Downloads are kept in `~/iDroid/iPhone14,7_27.2.1_24B156`. iPad downloads use `~/iDroid/iPad14,1_27.2.1_24B156`, and Watch downloads use `~/iDroid/Watch7,1_27.2_24S118`, each with a separate kernel scratch arena. New installations publish a prepared `system/` directory there. The launcher also recognizes the earlier `root/` and `ikernel` layout.

### Apple Watch Series 9 (experimental)

Choose `Watch7,1` for the 41 mm model. The 352 × 430 panel has two controls on the right. Tap the upper crown for Home or drag it vertically to scroll. Hold or tap the lower side button for power. The watch follows the host battery level and reports that it is off the charger. Its Metal bundle supports watch faces on compatible GPUs. CPU rendering can show a fallback face.

With both systems prepared in their default locations, open **Watch** from the iPhone floating menu. The watch has its own window and user service. Switch between the two running windows in Sailfish. Closing one leaves the other running. To sync the native stopwatch or a single new countdown, enable **Sync stopwatch and timer** before starting iOS, launch the companion and open the relevant clock apps on both sides. Leave both timers idle before starting a countdown.

**Sync new one-time alarms** is a separate option, off by default. Start both systems with the option enabled. Open Clock on iPhone and Alarms on the companion watch, wait a few seconds, then create a one-time alarm at an unused time. Check that it appears on the other side. Once paired, changes to the time or enabled state and deletions can propagate in either direction. Tapping Stop while both are ringing can silence both. Existing, repeating, sleep and snoozed alarms are excluded. Pairings last only for the current connection. A fresh timer or alarm can wake the foreground watch panel while the Sailfish display is on. Keep an independent alarm for anything important.

### iPhone and iPad bridges

On a prepared system, **Package records** in setup shows the local environment record and up to 50 IPA installation receipts. It cannot install or remove a package environment.

On iPhone with sfos-quickshare installed, choose AirDrop in the share sheet, then use **Find devices** and select a recipient for each file. Text and URLs are shared as text files. Check the final result in the Quick Share window before returning to iOS. This route requires a Quick Share receiver.

The experimental CarPlay option uses BlueZ and the current ConnMan network. The panel now sends the guest the upstream Wi-Fi status records. It cannot yet negotiate a dedicated head unit network. Set `IDROID_WIFI_WIF1=1` to select the legacy file interface.

On boot, the launcher installs the upstream `idroid-daemon` daemon and runs `fwprep job` to register it. It handles IPA installation and IPv4 lookups from iOS apps through the host resolver. Existing prepared systems get the bridge on their next boot.

The guest uses a virtual USB Ethernet interface over Sailfish's active network. The panel forwards battery readings from MCE and the Linux power supply, the active ringer profile from `profiled`, and available accelerometer, gyroscope, magnetometer, and orientation samples from QtSensors. It sets the guest time zone to the Sailfish time zone at boot.

On devices with `droidcamsrc`, the panel exposes the available rear and front cameras through iDroid's camera provider. It starts the Sailfish camera when iOS opens a lens. The iOS capture graph uses nominal optical properties. Still captures use a frame from the preview stream.

While the panel is active the unified daemon requests balanced or high accuracy fixes from Qt Positioning over the IDLC link. Guest apps use Core Location permissions. Set `IDROID_GPS_NMEA=1` to select the legacy external GNSS receiver. The ambient light sensor supplies illuminance where available.

The RPM builds `ikernel` and `tools/fwprep` for Linux arm64 from this source tree. It stages the Vulkan renderer and phone and watch Metal bundles from the verified iDroid v0.13.0 APK at `4303b0f1`. Sailfish requires ARM64 LSE atomics and Linux 4.9 or newer. CPUs advertising PACA also need working PAC key controls. Linux 4.9 through 4.18 is experimental. See [upstream requirements](../README.md#requirements) for Android. Devices with an Android adaptation use its Android Vulkan libraries. The same RPM includes a private glibc Vulkan loader, Turnip driver and native GPU host. On this backend, Auto uses Metal for applications with CPU system compositing and copied panel frames. Full Metal system compositing is still experimental; native Wayland GPU buffer presentation is not implemented.

While iOS is running, expand the floating menu and tap **IPA**. The native Sailfish file picker works like **Import IPSW**. Choose a storage location and select an unencrypted ARM64 `.ipa` file. The app is queued for the current system and processed by the running guest installer. Cancel to return to iOS, or follow the installation status after selecting a file. Registration does not guarantee that the app will launch.

See [WSL RPM packaging](BUILDING.md) for the PowerShell build command and toolchain paths. From the repository root, stage the verified release assets and build with the Sailfish SDK.

```sh
python3 sailfish/prepare-gpu.py
sh sailfish/build-ikernel.sh
sh sailfish/build-fwprep.sh
python3 scripts/build-location.py
```

The scripts use CMake, Go, zlib development files for the target architecture, `aarch64-linux-gnu-gcc`, and `aarch64-linux-gnu-g++`. The GNSS provider can be built with the iOS SDK or with `clang` and `ld64.lld` on Linux. Keep `build/sailfish-gpu/`, `build/sailfish-kernel/ikernel`, and `build/guest-location/idroid-gps.dylib` when staging the SDK build. The launcher starts the GPU host before `launchd` and falls back to CPU rendering if GPU initialization fails. On phones with Android Vulkan, Auto uses Metal compositing and copies frames over the panel connection. Set `IDROID_DIRECT_DISPLAY=1` for experimental Wayland buffer presentation. This can stall at the first frame on Jolla Phone. Touch, display power state and fallback copied frames use the existing panel connection.

For both backends, use WSL `Ubuntu-22.04` (Ubuntu 22.04.3 LTS).
The PowerShell entry point prepares the patched upstream sources and compiles both hosts.
Place `libvulkan1_1.4.304.0-1_arm64.deb` and
`mesa-vulkan-drivers_25.2.8-0ubuntu0.24.04.5_arm64.deb` in
`build/mainline-gpu/packages/`; these are private runtime inputs, including
their packaged copyright notices. The preparation script checks their pinned
SHA-256 values before extracting either package. It does not install them into
WSL or Sailfish. With Rust nightly `2026-11-03` and the arm64 GNU target installed:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File sailfish/build-rpm.ps1
```

The staging script includes `build/mainline-gpu/dma/` in the SDK staging tree alongside the
standard build inputs above. `CARGO_TARGET_DIR` can point to an existing Linux
build cache. The Vulkan package versions describe the bundled runtime; the
build distribution remains Ubuntu 22.04.

The iPhone setup switches request 60 Hz (otherwise 30 Hz) and optionally reduce rendering from 1170 × 2532 to 780 × 1688 with the same logical layout. Actual frame delivery depends on workload and presentation costs.

On Android adaptations, failed GPU initialization retries with copied frames, then with CPU compositing and the smaller Metal feature set. Older Vulkan drivers get a further attempt through the Vulkan 1.3 adapter. On KGSL devices the last GPU attempt uses the APK's Turnip HAL from a private directory. These attempts share one `gpu-host.log` per boot. A successful small-floor boot uses Metal for applications and keeps `backboardd` on the CPU.

To test the Android Turnip path without booting a guest, run `python3 /path/to/sailfish/tests/gpu-scaler.py --turnip` from a writable copy of the extracted Android GPU directory. The test checks the mapped driver, wire version and surface requests.

For comparisons, `harbour-guest-panel --renderer gpu-copy` keeps GPU rendering and uses the panel connection. `--renderer cpu` uses CPU rendering. Run one panel per prepared system. Set `IDROID_DISPLAY_STATS=1` to log the rate and P95 interval of the frames drawn over the copied path or acknowledged by a Wayland frame callback.

On phones, enable **SDL2 display (experimental)** in setup or use `IDROID_SDL=1` for one launch. The default is Qt (`IDROID_SDL=0`). The SDL2 helper uses Wayland and an accelerated OpenGL ES 2 renderer, independently of the guest rendering mode. It uploads the panel pixels to a streaming texture. For phone frames up to 12 MiB, ikernel writes directly into a three-slot memfd passed over a private Unix socket. SDL owns one slot until its next upload. The producer replaces any unread frame and sends one IDSH notification per pending picture. This removes loopback pixel traffic but retains the scanout and texture upload. Larger pictures and failed mapping creation use ordinary inline frames. Set IDROID_PANEL_SHM=0 to force TCP. Check for "SDL shared frames connected" and a panel-frames mapping in the helper. Run sailfish/tests/panel-frames.cpp on Linux to stress concurrent slot transfers. Direct display is disabled for SDL. Qt keeps a control-only connection for input and hardware, and resumes receiving frames if the helper fails or takes over 20 seconds to present its first frame.

On phones, MCE display-off pauses picture delivery while keeping the guest and controls connected. SDL also pauses when it loses focus. Returning to the foreground requests a fresh snapshot even for a static screen. The SDL resume log measures time from processing the resume command to the first completed presentation.

With `IDROID_DISPLAY_STATS=1`, compare SDL presents with Qt draws using the same foreground workload. SDL measures intervals between completed RenderPresent calls for new frames, excluding redraws and resetting after gaps over 500 ms. These are application timings, not compositor scanout times.

On arm64, the 8-bit scanout accumulates 16 independent pixel lanes while copying the frame. With `IDROID_COPY_TRACE=1`, `ready_us` measures preparation through acquisition of the front surface (including any GPU synchronization), `pixels_us` covers buffer setup, pixel conversion, duplicate detection and surface release, and `write_us` covers publication. Only published frames are logged.

Phone panels request opaque BGRA (IDBG) so Qt can scale a native RGB32 image. They still accept RGBA (IDFB) during negotiation and with older kernels. Set `IDROID_PANEL_BGRA=0` for the previous path. To compare the two formats on a running phone with a changing picture, run `python3 sailfish/tests/panel-formats.py PORT` on the device using the loopback port in `ikernel.log`. This opens two additional clients, so run it separately from timing tests.

For short profiling runs set `IDROID_COPY_TRACE=1`. Match `panel-copy` in `ikernel.log` to `panel-rx` and `panel-draw` in the Qt log by sequence within one connection. Socket write and receive times overlap. A replaced frame never reached the painter, and a flush does not confirm physical scanout. Keep the window exposed during measurements and check for missing journal records.

`setup.log` is written next to the IPSW. The GPU and guest logs are `gpu-host.log` and `ikernel.log` under `~/.cache/harbour-guest-panel/systems/<directory-hash>/`, alongside that system?s scratch arena and GPU work directory. The panel logs to the user service journal.

For a cross-built static zlib outside the compiler sysroot, set `CGO_CFLAGS`
and `CGO_LDFLAGS` to its include/library directories and `ZLIB_LICENSE` to its
license file when running `sailfish/build-fwprep.sh`. The fast APFS reader is
applied by upstream `tools/fwprep/with-apfs.sh` during the build.

To launch a prepared model directly without the selection window:

```sh
harbour-guest-panel --device iPad14,1
harbour-guest-panel --device Watch7,1
harbour-guest-panel --device iPhone14,7
```

`--firmware-dir DIR` overrides the selected model's default storage directory and
locks the selector for that invocation. Use it with `--device MODEL` for iPad or Watch.
`fwprep setup -device iPad14,1 -directory DIR -ikernel PATH` selects the same
verified archive and upstream iPad firmware preparation profile. The default
CLI setup model remains iPhone for compatibility. macOS is not offered yet.
