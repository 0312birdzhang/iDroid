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

## 2026-12-14 第四阶段

- 0.7.1-5 改用本分支的 GPU host，支持 `kScalerSurfaceLock`。合并时出现两份操作同一行的 0022 补丁。保留 v0.7 自带的 `rgfxListenerQueue` 和测试，移除 PR 中重复的固定串行队列实现。独立 `work/src/reims-vgpu` 在 `idroid` 分支重放并用 `scripts/gpu-sources.sh save reims-vgpu` 导出，24 个补丁核对通过。APK 的 bundle 有 `IOSurfaceSharedEventListener` 类名，本次沿用该签名 bundle，未在 Xcode 重编。Linux 原生 GPU 后端未测试。
- `guest/vt_bridge.c` 已通过 `tools/fwprep/vt_bridge_generated.go` 进入 fwprep。开启 `IDROID_IAP_IN=1` 时，面板在系统锁内、启动 launchd 之前调用 `fwprep cache -screen-only DIR`，随后由原来的 `fwprep job` 更新启动任务。只支持实测 iPhone14,7 24B156 缓存 UUID。先校验 `.06` 和 `.05` 的五处内容，保留变化文件的硬链接，再按适配器、调用方顺序逐文件原子替换，最后写 `idroid-screen-v6`。中断后用相同命令重试。每个文件独立替换，两个文件不构成单次事务。关闭开关不会自动回滚。
- 如需手动回滚，先完全停止 Guest 和面板，进入 `root/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld`。核实是本轮迁移产生的备份，删除 `idroid-screen-v6`，依次把 `.05`、`.06` 对应的 `dyld_shared_cache_arm64e.0N.before-screen-v6` 改回原名。仅恢复有备份的文件。如果备份和原文件仍是同一 inode，保留原文件即可。下次普通启动不设 `IDROID_IAP_IN`。
- `go test ./...` 通过。RPM 构建时间 `1797211875`，SHA-256 `5c3c1ce5f0d22f69c47be13d212c6b066cb3069333c67fea7d3f1707a8843cc1`，摘要通过，rpmlint 仍有 5 个错误和 5 个警告。包内 host SHA-256 `9aa4d21e3d5717e766b151b2103c99c14b030789d6c26cd405b760d754e89df0`，fwprep `93f51e0993e56a0d16209d2198033e5f65497cf1387cd435fd76efcb4e970822`，后者经 SDK 处理后与打包前文件不同，测试使用解包版本。
- Jolla Phone 临时目录放入 RPM 解出的 GPU 目录内四个 `.so`、fwprep 和 `sailfish/tests/{gpu-scaler,screen-cache}.py`。普通用户执行 `python3 gpu-scaler.py`，实测 wire 3 握手成功，操作 15 对无效区间、无导出事件分别返回 `0xe00002c2`、`0xe00002d8`，操作 13 返回成功。终止测试进程记录 `quiesced (not clean)`。尚未测量真实外接屏事件和回读。执行 `python3 screen-cache.py ~/iDroid/iPhone14,7_27.2.1_24B156/root/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld`，旧缓存副本通过迁移、重复执行、逐文件哈希回滚及截断 `.05` 拒绝测试。临时文件已清理，原缓存没有迁移标记，手机仍安装 0.7.1-1。

## 2026-12-14 第五阶段 · Jolla Phone 实机启动

