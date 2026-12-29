# Sailfish RPM 打包

## 只改面板和 QML

在本机 `D:\code\iDroid` 下打开 PowerShell，执行以下命令打同时支持 Android 适配设备和主线 Linux 平板的统一包。

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File sailfish/build-rpm.ps1
```

脚本使用 Ubuntu-22.04 的 `pc` 用户，`stage-rpm.sh` 在 `/home/pc/code` 下新建独立目录并记录到 `build/sailfish-panel/stage.txt`。脚本会处理许可证、desktop、service 和 spec 的换行，使用 WSL root 调用 `/srv/sailfishos/sdks/sfossdk/sdk-chroot -u pc -m all`，加载 `/home/pc/.hadk.env` 后执行 `mb2 -t SailfishOS-latest-aarch64 -s sailfish/rpm/harbour-guest-panel.spec build`。成功后校验摘要并导出到 `build/sailfish-panel/`。暂存目录保留供排查。

该命令复用 `build/` 里的内核、fwprep、Android Vulkan 库和 guest 文件。首次打包前按 [README](README.md) 准备两个固定版本的 arm64 deb 包、Rust nightly 和交叉编译器。每次打包会在 WSL 中执行 `build-panel-gpu.sh`，核对 GPU 源码和补丁，增量编译 Linux 后端，并同步同版本头文件。Git 和 Cargo 缓存默认在 `~/.cache/idroid-panel-gpu/`。

从 0.7.1-5 开始，PowerShell 每次调用 `build-gpu-host.ps1` 重编 Android GPU host。默认使用 `D:/android_sdk/ndk/28.2.13676358`，其他位置设置 `$env:ANDROID_NDK` 指向 Windows NDK 根目录。默认使用 `build/sailfish-gpu-headers/` 下同步的头文件。先运行下方 `prepare-gpu.py` 准备链接库。生成的 `build/libgpuhost.so` 在 SDK 暂存时覆盖 APK 旧 host，保留 v0.13.0 的 iOS 和 watchOS 两套 wire 3 Metal bundle、Vulkan 库和编译助手。不要跳过 PowerShell 入口直接复用旧暂存目录。修改 `tools/fwprep` 后也需先重建它，旧版本不认识 `cache -screen-only`。

## 首次准备或更新组件

通过 `wsl -d Ubuntu-22.04 -u pc` 进入 Bash，直接执行下面的命令。确保仓库的 shell 脚本使用 LF，避免 PowerShell 多行管道带入 CR。SDK 的 usr/bin 仅供 chroot 使用。

```bash
set -e
cd /mnt/d/code/iDroid
export PATH=/home/pc/.cache/idroid-toolchain/go/bin:/usr/local/bin:/usr/bin:/bin
go version # Go 1.26.0
sh sailfish/build-ikernel.sh
python3 sailfish/prepare-gpu.py --apk build/sailfish-gpu/iDroid-v0.13.0.apk
LD64=ld64.lld-20 python3 scripts/build-location.py
(cd tools/fwprep && sh with-apfs.sh test ./...)
CGO_CFLAGS=-I/home/pc/code/zlib-arm64/install/include \
CGO_LDFLAGS=-L/home/pc/code/zlib-arm64/install/lib \
ZLIB_LICENSE=/home/pc/code/zlib-arm64/zlib-1.3.1/LICENSE \
sh sailfish/build-fwprep.sh
```

可省略 `--apk` 和路径，直接下载上游正式版 APK。脚本校验固定版本和 SHA-256，只有本地缺少对应摘要的许可证时才会重新下载。升级时用各固定提交的 LICENSE 核对摘要。确认 `build/sailfish-gpu/` 有统一 daemon、五个手机动态库、两套原生时钟适配库、音频驱动、相机组件、fwprep 和许可证，并确认 `build/sailfish-kernel/ikernel` 与 `build/guest-location/idroid-gps.dylib` 均已生成。

遇到 `cannot find -lz` 时检查上述 lib 目录下的 aarch64 静态库 `libz.a`。如需重建，在 `/home/pc/code/zlib-arm64/zlib-1.3.1` 源码目录运行 `CHOST=aarch64-linux-gnu ./configure --static --prefix=/home/pc/code/zlib-arm64/install` 和 `make -j6 && make install`。

## 核对产物

在 WSL 仓库根目录按实际版本检查，留意 mb2 的 rpmlint 输出，SDK 可能把错误当作警告返回成功。

```bash
pkg=build/sailfish-panel/harbour-guest-panel-0.13.0-7.aarch64.rpm
rpm -qpi "$pkg"
rpm -qpl "$pkg" | grep -E '/(idroid-daemon|fwprep|ikernel|bin/harbour-guest-panel|libgpuhost.so|native-gpu/.*)$'
sha256sum "$pkg"
```

手机上先核对上传文件的 SHA-256。安装后执行 `rpm -q harbour-guest-panel` 和 `rpm -V harbour-guest-panel`。QML 编入主程序，已经运行的旧进程需要退出后重开。升级前保存来宾系统中的工作。

## 界面翻译

WSL 构建需要 Qt 5 的 `lrelease` 和 `lupdate`（Ubuntu 的 `qttools5-dev-tools`）。QML 使用 `qsTr()`，面板 C++ 使用 `QCoreApplication::translate("iFish", ...)`。修改文案后在 WSL 仓库根目录更新翻译，补齐各语言的 TS 文件并运行检查。新增语言可使用 `ifish_<语言代码>.ts` 文件名。暂存脚本将翻译编译到 RPM，启动时按系统语言加载，缺少译文时显示英文。

```bash
(cd sailfish && lupdate *.cpp *.qml -locations none -no-obsolete -ts translations/ifish_*.ts)
python3 sailfish/tests/translations.py
```

## 0.13 面板测试

从 WSL 仓库根目录运行。测试只使用临时目录、本地套接字和模拟音频输出。

```bash
set -e
for t in phone-display guest-lock cellular-report camera-controls location-report share-batch package-records watch-panel clock-pair alarm-pair; do
    g++ -std=c++11 -fPIC "sailfish/tests/$t.cpp" $(pkg-config --cflags --libs Qt5Core) -o "build/test-$t"
    "build/test-$t"
