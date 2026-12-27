# REDMI Watch 5 eSIM 录音/日志高速导出 & 手机影音中转教程（零基础保姆级）

> **一句话总结**：原厂手表导出录音或系统日志走蓝牙小包（`~20 KB/s`）非常慢；升级 **`rec_export v1.4.1`** 后，改走手表自带的 **蓝牙网络通道（`bt-net`）明文 HTTP 高速直推**（稳态 `--limit-rate 100k` 限速防重启、跳过 `Expect: 100-continue` 停顿、支持大文件断点续传与已传秒过、导出中随时取消），**不需要电脑、不需要 Docker**，在安卓手机 **Termux** 里运行单文件 `rec_server.py`，即可一站式搞定 **录音高速导出**、**系统日志导出（Crash / 电池 / Canopus）**、**本地视频免 TLS 传给手表（支持 Range 断点/拖进度）**、**本地音乐与 `.lrc` 歌词同步** 以及 **手机端 HTTPS 代理卸载**！

---

## 一、三种导出方式怎么选？

| 导出方式 | 实测速度 | 导出 10 分钟录音（约 1.2 MB） | 需要电脑 / Docker？ | 户外没 Wi-Fi 能用吗？ | 推荐指数 |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **方案 1：安卓手机 Termux 直收（最推荐）** | **~100 KB/s 稳态直推（支持断点续传）** | **约 12–15 秒** | 不需要 | **可以（纯离线直连）** | ⭐⭐⭐⭐⭐ |
| **方案 2：Windows / macOS 电脑直收** | **~100 KB/s 稳态直推（支持断点续传）** | **约 12–15 秒** | 仅需 Python（无需 Docker） | 需手机与电脑在同一 Wi-Fi | ⭐⭐⭐⭐ |
| **方案 3：AstroBox / OronBox 蓝牙插件（兼容保底）** | ~20 KB/s | 约 60–90 秒 | 不需要 | 可以 | ⭐⭐⭐ |

> **为什么手机 Termux 连户外没网都能用，还能省掉 TLS 开销？**
> 小米手表连接手机蓝牙后，系统会自动建立一条蓝牙底层已加密的虚拟网络隧道（`bt-net`）。手表访问 `http://127.0.0.1:8768` 时，流量会直接穿透到**你手里这台手机的 `8768` 端口**，不经过外网也不消耗手机流量；同时因为手表到手机这一段走纯明文 HTTP，手表 Cortex-M55 彻底免去了重复的 TLS 握手与加解密负担，`rec_export` 默认地址就是 `http://127.0.0.1:8768`，**连 IP 都不用填**！

---

## 二、前置准备（手表端，只需做一次）

1. **确认固件**：手表已刷入本仓库任意带 `canopus` 的 HyperOS 4 杂交固件（推荐公开主力版 `3.110.078_o65m_os4.zip` 或极客满血版 `3.110.078_o65m_os4_private.zip`）。
2. **安装 / 更新模块**：
   - 打开手表里的 **「模块商店」**（`Canopus Store`）→ 点击 **「刷新」**；
   - 找到 **「录音与日志导出（`rec_export`）」**，确认版本为 **`v1.4.1` 或更高**，点击安装/更新（升级后重启手表生效）。
3. **确认入口**：安装完成后，打开手表应用列表中的 **Canopus Manager**，应该能看到 **「录音与日志导出」** 页面。

---

## 三、方案 1：安卓手机 Termux 高速直收（最推荐，零基础照抄）

只需跟着下面 5 步复制粘贴，**全过程大约 3 分钟**，以后每次启动只需要输入 1 个词！

### 第 1 步：安装 Termux（务必从 F-Droid 下载）

> [!IMPORTANT]
> **千万不要从 Google Play 商店下载 Termux**（Google Play 上的旧版早已停止维护，会导致无法安装 Python）。

