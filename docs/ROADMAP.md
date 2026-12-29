# REDMI Watch 5 eSIM (`o65m`) 开发计划与进度

> 本页同步记录固件补丁、Canopus 原生生态与健康/影音套件的当前开发状态。如果你有功能想法或遇到 Bug，欢迎直接去 [反馈与许愿池](/feedback/) 提交（无需 GitHub 账号）。实机回归测试请参考 `docs/TESTER_GUIDE_O65M.md`。

## 一、已完成（代码 / CI / 工具链全部收尾）

| 领域 | 项目 / 模块 | 当前状态 | 核心成果 |
| :--- | :--- | :---: | :--- |
| 固件基础补丁 | `o65m-pack` Rust 打包引擎 + Python 补丁 | 已发布 | 应用/表盘上限 `20 → 256`、空间保留 `350 MB → 32 MB`、精简 17 个冗余轻应用（省约 6.49 MB）、禁用 `onetrack` |
| 通信与稳定性 | WAMR 多实例 eSIM 修复 | 已发布 | 修复二次启动 `iwasm` 破坏 `/etc/ofonod.aot` 导致的 eSIM/通话/飞行模式异常 |
| 定位与导航 | GNSS 全套修复（GPS 零值过滤 + 海拔 + EPO） | 已发布 | 实机窗边 14 秒定位成功，修复快应用 `system.geolocation` 静止/无 GST 时丢帧与海拔锁死 |
| 防变砖与崩溃隔离 | 两级安全模式 + 单模块崩溃面包屑隔离 (`-28`) | 已发布 | +30s 错峰启动、`/data/canopus/load.<id>.dirty` 单模块崩溃隔离（`CANOPUS_SUP_ERR_LOAD_CRASH = -28`），453 项宿主 Supervisor 单测通过，Store 支持可视化隔离提示与恢复；MPU 深睡重载审计完成（`analysis/O65M-MPU-DEEPSLEEP-AUDIT.md`） |
| 蜂窝与模糊结构诊断一键上报 | `rec_export v1.7.5`（无固件改动） | 已实现 | 在「录音和日志上传」中接入 `/data/honeycomb_diag` 与 `/tmp/fg_diag.txt`，自动映射为 `log_canopus_honeycomb_diag.log` / `log_canopus_fg_diag.log` 随反馈上传 |
| 本地星历保护 | `o65m_core v1.5.27` | 分支测试 | 停用第三方写入，保留原件与旧备份，支持只读检查和本地留样。私有轨道实验与正式下发隔离。 |
| 星历防降级全量校验与 GPS 回退分类（Codex 审查） | `o65m_core v1.5.26`（无固件改动） | 已实现 | 12 段连续性与每条 72B XOR 校验、拒绝未来星历与降级覆盖、支持 28→32 星升级恢复、4 类汇总与 3 类 GPS 回退提示 |
| 超级岛通透刷新与液态玻璃开关子菜单（反馈 #32） | `o65m_core v1.5.25`（无固件改动） | 已实现 | 超级岛改 `~75%/25%` 通透配比并按活跃屏从干净模糊缓冲安全刷新；新增「液态玻璃开关」独立子菜单（8 节点）管控 6 项 `/data/*` 开关 |
| 星历防覆盖与 GPS 回退提示优化（反馈 #31） | `o65m_core v1.5.24`（无固件改动） | 已实现 | 星历更新前校验本地有效性（`rem_h > 24` 跳过并记 `EPH_SKIP_VALID`）；GPS 探测前清零 `errno` 并明确提示转用 NTP 原因 |
| 启动器稳定性热修（`lsub` 防护与 UAF 修复） | `o65m_core v1.5.22`（无固件改动） | 已实现 | `fg_clear_ancestor_chain()` 增加 `cur != lsub` 硬拦截，收紧 `fg_launcher_bg_detach()` 与 `fg_launcher_bg_sync()` 中旧 `launcher_lroot_hooked` 回调解绑条件，消除启动器销毁/重建窗口风险 |
| 主屏蜂窝应用视图 MVP（路线 A） | `o65m_core v1.5.20`（无固件改动） | 已实现（实验默认关闭） | `core_honeycomb.inc.c` 完成 30 应用紧凑六边形簇、`432×514` 椭圆衰减、弹簧惯性回弹、`/data/enable_honeycomb` 开关及 `/data/honeycomb_diag` 诊断导出；待从固件补齐原厂「应用视图」第 4 项菜单、图像/变换缩放 API 与表冠编码器符号后接入 Phase 2 |
| 实时模糊刷新、应用列表修复与卡片玻璃化（反馈 #17 / #18） | `o65m_core v1.5.19`（无固件改动） | 已实现 | 共享双缓冲 `96×112` Q12 模糊底图支持亮屏 `2s`（慢帧自动降频 `6s`）动态刷新与唤醒重采（`/data/no_live_blur`）；修复应用列表祖先容器遮挡与重绘；新增小组件页与通知列表卡片半透明玻璃化（`/data/no_widget_card_blur`、`/data/no_notify_card_blur`）及可选 `/data/fg_diag` 取证导出；不做蜂窝列表 |
| GNSS 预设默认开启与 NTP 诊断日志 | `o65m_core v1.5.18` + `o65m-pack`（含固件变更） | 已准备补丁 | `ApPatchOptions::preset_all()` 默认开启 `fix_gnss_altitude` 与 `fix_gnss_epo`；`core_gps_sync.inc.c` 新增线程安全 `NTP_DNS`/`NTP_TRY`/`NTP_DONE` 分步诊断日志（含 `errno`、耗时与本地时间差值） |
| 小组件圆角与 GPS 节点探测（反馈 #22 / #21） | `o65m_core v1.5.17`（无固件改动） | 已准备补丁 | `FG_VAR_WIDGET` 改用各向异性椭圆圆角掩膜（`rx=11 / ry=26`）；GPS 对时增加 `/dev/uorb/gnss_info0` 只读探测与日志记录并立即关闭句柄 |
| 星历更新稳健性（反馈 #16） | `o65m_core v1.5.15`（无固件改动） | 已准备补丁 | 直连源优先 + 中转代理兜底、缩短冷超时至 8s/20s，补齐 ELPO 头/尾记录 XOR 与段完整性校验 |
| 通知超级岛排版（反馈 #15） | `o65m_core v1.5.14`（无固件改动） | 已准备补丁 | 收窄展开态通知正文左右显示范围至 `iw - 48`（`24px` 边距），动态同步 `pill_sub_label` 宽度消除横向溢出与左右滑动 |
| 控制中心与动效管线 | `o65m_core v1.5.0` + HyperOS 4 Liquid Glass v2.1 | 已完成 | 重绘 26 枚控制中心水晶液态玻璃瓦片（含 `battery_around.bin` 边框修复），`o65m_core v1.5.0` 复刻 HyperOS 4 60 FPS 控制中心动画管线与表盘预渲染毛玻璃；禁用有缺陷的 `112×128` 卡片 `S:` 拦截、消除超级岛黑色残留重影，默认稳定保留原厂 OS 3 负一屏小组件 |
| Canopus 生态与商店 | Supervisor + Native Manager + `canopus_store v1.2.6` | 已发布 | 目标配置升级 `cortex-m55` / `armv8.1-m.main`，193 项符号 100% 通过 Draft7 Schema 校验；Store 新增国内反代优先源（`store-cf.luomu-theend.xyz`）、**表端 eSIM 增量固件 OTA**（30% 电量门禁 + 桥接端分片 SHA-256 + 原子重命名）、禁用/卸载/`uninstall_app.db` 保护与 USTAR `mass_install` |
| 影音、音频与蓝牙通信 | `video_player v2.1.9` + `music_player v1.3.4` + `rec_export v1.3.0` + `vib_player v1.2.0` + `audio_probe v1.0.0` + `astrolink v0.1.5` | 已完成 | Hantro x170 硬解 + VG-Lite 渲染 + File IPC；`music_player v1.3.4` 修复待机常驻 `500 ms` 定时器与重复 VFS 读取耗电（无固件变更）；`rec_export` 100 KB/s 断点续传与 `/proxy` TLS 卸载；新增 `vib_player`、`audio_probe` 与 `astrolink v0.1.5` |
| 性能与体验 | `cpu_freq v2.0.0` + `scrollbar v7.0.2` + `ui_boost.wasm` | 已发布 | 亮屏持续/动态调频迁入原生模块；`ui_boost.wasm` 接入 CI 构建并新增宿主 C 单测；优化 `ui_boost`/`scrollbar`/`o65m_core`/`video_player` 轮询开销 |
| 健康监测套件 | `sleep_h4 v2.2.2` + `pressure_h4 v1.1.0` + `breath_h4 v1.1.0` + HRV 开放导出与看板 | 已发布 | `sleep_h4 v2.2.2` 支持 7 天睡眠趋势与 V6 JSONL 快照导出；`scripts/hrv_open_export.py` 与 `scripts/hrv_dashboard.py`（及 `hrv_export_server.py`）完整解析并可视化 `sleepSnapshots`；同步发布 `pressure_h4 v1.1.0` 与 `breath_h4 v1.1.0` |
| 资产与动效工具链 | `port_q65_assets.py` + `port_hyperos4_assets.py` + `liquid_glass_control_center.py` + `svg2vmot.py` | 已完成 | 纯 Python LZ4→RLE 表盘转码与 `q65` RPK 移植；控制中心液态玻璃瓦片生成器；`grasslte` 可选 `os40anim`/音效/科学计算器 RPK 开关；`svg2vmot.py` 三次贝塞尔缓动与 `--inspect` 二进制校验 |
| 离线传输与调试 | `pack_mass_module.py` + `push_mass_module.py` + `rfcomm_console.py` | 已完成 | 零依赖 USTAR `.mass` 打包与一键推送/触发 `mass_install`/轮询 `store_status.json`（含 `-28` 隔离诊断）CLI；标准库 RFCOMM SPP (`UUID 0x1101`, `SCN 5`) 交互控制台 |
| CI/CD 与质量门禁 | 全量 Node 24 工作流 + `preflight_o65m.py` + 16 模块仓库管理 | 已完成 | `Canopus` CI 接入 `test-supervisor` 与 `validate_o65m_target.py`；`o65m-hyperos4-hybrid` CI 接入全部 Python 单测套件与 C 宿主单测；单命令发布前体检 `scripts/preflight_o65m.py`；仓库共维护 **16 个模块**（11 个活跃发布至 Canopus Store，5 个归档参考模块） |

