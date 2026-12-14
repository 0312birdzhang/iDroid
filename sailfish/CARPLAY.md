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

## 下一阶段

1. 在 Jolla Phone 验证 ConnMan 的字段、断线状态和 iOS en0。检查冷启动时序。
2. 对接 `kernel/bluetooth.cpp` 的 `panel_radio()` 与 BlueZ RFCOMM，对照 `IncomingIap.java` 验证已配对 WinPlay 的入站连接及断开清理。
3. 通过 `kernel/avc_protocol.h` 接入 droidmedia。验证 NV12、时间戳、关键帧、SPS/PPS。旧系统还需评估屏幕缓存更新与回滚。
4. 重建 GPU host 和对应 bundle。当前开发包沿用 v0.7 APK GPU 资源，缺少新 `kScalerSurfaceLock` 操作，不能用于确认外接屏出图。
5. 分别验收 WinPlay 出图、点击、滑动、返回、持续帧率、音频和重连。上游固定的 WinPlay 显示器 UUID 需在实体车机阶段验证动态匹配。
