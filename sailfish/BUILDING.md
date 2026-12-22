# Sailfish RPM 打包

## 只改面板和 QML

在本机 `D:\code\iDroid` 下打开 PowerShell，执行以下命令打 Jolla Phone 的标准包。

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File sailfish/build-rpm.ps1
```

脚本使用 Ubuntu-22.04 的 `pc` 用户，`stage-rpm.sh` 在 `/home/pc/code` 下新建独立目录并记录到 `build/sailfish-panel/stage.txt`。脚本会处理许可证、desktop、service 和 spec 的换行，使用 WSL root 调用 `/srv/sailfishos/sdks/sfossdk/sdk-chroot -u pc -m all`，加载 `/home/pc/.hadk.env` 后执行 `mb2 -t SailfishOS-latest-aarch64 -s sailfish/rpm/harbour-guest-panel.spec build`。成功后校验摘要并导出到 `build/sailfish-panel/`。暂存目录保留供排查。

该命令复用 `build/` 里的内核、fwprep、GPU 库和 guest 文件。修改这些组件后先执行下一节相应步骤。主线 Linux 平板需要额外暂存 `build/mainline-gpu/dma/`，按 [README](README.md) 的 `--with mainline` 流程构建。

从 0.7.1-5 开始，PowerShell 每次调用 `build-gpu-host.ps1` 重编 Android GPU host。默认使用 `D:/android_sdk/ndk/28.2.13676358`，其他位置设置 `$env:ANDROID_NDK` 指向 Windows NDK 根目录。首次构建在 LF 检出的仓库运行 `bash scripts/gpu-sources.sh reims-vgpu`，准备 `work/src/reims-vgpu` 的头文件。先运行下方 `prepare-gpu.py` 准备链接库。生成的 `build/libgpuhost.so` 在 SDK 暂存时覆盖 APK 旧 host，保留 acd809bf 的 iOS 和 watchOS 两套 wire 3 Metal bundle、Vulkan 库和编译助手。不要跳过 PowerShell 入口直接复用旧暂存目录。修改 `tools/fwprep` 后也需先重建它，旧版本不认识 `cache -screen-only`。

## 首次准备或更新组件

通过 `wsl -d Ubuntu-22.04 -u pc` 进入 Bash，直接执行下面的命令。确保仓库的 shell 脚本使用 LF，避免 PowerShell 多行管道带入 CR。SDK 的 usr/bin 仅供 chroot 使用。

```bash
set -e
cd /mnt/d/code/iDroid
export PATH=/home/pc/.cache/idroid-toolchain/go/bin:/usr/local/bin:/usr/bin:/bin
go version # Go 1.26.0
sh sailfish/build-ikernel.sh
python3 sailfish/prepare-gpu.py --apk build/sailfish-gpu/iDroid-acd809bf.apk
LD64=ld64.lld-20 python3 scripts/build-location.py
(cd tools/fwprep && sh with-apfs.sh test ./...)
CGO_CFLAGS=-I/home/pc/code/zlib-arm64/install/include \
CGO_LDFLAGS=-L/home/pc/code/zlib-arm64/install/lib \
ZLIB_LICENSE=/home/pc/code/zlib-arm64/zlib-1.3.1/LICENSE \
sh sailfish/build-fwprep.sh
```

上游 `beta` 标签会移动，请保留与 `acd809bf` 匹配的 APK。仅在该标签仍指向相同构建时可省略 `--apk` 和路径。脚本校验固定版本和 SHA-256，读取上游许可证需要联网。确认 `build/sailfish-gpu/` 有 `idroid-installd`、`fwprep` 和许可证，`build/sailfish-kernel/ikernel` 与 `build/guest-location/idroid-gps.dylib` 均已生成。

遇到 `cannot find -lz` 时检查上述 lib 目录下的 aarch64 静态库 `libz.a`。如需重建，在 `/home/pc/code/zlib-arm64/zlib-1.3.1` 源码目录运行 `CHOST=aarch64-linux-gnu ./configure --static --prefix=/home/pc/code/zlib-arm64/install` 和 `make -j6 && make install`。

## 核对产物

在 WSL 仓库根目录按实际版本检查，留意 mb2 的 rpmlint 输出，SDK 可能把错误当作警告返回成功。

```bash
pkg=build/sailfish-panel/harbour-guest-panel-0.11.0-2.aarch64.rpm
rpm -qpi "$pkg"
rpm -qpl "$pkg" | grep -E '/(idroid-installd|fwprep|ikernel|bin/harbour-guest-panel)$'
sha256sum "$pkg"
```

手机上先核对上传文件的 SHA-256。安装后执行 `rpm -q harbour-guest-panel` 和 `rpm -V harbour-guest-panel`。QML 编入主程序，已经运行的旧进程需要退出后重开。升级前保存来宾系统中的工作。

## 验证手表面板

在 WSL 中运行以下命令，检查横竖屏布局、表冠点击与滚动、侧键按下及取消释放。`tools/fwprep` 的测试覆盖手表固件参数和安装目录隔离。真机启动和表盘显示需要另外验证。

```bash
g++ -std=c++11 -fPIC sailfish/tests/watch-panel.cpp $(pkg-config --cflags --libs Qt5Core) -o build/test-watch-panel
build/test-watch-panel
```

## 验证 CarPlay Wi-Fi 快照

在 WSL 仓库根目录运行下面的测试。它用假的 ConnMan 属性和回环 IPv4 组装一个关联 BSS，再把快照交给内核的 WIF1 解码器和 `CURRENT_NETWORK` 查询，覆盖 RSSI 有符号值及 8 位回绕表示。它不会连接 Sailfish D-Bus，也不验证真实蓝牙或 CarPlay 接收端。

```bash
g++ -std=c++17 -fPIC sailfish/tests/wlan-state.cpp sailfish/wlan-link.cpp \
  $(pkg-config --cflags --libs Qt5Network Qt5DBus) -o build/test-wlan
build/test-wlan
```
