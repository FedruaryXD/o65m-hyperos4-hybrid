# o65m 私有轨道实验

这个目录只产出研究用 JSON。它没有小米账号、设备标识、定位坐标、手表文件或 ELPO 编码器。不要把实验接口配置为手表星历源。已有 Pages 站点、商店和正式发布流程均不依赖本服务。

## 计算与回测

- 从 [GFZ ultra-rapid](https://isdc-data.gfz.de/gnss/products/ultra/) 获取本批和上一批相隔 6 小时的 48 小时 SP3。以文件标识及 GPS 周定位跨日、跨周产品。仅当产品尚未发布（HTTP 404）时回退，最多两个批次。文件损坏或不完整会终止任务。
- 按 [IGS 的超快速产品说明](https://www.igs.org/products/) 区分前 24 小时观测解和后 24 小时预测解。按 GPS 时标读取 576 个五分钟采样点。每 15 分钟取一个预测位置，用前后各两个采样点计算四阶中心差分速度。每颗卫星输出 96 行 ECEF 状态。时钟单位为微秒，缺失时用 null，缺轨卫星不插补。
- `previous_6h` 比较上一批前 6 小时预测解与本批同历元观测解。位置误差是三维欧氏距离，单位为米。时钟残差按星座和历元减去公共偏差中位数，单位为纳秒。它们是两个 GFZ 产品之间的一致性指标，不能推导手表的定位精度。
- `coverage` 的 G、R、E、C 分别表示 GPS、GLONASS、Galileo、北斗。缺失星座记为 0。暂不向外推算第 25–72 小时。没有通过原厂格式和实机对照前，任何轨道批次都保持 `watch_compatible=false`。
- `start_gps_s` 从 GPS 历元起算。Worker 以 GPST−UTC 为 18 秒判定是否过期，未来遇到闰秒调整时需更新。预测区间为左闭右开的 24 小时。

## 运行和访问

在仓库根目录执行以下命令。离线测试不需要 Cloudflare 凭据。

```sh
python3 -m unittest ephemeris_lab.test_compute
node --test ephemeris_lab/test_worker.mjs
python3 ephemeris_lab/compute.py /tmp/o65m-orbits.json
```

GitHub Actions 工作流 `ephemeris-lab.yml` 位于默认分支后，每天 UTC 04:23、10:23、16:23 和 22:23 执行。手动运行同样只允许默认分支写实验桶。PR 只测试。计算失败时保留最后一个完整对象，过期后读取返回 HTTP 410。没有自动切换到第三方星历的逻辑。

实验桶 `o65m-elpo-lab` 保持私有，绑定为 `LAB`。Worker 从本目录用 Wrangler 部署。设置两个彼此独立的随机 Worker secret `LAB_WRITE` 和 `LAB_READ`。GitHub 仅配置写密钥 `ELPO_LAB_WRITE` 和变量 `ELPO_LAB_URL`。更换服务域名时还需要同步工作流里的域名校验。单一对象 `lab/v1/latest.json` 使用 ETag 条件写。重复同批同内容返回 204，回退或同批不同内容返回 409。

唯一接口为 HTTPS `/lab/v1/orbits`。GET 要求只读 Bearer 密钥，PUT 要求写密钥。匿名、角色错误和其他路径返回 404。响应禁用缓存。以下示例使用本机权限受限的配置目录，密钥不会作为命令行参数传递。

```sh
lab="$HOME/.config/o65m-ephemeris-lab"
printf 'Authorization: Bearer %s\n' "$(cat "$lab/READ")" |
  curl --fail --silent --show-error --header @- "$(cat "$lab/url")/lab/v1/orbits" -o /tmp/private-orbits.json
```

不要将密钥、星历原件或计算结果提交进仓库。生产接入需另行评审数据来源授权、轨道与钟差精度、厂商编码、跨星座一致性和实机首次定位时间。
