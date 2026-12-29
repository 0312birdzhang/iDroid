# SPDX-License-Identifier: GPL-3.0-or-later
Name:       harbour-guest-panel
Version:    0.13.0
Release:    7
Summary:    iFish - iDroid client for Sailfish OS
License:    GPLv3+
URL:        https://idroid.run/
Source0:    %{name}-%{version}.tar.bz2
BuildRequires: pkgconfig(Qt5Gui)
BuildRequires: pkgconfig(Qt5DBus)
BuildRequires: pkgconfig(Qt5Network)
BuildRequires: pkgconfig(Qt5Positioning)
BuildRequires: pkgconfig(Qt5Qml)
BuildRequires: pkgconfig(Qt5Quick)
BuildRequires: pkgconfig(Qt5Sensors)
BuildRequires: pkgconfig(gstreamer-app-1.0)
BuildRequires: pkgconfig(gstreamer-video-1.0)
BuildRequires: pkgconfig(wayland-client)
BuildRequires: pkgconfig(wayland-scanner)
BuildRequires: pkgconfig(sdl2)
BuildRequires: qt5-qmake
Requires:   systemd
Requires:   sailfishsilica-qt5
Requires:   qml(Nemo.KeepAlive)
Requires:   qml(Nemo.DBus)
Requires:   qml(Amber.Mpris)
Requires:   /usr/bin/pacat
Requires:   qml(Sailfish.Pickers)
Requires:   qml(Qt.labs.folderlistmodel)
Requires:   qt5-plugin-position-geoclue
Requires:   ca-certificates
ExclusiveArch: aarch64

%global gpu_dir %{_prefix}/libexec/droid-hybris/system/bin/%{name}
%global native_dir %{_libexecdir}/%{name}/native-gpu
%global __requires_exclude_from ^(%{gpu_dir}|%{native_dir})/.*
%global __provides_exclude_from ^(%{gpu_dir}|%{native_dir})/.*

%description
Download and prepare iOS, iPadOS or watchOS firmware.
Display and control the prepared system with iDroid.

%prep
%setup -q

%build
%{__cxx} %{optflags} -std=c++14 -fPIE -pie -Wl,-s -o sdl-panel sailfish/sdl-panel.cpp $(pkg-config --cflags --libs sdl2)
wayland-scanner client-header sailfish/panel-wayland.xml sailfish/panel-wayland-client.h
wayland-scanner private-code sailfish/panel-wayland.xml sailfish/panel-wayland-client.c
%{__cc} %{optflags} -std=gnu11 -fPIE -pie -Wl,-s -o display-relay tools/display-relay.c
# Keep the Android shim free of glibc dependencies and symbol versions.
%{__cc} -std=gnu11 -O2 -fPIC -ffreestanding -fno-stack-protector -fvisibility=hidden \
    -nostdlib -shared -Wl,-soname,libidroid_refresh.so,-z,now,-s \
    -o libidroid_refresh.so sailfish/android-refresh.c
%qmake5 sailfish/panel.pro IFISH_VERSION=%{version}-%{release}
%make_build

%install
%qmake5_install
install -d %{buildroot}%{_datadir}/%{name}/translations
install -m644 sailfish/translations/ifish_*.qm %{buildroot}%{_datadir}/%{name}/translations/
install -D -m755 sdl-panel %{buildroot}%{_libexecdir}/%{name}/sdl-panel
install -D -m755 display-relay %{buildroot}%{_libexecdir}/%{name}/display-relay
install -D -m755 build/sailfish-gpu/fwprep %{buildroot}%{_libexecdir}/%{name}/fwprep
install -D -m755 build/sailfish-kernel/ikernel %{buildroot}%{_libexecdir}/%{name}/ikernel
install -D -m644 build/sailfish-gpu/idroid-daemon %{buildroot}%{_datadir}/%{name}/guest/idroid-daemon
for lib in status-bar map-snapshot camera-zoom sensors airdrop; do
    install -m644 "build/sailfish-gpu/idroid-$lib.dylib" %{buildroot}%{_datadir}/%{name}/guest/