- 安装 0.7.1-5 后在已有 24B156 系统完成屏幕缓存迁移，确认 `.05`、`.06` 备份和 v6 标记。0.7.1-6 起 iPhone 启动页有单次无线 CarPlay 开关，默认关闭。启用后先等待 ConnMan 首次异步响应，离线或 D-Bus 超时（2500 ms）也允许启动。命令行直接启动用 `IDROID_IAP_IN=1 harbour-guest-panel --device iPhone14,7`。先退出已有面板。
- 临时加 `IDROID_WIFI_TRACE=1` 后检查 `~/.cache/harbour-guest-panel/systems/*/ikernel.log` 的 `wifi-ioctl`。0.7.1-6 上 wifid 的 en0 GET1 成功，但 GET103 返回 2。0.7.1-7 从 ConnMan 获取 BSSID、频率和安全类型，从 `/proc/net/wireless` 读取对应接口的信号强度，补充一条已关联接入点记录及空的 RSN 区。没有有效测量时保留基础快照，不生成邻近网络。真机快照 192 字节，GET103 连续四次 `daemon=1 err=0`。强制停止服务可留下旧快照，18 秒后过期，下一次启动会清除。0.7.1-6 一次诊断启动发生 backboardd 断点及 SpringBoard 重启，未确定原因，日常关闭诊断。
- 0.7.1-7 aarch64，构建时间 `1797214095`，RPM SHA-256 `04b406b58304776f1075d5e134f944f4db7233f6f725b7305990ba02b5a3dc0f`。rpmlint 仍有 5 个错误和 5 个警告。上传摘要、rpm -V、运行进程与安装文件哈希核对通过。无诊断启动使用临时用户服务 `idroid-car7`，可用 `systemctl --user stop idroid-car7` 结束。本机 SpringBoard、backboardd、wifid、bluetoothd、accessoryd、carkitd、AVC 子进程运行，BlueZ hci1 已发布 iAP UUID。未连接接收端，尚无投屏和触控结果。

## 2026-12-14 第六阶段 · 关联 Wi-Fi BSS 与 Guest 查询闭环

- `WlanLink::snapshot` 可接收 `/proc/net/wireless` 内容供离线测试。正常运行仍从系统文件读取。新增 WSL 主机测试用隔离回环地址和固定 ConnMan 属性生成一条关联 BSS，并验证 WIF1 读取、扫描项解码、CURRENT_NETWORK 查询、频率、RSSI、安全类型，以及有符号和 8 位回绕 RSSI。无效多播 BSSID 不会输出扫描行。
- 完整命令见 [BUILDING.md](BUILDING.md)。测试通过。它覆盖 Sailfish 快照到 guest 查询的纯数据路径，不能代替手机 ConnMan 实测、WinPlay Bluetooth 握手或画面输入验收。

## 第七阶段 · WinPlay 真机认证

