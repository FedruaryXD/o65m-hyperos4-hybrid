#!/usr/bin/env python3
"""
REDMI Watch 5 eSIM (o65m) Plain-HTTP bt-net Media & Recording Hub
Zero external dependencies (Python 3 standard library only — no Docker needed).

Capabilities:
  1. High-speed Voice Recording Receiver (`PUT/POST /upload/<name>`, `GET /files/<name>`):
     Handles stock o65m recorder filenames (`%lld` or `%lld-%02d` with no extension,
     as well as `*.opus`) and saves every received recording with a `.opus` extension.
  2. Plain-HTTP Video Host (`GET/HEAD /videos/<name>`, `GET /videos.json`):
     Serves local H.264/AAC `.mp4`/`.m4v`/`.mov`/`.ts`/`.m3u8` files with HTTP Range
     (206 Partial Content) support so the watch `video_player` can pull or stream
     videos over bt-net without TLS overhead.
  3. Plain-HTTP TLS-Offload Relay (`GET/HEAD /proxy?url=<https_url>`):
     Offloads HTTPS/TLS handshakes and decryption from the watch's Cortex-M55 onto
     the phone/PC so public HTTPS video streams (e.g. Bilibili MP4/HLS) can be fetched
     by the watch over plain HTTP (`http://127.0.0.1:8768/proxy?url=...`).
     Restricted to loopback (`127.0.0.1` / `::1`) by default; pass `--allow-lan-proxy`
     to allow LAN watch connections.

Works directly on:
  - Android Termux:
      Recordings -> ~/storage/downloads/WatchRecordings/
      Videos     -> ~/storage/downloads/WatchVideos/
      Watch reaches it at http://127.0.0.1:8768 directly over Xiaomi bt-net!
  - Windows / macOS / Linux PC:
      Recordings -> ./WatchRecordings/
      Videos     -> ./WatchVideos/
      Watch reaches it at http://<PC_LAN_IP>:8768

Usage:
  python3 rec_server.py
  python3 rec_server.py --port 8768 --dir ./my_recordings --video-dir ./my_videos
  python3 rec_server.py --allow-lan-proxy
"""

from __future__ import annotations

import argparse
import datetime as dt
import html
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request
from email.parser import BytesParser
from email.policy import default as email_policy_default
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, quote, unquote, urlparse


# Stock o65m recorder files are named "%lld" or "%lld-%02d" (no extension),
# e.g. "1734512345" or "1734512345-01". We also accept "*.opus".
SAFE_UPLOAD_RE = re.compile(r"^[A-Za-z0-9._-]{1,95}$")
SAFE_OPUS_RE = re.compile(r"^[A-Za-z0-9._-]{1,100}\.opus$", re.IGNORECASE)
DISALLOWED_NAMES = {"flag.bin", "flagtmp.bin"}
LOG_PREFIX_MAP = {
    "log_crash_": "crash",
    "log_power_": "power",
    "log_canopus_": "canopus",
}
LOG_CATEGORIES = ("crash", "power", "canopus")

VIDEO_CONTENT_TYPES = {
    ".mp4": "video/mp4",
    ".m4v": "video/mp4",
    ".mov": "video/quicktime",
    ".ts": "video/mp2t",
    ".m3u8": "application/vnd.apple.mpegurl",
}
MUSIC_AUDIO_CONTENT_TYPES = {
    ".mp3": "audio/mpeg",
    ".m4a": "audio/mp4",
    ".aac": "audio/aac",
    ".ogg": "audio/ogg",
    ".opus": "audio/ogg",
    ".flac": "audio/flac",
    ".wav": "audio/wav",
}
MUSIC_SYNC_CONTENT_TYPES = {
    **MUSIC_AUDIO_CONTENT_TYPES,
    ".lrc": "text/plain; charset=utf-8",
}
TRANSCODE_SOURCE_EXTS = {".flac", ".wav", ".ogg", ".m4a"}
MAX_MUSIC_UPLOAD_BYTES = 128 * 1024 * 1024
MAX_VIDEO_UPLOAD_BYTES = 256 * 1024 * 1024
RANGE_RE = re.compile(r"^bytes=(\d*)-(\d*)$", re.ASCII | re.IGNORECASE)
PROXY_FWD_REQ_HEADERS = ("Range", "Referer", "User-Agent", "Cookie", "Accept")
PROXY_FWD_RESP_HEADERS = (
    "Content-Type",
    "Content-Length",
    "Content-Range",
    "Accept-Ranges",
    "ETag",
    "Last-Modified",
)


def detect_default_output_dir() -> Path:
    """Use Android Downloads folder automatically when running inside Termux."""
    termux_downloads = Path.home() / "storage" / "downloads"
    if termux_downloads.is_dir():
        return termux_downloads / "WatchRecordings"
    return Path.cwd() / "WatchRecordings"


def detect_default_video_dir() -> Path:
    """Use Android Downloads/WatchVideos automatically when running inside Termux."""
    termux_downloads = Path.home() / "storage" / "downloads"
    if termux_downloads.is_dir():
        return termux_downloads / "WatchVideos"
    return Path.cwd() / "WatchVideos"


def detect_default_log_dir() -> Path:
    """Use Android Downloads/WatchLogs automatically when running inside Termux."""
    termux_downloads = Path.home() / "storage" / "downloads"
    if termux_downloads.is_dir():
        return termux_downloads / "WatchLogs"
    return Path.cwd() / "WatchLogs"


def detect_default_music_dir() -> Path:
    """Use Android Downloads/WatchMusic automatically when running inside Termux."""
    termux_downloads = Path.home() / "storage" / "downloads"
    if termux_downloads.is_dir():
        return termux_downloads / "WatchMusic"
    return Path.cwd() / "WatchMusic"


def detect_lan_ips() -> list[str]:
    ips: list[str] = []
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("8.8.8.8", 80))
            ip = s.getsockname()[0]
            if ip and not ip.startswith("127."):
                ips.append(ip)
    except OSError:
        pass
    return ips


def format_size(num_bytes: int) -> str:
    if num_bytes >= 1024 * 1024:
        return f"{num_bytes / (1024 * 1024):.2f} MB"
    if num_bytes >= 1024:
        return f"{num_bytes / 1024:.1f} KB"
    return f"{num_bytes} B"


def normalize_log_upload(raw_name: str) -> tuple[str, str] | None:
    """Validate virtual log name (log_crash_/log_power_/log_canopus_) -> (category, leaf)."""
    if not raw_name or raw_name.startswith(".") or "/" in raw_name or "\\" in raw_name or ".." in raw_name:
        return None
    if not SAFE_UPLOAD_RE.match(raw_name):
        return None
    for prefix, category in LOG_PREFIX_MAP.items():
        if raw_name.startswith(prefix):
            leaf = raw_name[len(prefix):]
            if not leaf or leaf.startswith(".") or ".." in leaf:
                return None
            if leaf.lower() in DISALLOWED_NAMES:
                return None
            return category, leaf
    return None