1. 用手机浏览器打开 F-Droid 官网下载页：[https://f-droid.org/zh_Hans/packages/com.termux/](https://f-droid.org/zh_Hans/packages/com.termux/)
2. 页面往下滑，找到最新版本下面的 **「下载 APK」** 并安装到手机。

### 第 2 步：给 Termux 授权访问手机「下载」文件夹

1. 打开刚装好的 **Termux**（会看到一个黑色命令行窗口）。
2. 复制下面这行命令，在 Termux 黑色空白处**长按 → Paste（粘贴）→ 按键盘回车**：

```bash
termux-setup-storage
```

3. 手机会弹出「是否允许 Termux 访问文件和媒体？」的提示，点击 **「允许」**。
   > 授权后，收到的文件会自动归类到手机自带文件管理器的 `Download` 目录：
   > - 录音保存目录：**`Download/WatchRecordings`**
   > - 系统日志保存目录：**`Download/WatchLogs`**（按 `crash` / `power` / `canopus` 子目录分类）
   > - 视频托管目录：**`Download/WatchVideos`**（放入 `.mp4` 供手表 `video_player` 高速拉取）
   > - 音乐同步目录：**`Download/WatchMusic`**（放入音频与 `.lrc` 歌词供手表 `music_player` 同步）

### 第 3 步：一键安装 Python 并下载服务端脚本（仅首次需要）

复制下面**一整行**命令，粘贴进 Termux 并回车（期间如果提示 `[Y/n]` 或询问是否保留配置，直接按回车即可）：

```bash
pkg update -y && pkg install -y python curl && curl -fsSL https://raw.githubusercontent.com/xxvinciaxx/o65m-hyperos4-hybrid/main/rec_export_server/rec_server.py -o ~/rec_server.py
```

*(如果国内访问 GitHub Raw 较慢，也可以直接从电脑把本仓库的 `rec_export_server/rec_server.py` 发到手机的 `Download` 文件夹，然后在 Termux 里运行 `cp ~/storage/downloads/rec_server.py ~/rec_server.py` 即可。)*

*(可选快捷方式)* 再粘贴下面这行回车，以后每次启动只要敲 3 个字母 `rec` 就行：

```bash
echo "alias rec='python ~/rec_server.py'" >> ~/.bashrc && source ~/.bashrc
```

### 第 4 步：启动手机中转服务

在 Termux 里输入并回车：

```bash
python ~/rec_server.py
```

看到类似下面这样的提示，就说明手机已经准备好接收录音/日志并提供明文影音服务了：

```text
================================================================
  REDMI Watch 5 eSIM 明文高速传输中转站已启动 (零依赖 Python 版)
================================================================
  录音保存目录 : /data/data/com.termux/files/home/storage/downloads/WatchRecordings
  视频托管目录 : /data/data/com.termux/files/home/storage/downloads/WatchVideos
  日志保存目录 : /data/data/com.termux/files/home/storage/downloads/WatchLogs
  音乐同步目录 : /data/data/com.termux/files/home/storage/downloads/WatchMusic
  监听端口     : 0.0.0.0:8768
  手机 Termux  : http://127.0.0.1:8768  (手表默认地址，零 TLS 开销)
  视频直链前缀 : http://127.0.0.1:8768/videos/<文件名>.mp4
  音乐同步清单 : http://127.0.0.1:8768/music_manifest.txt
  TLS 卸载反代 : http://127.0.0.1:8768/proxy?url=<HTTPS地址> (仅本机 127.0.0.1 (Termux bt-net))
  按 Ctrl+C 停止服务
================================================================
```

> **小提示**：保持 Termux 在前台或后台运行（建议下拉手机通知栏，点一下 Termux 通知里的 **`Acquire wakelock`** 防止手机息屏杀后台）。

### 第 5 步：在手表上一键导出录音或系统日志！

1. 确保手表已正常通过蓝牙连接手机（小米运动健康 / 蓝牙网络保持连接）。
2. 在手表上打开 **Canopus Manager → 录音与日志导出**。
3. 你会看到 **本地录音** 数量、**系统日志** 数量、**接收地址**（默认 `http://127.0.0.1:8768`）以及 **保存路径** 提示。
4. 按需点击对应按钮：
   - 点击 **「一键高速导出全部录音」** 导出全部 `.opus` 录音（已导完的会自动秒跳过，中断后支持断点续传；若部分失败可直接点 **「仅导出失败的录音」** 重试）；
   - 点击 **「一键高速导出系统日志」** 一键导出 Crash / 电池 / Canopus 模块排障日志；
   - 导出进行中页面顶部会出现 **「停止当前导出」** 按钮，随时可中止剩余推送队列并恢复按钮操作。
5. 等手表显示 **「导出完成 · 成功 X/X」**，就全部导完了！

### 第 6 步：试听、查看日志与管理文件

你有 **两种** 最简单的方式查看刚刚导出的文件：

- **方式 A（手机浏览器直接访问）**：趁着 Termux 还没关，打开手机浏览器，地址栏输入 **`http://127.0.0.1:8768`**，就能在一个干净的网页里试听已收到的录音、查看已导出的系统日志、复制 `WatchVideos` 视频直链，以及拖拽上传音乐到 `WatchMusic`。
- **方式 B（手机文件管理器查看/发微信）**：打开手机自带的 **「文件管理」→「内部存储」→「Download」**：
  - 录音位于 **`Download/WatchRecordings/`**（`.opus` 文件）；
  - 系统日志位于 **`Download/WatchLogs/`**（按 `crash/`、`power/`、`canopus/` 分类），可直接分享到微信、QQ 或提交反馈。

---

## 四、进阶能力：明文视频托管、音乐同步与 HTTPS 卸载

同一个 `rec_server.py` 无需任何额外配置，启动后即自动开启三项针对手表影音播放的明文提速能力：

### 1. 本地视频明文直传 / 边下边播（配合 `video_player`）
- 将准备好的 H.264/AAC `.mp4`（或 `.m4v` / `.mov` / `.ts` / `.m3u8`）放进 **`Download/WatchVideos`**（电脑端为当前目录下的 `./WatchVideos/`）。
- 手表端可直接通过明文 HTTP 拉取或在线播放，内置完整的 **`Accept-Ranges: bytes` / `206 Partial Content`** 支持（支持断点续传与拖动进度）：
  - 视频列表 JSON：`http://127.0.0.1:8768/videos.json`
  - 单文件直链：`http://127.0.0.1:8768/videos/demo.mp4`
- 相比走公网 HTTPS，既免去了手表的 TLS 握手与加密算力消耗，也能保持流畅稳定的 `bt-net` 传输。

### 2. 本地音乐与 `.lrc` 歌词同步（配合 `music_player`）
- 将 `.mp3` / `.m4a` / `.aac` / `.ogg` / `.opus` / `.flac` / `.wav` 与同名 `.lrc` 歌词放进 **`Download/WatchMusic`**（电脑端为 `./WatchMusic/`），或在 `http://127.0.0.1:8768` 网页内直接上传。
- 手表端 **「音乐播放器（`music_player`）」** 可直接读取 `http://127.0.0.1:8768/music_manifest.txt` 增量同步曲库与歌词。

### 3. 公网 HTTPS 视频流 TLS 卸载代理（`/proxy?url=<完整URL>`）
- 当手表需要拉取公网 HTTPS 视频流（例如 B 站或网盘直链）时，可把原地址交给手机 Termux 的 `/proxy` 接口，由手机完成 HTTPS/TLS 握手与解密，再通过 `bt-net` 以明文 HTTP 流式转发给手表（自动透传 `Range` / `Referer` / `User-Agent`）：
  ```text
  http://127.0.0.1:8768/proxy?url=https%3A%2F%2Fexample.com%2Fvideo.mp4
  ```
- **默认安全策略**：`/proxy` 默认**仅允许本机回环（`127.0.0.1` / `::1`，即手机 Termux `bt-net` 直连）访问**，防止被局域网内其他设备滥用。如果需要在电脑端对局域网内手表开放 `/proxy`，启动时显式加上 `--allow-lan-proxy` 即可。

---

## 五、方案 2：Windows / macOS / Linux 电脑高速接收（无需 Docker）

如果你更习惯把录音或日志直接存到电脑硬盘里，也不需要装 Docker，只要电脑有 **Python 3** 就能跑。

### 1. 准备脚本与 Python

- **macOS / Linux**：系统一般已自带 `python3`（可在终端输入 `python3 --version` 确认）。
- **Windows**：前往 [python.org/downloads](https://www.python.org/downloads/) 下载安装 Python 3（安装界面**务必勾选底部的 `Add Python to PATH`**）。
- 下载本仓库里的 `rec_export_server/rec_server.py` 到电脑任意文件夹。

### 2. 在电脑启动服务端

打开终端（Windows 打开「命令提示符」或 PowerShell），进入脚本所在目录并运行：

```bash
# macOS / Linux
python3 rec_server.py

# Windows
python rec_server.py

# 如需向局域网内的手表同时开放 HTTPS TLS 卸载 (/proxy)
python3 rec_server.py --allow-lan-proxy
```

> **Windows 重要提示**：首次运行时 Windows 防火墙会弹出提示，请勾选 **「专用网络」** 并点击 **「允许访问」**，否则手表连不上电脑的 `8768` 端口。

启动后，终端会打印出电脑的局域网地址，例如：`http://192.168.1.50:8768`。

### 3. 将手表的接收地址改为电脑 IP

确保**连接手表的手机和电脑连在同一个 Wi-Fi 下**，然后通过以下任意方式把手表地址设为电脑地址：

- **方式 A（最简单，推荐，无需调试桥 — 直接在手表上改 IP）**：
  1. 在手表打开 **Canopus Manager → 录音与日志导出 → 「修改电脑接收 IP」**；
  2. 点击 **「切换常用网段」** 快速切到电脑所在的网段（支持 `192.168.1.x` / `192.168.0.x` / `192.168.31.x` / `192.168.50.x` / `10.0.0.x`）；
  3. 用 **`+100` / `+10` / `+1` / `-1` / `-10` / `归零`** 调整第 4 段主机号（如需改前 3 段可点 **「切换修改第 1-4 段」**）；
  4. 点击 **「保存并使用此电脑 IP」**，配置会自动持久保存，之后再点 **「一键高速导出全部录音」** 或 **「一键高速导出系统日志」** 即可。
- **方式 B（通过 AstroBox / OronBox / CanopusConnect 发送指令）**：向 `rec_export` 发送文本命令：
  ```text
  SET_URL http://192.168.1.50:8768
  ```
- **方式 C（如果装了调试桥，直接写入配置文件）**：
  ```sh
  echo -n "http://192.168.1.50:8768" > /data/canopus/m.rec_export/server_url.txt
  ```

改好后，在手表 **Canopus Manager → 录音与日志导出** 点击 **「一键高速导出全部录音」**（或 **「一键高速导出系统日志」**），文件就会直接飞进电脑当前目录下的 `WatchRecordings/`（或 `WatchLogs/`）文件夹，电脑浏览器打开 `http://127.0.0.1:8768` 即可直接查看。

*(以后想改回手机 Termux 接收？在手表 **「录音与日志导出」** 页面点一下 **「恢复默认 Termux 地址」** 即可一键重置为 `http://127.0.0.1:8768`！)*

---

## 六、方案 3：兼容保底（AstroBox / OronBox 蓝牙 L2 插件导出）

如果你只有少量短录音或需要抓一两个系统日志，不想装 Termux 也不想开电脑，`rec_export v1.4.1` **100% 向下兼容** CanopusConnect BLE L2（通道 `0x43`）协议，可直接配合配套插件 **`Watch Recorder & Log Export v1.2.1`**（位于 `canopus/plugins/rec-export-plugin/`）在 AstroBox / OronBox 中导出录音或系统日志（支持行内 `导出中 XX% · 取消` 与 `最近保存` 路径提示）。

---

## 七、常见问题排查（FAQ）

### Q1：手表点「一键高速导出全部录音」或「一键高速导出系统日志」后提示「部分失败」怎么办？
按顺序检查这 3 件事，99% 的问题都能解决：
1. **手机 Termux 还在运行吗？** 切回 Termux 看看是不是被手机系统杀后台了，或是不是忘了运行 `python ~/rec_server.py`。
2. **手表蓝牙网络（`bt-net`）通吗？** 试着打开手表「模块商店」点一下刷新，如果商店也刷不出来，说明手机蓝牙网络共享没连通，重连一下手表蓝牙（或打开小米运动健康）再试。
3. **如果是电脑接收**：检查电脑和手机是否在**同一个 Wi-Fi**，以及 **Windows 防火墙**有没有放行 Python 的 `8768` 端口。
4. 排查完后，录音可以直接点手表页面里的 **「仅导出失败的录音」** 补传，已成功的文件会自动跳过。

### Q2：导出过程中手表会卡死，或者中途想停掉怎么办？
不会卡死。`rec_export v1.4.1` 将后台 `curl` 任务的 NuttX 调度优先级保持在 `60`（低于表盘与系统 UI），采用稳态 `--limit-rate 100k` 限速、`500 ms` 文件间冷却与 `20 KB` 独立栈（防止 `bt-net` / IOB 耗尽重启），且导出过程仅为只读 Flash I/O，期间手表可正常滑动、亮息屏；如需提前中止，直接点页面里的 **「停止当前导出」** 即可取消剩余队列。

### Q3：为什么 `.opus` 录音在手机自带播放器里打不开，或者想转成 MP3 怎么办？
手表原厂录音机录制的是标准 **16 kHz 单声道 Ogg Opus（`.opus`）** 无加密音频：
- **直接播放**：在浏览器打开 `http://127.0.0.1:8768` 可直接播放；手机端推荐使用免费开源的 **VLC** 或 **MX Player**，电脑端用 **VLC / PotPlayer / Chrome 浏览器** 都能直接拖进去播放。
- **在 Termux 一键批量转成 MP3**（可选）：
  ```bash
  pkg install -y ffmpeg
  cd ~/storage/downloads/WatchRecordings
  for f in *.opus; do ffmpeg -i "$f" -b:a 64k "${f%.opus}.mp3"; done
  ```

### Q4：可以自定义保存路径、日志/影音目录或端口号吗？
可以！运行脚本时加上参数即可：
```bash
python3 rec_server.py --port 9000 --dir /path/to/recordings --video-dir /path/to/videos --log-dir /path/to/logs --music-dir /path/to/music
```
如果改了端口号，记得把手表端的接收地址也同步改成对应端口（例如 `http://127.0.0.1:9000`）。

### Q5：导出完成后会自动删除手表上的原录音或原日志吗？
**不会**，高速导出是纯只读上传，绝不会擅自删除手表上的原文件。确认手机/电脑都收齐并能正常查看后，可以在手表原厂「录音机」App 里手动清理录音以释放存储空间。
