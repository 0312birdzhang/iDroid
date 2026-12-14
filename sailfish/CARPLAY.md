# Sailfish 无线 CarPlay 移植记录

目标是让 iOS Guest 在 Windows WinPlay 1.3.2 的现有局域网模式下显示独立桌面并接收触控。实体车机单独验收。

## 2026-12-14 第一阶段

- `main` 的 `eb5eb63` 保存 v0.7.1、IPA 选择器和 RPM 构建脚本。
- `sailfish/carplay` 的 `0660e43` 合入 [PR 1370](https://github.com/tiann/iDroid/pull/1370) 的 `42d53c2`。合并保留了 Sailfish 相机、定位和触觉设备接口，GPU 方法返回后的描述符回收，以及两边的 launchd 测试。
- ARM64 ikernel、fwprep 已重建。`tools/fwprep` 的 `go test ./...` 通过。编译步骤见 [BUILDING.md](BUILDING.md)。切换分支后需重建两者，避免混用忽略目录中的产物。
- `0.7.1-2` 是开发包。面板启动时设置 `IDROID_WIFI=1` 可启用 ConnMan 当前连接同步。默认关闭。该开关只控制 Wi-Fi，合入的 fwprep 和内核改动始终随包生效。
- `wlan-link.cpp` 每 5 秒异步读取 `net.connman.Manager.GetServices`，检查接口与 IPv4 地址后在 `root` 同级原子更新仅用户可读写的 `wlan-state`。断网时写入未连接状态，内核在 18 秒后丢弃过期记录。首次查询可能晚于 wifid 启动。暂未提供扫描结果、BSSID、频率和信号强度。

WSL 下从仓库根目录执行下面的测试。使用回环接口和模拟属性验证内核实际 WIF1 读取逻辑，未覆盖真机 D-Bus 和 iOS 设置页。

```sh
g++ -std=c++17 -fPIC sailfish/tests/wlan-state.cpp sailfish/wlan-link.cpp $(pkg-config --cflags --libs Qt5Network Qt5DBus) -o build/test-wlan
build/test-wlan
```

## 2026-12-14 第二阶段 · BlueZ 入站 iAP

`0.7.1-3` 默认关闭蓝牙桥。启动面板前设置 `IDROID_IAP_IN=1`，面板选择首个有有效本机地址的 BlueZ 适配器，设置 `IDROID_BT_CONTROLLER=panel`、`IDROID_PAIRED_PHONE`，同步开启 ConnMan，并在未指定时使用 WinPlay 1.3.2 的显示器 UUID。多适配器选择、扫描和主动连接未实现。先在 Sailfish 中配对 Windows 并接入同一局域网。

- `radio-link.cpp` 接受同 UID 控制器的命令 13，通过 BlueZ Profile1 注册手机端服务。只接受 BlueZ 传入、已连接且已配对的设备，要求 RFCOMM 报告至少 MEDIUM 和 7 至 16 字节密钥长度。无法读取有效长度时拒绝连接。虚拟 HCI 标识只在本次连接内有效。
- `iap-mux.cpp` 参照本仓库 Android 的 IapSdp 和 IncomingRfcomm，向 Guest 查询 SDP，建立双向 RFCOMM，处理 MTU、流控、队列上限和断开。iAP 内容由两端处理。
- JollaPhone2026 的 BlueZ 5.88 在 `hci1`。独立 ARM64 程序使用最终 RPM 构建目录内的对象文件，模拟内核控制器，两轮注册、分段命令、断开与重连通过。实查适配器 UUID 包含 `00000000-deca-fade-deca-deafdecacafe`，退出后消失。真实 ConnMan 返回的在线 Wi-Fi 生成 64 字节 WIF1，退出后删除。未启动 Guest，未替换手机上的 `0.7.1-1`。
- `build/sailfish-panel/harbour-guest-panel-0.7.1-3.aarch64.rpm` SHA-256 `f3168e89d2cdd9ca2ddf71d82ef8111fc15eb012c0098b718b89bb805625d5af`。摘要校验和面板字符串检查通过，rpmlint 仍有 5 个错误和 5 个警告。

WSL 仓库根目录运行模拟测试，覆盖 SDP、复合信令、早到数据、双向传输、信用流控、错误校验码、断开及队列溢出。

```sh
g++ -std=c++11 -fPIC -fsanitize=address,undefined sailfish/tests/iap-mux.cpp sailfish/iap-mux.cpp $(pkg-config --cflags --libs Qt5Core) -o build/test-iap
build/test-iap
```

打包后在 SDK chroot 加载 `/home/pc/.hadk.env`，进入 `build/sailfish-panel/stage.txt` 指向的目录，执行下面命令。将 `radio-device` 放在手机临时目录，面板未启用蓝牙桥时以普通用户运行 `QT_LOGGING_TO_CONSOLE=1 ./radio-device`，返回码 0 表示通过，随后清理测试程序。测试期间会短暂发布蓝牙服务。

```sh
sb2 -t SailfishOS-latest-aarch64 -m sdk-build g++ -std=c++11 -fPIC -pie -I/usr/include/qt5 -I/usr/include/qt5/QtCore -I/usr/include/qt5/QtNetwork -I/usr/include/qt5/QtDBus sailfish/tests/radio-device.cpp radio-link.o moc_radio-link.o wlan-link.o iap-mux.o -lQt5DBus -lQt5Network -lQt5Core -o radio-device
```

## 2026-12-14 第三阶段 · H.264 硬件编码

`0.7.1-4` 在 `IDROID_IAP_IN=1` 且蓝牙桥启动成功时启动独立的 `--avc-service` 子进程。已有 `IDROID_AVC` 时保留外部服务。通过同 UID 的抽象 Unix `SOCK_SEQPACKET` 和限制大小的 memfd 实现 `kernel/avc_protocol.h`。每次连接只处理一个在途请求。面板退出或 Guest 停止时清理服务。

JollaPhone2026 上 `droidvenc` 协商只接受 `memory:DroidVideoMetaData`。改用 `libgstdroid-1.0.so.0` 导出的 droidmedia 接口，直接送 NV12，要求硬件编码。实测 `c2.mtk.avc.encoder`。输入时间戳用微秒，回调为纳秒。驱动分开发送参数集和图像，两个标志都可能为零，因此按 Annex B NAL 类型识别。其他设备的输入格式和 ABI 还需确认。系统有可选 Android 库加载警告。

开发包 `build/sailfish-panel/harbour-guest-panel-0.7.1-4.aarch64.rpm` 内部构建时间 `1797210450`，SHA-256 `7b26030e4029f102f11b15c32567a478a358c86eecfd93605ce6459ec3706d7b`。RPM 摘要通过，rpmlint 仍为 5 个错误、5 个警告。手机保留 `0.7.1-1`，从开发包提取面板临时运行，未改固件。

测试直接调用 `kernel/avc_client.h`，同一连接从 720p 切换到 1080p。每组 62 帧，第 0、31 帧包含 SPS/PPS/IDR，电脑 FFmpeg 解码全部通过，移动亮条和 U/V 采样正确。普通帧平均往返分别为 20.76 和 24.77 毫秒。请求 IDR 时重建编码器，耗时 169 和 192 毫秒，接近客户端后续请求 240 毫秒超时。尚未达到持续 60 fps，也未覆盖 Guest 和 WinPlay。

复测时按 [BUILDING.md](BUILDING.md) 打包，在 WSL 根仓库编译客户端并解包到临时目录。

```sh
aarch64-linux-gnu-g++ -std=c++20 -O2 -static sailfish/tests/avc-device.cpp -o build/avc-device
rpmfile=$PWD/build/sailfish-panel/harbour-guest-panel-0.7.1-4.aarch64.rpm
stage=$(mktemp -d)
(cd "$stage" && rpm2cpio "$rpmfile" | cpio -id ./usr/bin/harbour-guest-panel)
```

将解出的面板和客户端放入手机独立临时目录，普通用户在该目录运行以下命令。拉回 `out.h264` 后在仓库执行 `python3 sailfish/tests/check-avc.py out.h264`，随后清理测试文件。

```sh
(
  export IDROID_AVC=idroid.test.$$
  ./harbour-guest-panel --avc-service "$IDROID_AVC" >ready & pid=$!
  trap 'kill "$pid" 2>/dev/null' EXIT
  sleep 1
  grep -qx OK ready && ./avc-device >out.h264
)
```

## 下一阶段

1. 在 Jolla Phone 验证断线状态和 iOS en0。检查冷启动时序。
2. 使用已配对 WinPlay 验证真实 NewConnection、RFCOMM 密钥长度可读性、iOS bluetoothd 协商及断开重连。
3. 验证 Guest VT 桥和旧系统屏幕缓存更新与回滚。带负载复测强制关键帧耗时。
4. 重建 GPU host 和对应 bundle。当前开发包沿用 v0.7 APK GPU 资源，缺少新 `kScalerSurfaceLock` 操作，不能用于确认外接屏出图。
5. 分别验收 WinPlay 出图、点击、滑动、返回、持续帧率、音频和重连。上游固定的 WinPlay 显示器 UUID 需在实体车机阶段验证动态匹配。