def normalize_upload_name(raw_name: str) -> str | None:
    """Validate incoming filename and ensure saved file ends with .opus."""
    if not raw_name or raw_name.startswith(".") or "/" in raw_name or "\\" in raw_name or ".." in raw_name:
        return None
    if raw_name.lower() in DISALLOWED_NAMES:
        return None
    if not SAFE_UPLOAD_RE.match(raw_name):
        return None
    # Reject arbitrary non-audio extensions (e.g. .txt, .sh, .exe), while allowing
    # extensionless stock names ("%lld" / "%lld-%02d") and ".opus".
    if "." in raw_name and not raw_name.lower().endswith(".opus"):
        return None
    return raw_name if raw_name.lower().endswith(".opus") else f"{raw_name}.opus"


def resolve_upload_target(
    raw_name: str,
    out_dir: Path,
    log_dir: Path,
) -> tuple[Path, Path, str, bool] | None:
    """Resolve upload name to (final_path, part_path, display_name, is_log)."""
    if raw_name.startswith("log_"):
        log_parsed = normalize_log_upload(raw_name)
        if log_parsed is None:
            return None
        category, leaf = log_parsed
        cat_dir = log_dir / category
        return cat_dir / leaf, cat_dir / f".{leaf}.part", f"{category}/{leaf}", True
    save_name = normalize_upload_name(raw_name)
    if not save_name:
        return None
    return out_dir / save_name, out_dir / f".{save_name}.part", save_name, False


def is_safe_opus_name(name: str) -> bool:
    if not name or name.startswith(".") or "/" in name or "\\" in name:
        return False
    return bool(SAFE_OPUS_RE.match(name))


def is_safe_video_name(name: str) -> bool:
    if not name or name.startswith(".") or "/" in name or "\\" in name or ".." in name:
        return False
    if any(ord(c) < 32 for c in name):
        return False
    if len(name.encode("utf-8")) > 94:
        return False
    if name.lower() in DISALLOWED_NAMES:
        return False
    return Path(name).suffix.lower() in VIDEO_CONTENT_TYPES


def is_safe_music_sync_name(name: str) -> bool:
    """Allow safe single-segment audio and .lrc lyric filenames (UTF-8 <= 120 bytes)."""
    if not name or name.startswith(".") or "/" in name or "\\" in name or ".." in name:
        return False
    if any(ord(ch) < 32 or ord(ch) == 127 for ch in name):
        return False
    if len(name.encode("utf-8")) > 120:
        return False
    if name.lower() in DISALLOWED_NAMES:
        return False
    return Path(name).suffix.lower() in MUSIC_SYNC_CONTENT_TYPES


def _try_extract_embedded_lrc(audio_path: Path, music_dir: Path) -> str | None:
    """Best-effort extract embedded lyrics tag via ffprobe if no .lrc file exists."""
    ffprobe = shutil.which("ffprobe")
    if not ffprobe:
        return None
    lrc_path = music_dir / f"{audio_path.stem}.lrc"
    if lrc_path.exists():
        return None
    try:
        res = subprocess.run(
            [ffprobe, "-v", "quiet", "-print_format", "json", "-show_format", str(audio_path)],
            capture_output=True,
            text=True,
            timeout=15,
            check=False,
        )
        if res.returncode != 0 or not res.stdout:
            return None
        info = json.loads(res.stdout)
        tags = (info.get("format") or {}).get("tags") or {}
        lyric_text = None
        for k, v in tags.items():
            kl = str(k).lower()
            if kl in ("lyrics", "uslt", "unsyncedlyrics") or kl.startswith("lyrics-"):
                if isinstance(v, str) and v.strip():
                    lyric_text = v.strip()
                    break
        if not lyric_text:
            return None
        if not re.search(r"\[\d{1,2}:\d{2}", lyric_text):
            return None
        tmp = music_dir / f".{lrc_path.name}.part"
        tmp.write_text(lyric_text + "\n", encoding="utf-8")
        tmp.replace(lrc_path)
        return lrc_path.name
    except (OSError, ValueError, subprocess.SubprocessError):
        return None


def _try_transcode_to_mp3(src_path: Path, music_dir: Path) -> Path:
    """Optional 128k MP3 transcode via ffmpeg; falls back cleanly to src_path."""
    if src_path.suffix.lower() not in TRANSCODE_SOURCE_EXTS:
        return src_path
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        return src_path
    dst_path = music_dir / f"{src_path.stem}.mp3"
    if not is_safe_music_sync_name(dst_path.name):
        return src_path
    tmp_path = music_dir / f".{dst_path.name}.transcode.mp3"
    try:
        res = subprocess.run(
            [
                ffmpeg, "-y", "-v", "error", "-i", str(src_path),
                "-vn", "-c:a", "libmp3lame", "-b:a", "128k",
                str(tmp_path),
            ],
            capture_output=True,
            timeout=180,
            check=False,
        )
        if res.returncode == 0 and tmp_path.is_file() and tmp_path.stat().st_size > 0:
            tmp_path.replace(dst_path)
            if dst_path != src_path:
                src_path.unlink(missing_ok=True)
            return dst_path
    except (OSError, subprocess.SubprocessError):
        pass
    tmp_path.unlink(missing_ok=True)
    return src_path


def parse_byte_range(range_header: str, file_size: int) -> tuple[int, int] | None:
    """Parse single HTTP Range header; returns inclusive (start, end) or None if invalid."""
    m = RANGE_RE.match(range_header.strip())
    if not m or file_size <= 0:
        return None
    start_s, end_s = m.group(1), m.group(2)
    if not start_s and not end_s:
        return None
    try:
        if not start_s:
            suffix = int(end_s)
            return (max(0, file_size - suffix), file_size - 1) if suffix else None
        start = int(start_s)
        end = min(int(end_s), file_size - 1) if end_s else file_size - 1
    except ValueError:  # Python may limit the number of decimal digits.
        return None
    if start > end:
        return None
    return start, end


def parse_content_range(header_val: str | None) -> tuple[int, int, int] | None:
    """Parse HTTP Content-Range: bytes <start>-<end>/<total>."""
    if not header_val:
        return None
    val = header_val.strip()
    if not val.lower().startswith("bytes "):
        return None
    spec = val[6:].strip()
    if "/" not in spec:
        return None
    rng_part, total_str = spec.split("/", 1)
    if "-" not in rng_part:
        return None
    start_s, end_s = rng_part.split("-", 1)
    try:
        start = int(start_s.strip())
        end = int(end_s.strip())
        total = int(total_str.strip())
    except ValueError:
        return None
    if start < 0 or end < start or total <= 0 or end >= total:
        return None
    return start, end, total


def is_loopback_client(ip: str) -> bool:
    return ip in ("127.0.0.1", "::1", "::ffff:127.0.0.1")