done
moc sailfish/audio-link.h -o build/moc_audio.cpp
g++ -std=c++11 -fPIC sailfish/tests/audio-link.cpp sailfish/audio-link.cpp build/moc_audio.cpp \
    $(pkg-config --cflags --libs Qt5Core Qt5Network Qt5Test) -o build/test-audio
build/test-audio
for t in clock-link alarm-link; do
    g++ -std=c++11 -fPIC "sailfish/tests/$t.cpp" sailfish/clock-link.cpp \
        $(pkg-config --cflags --libs Qt5Core Qt5Network Qt5Test) -o "build/test-$t"
    "build/test-$t"
done
export PATH=/home/pc/.cache/idroid-toolchain/go/bin:$PATH
(cd tools/fwprep && sh with-apfs.sh test -run 'TestWatch(Alarm|Timer)Event' -count=1 .)
(cd tools/fwprep && sh with-apfs.sh build -o "$PWD/../../build/fwprep-wake-test" .)
g++ -std=c++11 -fPIC sailfish/tests/watch-timer-wake.cpp sailfish/watch-timer-wake.cpp \
    $(pkg-config --cflags --libs Qt5Core Qt5Test) -o build/test-watch-timer-wake
build/test-watch-timer-wake "$PWD/build/fwprep-wake-test"
```

在有 Wayland 会话的 Sailfish 设备上，保留 tests 目录和上一级 QuickShare.qml、Cover.qml 的相对位置，运行 `python3 sailfish/tests/quickshare.py`。脚本需要 python3-dbus、PyGObject、dbus-run-session 和 qmlscene，单独创建模拟服务，验证选择页的状态变化。手机上实际传输需用户选择接收方。

## 验证手表面板

在不支持 Arm DotProd 的设备上，ikernel 遇到 UDOT 或 SDOT 时会执行软件兼容路径。以下测试覆盖 watchOS 启动时用到的两条指令、索引形式、累加溢出和寄存器重叠。

```bash
g++ -std=c++20 -fsanitize=undefined sailfish/tests/dotprod.cpp -o build/test-dotprod
build/test-dotprod
```

在 WSL 中运行以下命令，检查横竖屏布局、表冠点击与滚动、侧键按下及取消释放。`tools/fwprep` 的测试覆盖手表固件参数和安装目录隔离。真机启动和表盘显示需要另外验证。

```bash
g++ -std=c++11 -fPIC sailfish/tests/watch-panel.cpp $(pkg-config --cflags --libs Qt5Core) -o build/test-watch-panel
build/test-watch-panel
```

## 验证 CarPlay Wi-Fi 快照

在 WSL 仓库根目录运行下面的测试。用模拟 ConnMan 属性和回环 IPv4 验证 WIF1 与上游 IDWF、IDWS 记录，并用私有套接字验证离线、分段 IDWC 请求和重连。测试不涉及真实蓝牙或车机。

```bash
g++ -std=c++17 -fPIC sailfish/tests/wlan-state.cpp sailfish/wlan-link.cpp \
  $(pkg-config --cflags --libs Qt5Network Qt5DBus Qt5Test) -o build/test-wlan
build/test-wlan
```