done
install -D -m644 build/sailfish-gpu/ISP.mediacapture %{buildroot}%{_datadir}/%{name}/guest/ISP.mediacapture
for target in native-clock-phone native-clock-watch; do
    install -D -m644 "build/sailfish-gpu/$target/idroid-stopwatch.dylib" "%{buildroot}%{_datadir}/%{name}/guest/$target/idroid-stopwatch.dylib"
done
for part in Info.plist iDroidAudio; do
    install -D -m644 "build/sailfish-gpu/iDroidAudio.driver/$part" "%{buildroot}%{_datadir}/%{name}/guest/iDroidAudio.driver/$part"
done
install -D -m644 build/guest-location/idroid-gps.dylib %{buildroot}%{_datadir}/%{name}/guest/idroid-gps.dylib
chmod 644 %{buildroot}%{_datadir}/applications/%{name}.desktop \
    %{buildroot}%{_datadir}/icons/hicolor/128x128/apps/%{name}.png \
    %{buildroot}%{_prefix}/lib/systemd/user/%{name}.service
gpu=%{buildroot}%{gpu_dir}
bundle=reims-graphics.bundle
# Keep the APK's Android ELF relocation metadata. The SDK strip pass skips
# non-executable staging files. Set the installed executable modes below.
install -D -m644 build/sailfish-gpu/libgpuhost.so "$gpu/libgpuhost.so"
install -D -m644 libidroid_refresh.so "$gpu/libidroid_refresh.so"
install -D -m644 build/sailfish-gpu/libidroid_vulkan.so "$gpu/libidroid_vulkan.so"
install -D -m644 build/sailfish-gpu/turnip/vulkan.adreno.so "$gpu/turnip/vulkan.adreno.so"
install -D -m644 build/sailfish-gpu/libreims_vgpu_compile.so "$gpu/libreims_vgpu_compile.so"
install -D -m644 build/sailfish-gpu/libreims_vgpu.so "$gpu/libreims_vgpu.so"
for file in reims-graphics Info.plist wire-version-3 _CodeSignature/CodeResources; do
    install -D -m644 "build/sailfish-gpu/$bundle/$file" "$gpu/$bundle/$file"
    install -D -m644 "build/sailfish-gpu/watch/$bundle/$file" "$gpu/watch/$bundle/$file"
