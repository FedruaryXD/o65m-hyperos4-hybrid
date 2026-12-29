# o65m 私有轨道实验

这个目录只产出研究用 JSON。它没有小米账号、设备标识、定位坐标、随附的手表文件或可部署的 ELPO 生成器。不要把实验接口配置为手表星历源。已有 Pages 站点、商店和正式发布流程均不依赖本服务。

## 计算与回测

- 从 [GFZ ultra-rapid](https://isdc-data.gfz.de/gnss/products/ultra/) 获取本批和上一批相隔 6 小时的 48 小时 SP3。以文件标识及 GPS 周定位跨日、跨周产品。仅当产品尚未发布（HTTP 404）时回退，最多两个批次。文件损坏或不完整会终止任务。
- 按 [IGS 的超快速产品说明](https://www.igs.org/products/) 区分前 24 小时观测解和后 24 小时预测解。按 GPS 时标读取 576 个五分钟采样点。每 15 分钟取一个预测位置，用前后各两个采样点计算四阶中心差分速度。每颗卫星输出 96 行 ECEF 状态。时钟单位为微秒，缺失时用 null，缺轨卫星不插补。
- `previous_6h` 比较上一批前 6 小时预测解与本批同历元观测解。位置误差是三维欧氏距离，单位为米。时钟残差按星座和历元减去公共偏差中位数，单位为纳秒。它们是两个 GFZ 产品之间的一致性指标，不能推导手表的定位精度。
- `coverage` 的 G、R、E、C 分别表示 GPS、GLONASS、Galileo、北斗。缺失星座记为 0。暂不向外推算第 25–72 小时。没有通过原厂格式和实机对照前，任何轨道批次都保持 `watch_compatible=false`。
- `start_gps_s` 从 GPS 历元起算。Worker 以 GPST−UTC 为 18 秒判定是否过期，未来遇到闰秒调整时需更新。预测区间为左闭右开的 24 小时。

## 运行和访问

在仓库根目录执行以下命令。离线测试不需要 Cloudflare 凭据。

```sh
python3 -m unittest discover -s ephemeris_lab -t .
node --test ephemeris_lab/test_worker.mjs
python3 ephemeris_lab/compute.py /tmp/o65m-orbits.json
```

GitHub Actions 工作流 `ephemeris-lab.yml` 位于默认分支后，每天 UTC 04:23、10:23、16:23 和 22:23 执行。手动运行同样只允许默认分支写实验桶。PR 只测试。计算失败时保留最后一个完整对象，过期后读取返回 HTTP 410。没有自动切换到第三方星历的逻辑。

实验桶 `o65m-elpo-lab` 保持私有，绑定为 `LAB`。Worker 从本目录用 Wrangler 部署。设置两个彼此独立的随机 Worker secret `LAB_WRITE` 和 `LAB_READ`。GitHub 仅配置写密钥 `ELPO_LAB_WRITE` 和变量 `ELPO_LAB_URL`。更换服务域名时还需要同步工作流里的域名校验。两个独立对象 `lab/v1/latest.json` 和 `lab/v2/latest.json` 使用 ETag 条件写。重复同批同内容返回 204，回退或同批不同内容返回 409。

两个 HTTPS 接口分别为 `/lab/v1/orbits` 和 `/lab/v2/orbits`。GET 要求只读 Bearer 密钥，PUT 要求写密钥。匿名、角色错误和其他路径返回 404。响应禁用缓存。以下示例使用本机权限受限的配置目录，密钥不会作为命令行参数传递。

```sh
lab="$HOME/.config/o65m-ephemeris-lab"
printf 'Authorization: Bearer %s\n' "$(cat "$lab/READ")" |
  curl --fail --silent --show-error --header @- "$(cat "$lab/url")/lab/v1/orbits" -o /tmp/private-orbits.json
```

不要将密钥、星历原件或计算结果提交进仓库。生产接入需另行评审数据来源授权、轨道与钟差精度、厂商编码、跨星座一致性和实机首次定位时间。

## 四系统实验与独立对照

v1 仍使用 GFZ。v2 在 v1 基础上取武汉大学 `WUM0MGXNRT` 的两批 SP3，只取其中北斗星座。检查 GPS 时标、576 个历元、星座清单和观测/预测边界，按同一 GPS 小时拼接。保留地球静止轨道卫星在地固系中的低速度，缺失钟差保持 null。源自公开匿名 FTP，未认证上游身份，记录哈希仅用于复现实验。因此数据只允许进入私有实验环境。失败时不以历史解替代预报，v1 已写入的结果不受影响。

单独以德国 BKG 归档的 GFZ `GBM0MGXRAP` 快速解对照已结束的预报日。按 6 小时分别报告最大偏差及卫星编号。后处理参考解有延迟，不能填充实时缺星。星历、星座和时间尺度不匹配时不要拼接。以下命令均从仓库根目录运行。

```sh
python3 -m ephemeris_lab.beidou /tmp/o65m-orbits.json /tmp/v2.json
python3 -m ephemeris_lab.backtest 2026-12-27
# 也可指定同一个 GPS 日的预报和参考产品。预报的 SP3 文件从前一天开始。
python3 -m ephemeris_lab.backtest 2026-12-27 --pair whu.sp3.gz gbm.sp3.gz
```

## 离线编码研究

`elpo.py` 按每条 72 字节、小端 18 字、每 6 小时一段、共 12 段检查。按手表上观察到的首字高字节映射 G01–32、R01–24、C 和 E，检查 BD/GAL 头及位图。逐条拆包、重新计算末字校验并重组后必须与原始样本逐字节相同。未知字保持不变。比较原厂与其他样本要求同星座、同起始历元，按卫星和时间对齐。`--orbits` 只检查与 v2 有交集的时间段和卫星编号。格式一致并不能证明能缩短搜星时间。

```sh
python3 -m ephemeris_lab.elpo bds ep_bds.arh --compare other_bds.arh
python3 -m ephemeris_lab.elpo gps ep_gps.arh --orbits /tmp/v2.json
```

`fit.py` 使用独立的六小时分段切比雪夫模型，位置单位为米，钟差为微秒。时间变量取段内秒数除以 10800 再减一。位置采用 14 阶多项式，训练样本地心距变化超过一千公里时采用 22 阶；钟差采用二次式，缺样时留空。以 5 分钟网格交替留出内部采样点，保留两端。输出每段的最大留出偏差，此值不衡量真实定位误差。禁止使用 `last_sample_s` 之后的模型值。

```sh
# 参数日期是输入文件的第一个 GPS 历元。WHU/GFZ 每批仅提供一天预测。
python3 -m ephemeris_lab.fit whu 2026-12-28 whu-fit.json whu.sp3.gz
python3 -m ephemeris_lab.fit gfz 2026-12-28 gfz-fit.json gfz.sp3.gz
# 三个连续历史日的 12 段回放，不能用于预测今天之后的轨道。
python3 -m ephemeris_lab.fit gbm 2026-12-25 replay.json d25.gz d26.gz d27.gz
```

这些工具只生成离线研究 JSON，不把拟合值写入手表。没有将未知私有字段猜常量、用占位卫星填补缺口、复用旧钟差或重新标记旧模板的路径。原厂同历元对照和 AG3335M 实机验证仍未完成。任何正式分发均需单独审批。

## 私有运行服务

`pipeline.py` 的两个阶段共享一次性工作目录，每个阶段只读取本次固定时段的原始 SP3，避免重复下载。模型中的来源哈希、GPS 起始时刻必须与轨道批次相同。模型和轨道在单个 R2 对象中条件提交，整批失败不会改动先前可用的 v2。v1 可以独立成功。时效以各响应携带的 GPS 时间为准，不能把 v1、v2 或不同请求的不同批次混合使用。

| 路径 | 鉴权 | 响应 |
| --- | --- | --- |
| `/lab/v2/orbits` | GET 只读、PUT 只写 | 完整批次，含原始研究状态向量和通过门限的模型 |
| `/lab/v2/model` | GET 只读 | 轨道和钟差系数、来源哈希、逐星回测和排除原因 |
| `/lab/v2/status` | GET 只读 | 数据年龄、覆盖、排除、有效期与前 6 小时统计 |
| `/lab/v2/now` | GET 只读 | Worker 以当前 GPS 秒求出的卫星 ECEF 坐标（米）和钟差（微秒），不含用户位置 |

前三个六小时段包含终点，末段到 23:55 为止。模型过期后查询返回 410。生成阶段每颗卫星要求上一批与观测段至少 60 对可比较钟差、最大三维偏差不超过 10 米、最大相对钟差偏差不超过 100 ns。当前批次必须有完整钟差，位置拟合残差不超过 1 米、钟差拟合残差不超过 10 ns。缺少任一星座的全部合格模型则拒绝提交。上述门限是实验筛选参数，不代表实机精度或认证标准。

```sh
work=$(mktemp -d)
python3 -m ephemeris_lab.pipeline baseline "$work"
python3 -m ephemeris_lab.pipeline bundle "$work"
# 线上读取只需本地 READ 凭据
lab="$HOME/.config/o65m-ephemeris-lab"
printf 'Authorization: Bearer %s\n' "$(cat "$lab/READ")" |
  curl -fsS --header @- "$(cat "$lab/url")/lab/v2/status"
```

Cloudflare Worker 的版本和 GitHub 计算工作流分开部署。更改模型格式时先发布兼容的 Worker，验证测试与权限，再启用默认分支定时写入。正式星历路径在实验域名上始终返回 404。

### 读取与容量

v2 上传与存储保留原始浮点数和完整批次哈希。生成器把 `model` 放在 JSON 末尾，Worker 同步记录模型字节偏移和小型状态摘要。常规 `status` 只读 R2 元数据，`model` 和 `now` 通过 ETag 条件范围请求读取模型。若读取期间批次变化则重新获取索引并重试一次，仍冲突则返回 503。旧对象、非标准排列或过大的状态摘要仍可回退到整包读取。同历元仅允许逐字节相同的原件补建索引，冲突内容返回 409。

应用限制 v1 为 2 MiB、v2 为 4 MiB，达到 80% 在 Actions 告警。WHU 网络故障或文件尚未提供时，计算器返回 75，工作流保留已更新的 v1，跳过 v2 并写入任务摘要。解析、拟合、超限和 R2 写入错误会让任务失败。不可将保留的旧 v2 当成最新的 v1 批次。

### 手表反馈附件离线检查

从同一条反馈的同一批次单独保存 `elpo_gps_gr.arh`、`elpo_bds.arh` 和 `elpo_gal.arh`，在本地运行以下命令。不要把附件提交到仓库或上传到实验桶。

```sh
python3 -m ephemeris_lab.elpo batch /path/to/feedback-batch
# 可选，用同历元另一批样本和有时间交集的私有轨道数据做对照
python3 -m ephemeris_lab.elpo batch /path/to/feedback-batch --compare /path/to/reference --orbits /path/to/bundle.json
```

缺文件、校验错误或历元不一致会拒绝整批。单个文件仍可分别用 gps、bds、gal 检查。手表导出的是当前磁盘内容，可能包含历史第三方数据。通过结构检查不证明是原厂文件，也不代表轨道和钟差有效。须独立核实来源和最近一次官方同步时间。
