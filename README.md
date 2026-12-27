# REDMI Watch 5 eSIM (`o65m`) 强化固件与原生插件生态

> 基于 [sensen1234/RedmiWatch5-ReserchNote](https://github.com/sensen1234/RedmiWatch5-ReserchNote) 持续演进（Apache-2.0），当前主线版本 **`v2.4.4`**。
>
> [!WARNING]
> **仅限 REDMI Watch 5 eSIM（`miwear.watch.o65m`，固件 `3.110.078`）**，蓝牙版或其他型号切勿刷入。

## 在线文档与下载站（国内直连）

- **文档首页**：[`https://canopus-store-o65m.pages.dev/`](https://canopus-store-o65m.pages.dev/)（国内反代加速：[`https://store-cf.luomu-theend.xyz/`](https://store-cf.luomu-theend.xyz/)）
- **普通用户指南（推荐先看）**：[`https://canopus-store-o65m.pages.dev/user/`](https://canopus-store-o65m.pages.dev/user/)（源文件：[docs/USER_GUIDE.md](docs/USER_GUIDE.md)）
- **在线固件下载页（轻量增量包）**：[`https://canopus-store-o65m.pages.dev/releases/`](https://canopus-store-o65m.pages.dev/releases/)
- **开发计划与进度**：[`https://canopus-store-o65m.pages.dev/roadmap/`](https://canopus-store-o65m.pages.dev/roadmap/)
- **报 Bug / 提建议（免登录）**：[`https://canopus-store-o65m.pages.dev/feedback/`](https://canopus-store-o65m.pages.dev/feedback/)

## 核心亮点一览（`v2.4.4`）

- **解除限制 + GPS 彻底可用**：应用/表盘安装上限从 20 提升到 256，释放额外可用空间；彻底修复第三方快应用 GPS 搜不到星、海拔不刷新及 eSIM 异常掉线问题。
- **表端模块商店 + 表端 eSIM 增量固件 OTA（`canopus_store v1.3.0`）**：刷机后无需电脑，在手表打开「模块商店」即可经国内反代（`store-cf.luomu-theend.xyz` → Cloudflare Pages → GitHub Releases）一键安装/禁用/卸载原生插件，并支持**表端直连检查与下载同档增量固件 OTA**（30% 电量门禁 + 桥接层分片 SHA-256 校验 + 原子落盘）。
- **2 款 HyperOS 4 杂交固件 + 液态玻璃控制中心**：仅保留 **`os4`（公开主力版）** 与 **`os4_private`（极客满血版）** 两款，全线标配全量 HyperOS 4 视听与原生 App 资源（含 **829 枚全量零解压热图标 + 255 KB 字体缓存 + 内置 2.97 MiB 精简 OS 4 呼吸动画 + 26 枚 HyperOS 4 Liquid Glass v2.1 控制中心水晶玻璃瓦片与 `battery_around.bin` 边框修复**，负一屏稳定保留原厂 OS 3 小组件）、上游 Canopus Supervisor + 多语言包（`canopus_i18n.bin`）、低功耗 24h HRV 后台与完整 GNSS 修复，并提供 `< 25 MiB` 的 `*_code_slim.zip` 同档增量包。
- **超越原厂的 `o65m_core v1.5.6` 核心引擎与快应用 SDK**：四合一原生引擎集齐 **HyperOS 4 60 FPS 控制中心动画管线与表盘预渲染毛玻璃背景、Q12 实时液态玻璃（零残影圆角裁切）、VelaMotion 60 FPS VG-Lite 矢量动效、超级岛 2.0 声明式交互浮窗（支持进度条、双快捷按钮与媒体活态岛）、统一 100 级无级系统音量联动、按需 GPS 对时（30 s 超时自动回退阿里云 NTP）、软墓碑/分层后台租约、当前固件发布标签/变体识别、隐藏原生截屏与 6 小时传输残留自动 GC**，并配套官方 `o65m_core_sdk.js` 及三款自研快应用参考样例。
- **全链路深度续航治理**：Canopus Supervisor 升级事件驱动低功耗定时器，解除原 10 ms 定时器锁死 XRing AP `10.1 ms` 深睡门槛；固件全线关闭 `offline_log`、静音 `dvfs_cpufreq_notifier` 调频日志、设置 `OFONO_RIL_TRACE=0`，移除固件级快应用后台保活/8 ms 触控轮询，并由独立模块 `cpu_freq v2.0.0`（原生 `cpufreq_qos`，100% eSIM 安全）承接按需亮屏调频。
- **影音、音频与扩展生态**：内置硬件视频播放服务（`video_player v2.2.0`，支持本地 MP4、IPTV 与在线直播流畅播放及 100 级音量联动）、原生扬声器音乐播放器（`music_player v1.3.1`，支持本地曲库、LRC 歌词、表冠 100 级调音、超级岛接管与 `WatchMusic` 同步）、录音与系统日志高速导出（`rec_export v1.4.1`，支持断点续传、Crash/电池/Canopus 日志导出与导出中取消），以及社区测试模块 **`astrolink v0.1.4`**（BLE L2CAP LE CoC 蓝牙直连通信）、**`vib_player v1.1.0`**（Rust 本地音乐播放器）与 **`audio_probe v1.0.3`**（`mediad` 纯音频扬声器探针）。
- **防变砖安全模式**：内置开机错峰启动、单模块崩溃面包屑隔离（`-28`）与三连异常重启自动熔断，遇到插件冲突会自动退回纯净原厂系统开机，不会变砖；`cpc_boot_init` 开机自动清理 `/data/app/system/uninstall_app.db` 防止商店/管理器图标被误删。

### 近期突破（`v2.2.0 ~ v2.4.4`）

- **HyperOS 4 控制中心 60 FPS 管线、无级音量与按需对时（`o65m_core v1.5.6`）**：重绘 26 枚控制中心水晶边框瓦片（含 `battery_around.bin` 边框修复），复刻 HyperOS 4 控制中心 60 FPS 动画与表盘预渲染毛玻璃背景，并新增 100 级 Q8 无级系统音量统一同步（联动 `video_player v2.2.0` 与 `music_player v1.3.1`）以及按需 GPS 对时（30 s 超时自动回退阿里云 NTP）。
- **表端 eSIM 增量固件 OTA 与国内加速源**：`canopus_store v1.2.4 ~ v1.2.6` 接入 `store-cf.luomu-theend.xyz` 国内反代优先源与表端增量 OTA（30% 电量门禁、`reqId` 防竞态、桥接端分片 SHA-256 校验与原子重命名，并优化商店 UI 内存与重绘开销）。
- **原生影音与蓝牙生态落地**：新增 `music_player v1.3.1`（C 原生扬声器音乐播放器，支持表冠 100 级调音、LRC 歌词、超级岛控制与 `WatchMusic` HTTP 同步）；`rec_export v1.4.1` 新增系统日志导出、导出中随时取消与保存路径提示；`astrolink v0.1.4`、`vib_player v1.1.0` 与 `audio_probe v1.0.3` 均已接入 Canopus Store 与 CI 构建。
- **HyperOS 4 原生健康前端矩阵**：`sleep_h4 v2.1.0`（近 7 日睡眠趋势 + V6 JSONL 快照导出）、`pressure_h4 v1.1.0`（压力/情绪四档视觉）与 `breath_h4 v1.1.0`（三种呼吸节奏与 ABI 2 触觉引导）。
- **开发者工具链与验证基线**：完成 MPU 深睡唤醒 `RLAR.PXN=0` 持久化静态审计（[analysis/O65M-MPU-DEEPSLEEP-AUDIT.md](analysis/O65M-MPU-DEEPSLEEP-AUDIT.md)），提供 `MASS` 离线打包推送（`scripts/pack_mass_module.py` / `scripts/push_mass_module.py`）、蓝牙 RFCOMM SPP 控制台（`scripts/rfcomm_console.py`）、`q65` 表盘 LZ4→RLE 转码与单命令发布前体检 `scripts/preflight_o65m.py`。

## 相较于原厂 HyperOS 3 与原厂 HyperOS 4 的核心优化

| 维度 | 原厂 HyperOS 3 (`3.110.078`) | 原厂 HyperOS 4 (`q65` / `grasslte`) | 本项目强化版（`o65m` 杂交 + `o65m_core v1.5.6`） |
| :--- | :--- | :--- | :--- |
| **交互与动效** | 仅基础通知弹窗，无系统级液态玻璃 | 全新图标/字体/音效，无第三方超级岛浮窗开放能力 | **超越原厂 OS 4**：26 枚控制中心水晶液态玻璃瓦片 + **60 FPS 控制中心动画管线与表盘预渲染毛玻璃** + 实时 Q12 液态玻璃 + **60 FPS VG-Lite 超级岛 2.0 声明式交互浮窗**（不打断前台、支持进度条与双操作键）+ 全局 LVGL 弹簧物理曲线 + 媒体活态常驻岛 |
| **流畅度与续航** | 全量图标 RLE 实时解压，默认小字体缓存；`offline_log` 频繁 `fsync` + `OFONO_RIL_TRACE=1` | 依赖新一代芯片算力 | **全线标配 829 枚零解压热图标 + 255 KB 字体缓存 + AP 深睡解锁 + `offline_log`/DVFS/RIL 冗余日志静音**；保留原厂 16 ms 低功耗触控，亮屏 `200/250/500 MHz` 由商店独立 `cpu_freq v2.0.0`（原生 `cpufreq_qos`）按需控制，极客版叠加 Tileview 零透明混合与遥测裁剪 |
| **空间与资源效率** | 应用/表盘上限 20 个，预留 350 MB，`breath.res` 臃肿占 19.25 MiB | 资源分区独立 | 上限扩至 **256 个**、释放预留至 32 MB；通过 EGMI 索引去重与无损裁剪将 OS 4 `breath.res` 压至 **2.97 MiB**（狂省 16.28 MiB），并内置 **6 小时传输残留自动 GC** |
| **快应用后台与生态** | 仅原厂音乐有 60s 后台槽位，普通快应用退后台即死，无 `@system.notification` | 同样对第三方快应用严格封闭 | **超越原厂 OS 4**：Canopus 原生 C/Rust 插件生态（12 款商店发布模块）+ 表端 eSIM 增量 OTA + 官方 `o65m_core_sdk.js` **软墓碑 / 16 槽零功耗托管后台 / 限时租约**，兼顾多任务与续航 |
| **健康与专业数据** | 仅基础心率/压力，无开放 HRV 原始记录 | 封闭生态，不支持导出至专业训练平台 | 内置低功耗独立沙箱 **`hrv_daemon.wasm`**（默认节能单路 PPG / 睡眠 30m · 清醒 60m + 息屏 `screen_status0` `poll()` 零唤醒，可切双路融合）与 HyperOS 4 健康前端三件套（`sleep_h4 v2.1.0` / `pressure_h4 v1.1.0` / `breath_h4 v1.1.0`），配套 Docker 趋势看板一键导出 **Intervals.icu / Apple Health / Health Connect** |
| **定位、影音与实用性** | 第三方快应用 GPS 丢帧/海拔锁死；蓝牙导录音极慢；无硬件视频播放 | 同平台受限，无第三方硬件视频服务 | 彻底修复 GNSS 静止/海拔/EPO；内置 **Hantro x170 硬件视频播放服务**（`video_player v2.2.0`，本地 MP4 / IPTV / B 站流媒体）、**`music_player v1.3.1` 原生音乐播放器**、**`rec_export v1.4.1` 录音与系统日志高速导出**（支持断点续传与取消）及 **`vib_player v1.1.0` / `astrolink v0.1.4`** 扩展能力 |

## 按身份选择入口

| 你的需求 | 直达入口 |
| :--- | :--- |
| **我是普通表友，想选包、刷机、装插件** | 👉 **[普通用户指南 (`docs/USER_GUIDE.md`)](docs/USER_GUIDE.md)** |
| **我是社区测试者，想按清单做实机验收** | 👉 **[实机测试验收指南 (`docs/TESTER_GUIDE_O65M.md`)](docs/TESTER_GUIDE_O65M.md)** |
| **我是开发者，想看固件地址、写模块或做二次开发** | 👉 **[开发者文档 (`docs/DEVELOPER_GUIDE.md`)](docs/DEVELOPER_GUIDE.md)** |
| **我用 AI / Coding Agent 协作开发** | 👉 **[Coding Agent 指南 (`docs/CODING_AGENT_GUIDE.md`)](docs/CODING_AGENT_GUIDE.md)** |

<details>
<summary>展开查看开发者与架构档案直达链接</summary>

- [最新 GitHub Releases 下载](https://github.com/xxvinciaxx/o65m-hyperos4-hybrid/releases/latest)
- [录音/日志高速导出与手机影音中转教程](rec_export_server/README.md)
- [Canopus `o65m` 模块开发规范](docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md)
- [Canopus 全模块功耗、唤醒与收益比审计报告](analysis/CANOPUS-POWER-WAKEUP-AUDIT.md)
- [MPU 深睡唤醒 `RLAR.PXN=0` 持久化审计报告](analysis/O65M-MPU-DEEPSLEEP-AUDIT.md)
- [蓝牙 RFCOMM SPP 控制台分析](analysis/O65M-RFCOMM-SPP-CONSOLE.md)
- [全部逆向分析与排障档案 (`analysis/`)](analysis/)

</details>
