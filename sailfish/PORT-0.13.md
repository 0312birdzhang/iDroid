<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# iFish 0.13 移植进度

基线为上游 [v0.13.0](https://github.com/tiann/iDroid/releases/tag/v0.13.0)（4303b0f1）和本地合并 0beaf55c。按功能记录实现、打包和设备结果。升级保留 harbour-guest-panel 包名和已有系统目录。

| 次序 | 范围 | 当前进度 | 验收依据 |
| --- | --- | --- | --- |
| 1 | Guest 组件、界面尺寸、刘海与灵动岛 | 开始 | RPM 与官方 APK 逐项核对。检查 SpringBoard 加载、画面尺寸、触摸和切回固定布局 |
| 2 | GPU、刷新率与显示路径 | 待处理 | 区分 GPU 绘制、面板呈现和物理刷新率。检查共享池协商 |
| 3 | 信号、锁屏和后台媒体 | 待处理 | SIM 状态变化、切后台与唤醒、媒体控制分别验收 |
| 4 | 相机、传感器与定位 | 已有预览、QtSensors 和定位桥 | 验证镜头控制、请求频率、暂停和恢复 |
| 5 | 新版无线 CarPlay | 现有单次实验开关 | 需要蓝牙、Wi-Fi、编码、车机显示和输入全链路验证 |
| 6 | AirDrop 分享到 Sailfish Quick Share | 待处理 | 对接已有 sfos-quickshare，验证收件内容、取消、发送端结果和临时文件清理 |
| 7 | Watch 伴随运行与时钟同步 | 已可独立启动 | 验证双系统同时运行、独立退出、计时器和闹钟同步 |
| 8 | 软件包管理及其他系统 | 待处理 | 区分 IPA、包环境管理和新设备固件。逐项验证安装、重启与回退 |

## 2026-12-29 基线检查

JP2601 上 0.13.0-1 已运行统一的 idroid-daemon，观察到空闲服务回收和 backboardd 的 GPU 绘制。日志报告共享池未启用。手机原有设置为 SDL、60 Hz、2 倍缩放，启动参数为 780×1688@2。只有独立的 iPhone 系统。完整保留用户设置作为回归参照。

上游的 Android 设置和服务需分别接入 Sailfish。官方 APK 的 assets/daemons/ 与计时器资源分开，依赖宿主服务的组件在通信端实现后再启用。未在设备上验证的项目不计为真机通过。

### 1.1 手机 Guest 组件

从固定 SHA-256 的 APK 提取 status-bar、map-snapshot、camera-zoom、sensors 四个动态库。RPM 逐个列出，启动 iPhone 时按内容差异写入 usr/libexec。kernel/proc.cpp 按进程和文件存在性选择加载。相机控制仍要宿主响应，地图小组件和运动传感器需分别在应用中验收。