def make_handler(
    out_dir: Path,
    video_dir: Path | None = None,
    allow_lan_proxy: bool = False,
    log_dir: Path | None = None,
    music_dir: Path | None = None,
):
    resolved_video_dir = video_dir if video_dir is not None else out_dir.parent / "WatchVideos"
    resolved_log_dir = log_dir if log_dir is not None else out_dir.parent / "WatchLogs"
    resolved_music_dir = music_dir if music_dir is not None else out_dir.parent / "WatchMusic"

    class RecHandler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt: str, *args) -> None:
            ts = dt.datetime.now().strftime("%H:%M:%S")
            sys.stdout.write(f"[{ts}] {self.address_string()} - {fmt % args}\n")
            sys.stdout.flush()

        def _send_text(self, status: int, body: str, content_type: str = "text/plain; charset=utf-8") -> None:
            raw = body.encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(raw)))
            self.send_header("Connection", "close")
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(raw)

        def _serve_video(self, raw_name: str, head_only: bool = False) -> None:
            if not is_safe_video_name(raw_name):
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_VIDEO_NAME\n")
                return
            target = resolved_video_dir / raw_name
            if not target.is_file():
                self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                return

            size = target.stat().st_size
            ctype = VIDEO_CONTENT_TYPES.get(target.suffix.lower(), "application/octet-stream")
            range_hdr = self.headers.get("Range")

            if range_hdr:
                parsed = parse_byte_range(range_hdr, size)
                if parsed is None:
                    self.send_response(HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE)
                    self.send_header("Content-Range", f"bytes */{size}")
                    self.send_header("Content-Length", "0")
                    self.send_header("Connection", "close")
                    self.end_headers()
                    return
                start, end = parsed
                length = end - start + 1
                self.send_response(HTTPStatus.PARTIAL_CONTENT)
                self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
            else:
                start, end = 0, max(0, size - 1)
                length = size
                self.send_response(HTTPStatus.OK)

            self.send_header("Content-Type", ctype)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(length))
            self.send_header("Connection", "close")
            self.end_headers()
            if head_only or length == 0:
                return

            t0 = time.monotonic()
            sent = 0
            try:
                with target.open("rb") as f:
                    if start > 0:
                        f.seek(start)
                    remaining = length
                    while remaining > 0:
                        buf = f.read(min(65536, remaining))
                        if not buf:
                            break
                        self.wfile.write(buf)
                        sent += len(buf)
                        remaining -= len(buf)
            except (BrokenPipeError, ConnectionResetError):
                return
            elapsed = max(time.monotonic() - t0, 0.001)
            kbps = (sent / 1024.0) / elapsed
            ts = dt.datetime.now().strftime("%H:%M:%S")
            print(
                f"[{ts}] [VIDEO] 已发送 {raw_name} ({format_size(sent)}, "
                f"耗时 {elapsed:.2f}s, 速度 {kbps:.1f} KB/s)",
                flush=True,
            )

        def _handle_proxy(self, head_only: bool = False) -> None:
            client_ip = self.client_address[0]
            if not allow_lan_proxy and not is_loopback_client(client_ip):
                self._send_text(
                    HTTPStatus.FORBIDDEN,
                    "ERR PROXY_LOOPBACK_ONLY (restart with --allow-lan-proxy for LAN)\n",
                )
                return

            qs = parse_qs(urlparse(self.path).query)
            target_url = (qs.get("url") or [""])[0].strip()
            try:
                parsed = urlparse(target_url)
                if parsed.scheme not in ("http", "https") or not parsed.hostname:
                    raise ValueError("invalid proxy URL")
                _ = parsed.port  # urlparse defers port validation until access.
            except ValueError:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR INVALID_PROXY_URL\n")
                return

            req_headers = {}
            for hdr in PROXY_FWD_REQ_HEADERS:
                val = self.headers.get(hdr)
                if val:
                    req_headers[hdr] = val

            req = urllib.request.Request(
                target_url,
                headers=req_headers,
                method="HEAD" if head_only else "GET",
            )
            started = False
            try:
                with urllib.request.urlopen(req, timeout=30) as resp:
                    self.send_response(resp.status)
                    for hdr in PROXY_FWD_RESP_HEADERS:
                        val = resp.headers.get(hdr)
                        if val is not None:
                            self.send_header(hdr, val)
                    self.send_header("Connection", "close")
                    started = True
                    self.end_headers()
                    if head_only:
                        return
                    while True:
                        chunk = resp.read(65536)
                        if not chunk:
                            break
                        self.wfile.write(chunk)
            except urllib.error.HTTPError as exc:
                exc.close()
                if not started:
                    self._send_text(exc.code, f"ERR UPSTREAM_HTTP_{exc.code}\n")
            except (BrokenPipeError, ConnectionResetError):
                return
            except Exception as exc:
                # After headers the only valid failure signal is a truncated stream.
                if not started:
                    self._send_text(HTTPStatus.BAD_GATEWAY, f"ERR PROXY_FAILED: {exc}\n")

        def _handle_upload_status(self) -> None:
            parsed = urlparse(self.path)
            path = parsed.path
            raw_name = unquote(path[len("/upload_status/"):]).strip()
            resolved = resolve_upload_target(raw_name, out_dir, resolved_log_dir)
            if resolved is None:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_FILENAME\n")
                return
            final_path, part_path, _disp_name, _is_log = resolved

            qs = parse_qs(parsed.query)
            expected_size: int | None = None
            size_vals = qs.get("size")
            if size_vals and size_vals[0].strip():
                try:
                    expected_size = int(size_vals[0].strip())
                    if expected_size < 0:
                        expected_size = None
                except ValueError:
                    expected_size = None

            final_path.parent.mkdir(parents=True, exist_ok=True)

            if final_path.is_file():
                fsz = final_path.stat().st_size
                if expected_size is None or fsz == expected_size:
                    self._send_text(HTTPStatus.OK, f"DONE {fsz}\n")
                    return

            if part_path.is_file():
                psz = part_path.stat().st_size
                if expected_size is not None and psz >= expected_size:
                    try:
                        part_path.unlink()
                    except OSError:
                        pass
                    self._send_text(HTTPStatus.OK, "NONE 0\n")
                    return
                if psz > 0:
                    self._send_text(HTTPStatus.OK, f"PARTIAL {psz}\n")
                    return

            self._send_text(HTTPStatus.OK, "NONE 0\n")

        def _handle_upload(self) -> None:
            path = self.path.split("?", 1)[0]
            if not path.startswith("/upload/"):
                self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                return

            raw_name = unquote(path[len("/upload/"):]).strip()
            resolved = resolve_upload_target(raw_name, out_dir, resolved_log_dir)
            if resolved is None:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_FILENAME\n")
                return
            final_path, part_path, save_name, _is_log = resolved

            length_hdr = self.headers.get("Content-Length")
            transfer_enc = (self.headers.get("Transfer-Encoding") or "").lower()
            content_range_hdr = self.headers.get("Content-Range")
            cr: tuple[int, int, int] | None = None
            if content_range_hdr is not None:
                cr = parse_content_range(content_range_hdr)
                if cr is None:
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_CONTENT_RANGE\n")
                    return

            length = None
            if length_hdr is not None:
                try:
                    length = int(length_hdr)
                except ValueError:
                    length = -1
                if length < 0 or (cr is not None and length != cr[1] - cr[0] + 1):
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_LENGTH\n")
                    return

            final_path.parent.mkdir(parents=True, exist_ok=True)

            resume_start = 0
            if cr is not None:
                start, end, total = cr
                cur_part_size = part_path.stat().st_size if part_path.is_file() else 0
                if start > cur_part_size:
                    self._send_text(
                        HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE,
                        f"ERR RANGE_GAP {cur_part_size}\n",
                    )
                    return
                resume_start = start

            t0 = time.monotonic()
            received = 0
            try:
                open_mode = "r+b" if (resume_start > 0 and part_path.is_file()) else "wb"
                with part_path.open(open_mode) as f:
                    if resume_start > 0:
                        f.seek(resume_start)
                        f.truncate()  # A retry can supersede a longer partial upload.
                    if length is not None:
                        remaining = length
                        while remaining > 0:
                            chunk = self.rfile.read(min(65536, remaining))
                            if not chunk:
                                raise IOError("unexpected EOF during upload")
                            f.write(chunk)
                            received += len(chunk)
                            remaining -= len(chunk)
                    elif "chunked" in transfer_enc:
                        while True:
                            line = self.rfile.readline(65536)
                            if not line:
                                raise IOError("unexpected EOF in chunked header")
                            size_str = line.split(b";", 1)[0].strip()
                            chunk_size = int(size_str, 16)
                            if chunk_size == 0:
                                self.rfile.readline(65536)
                                break
                            left = chunk_size
                            while left > 0:
                                data = self.rfile.read(min(65536, left))
                                if not data:
                                    raise IOError("unexpected EOF in chunked body")
                                f.write(data)
                                received += len(data)
                                left -= len(data)
                            self.rfile.readline(65536)
                    else:
                        while True:
                            chunk = self.rfile.read(65536)
                            if not chunk:
                                break
                            f.write(chunk)
                            received += len(chunk)
                    f.flush()

                if cr is not None:
                    start, end, total = cr
                    if start + received != end + 1:
                        raise IOError("short body for Content-Range")
                    if end + 1 < total:
                        elapsed = max(time.monotonic() - t0, 0.001)
                        kbps = (received / 1024.0) / elapsed
                        ts = dt.datetime.now().strftime("%H:%M:%S")
                        print(
                            f"[{ts}] [PART] 续传分片 {save_name} ({format_size(end + 1)}/{format_size(total)}, "
                            f"本次 {format_size(received)}, 速度 {kbps:.1f} KB/s)",
                            flush=True,
                        )
                        self._send_text(HTTPStatus.OK, f"OK_PARTIAL {save_name} {end + 1}/{total}\n")
                        return
                    total_written = total
                else:
                    total_written = received

                os.replace(part_path, final_path)
            except Exception as exc:
                try:
                    if part_path.is_file() and part_path.stat().st_size == 0:
                        part_path.unlink()
                except OSError:
                    pass
                self._send_text(HTTPStatus.INTERNAL_SERVER_ERROR, f"ERR WRITE_FAILED: {exc}\n")
                return

            elapsed = max(time.monotonic() - t0, 0.001)
            kbps = (received / 1024.0) / elapsed
            ts = dt.datetime.now().strftime("%H:%M:%S")
            tag = "已续传完成" if resume_start > 0 else "已接收"
            print(
                f"[{ts}] [OK] {tag} {save_name} ({format_size(total_written)}, "
                f"本次 {format_size(received)}, 耗时 {elapsed:.2f}s, 速度 {kbps:.1f} KB/s) -> {final_path}",
                flush=True,
            )
            self._send_text(HTTPStatus.OK, f"OK {save_name} {total_written}\n")

        def _serve_music(self, raw_name: str, head_only: bool = False) -> None:
            if not is_safe_music_sync_name(raw_name):
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_MUSIC_NAME\n")
                return
            target = resolved_music_dir / raw_name
            if not target.is_file():
                self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                return

            size = target.stat().st_size
            ctype = MUSIC_SYNC_CONTENT_TYPES.get(target.suffix.lower(), "application/octet-stream")
            range_hdr = self.headers.get("Range")

            if range_hdr:
                parsed = parse_byte_range(range_hdr, size)
                if parsed is None:
                    self.send_response(HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE)
                    self.send_header("Content-Range", f"bytes */{size}")
                    self.send_header("Content-Length", "0")
                    self.send_header("Connection", "close")
                    self.end_headers()
                    return
                start, end = parsed
                length = end - start + 1
                self.send_response(HTTPStatus.PARTIAL_CONTENT)
                self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
            else:
                start, end = 0, max(0, size - 1)
                length = size
                self.send_response(HTTPStatus.OK)

            self.send_header("Content-Type", ctype)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(length))
            self.send_header("Connection", "close")
            self.end_headers()
            if head_only or length == 0:
                return

            try:
                with target.open("rb") as f:
                    if start > 0:
                        f.seek(start)
                    remaining = length
                    while remaining > 0:
                        buf = f.read(min(65536, remaining))
                        if not buf:
                            break
                        self.wfile.write(buf)
                        remaining -= len(buf)
            except (BrokenPipeError, ConnectionResetError):
                return

        def _save_music_file(self, raw_name: str, data: bytes, transcode: bool) -> dict | None:
            if not raw_name or "/" in raw_name or "\\" in raw_name or ".." in raw_name:
                return None
            safe_name = raw_name.strip()
            if not is_safe_music_sync_name(safe_name):
                return None
            resolved_music_dir.mkdir(parents=True, exist_ok=True)
            final_path = resolved_music_dir / safe_name
            part_path = resolved_music_dir / f".{safe_name}.part"
            part_path.write_bytes(data)
            part_path.replace(final_path)

            extracted_lrc = None
            if final_path.suffix.lower() in MUSIC_AUDIO_CONTENT_TYPES:
                extracted_lrc = _try_extract_embedded_lrc(final_path, resolved_music_dir)
                if transcode:
                    final_path = _try_transcode_to_mp3(final_path, resolved_music_dir)
            return {
                "name": final_path.name,
                "size": final_path.stat().st_size,
                "kind": "lyric" if final_path.suffix.lower() == ".lrc" else "audio",
                "extracted_lrc": extracted_lrc,
            }

        def _handle_music_upload(self) -> None:
            parsed = urlparse(self.path)
            qs = parse_qs(parsed.query)
            transcode = (qs.get("transcode", ["0"])[0] == "1")
            try:
                content_len = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_LENGTH\n")
                return
            if content_len <= 0 or content_len > MAX_MUSIC_UPLOAD_BYTES:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_LENGTH\n")
                return
            body = self.rfile.read(content_len)
            if len(body) != content_len:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR TRUNCATED\n")
                return

            ctype = (self.headers.get("Content-Type") or "").strip()
            saved: list[dict] = []
            rejected: list[str] = []

            if ctype.lower().startswith("multipart/form-data"):
                raw_msg = (
                    f"Content-Type: {ctype}\r\nMIME-Version: 1.0\r\n\r\n".encode("latin-1")
                    + body
                )
                msg = BytesParser(policy=email_policy_default).parsebytes(raw_msg)
                for part in msg.iter_parts():
                    name_field = part.get_param("name", header="content-disposition")
                    fname = part.get_filename()
                    payload = part.get_payload(decode=True)
                    if name_field == "transcode" and payload is not None:
                        if payload.strip() in (b"1", b"true", b"on"):
                            transcode = True
                        continue
                    if not fname or payload is None:
                        continue
                    info = self._save_music_file(fname, payload, transcode)
                    if info is None:
                        rejected.append(fname)
                    else:
                        saved.append(info)
            else:
                raw_name = unquote((qs.get("name", [""])[0] or "").strip())
                if not raw_name:
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR MISSING_NAME\n")
                    return
                info = self._save_music_file(raw_name, body, transcode)
                if info is None:
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_MUSIC_NAME\n")
                    return
                saved.append(info)

            if not saved:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR NO_VALID_FILES\n")
                return
            resp = {"ok": True, "saved": saved, "rejected": rejected}
            self._send_text(
                HTTPStatus.OK,
                json.dumps(resp, ensure_ascii=False) + "\n",
                "application/json; charset=utf-8",
            )

        def _handle_music_delete(self) -> None:
            parsed = urlparse(self.path)
            qs = parse_qs(parsed.query)
            raw_name = unquote((qs.get("name", [""])[0] or "").strip())
            if not is_safe_music_sync_name(raw_name):
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_MUSIC_NAME\n")
                return
            target = resolved_music_dir / raw_name
            if not target.is_file():
                self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                return
            target.unlink()
            self._send_text(HTTPStatus.OK, f"OK DELETED {raw_name}\n")

        def _save_video_file(self, raw_name: str, data: bytes) -> dict | None:
            leaf = Path(raw_name.replace("\\", "/")).name.strip()
            if not is_safe_video_name(leaf):
                return None
            resolved_video_dir.mkdir(parents=True, exist_ok=True)
            dst = resolved_video_dir / leaf
            tmp = resolved_video_dir / f".{leaf}.part"
            tmp.write_bytes(data)
            tmp.replace(dst)
            return {
                "name": dst.name,
                "size": dst.stat().st_size,
                "url": "/videos/" + quote(dst.name),
            }

        def _handle_video_upload(self) -> None:
            parsed = urlparse(self.path)
            qs = parse_qs(parsed.query)
            try:
                content_len = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_LENGTH\n")
                return
            if content_len <= 0 or content_len > MAX_VIDEO_UPLOAD_BYTES:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_LENGTH\n")
                return
            body = self.rfile.read(content_len)
            if len(body) != content_len:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR TRUNCATED\n")
                return

            ctype = (self.headers.get("Content-Type") or "").strip()
            saved: list[dict] = []
            rejected: list[str] = []

            if ctype.lower().startswith("multipart/form-data"):
                raw_msg = (
                    f"Content-Type: {ctype}\r\nMIME-Version: 1.0\r\n\r\n".encode("latin-1")
                    + body
                )
                msg = BytesParser(policy=email_policy_default).parsebytes(raw_msg)
                for part in msg.iter_parts():
                    fname = part.get_filename()
                    payload = part.get_payload(decode=True)
                    if not fname or payload is None:
                        continue
                    info = self._save_video_file(fname, payload)
                    if info is None:
                        rejected.append(fname)
                    else:
                        saved.append(info)
            else:
                raw_name = unquote((qs.get("name", [""])[0] or "").strip())
                if not raw_name:
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR MISSING_NAME\n")
                    return
                info = self._save_video_file(raw_name, body)
                if info is None:
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_VIDEO_NAME\n")
                    return
                saved.append(info)

            if not saved:
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR NO_VALID_FILES\n")
                return
            resp = {"ok": True, "saved": saved, "rejected": rejected}
            self._send_text(
                HTTPStatus.OK,
                json.dumps(resp, ensure_ascii=False) + "\n",
                "application/json; charset=utf-8",
            )

        def _handle_video_delete(self) -> None:
            parsed = urlparse(self.path)
            qs = parse_qs(parsed.query)
            raw_name = unquote((qs.get("name", [""])[0] or "").strip())
            if not is_safe_video_name(raw_name):
                self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_VIDEO_NAME\n")
                return
            target = resolved_video_dir / raw_name
            if not target.is_file():
                self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                return
            target.unlink()
            self._send_text(HTTPStatus.OK, f"OK DELETED {raw_name}\n")

        def do_PUT(self) -> None:
            path = self.path.split("?", 1)[0]
            if path == "/music/upload":
                self._handle_music_upload()
                return
            if path == "/videos/upload":
                self._handle_video_upload()
                return
            self._handle_upload()

        def do_POST(self) -> None:
            path = self.path.split("?", 1)[0]
            if path == "/music/upload":
                self._handle_music_upload()
                return
            if path == "/music/delete":
                self._handle_music_delete()
                return
            if path == "/videos/upload":
                self._handle_video_upload()
                return
            if path == "/videos/delete":
                self._handle_video_delete()
                return
            self._handle_upload()

        def do_HEAD(self) -> None:
            path = self.path.split("?", 1)[0]
            if path.startswith("/videos/"):
                raw_name = unquote(path[len("/videos/"):]).strip()
                self._serve_video(raw_name, head_only=True)
                return
            if path.startswith("/music/"):
                raw_name = unquote(path[len("/music/"):]).strip()
                self._serve_music(raw_name, head_only=True)
                return
            if path == "/proxy":
                self._handle_proxy(head_only=True)
                return
            self._send_text(HTTPStatus.NOT_FOUND, "")

        def do_GET(self) -> None:
            path = self.path.split("?", 1)[0]
            if path == "/health":
                self._send_text(HTTPStatus.OK, "OK rec_server\n")
                return

            if path.startswith("/upload_status/"):
                self._handle_upload_status()
                return

            if path == "/proxy":
                self._handle_proxy(head_only=False)
                return

            if path == "/music.json":
                resolved_music_dir.mkdir(parents=True, exist_ok=True)
                mfiles = sorted(
                    [p for p in resolved_music_dir.iterdir() if p.is_file() and is_safe_music_sync_name(p.name)],
                    key=lambda p: p.name.lower(),
                )
                payload = {
                    "music_dir": str(resolved_music_dir),
                    "files": [
                        {
                            "name": p.name,
                            "size": p.stat().st_size,
                            "kind": "lyric" if p.suffix.lower() == ".lrc" else "audio",
                            "url": "/music/" + quote(p.name),
                        }
                        for p in mfiles
                    ],
                }
                self._send_text(
                    HTTPStatus.OK,
                    json.dumps(payload, ensure_ascii=False, indent=2) + "\n",
                    "application/json; charset=utf-8",
                )
                return

            if path == "/music_manifest.txt":
                resolved_music_dir.mkdir(parents=True, exist_ok=True)
                mfiles = sorted(
                    [p for p in resolved_music_dir.iterdir() if p.is_file() and is_safe_music_sync_name(p.name)],
                    key=lambda p: p.name.lower(),
                )
                lines = [f"{p.stat().st_size}\t{p.name}\n" for p in mfiles]
                self._send_text(HTTPStatus.OK, "".join(lines), "text/plain; charset=utf-8")
                return

            if path == "/music.txt":
                resolved_music_dir.mkdir(parents=True, exist_ok=True)
                mfiles = sorted(
                    [p for p in resolved_music_dir.iterdir() if p.is_file() and is_safe_music_sync_name(p.name)],
                    key=lambda p: p.stat().st_mtime,
                    reverse=True,
                )[:64]
                lines = [
                    f"{p.stat().st_size}\t{quote(p.name, safe='')}\t{p.name}\n"
                    for p in mfiles
                ]
                self._send_text(HTTPStatus.OK, "".join(lines), "text/plain; charset=utf-8")
                return

            if path.startswith("/music/"):
                raw_name = unquote(path[len("/music/"):]).strip()
                self._serve_music(raw_name, head_only=False)
                return

            if path == "/video.txt":
                resolved_video_dir.mkdir(parents=True, exist_ok=True)
                vids = sorted(
                    [
                        p for p in resolved_video_dir.iterdir()
                        if p.is_file() and is_safe_video_name(p.name) and p.suffix.lower() != ".m3u8"
                    ],
                    key=lambda p: p.stat().st_mtime,
                    reverse=True,
                )[:64]
                lines = [
                    f"{p.stat().st_size}\t{quote(p.name, safe='')}\t{p.name}\n"
                    for p in vids
                ]
                self._send_text(HTTPStatus.OK, "".join(lines), "text/plain; charset=utf-8")
                return

            if path == "/videos.json":
                resolved_video_dir.mkdir(parents=True, exist_ok=True)
                vids = sorted(
                    [p for p in resolved_video_dir.iterdir() if p.is_file() and is_safe_video_name(p.name)],
                    key=lambda p: p.stat().st_mtime,
                    reverse=True,
                )
                payload = {
                    "video_dir": str(resolved_video_dir),
                    "videos": [
                        {
                            "name": p.name,
                            "size": p.stat().st_size,
                            "url": "/videos/" + quote(p.name),
                        }
                        for p in vids
                    ],
                }
                self._send_text(
                    HTTPStatus.OK,
                    json.dumps(payload, ensure_ascii=False, indent=2) + "\n",
                    "application/json; charset=utf-8",
                )
                return

            if path.startswith("/videos/"):
                raw_name = unquote(path[len("/videos/"):]).strip()
                self._serve_video(raw_name, head_only=False)
                return

            if path.startswith("/logs/"):
                rel = unquote(path[len("/logs/"):]).strip()
                parts = rel.split("/", 1)
                if len(parts) != 2:
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_FILENAME\n")
                    return
                category, leaf = parts[0], parts[1]
                if (
                    category not in LOG_CATEGORIES
                    or not leaf
                    or leaf.startswith(".")
                    or "/" in leaf
                    or "\\" in leaf
                    or ".." in leaf
                    or not SAFE_UPLOAD_RE.match(leaf)
                ):
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_FILENAME\n")
                    return
                target = resolved_log_dir / category / leaf
                if not target.is_file():
                    self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                    return
                size = target.stat().st_size
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "text/plain; charset=utf-8")
                self.send_header("Content-Length", str(size))
                self.send_header("Content-Disposition", f'inline; filename="{category}_{leaf}"')
                self.send_header("Connection", "close")
                self.end_headers()
                with target.open("rb") as f:
                    while True:
                        buf = f.read(65536)
                        if not buf:
                            break
                        self.wfile.write(buf)
                return

            if path.startswith("/files/"):
                raw_name = unquote(path[len("/files/"):]).strip()
                if not is_safe_opus_name(raw_name):
                    self._send_text(HTTPStatus.BAD_REQUEST, "ERR BAD_FILENAME\n")
                    return
                target = out_dir / raw_name
                if not target.is_file():
                    self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")
                    return
                size = target.stat().st_size
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "audio/ogg")
                self.send_header("Content-Length", str(size))
                self.send_header("Content-Disposition", f'inline; filename="{raw_name}"')
                self.send_header("Connection", "close")
                self.end_headers()
                with target.open("rb") as f:
                    while True:
                        buf = f.read(65536)
                        if not buf:
                            break
                        self.wfile.write(buf)
                return

            if path == "/" or path == "/index.html":
                out_dir.mkdir(parents=True, exist_ok=True)
                resolved_video_dir.mkdir(parents=True, exist_ok=True)
                resolved_log_dir.mkdir(parents=True, exist_ok=True)
                resolved_music_dir.mkdir(parents=True, exist_ok=True)
                mfiles = sorted(
                    [p for p in resolved_music_dir.iterdir() if p.is_file() and is_safe_music_sync_name(p.name)],
                    key=lambda p: p.name.lower(),
                )
                music_rows = []
                for p in mfiles:
                    st = p.stat()
                    safe_disp = html.escape(p.name)
                    safe_url = "/music/" + quote(p.name)
                    kind_tag = "歌词" if p.suffix.lower() == ".lrc" else "音频"
                    music_rows.append(
                        f'<div class="card">'
                        f'<div class="meta"><strong>[{kind_tag}] {safe_disp}</strong>'
                        f'<span>{format_size(st.st_size)}</span></div>'
                        f'<div class="actions">'
                        f'<a class="btn" href="{safe_url}" download="{safe_disp}">下载</a> '
                        f'<button class="btn btn-del" data-del="{html.escape(quote(p.name))}">删除</button>'
                        f'</div></div>'
                    )
                empty_music_html = (
                    f'<div class="empty">还没有音乐或歌词文件。<br>'
                    f'拖拽或选择 <code>.mp3/.m4a/.flac/.wav/.lrc</code> 上传到上方区域，'
                    f'然后在手表 <strong>音乐播放器 → 同步歌曲与歌词</strong> 一键拉取。</div>'
                    if not music_rows
                    else "\n".join(music_rows)
                )
                files = sorted(
                    [p for p in out_dir.iterdir() if p.is_file() and is_safe_opus_name(p.name)],
                    key=lambda p: p.stat().st_mtime,
                    reverse=True,
                )
                vids = sorted(
                    [p for p in resolved_video_dir.iterdir() if p.is_file() and is_safe_video_name(p.name)],
                    key=lambda p: p.stat().st_mtime,
                    reverse=True,
                )
                rows = []
                for p in files:
                    st = p.stat()
                    mtime = dt.datetime.fromtimestamp(st.st_mtime).strftime("%Y-%m-%d %H:%M:%S")
                    safe_disp = html.escape(p.name)
                    safe_url = "/files/" + quote(p.name)
                    rows.append(
                        f'<div class="card">'
                        f'<div class="meta"><strong>{safe_disp}</strong>'
                        f'<span>{format_size(st.st_size)} · {mtime}</span></div>'
                        f'<audio controls preload="none" src="{safe_url}"></audio>'
                        f'<div class="actions"><a class="btn" href="{safe_url}" download="{safe_disp}">下载录音</a></div>'
                        f'</div>'
                    )
                empty_html = (
                    '<div class="empty">还没有收到录音文件。<br>'
                    '请在手表打开 <strong>Canopus Manager → 录音导出 → 一键高速导出全部录音</strong>。</div>'
                    if not rows
                    else "\n".join(rows)
                )

                vid_rows = []
                host_hdr = html.escape(self.headers.get("Host") or "127.0.0.1:8768")
                for p in vids:
                    st = p.stat()
                    mtime = dt.datetime.fromtimestamp(st.st_mtime).strftime("%Y-%m-%d %H:%M:%S")
                    safe_disp = html.escape(p.name)
                    safe_url = "/videos/" + quote(p.name)
                    full_http = f"http://{host_hdr}{safe_url}"
                    vid_rows.append(
                        f'<div class="card">'
                        f'<div class="meta"><strong>{safe_disp}</strong>'
                        f'<span>{format_size(st.st_size)} · {mtime}</span></div>'
                        f'<div class="url-line">明文直链：<code>{html.escape(full_http)}</code></div>'
                        f'<div class="actions"><a class="btn" href="{safe_url}">打开/下载</a></div>'
                        f'</div>'
                    )
                empty_vid_html = (
                    f'<div class="empty">暂无待传视频。<br>'
                    f'把 H.264/AAC 的 <code>.mp4</code> 放进 <code>{html.escape(str(resolved_video_dir))}</code>，'
                    f'手表即可通过明文 HTTP 满速拉取或边下边播（零 TLS 开销）。</div>'
                    if not vid_rows
                    else "\n".join(vid_rows)
                )

                log_entries: list[tuple[str, Path]] = []
                for cat in LOG_CATEGORIES:
                    cdir = resolved_log_dir / cat
                    if cdir.is_dir():
                        for p in cdir.iterdir():
                            if p.is_file() and not p.name.startswith("."):
                                log_entries.append((cat, p))
                log_entries.sort(key=lambda item: item[1].stat().st_mtime, reverse=True)
                log_rows = []
                for cat, p in log_entries:
                    st = p.stat()
                    mtime = dt.datetime.fromtimestamp(st.st_mtime).strftime("%Y-%m-%d %H:%M:%S")
                    safe_disp = html.escape(f"[{cat}] {p.name}")
                    safe_url = f"/logs/{quote(cat)}/{quote(p.name)}"
                    dl_name = html.escape(f"{cat}_{p.name}")
                    log_rows.append(
                        f'<div class="card">'
                        f'<div class="meta"><strong>{safe_disp}</strong>'
                        f'<span>{format_size(st.st_size)} · {mtime}</span></div>'
                        f'<div class="actions"><a class="btn" href="{safe_url}" download="{dl_name}">查看 / 下载日志</a></div>'
                        f'</div>'
                    )
                empty_log_html = (
                    '<div class="empty">还没有收到系统日志。<br>'
                    '请在手表打开 <strong>Canopus Manager → 录音与日志导出 → 一键高速导出系统日志</strong>。</div>'
                    if not log_rows
                    else "\n".join(log_rows)
                )

                page = f"""<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>REDMI Watch 5 明文高速传输中转站</title>
<style>
  body {{ font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
         background: #0f172a; color: #e2e8f0; margin: 0; padding: 16px; }}
  .wrap {{ max-width: 720px; margin: 0 auto; }}
  h1 {{ font-size: 20px; margin: 0 0 6px; }}
  h2 {{ font-size: 16px; margin: 22px 0 10px; color: #38bdf8; }}
  .sub {{ color: #94a3b8; font-size: 13px; margin-bottom: 12px; word-break: break-all; }}
  .card {{ background: #1e293b; border-radius: 12px; padding: 14px; margin-bottom: 12px; }}
  .meta {{ display: flex; justify-content: space-between; gap: 8px; flex-wrap: wrap;
           margin-bottom: 10px; font-size: 14px; }}
  .meta span {{ color: #94a3b8; font-size: 12px; }}
  .url-line {{ font-size: 12px; color: #cbd5e1; word-break: break-all; margin-bottom: 8px; }}
  code {{ background: #0f172a; padding: 2px 6px; border-radius: 4px; }}
  audio {{ width: 100%; height: 40px; }}
  .actions {{ margin-top: 8px; text-align: right; }}
  .btn {{ display: inline-block; background: #2563eb; color: #fff; text-decoration: none;
          padding: 6px 12px; border-radius: 8px; font-size: 13px; border: 0; cursor: pointer; }}
  .btn-del {{ background: #b91c1c; }}
  .dropzone {{ border: 2px dashed #475569; border-radius: 12px; padding: 18px;
               text-align: center; background: #1e293b; margin-bottom: 12px; }}
  .dropzone.drag {{ border-color: #38bdf8; background: #172554; }}
  .dropzone label {{ display: inline-block; margin-top: 8px; }}
  .opt-row {{ margin-top: 10px; font-size: 13px; color: #cbd5e1; }}
  #musicStatus {{ margin-top: 8px; font-size: 13px; color: #38bdf8; min-height: 18px; }}
  .empty {{ background: #1e293b; border-radius: 12px; padding: 20px; text-align: center;
            color: #94a3b8; line-height: 1.7; }}
</style>
</head>
<body>
<div class="wrap">
  <h1>REDMI Watch 5 eSIM 明文高速传输中转站</h1>
  <h2>一、已接收录音（共 {len(files)} 条）</h2>
  <div class="sub">保存目录：{html.escape(str(out_dir))}</div>
  {empty_html}
  <h2>二、视频同步与明文高速视频源 WatchVideos（共 {len(vids)} 个）</h2>
  <div class="sub">视频目录：{html.escape(str(resolved_video_dir))} · 清单：<code>/video.txt</code> · 支持手表拉取到 <code>/data/video/</code> 与在线 Range 播</div>
  <div class="dropzone" id="videoDrop">
    <div>拖拽 <code>.mp4</code> / <code>.m4v</code> / <code>.mov</code> / <code>.ts</code> 视频到此，或点击选择上传</div>
    <label class="btn" for="videoPicker">选择视频上传</label>
    <input id="videoPicker" type="file" multiple accept=".mp4,.m4v,.mov,.ts,video/*" style="display:none">
    <div id="videoStatus" style="margin-top:8px;font-size:13px;color:#38bdf8;min-height:18px;"></div>
  </div>
  {empty_vid_html}
  <h2>三、已接收系统日志（共 {len(log_entries)} 个）</h2>
  <div class="sub">日志目录：{html.escape(str(resolved_log_dir))} · 按 crash / power / canopus 分类保存</div>
  {empty_log_html}
  <h2>四、音乐与歌词同步 WatchMusic（共 {len(mfiles)} 个）</h2>
  <div class="sub">音乐目录：{html.escape(str(resolved_music_dir))} · 清单：<code>/music_manifest.txt</code></div>
  <div class="dropzone" id="musicDrop">
    <div>拖拽音频 / <code>.lrc</code> 歌词到此，或点击选择多个文件</div>
    <label class="btn" for="musicPicker">选择文件上传</label>
    <input id="musicPicker" type="file" multiple accept=".mp3,.m4a,.aac,.ogg,.opus,.flac,.wav,.lrc" style="display:none">
    <div class="opt-row"><label><input type="checkbox" id="optTranscode"> 自动转码为 128k MP3 省空间（需本机安装 ffmpeg）</label></div>
    <div id="musicStatus"></div>
  </div>
  {empty_music_html}
</div>
<script>
(function() {{
  const drop = document.getElementById('musicDrop');
  const picker = document.getElementById('musicPicker');
  const statusEl = document.getElementById('musicStatus');
  const tcEl = document.getElementById('optTranscode');
  async function uploadFiles(fileList) {{
    if (!fileList || !fileList.length) return;
    const fd = new FormData();
    if (tcEl && tcEl.checked) fd.append('transcode', '1');
    for (const f of fileList) fd.append('file', f, f.name);
    statusEl.textContent = '正在上传 ' + fileList.length + ' 个文件...';
    try {{
      const qs = (tcEl && tcEl.checked) ? '?transcode=1' : '';
      const r = await fetch('/music/upload' + qs, {{ method: 'POST', body: fd }});
      const txt = await r.text();
      if (!r.ok) {{ statusEl.textContent = '上传失败: ' + txt; return; }}
      statusEl.textContent = '上传成功，正在刷新...';
      location.reload();
    }} catch (e) {{
      statusEl.textContent = '上传异常: ' + e;
    }}
  }}
  if (picker) picker.addEventListener('change', () => uploadFiles(picker.files));
  if (drop) {{
    ['dragenter','dragover'].forEach(ev => drop.addEventListener(ev, e => {{ e.preventDefault(); drop.classList.add('drag'); }}));
    ['dragleave','drop'].forEach(ev => drop.addEventListener(ev, e => {{ e.preventDefault(); drop.classList.remove('drag'); }}));
    drop.addEventListener('drop', e => uploadFiles(e.dataTransfer && e.dataTransfer.files));
  }}
  document.querySelectorAll('[data-del]').forEach(btn => {{
    btn.addEventListener('click', async () => {{
      const nm = btn.getAttribute('data-del');
      const r = await fetch('/music/delete?name=' + nm, {{ method: 'POST' }});
      if (r.ok) location.reload();
    }});
  }});
  const vdrop = document.getElementById('videoDrop');
  const vpicker = document.getElementById('videoPicker');
  const vstatus = document.getElementById('videoStatus');
  async function uploadVideos(fileList) {{
    if (!fileList || !fileList.length) return;
    const fd = new FormData();
    for (const f of fileList) fd.append('file', f, f.name);
    vstatus.textContent = '正在上传 ' + fileList.length + ' 个视频...';
    try {{
      const r = await fetch('/videos/upload', {{ method: 'POST', body: fd }});
      const txt = await r.text();
      if (!r.ok) {{ vstatus.textContent = '上传失败: ' + txt; return; }}
      vstatus.textContent = '上传成功，正在刷新...';
      location.reload();
    }} catch (e) {{
      vstatus.textContent = '上传异常: ' + e;
    }}
  }}
  if (vpicker) vpicker.addEventListener('change', () => uploadVideos(vpicker.files));
  if (vdrop) {{
    ['dragenter','dragover'].forEach(ev => vdrop.addEventListener(ev, e => {{ e.preventDefault(); vdrop.classList.add('drag'); }}));
    ['dragleave','drop'].forEach(ev => vdrop.addEventListener(ev, e => {{ e.preventDefault(); vdrop.classList.remove('drag'); }}));
    vdrop.addEventListener('drop', e => uploadVideos(e.dataTransfer && e.dataTransfer.files));
  }}
}})();
</script>
</body>
</html>
"""
                self._send_text(HTTPStatus.OK, page, "text/html; charset=utf-8")
                return

            self._send_text(HTTPStatus.NOT_FOUND, "ERR NOT_FOUND\n")

    return RecHandler


