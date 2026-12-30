# o65m 轨道计算与 72 小时 ELPO 星历管线

本目录包含 `o65m` 四系统精密星历拉取、回测验证、原厂 ELPO 二进制编解码器、SP3 → 72 小时 ELPO 合成器以及 Cloudflare Worker 分发服务。所有源码与产物均不含任何小米账号、设备标识、用户位置或原厂受限样本。

## 1. 上游数据与轨道回测（`compute.py` / `beidou.py` / `backtest.py`）

- **GFZ 超快精密星历（GPS / GLONASS / Galileo）**：从 [GFZ ultra-rapid](https://isdc-data.gfz.de/gnss/products/ultra/) 获取本批与上一批相隔 6 小时的 48 小时 5 分钟采样 SP3（前 24h 观测解 + 后 24h 预报解）。仅当最新批次尚未发布（HTTP 404）时回退，最多回退 2 个批次。
- **WHU MGEX 超快星历（北斗 BDS）**：从武汉大学 `WUM0MGXNRT` 匿名 FTP 获取同 GPS 小时的 48 小时 MGEX SP3，提取北斗星座并与 GFZ 批次按严格 GPS 历元对齐；WHU 网络不可用时返回退出码 `75`，工作流保留已更新的 v1 基线而不阻断 GFZ 管线。
- **一致性与后处理对照**：`previous_6h` 对比上一批前 6h 预报与本批同历元观测解（三维欧氏距离米数与按星座去公共钟偏后的纳秒残差）；`backtest.py` 支持以德国 BKG 归档的 `GBM0MGXRAP` 快速解回测已结束预报日。

## 2. 原厂 ELPO 编解码与 72h 合成器（`elpo.py` / `elpo_encode.py`）

经过与真机原厂 `#34` 样本及实时 GFZ/WHU SP3 同历元核验（详见 [analysis/ELPO_STOCK_VS_SYNTH_AUDIT.md](../analysis/ELPO_STOCK_VS_SYNTH_AUDIT.md)），本目录已完整实现 GPS、GLONASS、Galileo、北斗四系统的字节级编解码与 72 小时合成：

- **统一容器与混淆掩码（`elpo.py`）**：每条记录 72 字节（18 个小端 `uint32`，末字 `W[17]` 为前 17 字异或校验）；`W[2..13]` 经每星掩码 `0x070E31C6 ^ (svid << 12)` 混淆；支持 12 段 × 6 小时容器全量校验、`decode_kepler()` / `encode_kepler()` 字节级往返、6h 边界连续性审计（`--continuity`）、切比雪夫拟合对照（`--fit`）与实时 SP3 绝对误差审计（`--sp3`）。
  - **时钟与星座细节**：GLONASS 直接使用 GPS 时间与 WGS-84/ITRF 并在 `W[16]` 携带对跖轨位 FDMA 频点 `k + 8`；Galileo `af0` 为 31 位有符号 $\times 2^{-34}\text{ s}$、`af1` 位于 `W[15] >> 8`（21 位有符号 $\times 2^{-46}\text{ s/s}$）；北斗采用 18 位谐波与 24/22 位钟差紧凑位域，并内置缺钟保护（如 C34 缺钟时标记不健康而非填零）。
- **SP3 → 72h ELPO 合成（`elpo_encode.py`）**：纯 Python 标准库零依赖。
  - **无奇点等春分点拟合（`fit_kepler_6h`）**：以 $(e\cos\omega, e\sin\omega, \omega + M_0)$ 两阶段列归一化 Levenberg-Marquardt 拟合 15 个广播星历轨道参数与线性钟差 $(a_{f0}, a_{f1})$，规避 Galileo/GLONASS 近圆轨道奇异性，并对大偏心率卫星（如 Galileo E14/E18）做质量筛选。
  - **24h → 72h 数值外推（`propagate_orbit`）**：内置 $J_2 + J_4 + C_{22}/S_{22} + \text{Sun}/\text{Moon}$ RK4 数值积分器与线性钟漂外推，将 48h 超快 SP3 平滑延展至完整 72 小时（12 段无不健康空洞）。

## 3. 本地测试与常用命令

在仓库根目录执行（离线测试无需 Cloudflare 凭据）：

```sh
# 1. 运行全部 Python 单测与 Worker Node 测试
python3 -m unittest discover -s ephemeris_lab -t .
node --test ephemeris_lab/test_worker.mjs

# 2. 离线检查手表导出的 ELPO 样本（支持 --continuity / --sp3 / --compare）
python3 -m ephemeris_lab.elpo batch /path/to/feedback-batch --continuity
python3 -m ephemeris_lab.elpo gps elpo_G\&R.arh --sp3 GFZ0OPSULT_20263621200_02D_05M_ORB.SP3.gz

# 3. 从 SP3 离线合成 72 小时三文件 ELPO
python3 -m ephemeris_lab.elpo_encode --sp3 gfz.sp3.gz --sp3 whu.sp3.gz --first-hour 411828 --out-dir /tmp/elpo_out

# 4. 完整三阶段流水线（baseline -> bundle -> elpo）
work=$(mktemp -d)
python3 -m ephemeris_lab.pipeline baseline "$work"
python3 -m ephemeris_lab.pipeline bundle "$work"
python3 -m ephemeris_lab.pipeline elpo "$work"
```

## 4. 定时流水线与 Worker 接口（`ephemeris-lab.yml` / `worker.mjs`）

- **GitHub Actions（`.github/workflows/ephemeris-lab.yml`）**：每天 UTC `04:23`、`10:23`、`16:23`、`22:23`（及手动 `workflow_dispatch`）运行：
  1. 执行 `baseline`（GFZ）与 `bundle`（WHU 北斗 + 切比雪夫质量门限），并将研究 JSON 写入私密 R2 桶；
  2. 执行 `elpo` 阶段，复用已验哈希的 GFZ + WHU SP3 合成当期 72 小时 `elpo_G&R.arh`、`elpo_GAL.arh`、`elpo_BD.arh` 及 `manifest.json`，输出精度/连续性摘要表并上传 7 天有效期的 `elpo-lab-test-batch` artifact；
  3. 通过 `LAB_WRITE` 将本批次生成的 `.arh` 逐个写入 `/lab/v2/elpo/{gps,gal,bds}`。每个对象独立更新，无北斗数据时不覆盖上一批北斗文件。
  4. 新写入（201）和相同内容重放（204）均执行 `python3 -m ephemeris_lab.verify_distribution "$RUNNER_TEMP/orbit-job/elpo/manifest.json"`。该步骤不使用写密钥，按清单并行访问正式站和国内代理，核对起始 GPS 小时、字节数及 SHA-256。每个地址最多尝试三次。若验证失败，工作流报错，已写入的 R2 对象保持不变。
- **Cloudflare Worker（`ephemeris_lab/worker.mjs`）**：使用独立 R2 桶 `o65m-elpo-lab`（绑定 `LAB`），区分写密钥 `LAB_WRITE` 与读密钥 `LAB_READ`：

| 路径 | 鉴权 | 说明 |
| :--- | :--- | :--- |
| `/lab/v1/orbits` | `GET` 读 / `PUT` 写 | GFZ 24h 研究状态向量 JSON（上限 2 MiB） |
| `/lab/v2/orbits`、`/model`、`/status`、`/now` | `GET` 读 / `PUT` 写（仅 `orbits`） | 四系统研究批次、ETag 范围读取模型、状态摘要与实时 ECEF 计算（上限 4 MiB） |
| `/lab/v2/elpo/{gps,bds,gal}` | `GET` 读 / `PUT` 写 | 私有 72h ELPO 二进制暂存：写入强制校验 72B 对齐、头魔数/星位图、逐条 XOR、卫星顺序和历元、`gh_tail == gh0 + 66`、单调不回滚（`409`）与 72h 过期拦截（`410`） |
| `/v2/elpo/{gps,bds,gal}` | `GET` / `HEAD`（只读分发） | 供商店 Pages/反代（`/api/ephemeris/{gps,bds,gal}`）回源拉取经完整校验的 72h ELPO 二进制，过期自动返回 `410` |

> 不要将密钥、原厂星历附件或临时计算产物提交进仓库。
