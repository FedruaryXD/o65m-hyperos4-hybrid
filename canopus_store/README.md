# Canopus Store (`com.canopus.store` `v1.3.0`)

轻量级独立手表快应用，用于在 REDMI Watch 5 eSIM (`o65m`) 上浏览、下载、SHA-256 校验并管理 `.canopus` 原生模块（支持安装 / 禁用 / 卸载 / 离线 `mass_install`），并内置**表端 eSIM 增量固件 OTA 检查与暂存**能力。

## 下载源架构

- **国内反代优先源**：`https://store-cf.luomu-theend.xyz/manifest.json` + `/modules/<filename>.canopus` + `/ota/manifest.json`
- **官方主源（Cloudflare Pages）**：`https://canopus-store-o65m.pages.dev/manifest.json` + `/modules/<filename>.canopus` + `/ota/manifest.json`
  - 静态托管，免费额度无限流量与请求数，天然免疫存储 API 刷量计费风险。
  - `_headers` 为 `/modules/*` 设置 1 年 `immutable` CDN 缓存，`/manifest.json` 与 `/ota/manifest.json` 设置 5 分钟缓存，`/ota/*` 设置 24 小时缓存。
- **备用源（GitHub Releases）**：`https://github.com/xxvinciaxx/o65m-hyperos4-hybrid/releases/latest/download/canopus_manifest.json`
  - 当国内反代与 Cloudflare Pages 不可达时自动回退。

## 本地暂存与桥接协议（`canopus_store_bridge.wasm`）

下载完成并通过校验后，写入快应用私有目录（手表侧对应 `/data/quickapp/files/com.canopus.store/`）：

- `internal://files/stage/<id>.canopus`：校验通过的模块二进制
- `internal://files/install_cmd.txt`：桥接指令行，支持：
  - `inspect <id> <version> <request_id>`（只读模块状态）
  - `install <id> <version> <sha256> <filename>`（模块安装与旧冲突模块自动清理）
  - `disable <id>` / `remove <id>`（模块停用与卸载）
  - `mass_install <bundle_filename>`（消费 `/data/mass/` 离线 USTAR 包）
  - `ota_stage ...`（表端增量固件 OTA 暂存：30% 电量门禁 + `reqId` 防竞态 + 桥接端分片 SHA-256 校验让出 CPU + 原子重命名）
- `internal://files/store_status.json`（只读状态回写）：手表侧回写已安装版本映射、`last_rc`（含 `-28` 崩溃隔离状态）、`last_msg`、`reboot_required` 与 OTA 暂存进度。

安装、离线安装、停用和卸载指令末尾都可附加 `request_id`。新版商店通过编号关联响应和页面恢复记录。旧桥接器缺少编号时，商店无法确认结果。请配套更新固件。组件错误分别记录在 `supervisor_error` 和 `activation_error`，原始操作结果保留在 `result_state`。已安装同版本时可直接查看状态。

## 本地开发与测试

```bash
cd canopus_store
npm test
npm install
npm run release
```
