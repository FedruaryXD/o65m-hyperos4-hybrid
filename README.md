# REDMI Watch 5 eSIM (`o65m`) 强化固件与原生插件生态

> 基于 [sensen1234/RedmiWatch5-ReserchNote](https://github.com/sensen1234/RedmiWatch5-ReserchNote) 持续演进（Apache-2.0），当前主线版本 **`v2.8.0`**。
>
> [!WARNING]
> **仅限 REDMI Watch 5 eSIM（`miwear.watch.o65m`，固件 `3.110.078`）**，蓝牙版或其他型号切勿刷入。

## 在线文档与下载站（国内直连）

- **文档首页**：[`https://canopus-store-o65m.pages.dev/`](https://canopus-store-o65m.pages.dev/)（国内反代加速：[`https://store-cf.luomu-theend.xyz/`](https://store-cf.luomu-theend.xyz/)）
- **普通用户指南（推荐先看）**：[`https://canopus-store-o65m.pages.dev/user/`](https://canopus-store-o65m.pages.dev/user/)（源文件：[docs/USER_GUIDE.md](docs/USER_GUIDE.md)）
- **在线固件下载页（轻量增量包）**：[`https://canopus-store-o65m.pages.dev/releases/`](https://canopus-store-o65m.pages.dev/releases/)
- **开发计划与进度**：[`https://canopus-store-o65m.pages.dev/roadmap/`](https://canopus-store-o65m.pages.dev/roadmap/)
- **报 Bug / 提建议（免登录）**：[`https://canopus-store-o65m.pages.dev/feedback/`](https://canopus-store-o65m.pages.dev/feedback/)

## 核心亮点一览（`v2.8.0`）

- **自建四系统 72h eSIM/BtNet 星历自动更新（`o65m_core v1.5.32`）**：已完成 GPS / GLONASS / Galileo / 北斗全四星座原厂 ELPO 二进制格式解析与亚米级精密星历（GFZ + WHU）合成管线，每 6 小时自动发布 72 小时星历。手表端默认开启「自动续期星历 (eSIM)」，下载后经逐条 XOR、星位与 6h 连续性全量校验再原子替换并保留 `.bak` 自动回滚，无需依赖手机小米运动健康即可维持辅助定位。
- **解除限制 + GPS 与 WAMR 彻底加固**：应用/表盘安装上限从 20 提升到 256，释放额外可用空间；默认开启全部 GNSS 静止/海拔/EPO 补丁；彻底修复 WAMR 客体空指针别名偏移 0 触发的总线异常（[反馈 #39](analysis/IWASM_BUSFAULT_39_AUDIT.md)）以及二次启动 `iwasm` 破坏 eSIM 的问题。
- **表端模块商店 + 表端 eSIM 增量固件 OTA（`canopus_store v1.3.3`）**：刷机后无需电脑，在手表打开「模块商店」即可经国内反代（`store-cf.luomu-theend.xyz` → Cloudflare Pages → GitHub Releases）一键安装/禁用/卸载原生插件，并支持**表端直连检查与下载同档增量固件 OTA**（30% 电量门禁 + 桥接层分片 SHA-256 校验 + 原子落盘 + ELF 入口 `e_entry` 安全校验）。
- **2 款 HyperOS 4 杂交固件 + 液态玻璃控制中心**：仅保留 **`os4`（公开主力版）** 与 **`os4_private`（极客满血版）** 两款，全线标配全量 HyperOS 4 视听与原生 App 资源（含 **829 枚全量零解压热图标 + 255 KB 字体缓存 + 内置 2.97 MiB 精简 OS 4 呼吸动画 + 26 枚 HyperOS 4 Liquid Glass v2.1 控制中心水晶玻璃瓦片与 `battery_around.bin` 边框修复**，负一屏稳定保留原厂 OS 3 小组件）、上游 Canopus Supervisor + 多语言包（`canopus_i18n.bin`）、低功耗 24h HRV 后台（`hrv_quickapp v2.0.14`）与完整 GNSS 修复，并提供 `< 25 MiB` 的 `*_code_slim.zip` 同档增量包。
- **超越原厂的 `o65m_core v1.5.32` 核心引擎**：集成 **HyperOS 4 60 FPS 控制中心动效与表盘预渲染毛玻璃、交互式亮度超级岛（滑块调光 + 自动亮度切换，[反馈 #23](analysis/BRIGHTNESS_ISLAND_23_AUDIT.md)）、实验性 Apple Watch 风格蜂窝应用视图（支持原生 LVGL 图标缩放与表冠旋转缩放，默认关闭）、超级岛 2.0 声明式交互浮窗与媒体活态岛、液态玻璃独立开关子菜单、软墓碑/分层后台租约、隐藏原生截屏与 6 小时传输残留自动 GC**。
- **全链路深度续航与生命周期治理**：Canopus Supervisor 升级事件驱动低功耗定时器，解除原 10 ms 定时器锁死 XRing AP `10.1 ms` 深睡门槛；`o65m_core` 息屏/表盘空闲自动降频轮询、默认单次静态采样底图并跳过手电筒全白页模糊；7 款独立 C 模块与 4 款快应用完成生命周期、定时器清理与边界防护加固；由独立模块 `cpu_freq v2.0.1`（原生 `cpufreq_qos`，100% eSIM 安全）承接按需亮屏调频。
- **影音、音频与扩展生态**：内置硬件视频播放服务（`video_player v2.3.1`，支持本地 MP4、IPTV 与在线直播流畅播放）、录音机与日志一键上传/高速导出（`rec_export v1.7.9`，提速 5–8 倍支持断点续传、网页拖拽传歌与同批日志自动归并），以及 **`music_player v1.3.5`**（本地扬声器音乐播放器）、**`astrolink v0.1.5`**（BLE L2CAP LE CoC 蓝牙直连通信）与 **`audio_probe v1.0.3`**（`mediad` 纯音频扬声器探针）。
- **防变砖安全模式与异常模块隔离**：内置开机错峰启动、单模块崩溃面包屑隔离（`-28`）、CI/桥接层 ELF 入口校验与三连异常重启自动熔断；遇到插件冲突会自动退回纯净原厂系统开机，不会变砖；`cpc_boot_init` 开机自动清理 `/data/app/system/uninstall_app.db` 防止商店/管理器图标被误删。

### 近期突破（`v2.7.0 ~ v2.8.0`）

- **自建四系统 72h ELPO 星历闭环（`o65m_core v1.5.31–1.5.32`）**：破解原厂四星座 ELPO 混淆掩码与 Kepler 轨道/钟差二进制布局，与实测 GFZ 超快精密星历对齐至亚米/亚纳秒级并实现字节级编解码对齐（含 C34 缺钟保护与 Galileo 大偏心率筛选）；GitHub Actions 每 6 小时自动合成并经 Pages/反代下发，手表端支持 eSIM/BtNet 自动续期与手动立即更新（[审计报告](analysis/ELPO_STOCK_VS_SYNTH_AUDIT.md)）。
- **亮度超级岛交互滑块（`o65m_core v1.5.32`）**：开启「状态变化超级岛」后调节亮度弹出交互式滑块与「自动亮度」快捷开关，拖动即时预览并节流写回系统亮度（[审计报告](analysis/BRIGHTNESS_ISLAND_23_AUDIT.md)）。
- **蜂窝应用视图原生缩放与表冠支持（`o65m_core v1.5.30+`）**：补齐 `vela_ap.bin` 已核验的 `lv_obj_set_pos`、`lv_image_set_scale` 及表冠移动事件符号，支持原生图标物理缩放与旋转表冠缩放（默认关闭，可在核心设置实验开关启用）。
- **全面稳定性与安全加固（`v2.8.0`）**：修复 WAMR `time()`/`posix_spawn()` 空指针别名导致的 BusFault（[反馈 #39](analysis/IWASM_BUSFAULT_39_AUDIT.md)）；下架隔离异常预编译包 **`vib_player v1.2.0`**（`e_entry=0` 引发重启，[反馈 #35](analysis/VIB_PLAYER_120_REBOOT_AUDIT.md)）并在 CI 与桥接层增加 ELF 入口拦截；完成 7 款独立 C 模块、4 款快应用、伴随 HTTP 服务及 ROMFS 打包器全量边界与生命周期加固；反馈站新增 15 分钟内重复手表日志自动合并与历史批次折叠（反馈 `#36`）。
- **HyperOS 4 原生健康前端矩阵**：`sleep_h4 v2.2.3`（近 7 日睡眠趋势 + V6 JSONL 快照导出 + 有效时长加权心率/血氧）、`pressure_h4 v1.1.0`（压力/情绪四档视觉）与 `breath_h4 v1.1.1`（三种呼吸节奏与 ABI 2 触觉引导）。

## 相较于原厂 HyperOS 3 与原厂 HyperOS 4 的核心优化

| 维度 | 原厂 HyperOS 3 (`3.110.078`) | 原厂 HyperOS 4 (`q65` / `grasslte`) | 本项目强化版（`o65m` 杂交 + `o65m_core v1.5.32`） |
| :--- | :--- | :--- | :--- |
| **交互与动效** | 仅基础通知弹窗，无系统级液态玻璃 | 全新图标/字体/音效，无第三方超级岛开放能力 | **超越原厂 OS 4**：26 枚控制中心水晶液态玻璃瓦片 + **60 FPS 控制中心动效与表盘预渲染毛玻璃** + **交互式亮度超级岛** + 实时 Q12 液态玻璃 + **60 FPS VG-Lite 超级岛 2.0 声明式浮窗** + 实验性 **Apple Watch 蜂窝应用视图（真图标缩放 + 表冠缩放）** |
| **流畅度与续航** | 全量图标 RLE 实时解压，默认小字体缓存；`offline_log` 频繁 `fsync` + `OFONO_RIL_TRACE=1` | 依赖新一代芯片算力 | **全线标配 829 枚零解压热图标 + 255 KB 字体缓存 + AP 深睡解锁 + `offline_log`/DVFS/RIL 冗余日志静音**；`o65m_core` 空闲自动降频且默认静态单采毛玻璃；亮屏调频由商店独立 `cpu_freq v2.0.1` 按需控制 |
| **空间与资源效率** | 应用/表盘上限 20 个，预留 350 MB，`breath.res` 占 19.25 MiB | 资源分区独立 | 上限扩至 **256 个**、释放预留至 32 MB；OS 4 `breath.res` 无损压至 **2.97 MiB**（省 16.28 MiB），内置 **6 小时传输残留自动 GC** |
| **快应用后台与生态** | 仅原厂音乐有 60s 后台槽位，普通快应用退后台即死 | 同样对第三方快应用严格封闭 | **超越原厂 OS 4**：Canopus 原生 C/Rust 插件生态 + 表端 eSIM 增量 OTA（`canopus_store v1.3.3`）+ 官方 `o65m_core_sdk.js` **软墓碑 / 16 槽零功耗托管后台 / 限时租约** |
| **健康与专业数据** | 仅基础心率/压力，无开放 HRV 原始记录 | 封闭生态，不支持导出至专业训练平台 | 内置低功耗独立沙箱 **`hrv_daemon.wasm`** + **`hrv_quickapp v2.0.14`** 与 HyperOS 4 健康前端三件套（`sleep_h4 v2.2.3` / `pressure_h4 v1.1.0` / `breath_h4 v1.1.1`），配套 Docker 趋势看板一键导出 **Intervals.icu / Apple Health / Health Connect** |
| **定位、影音与实用性** | 第三方快应用 GPS 丢帧/海拔锁死；星历强依赖手机 App；蓝牙导录音极慢 | 同平台受限，无第三方硬件视频服务 | 彻底修复 GNSS 静止/海拔/EPO，**支持自建四系统 72h eSIM/BtNet 星历自动续期**；内置 **Hantro x170 硬件视频播放服务**（`video_player v2.3.1`）、**`rec_export v1.7.9` 高速录音/日志导出**及 **`music_player v1.3.5` / `astrolink v0.1.5`** 扩展能力 |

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
- [录音机高速导出与手机视频中转教程](rec_export_server/README.md)
- [四系统 72h 星历管线与离线编解码文档](ephemeris_lab/README.md)
- [Canopus `o65m` 模块开发规范](docs/CANOPUS_O65M_MODULE_DEV_GUIDE.md)
- [Canopus 全模块功耗、唤醒与收益比审计报告](analysis/CANOPUS-POWER-WAKEUP-AUDIT.md)
- [MPU 深睡唤醒 `RLAR.PXN=0` 持久化审计报告](analysis/O65M-MPU-DEEPSLEEP-AUDIT.md)
- [ELPO 原厂与自生成轨道精度审计](analysis/ELPO_STOCK_VS_SYNTH_AUDIT.md)
- [全部逆向分析与排障档案 (`analysis/`)](analysis/)

</details>