done
install -d %{buildroot}%{_datadir}/licenses/%{name}-gpu
install -m644 build/sailfish-gpu/licenses/*.txt %{buildroot}%{_datadir}/licenses/%{name}-gpu/
install -d %{buildroot}%{_datadir}/licenses/%{name}-fwprep
install -m644 build/sailfish-gpu/fwprep-licenses/*.txt %{buildroot}%{_datadir}/licenses/%{name}-fwprep/

native=%{buildroot}%{native_dir}
install -d "$native"
cd build/mainline-gpu/dma
install -m755 gpu-host reims-vgpu-compile "$native/"
install -m644 libreims_vgpu.so libvulkan.so.1 libvulkan_freedreno.so "$native/"
install -m644 libvulkan1.txt mesa-vulkan-drivers.txt %{buildroot}%{_datadir}/licenses/%{name}-gpu/
cd ../../..
install -m644 sailfish/freedreno_icd.json "$native/"

%files
%{_libexecdir}/%{name}/sdl-panel
%{native_dir}
%license LICENSE
%license %{_datadir}/licenses/%{name}-gpu
%license %{_datadir}/licenses/%{name}-fwprep
%{_bindir}/%{name}
%{_datadir}/applications/%{name}.desktop
%{_datadir}/icons/hicolor/128x128/apps/%{name}.png
%{_prefix}/lib/systemd/user/%{name}.service
%{_prefix}/lib/systemd/user/harbour-guest-watch.service
%{_libexecdir}/%{name}/display-relay
%{_libexecdir}/%{name}/fwprep
%{_libexecdir}/%{name}/ikernel
%{_datadir}/%{name}
%dir %{gpu_dir}
%attr(0755,root,root) %{gpu_dir}/libgpuhost.so
%attr(0755,root,root) %{gpu_dir}/libreims_vgpu_compile.so
%{gpu_dir}/libreims_vgpu.so
%{gpu_dir}/libidroid_refresh.so
%{gpu_dir}/libidroid_vulkan.so
%{gpu_dir}/turnip
%{gpu_dir}/reims-graphics.bundle
%{gpu_dir}/watch

%changelog
* Tue Dec 29 2026 iFish - 0.13.0-7
- Add an iFish cover, an About page and Qt translations for Chinese and Russian.

* Tue Dec 29 2026 iFish - 0.13.0-6
- Sync new one-time alarms with explicit consent on companion boots.
- Wake the visible watch panel for fresh timer and alarm events.

* Tue Dec 29 2026 iFish - 0.13.0-5
- Show local package environment records and recent guest IPA receipts in setup.

* Tue Dec 29 2026 iFish - 0.13.0-4
- Stop the selected guest and release its session lock on systemd shutdown.

* Tue Dec 29 2026 iFish - 0.13.0-3
- Feed the upstream Wi-Fi control link from ConnMan for the experimental CarPlay boot.
- Open a Quick Share recipient picker for guest AirDrop exports when sfos-quickshare is installed.
- Launch an installed Watch companion in an independent user service.
- Offer opt-in synchronization for the native stopwatch and countdown timer.

* Tue Dec 29 2026 iFish - 0.13.0-2
- Install the phone layout, camera, Maps and Core Motion components from v0.13.0.
- Add adaptive display, refresh rate, Dynamic Island, lock screen, signal and audio options.

* Mon Dec 28 2026 iFish - 0.13.0-1
- Merge upstream v0.13.0 (4303b0f1) and ship its GPU runtime and unified guest daemon.

* Sat Dec 26 2026 iFish - 0.12.0-12
- Rename the Sailfish application to iFish and restore apps-only Turnip rendering.

* Sat Dec 26 2026 iOS Panel - 0.12.0-11
- Try full watch compositing on private Turnip before the apps-only fallback.

* Sat Dec 26 2026 iOS Panel - 0.12.0-10
- Disconnect panel callbacks before releasing frame and hardware state.

* Sat Dec 26 2026 iOS Panel - 0.12.0-9
- Emulate Advanced SIMD UDOT and SDOT on CPUs without DotProd.

* Fri Dec 25 2026 iOS Panel - 0.12.0-8
- Resolve Android ICU and Vulkan HAL paths and retry with the Vulkan adapter and KGSL Turnip.

* Fri Dec 25 2026 iOS Panel - 0.12.0-7
- Allow experimental Linux 4.9 hosts with LSE and retain the PAC control check.

* Fri Dec 25 2026 iOS Panel - 0.12.0-6
- Ship the Android and native Linux Vulkan backends in one RPM.

* Thu Dec 24 2026 iOS Panel - 0.12.0-5
- Stop the guest process group before switching systems or rebooting.

* Thu Dec 24 2026 iOS Panel - 0.12.0-4
- Hold Controls to open Notification Center with a top-left swipe.

* Thu Dec 24 2026 iOS Panel - 0.12.0-3
- Open Control Center with a swipe to avoid a spurious guest error alert.

* Thu Dec 24 2026 iOS Panel - 0.12.0-2
- Expand floating controls and add managed guest restart and system selection.

* Wed Dec 23 2026 iOS Panel - 0.12.0-1
- Merge upstream v0.12.0 (84de5983) and stage its GPU and guest components.

* Wed Dec 23 2026 iOS Panel - 0.11.0-11
- Open the IPA picker independently of the hidden Qt panel under SDL and recover overlay focus.

* Wed Dec 23 2026 iOS Panel - 0.11.0-10
- Vectorize panel frame deduplication and separate scanout timings.

* Wed Dec 23 2026 iOS Panel - 0.11.0-9
- Share the latest scanout with SDL over a private Unix socket.

* Wed Dec 23 2026 iOS Panel - 0.11.0-8
- Isolate blocking GeoClue calls from panel input and presentation.

* Wed Dec 23 2026 iOS Panel - 0.11.0-7
- Pause phone frames on display off and refresh the current picture on resume.

* Wed Dec 23 2026 iOS Panel - 0.11.0-6
- Add an optional SDL2 GLES phone display with Qt fallback.

* Wed Dec 23 2026 iOS Panel - 0.11.0-5
- Negotiate opaque BGRA for copied phone frames and add optional frame timing diagnostics.

* Wed Dec 23 2026 iOS Panel - 0.11.0-4
- Keep Metal rendering and use copied frames by default for iPhone boot stability.

* Tue Dec 22 2026 iOS Panel - 0.11.0-3
- Negotiate Wayland display protocol v1 and add 60 Hz and 2x iPhone options.

* Tue Dec 22 2026 iOS Panel - 0.11.0-2
- Merge upstream acd809bf and refresh guest and GPU components.
- Restore CarPlay services only when requested by the panel.

* Sat Dec 19 2026 iOS Panel - 0.11.0-1
- Merge upstream iDroid v0.11.0 (4dd8a9ad) and refresh GPU and guest components.

* Thu Dec 17 2026 iOS Panel - 0.9.0-1
- Merge upstream iDroid 2e6f972 (v0.9 and post-v0.9 fixes) and refresh GPU runtime and guest daemons from 5f7b614.

* Tue Dec 15 2026 iOS Panel - 0.8.0-3
- Merge upstream 4bab872 and refresh the GPU runtime and watchOS Metal bundle.

* Mon Dec 14 2026 iOS Panel - 0.8.0-2
- Stack Close, Install IPA and Home vertically. Keep Home available for double taps.

* Mon Dec 14 2026 iOS Panel - 0.8.0-1
- Merge upstream v0.8 and Sailfish CarPlay. Refresh the GPU and guest components.
- Add experimental watchOS 27.2 setup, Metal bundle and Digital Crown controls.

* Mon Dec 14 2026 iOS Panel - 0.7.1-15
- Paint an opaque background behind the IPA picker and installation status.

* Mon Dec 14 2026 iOS Panel - 0.7.1-14
- Keep the floating menu input region below the Wayland message limit.

* Mon Dec 14 2026 iOS Panel - 0.7.1-13
- Open the picker outside page transitions and time the first received frame.

* Mon Dec 14 2026 iOS Panel - 0.7.1-12
- Merge upstream 184e10e and fix floating actions, picker navigation and progress.

* Mon Dec 14 2026 iOS Panel - 0.7.1-11
- Restore IPA installation to the guest overlay with a lazy native Sailfish picker.

* Mon Dec 14 2026 iOS Panel - 0.7.1-10
- Queue IPA files from the native Sailfish picker below Start and keep only Home in the guest overlay.

* Mon Dec 14 2026 iOS Panel - 0.7.1-9
- Verify RFCOMM encryption size on the same Bluetooth link via L2CAP.

* Mon Dec 14 2026 iOS Panel - 0.7.1-8
- Exercise the connected Wi-Fi BSS snapshot through the guest current-network query.

* Mon Dec 14 2026 iOS Panel - 0.7.1-7
- Publish the connected BSS for guest CURRENT_NETWORK queries.

* Mon Dec 14 2026 iOS Panel - 0.7.1-6
- Add per-boot wireless CarPlay selection and prime Wi-Fi before launchd.

* Mon Dec 14 2026 iOS Panel - 0.7.1-5
- Build the Android GPU host with external display scaler support.

* Mon Dec 14 2026 iOS Panel - 0.7.1-4
- Encode CarPlay NV12 frames through a private Sailfish AVC service.

* Mon Dec 14 2026 iOS Panel - 0.7.1-3
- Add opt-in BlueZ incoming iAP profile and virtual SDP and RFCOMM channels.

* Mon Dec 14 2026 iOS Panel - 0.7.1-2
- Experimental CarPlay kernel and optional ConnMan Wi-Fi bridge.

* Mon Dec 14 2026 iOS Panel - 0.7.1-1
- Merge v0.7.1 and open a solid full-screen IPA list directly from the panel.

* Mon Dec 14 2026 BirdZhang <0312birdzhang@gmail.com> - 0.7.0-3
- Use an opaque IPA file chooser and reject directory selections.

* Sun Dec 13 2026 BirdZhang <0312birdzhang@gmail.com> - 0.7.0-2
- Choose local IPA files and track guest installation results.

* Sun Dec 13 2026 BirdZhang <0312birdzhang@gmail.com> - 0.7.0-1
- Merge upstream iDroid v0.7 through 591e8c9 with the Sailfish port preserved.

* Sun Dec 13 2026 BirdZhang <0312birdzhang@gmail.com> - 0.6.0-4
- Add a draggable floating Home button to return to the iOS SpringBoard.

* Sun Dec 13 2026 BirdZhang <0312birdzhang@gmail.com> - 0.6.0-3
- Add separate iPadOS setup, selection, and session storage.

* Sun Dec 13 2026 BirdZhang <0312birdzhang@gmail.com> - 0.6.0-2
- Merge upstream through cf4c80a: GPU lifecycle, network readiness, timers and faster firmware preparation.

* Sat Dec 12 2026 iOS Panel - 0.6.0-1
- Merge upstream iDroid v0.6 (bb5e85d), including its network and kernel fixes.
- Update the official guest bundle and Android GPU assets to v0.6.
- Rebuild native Vulkan with the v0.6 GPU patch series and Sailfish Shared pool support.
- Preserve Sailfish location, camera, hardware integration and CPU compositor mode.

* Sat Dec 12 2026 iOS Panel - 0.5.0-10
- Validate GPU reply descriptors and close all descriptors on truncated replies.
- Document and verify the private native Vulkan build inputs.

* Sat Dec 12 2026 iOS Panel - 0.5.0-9
- Enable native application Metal rendering with CPU system compositing.
- Share addressed Shared buffers through dedicated DMA-BUF pool allocations.

* Sat Dec 12 2026 iOS Panel - 0.5.0-7
- Rebase the Linux kernel and firmware preparation tool on upstream iDroid 40abc64.
- Keep the v0.5 graphics runtime and Sailfish direct display protocol.

* Sat Dec 12 2026 iOS Panel - 0.5.0-6
- Fix Apple Maps connections with Darwin socket, kqueue, and Ethernet route support.
- Adapt the network fixes from iDroid PRs #455, #456, and #458 by ash-iir.

* Sat Dec 12 2026 iOS Panel - 0.5.0-5
- Forward Sailfish satellite positioning to Core Location in iOS.

* Sat Dec 12 2026 iOS Panel - 0.5.0-4
- Connect the upstream iOS camera provider to Sailfish droidcamsrc.

* Sat Dec 12 2026 iOS Panel - 0.5.0-3
- Forward the Sailfish battery, motion sensors, ringer profile, and time zone.
- Present the host network as a USB Ethernet interface inside iOS.

* Sat Dec 12 2026 iOS Panel - 0.5.0-2
- Install the upstream DNS bridge and register it with launchd before boot.

* Sat Dec 12 2026 iOS Panel - 0.5.0-1
- Update the Linux arm64 ikernel, fwprep, and GPU runtime to iDroid v0.5 (45d4d35).
- Preserve Android ELF relocation metadata in the packaged GPU runtime.

* Fri Dec 11 2026 iOS Panel - 0.4.1-2
- Show the Silica setup page in a QQuickView and report host requirements before setup.

* Fri Dec 11 2026 iOS Panel - 0.4.1-1
- Keep the display on during downloads and import a local IPSW from the setup page.
- Build ikernel for Linux arm64 from the merged upstream sources.

* Fri Dec 11 2026 iOS Panel - 0.4.0-1
- Download, verify and prepare iOS from the desktop launcher with pause and resume.

* Fri Dec 11 2026 iOS Panel - 0.3.0-2
- Support offscreen Android Vulkan refresh queries and detect display initialization failure.

* Fri Dec 11 2026 iOS Panel - 0.3.0-1
- Present GPU buffers through Wayland on compatible devices, with panel link fallback.

* Fri Dec 11 2026 iOS Panel - 0.2.0-2
- Use the droid-hybris executable path for Android library resolution.

* Fri Dec 11 2026 iOS Panel - 0.2.0-1
- Start the Vulkan renderer with the phone's driver and retain the panel link.

* Fri Dec 11 2026 iOS Panel - 0.1.0-1
- Add a Sailfish launcher, CPU display and touch forwarding.