def main() -> int:
    parser = argparse.ArgumentParser(
        description="REDMI Watch 5 eSIM (o65m) Plain-HTTP bt-net Recording & Video Hub"
    )
    parser.add_argument("--host", default="0.0.0.0", help="Bind address (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=8768, help="Listen port (default: 8768)")
    parser.add_argument(
        "--dir",
        default="",
        help="Output directory for .opus files (auto-detects Termux Downloads or ./WatchRecordings)",
    )
    parser.add_argument(
        "--video-dir",
        default="",
        help="Directory of local .mp4/.m3u8 videos served over plain HTTP /videos/ (auto-detects Termux WatchVideos or ./WatchVideos)",
    )
    parser.add_argument(
        "--log-dir",
        default="",
        help="Output directory for exported watch logs (auto-detects Termux WatchLogs or ./WatchLogs)",
    )
    parser.add_argument(
        "--music-dir",
        default="",
        help="Directory of local audio & .lrc files synced via /music/ (auto-detects Termux WatchMusic or ./WatchMusic)",
    )
    parser.add_argument(
        "--allow-lan-proxy",
        action="store_true",
        help="Allow LAN clients (not only 127.0.0.1) to use /proxy TLS-offload endpoint",
    )
    args = parser.parse_args()

    out_dir = Path(args.dir).expanduser().resolve() if args.dir else detect_default_output_dir()
    video_dir = Path(args.video_dir).expanduser().resolve() if args.video_dir else detect_default_video_dir()
    log_dir = Path(args.log_dir).expanduser().resolve() if args.log_dir else detect_default_log_dir()
    music_dir = Path(args.music_dir).expanduser().resolve() if args.music_dir else detect_default_music_dir()
    out_dir.mkdir(parents=True, exist_ok=True)
    video_dir.mkdir(parents=True, exist_ok=True)
    log_dir.mkdir(parents=True, exist_ok=True)
    music_dir.mkdir(parents=True, exist_ok=True)

    server = ThreadingHTTPServer(
        (args.host, args.port),
        make_handler(
            out_dir,
            video_dir=video_dir,
            allow_lan_proxy=args.allow_lan_proxy,
            log_dir=log_dir,
            music_dir=music_dir,
        ),
    )
    lan_ips = detect_lan_ips()

    print("=" * 64)
    print("  REDMI Watch 5 eSIM 明文高速传输中转站已启动 (零依赖 Python 版)")
    print("=" * 64)
    print(f"  录音保存目录 : {out_dir}")
    print(f"  视频托管目录 : {video_dir}")
    print(f"  日志保存目录 : {log_dir}")
    print(f"  音乐同步目录 : {music_dir}")
    print(f"  监听端口     : {args.host}:{args.port}")
    print(f"  手机 Termux  : http://127.0.0.1:{args.port}  (手表默认地址，零 TLS 开销)")
    print(f"  视频直链前缀 : http://127.0.0.1:{args.port}/videos/<文件名>.mp4")
    print(f"  音乐同步清单 : http://127.0.0.1:{args.port}/music_manifest.txt")
    proxy_scope = "局域网 + 本机" if args.allow_lan_proxy else "仅本机 127.0.0.1 (Termux bt-net)"
    print(f"  TLS 卸载反代 : http://127.0.0.1:{args.port}/proxy?url=<HTTPS地址> ({proxy_scope})")
    for ip in lan_ips:
        print(f"  局域网 / PC  : http://{ip}:{args.port}")
    print("  按 Ctrl+C 停止服务")
    print("=" * 64, flush=True)

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n服务已停止。")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