## 二、仅剩实机硬件验证项（Hardware-Only Verification）

以下事项在软件代码、单测与 CI 层面均已闭环，需持有 **REDMI Watch 5 eSIM (`o65m`, FW `3.110.078`)** 实机的社区测试者按 `docs/TESTER_GUIDE_O65M.md` 完成真机验收：

1. **HyperOS 4 控制中心 60 FPS 管线与液态玻璃 v2.1 验收**：刷入新版固件并升级 `o65m_core v1.5.0`，检查 26 枚水晶瓦片与 `battery_around.bin` 边框显示、下拉控制中心 60 FPS 动画流畅度与表盘预渲染毛玻璃背景，确认负一屏原厂 OS 3 小组件正常无花屏。
2. **`astrolink v0.1.5` 激活与 BLE LE CoC 通信实测**：验证开机早启及打开模块商店期间激活 `astrolink` 不再触发 `-1104` / `-1101`，并与手机端建立稳定的双向 L2CAP LE CoC 通信。
3. **`canopus_store v1.2.6` 表端 eSIM 增量 OTA 验收**：测试国内反代源（`store-cf.luomu-theend.xyz`）拉取 `/ota/manifest.json`、低于 30% 电量拦截提示、下载后桥接端分片 SHA-256 校验与原子落盘流程。
4. **`vib_player v1.2.0` 与 `audio_probe v1.0.0` 扬声器实机验证**：验证 `audio_probe` 440 Hz 2 秒测试音、硬浮点音量调节与淡出退出，以及 `vib_player` 本地曲库播放、封面、LRC 歌词与手机插件导歌。
5. **多模块并发启动与 `-28` 崩溃隔离 / 深睡 MPU 持久化**：同时启用多模块验证 `/data/canopus/load.<id>.dirty` 隔离恢复、锁屏深睡 >= 5 min 唤醒后 `RLAR.PXN=0` 持久化，以及夜间待机功耗曲线。
6. **`sleep_h4 v2.2.2` V6 JSONL 导出与 `mass_install` / RFCOMM SPP 实机链路**：验证佩戴过夜 7 天趋势导出、离线 `.mass` 推送安装与 `o65m_core` 超级岛交互。

## 三、已明确 `wontfix` 项

- **反馈 #6（移植 S5E 支付宝「碰一下」贴板）**：经逆向核验 `vela_ap.bin`，`o65m` 原厂支付宝静态编译在固件内，且 NFC 栈仅实现 POS 刷卡端卡模拟（CE/eSE）模式，缺少无源贴板所需的主动 NFC NDEF 读卡器（PCD）链路；S5E 原生支付宝亦跨 SoC / ABI / NFC-HAL / TEE 安全芯片边界，无法移植。
