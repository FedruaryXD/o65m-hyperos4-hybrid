# Watch Recorder & Log Export — AstroBox / OronBox 插件

通过 CanopusConnect（BLE L2 `0x43`）从 REDMI Watch 5 eSIM (`o65m`) 导出原厂录音机 `/data/app/recorder/*.opus`（16 kHz 单声道 Opus，未加密）以及系统排障日志（Crash / 电池 / Canopus 模块日志，需手表端 `rec_export v1.4.0+`）到手机/电脑本地，同时支持删除手表上的录音文件。

## 兼容性

- **AstroBox-NG**：API Level 4 (`wasi_version: 3`, `psys-world-v4-canopusconnect`)
- **OronBox**：原生支持导入并运行 AstroBox-NG `.abp` 插件与 Canopus 模块
- **手表端配套模块**：`rec_export v1.4.1`（`canopus/modules/rec-export-o65m`，其中系统日志导出需 `v1.4.0+`）

## 构建 `.abp` 插件包

前置依赖：Rust (`rustup target add wasm32-wasip2`)、Python 3、Git。

```bash
rustup target add wasm32-wasip2
python3 scripts/build_abp.py --release --package
```

脚本会自动拉取最新 `AstralSightStudios/AstroBox-Plugin-WIT` 到 `wit/`，编译 `wasm32-wasip2` 组件并生成 `dist/watch-rec-export-1.2.1.abp`。

## 安装与使用

1. 手表端通过模块商店 / Canopus Manager / AstroBox / OronBox 安装并启用 `rec_export-1.4.1.canopus`。
2. 手机或电脑端在 AstroBox / OronBox 插件页点击右上角「+」导入 `watch-rec-export-1.2.1.abp`，重启宿主并授予 `device`、`canopusconnect.send`、`canopusconnect.listen` 权限。
3. 打开插件，点击「刷新列表」并在 **「录音」** / **「系统日志」** 标签间切换，点击「导出」通过系统保存对话框保存到本地（全过程带 CRC-16/CCITT-FALSE 逐包校验与自动重传；导出期间支持点击 **「导出中 XX% · 取消」** 中止，完成后在顶部显示 **「最近保存」** 路径提示）。