- 0.7.1-8 的 WinPlay 1.3.2 局域网接收端已监听 TCP 17000，但发送 12 字节后收到 0 字节。用 Windows 配对的 Jolla Phone 直连 Wireless iAP UUID 复现立即断开，面板记录 `Cannot verify RFCOMM security level and key size`。一次临时服务主进程正常退出后子进程清理超时，原因未确认。
- Linux 6.12 的 [RFCOMM](https://github.com/torvalds/linux/blob/v6.12/net/bluetooth/rfcomm/sock.c) 固定返回零长度。[L2CAP](https://github.com/torvalds/linux/blob/v6.12/net/bluetooth/l2cap_sock.c) 在已连接时返回实际长度。0.7.1-9 只在 RFCOMM 等级至少 MEDIUM 且长度为零时，用相同本机和对端地址打开临时 SDP 通道，核对 HCI handle 和安全等级，仍要求长度 7 至 16。连接等待上限 450 ms，在面板线程执行。对端不支持时拒绝连接。日志仅记录阶段、长度及计数。
- Jolla Phone 安装 0.7.1-9 aarch64，构建时间 `1797220025`，RPM SHA-256 `c778c542742aeeaf80330d3f855c18f330285459be1651752d605d315c59f90e`。摘要、rpm -V 和运行文件校验通过。rpmlint 5 错误 5 警告。WSL WIF1 与 ASan/UBSan iap-mux 测试通过。
- 退出 WinPlay 接收后，Windows 对已配对手机的 iAP UUID 发送 6 字节 iAP2 Detect，检查相同回复。首次安全检查通过但 Guest 未回复，随后两次收到正确回复，约 640 和 375 ms。实际 WinPlay 选择该手机，启动接收，面板报告等级 2、长度 16。WinPlay 显示 MFi 认证已通过，等待 CarPlay 请求。Guest 启动 ACCCarPlayService 和 CarPlaySetup。临时服务 `idroid-tr9`，检查 `grep BlueZ ~/.cache/harbour-guest-panel/idroid-tr9.log`。复测可在启动命令前添加 `QT_LOGGING_TO_CONSOLE=1`，用 `umask 077` 保护重定向日志。

## 下一阶段

1. 在 Guest 确认 CarPlay 首次授权和 Siri 状态，观察 TCP 17000、SETUP、RECORD 及断开重连。排查冷启动首次探测无回复。
2. 在 Jolla Phone 验证 Wi-Fi 断线、恢复和 iOS 设置页显示，排查曾出现的 backboardd 断点。
3. 验证真实 Guest VT 桥回调和外接屏共享事件的 ready、回读、release 顺序。带负载复测强制关键帧耗时。
4. 验证 v0.7 bundle 在真实 CarPlay 会话下的 IOSurface 监听器回调及显示器断开后的清理。
5. 分别验收 WinPlay 出图、点击、滑动、返回、持续帧率、音频和重连。上游固定的 WinPlay 显示器 UUID 需在实体车机阶段验证动态匹配。
## 上游同步与 IPA 菜单恢复

- 2026-12-14 已拉取并合并 `origin/main` 到 `v0.7.1-25`，合并提交 `493033a`。解决了 CarPlay、GPU、屏幕缓存以及 host tests 的重叠改动，保留了两边实现。
- 合并后 `tools/fwprep` 全量 Go 测试通过，`build/sailfish-kernel` 交叉编译通过。
- 用户反馈把 IPA 移到启动页外部后启动 iOS 变慢。Release 11 将 IPA 入口放回浮动菜单。菜单点击展开 Home 和 IPA 操作，IPA 的原生 Silica 文件选择器仅在首次点击时加载，不随启动创建大页或全屏窗口。选择 `.ipa` 后仍用 `fwprep ipa` 加入当前系统的安装队列。
- 再次合并 `origin/main` 至 `v0.7.1-40-g184e10e`（`4b26ca4`）。保留 Sailfish 的 ConnMan 快照及上游 Android Wi-Fi socket。ARM64 内核、GPU host 和 fwprep 已重建，Go 测试通过。
- Release 13 真机出现 Wayland 消息 4180 字节超过 4096 的错误。Release 14 将圆形按钮的输入区域改为各自的外接矩形。独立 QML 测试覆盖展开、收起、取消、再次打开和模拟选择，未安装真实 IPA。
- Jolla Phone 已安装 `0.7.1-14`，RPM SHA-256 `f9df86fd68e382812d5a074b30f6c3c5b198b8033338d671889eb9f1c7446343`。关闭 CarPlay 的一次启动从 PanelWindow::start 到收帧 7109 ms，绘制 7216 ms。未测桌面可操作时间。仍需手动确认触摸、遮挡效果和实际安装，以及合并后的 CarPlay 回归。

## IPA 页面背景回归验证（0.7.1-15）

在 Jolla Phone 上用 qmlscene 单独加载 IpaPicker.qml，分别在打开文件列表、模拟选择后返回状态页时调用 `grabToImage`。1032 × 2272 图像中，Release 14 两页完全透明的像素分别为 2285697 和 2246976。Release 15 在页面栈下绘制实色背景，同时设置两页的 `backgroundColor`，两张图的 alpha 范围均为 255–255。取消、重新打开和模拟选择通过。未安装真实 IPA。

手机已安装 0.7.1-15，RPM SHA-256 为 `1be3a4f413a1a1ebc202a600ea822f6aaaa9030985f72f6413f06d182dd23b6c`，`rpm -V` 通过。保留原来的 Release 14 进程。锁屏时系统截图全黑，仍需重新启动应用后在 iOS 设置页上确认最终合成效果。
