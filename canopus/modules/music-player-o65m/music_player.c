/*
 * music_player.c (v1.2.0) — Native Speaker Music Player for REDMI Watch 5 eSIM (o65m)
 *
 * Target: miwear.watch.o65m FW 3.110.078 (XRING T1 Cortex-M55 / NuttX FLAT)
 *
 * Architecture:
 *   - Opens `amovie_async@InMedia1` directly (fallback `Sport` -> `Music`) so
 *     playback routes through software `af_volume` (`precision=fixed`, 256-step
 *     Q8 gain) -> `VolMedia1` -> `amix@mix2` -> `/dev/audio/pcm0p`, bypassing
 *     `InMedia0` (`/dev/audio/compress0p`), whose driver integer-divides volume
 *     by 100 into only 11 coarse DSP levels (0..10).
 *   - Temporarily sets serial `VolMedia1` (or `VolSport`) to unity gain (`1`)
 *     via `media_graph_send_command()` after `prepare()`, never modifying
 *     persistent `persist.media.MediaVolume`.
 *   - Strictly monotonic 101-step perceptual Q8 volume table (`0%` = 0/256 mute,
 *     `1%..100%` = 2/256..256/256 exact binary float32 values) guaranteeing every
 *     single +1%/-1% tap changes actual output gain.
 *   - Reuses a single persistent `media_player` handle with `media_player_reset()`
 *     across track switches and replays (eliminating session/socket leaks).
 *   - Synced `.lrc` lyrics engine (zero libc/malloc, bounded .bss):
 *     searches `<dir>/<stem>.lrc`, `<dir>/<stem>.LRC`, `/data/lyrics/<stem>.lrc`,
 *     `/data/<stem>.lrc`, supports UTF-8 BOM, `[offset:±ms]`, multi-timestamp
 *     lines, enhanced inline `<mm:ss.xx>` stripping, live main-page lyric line,
 *     and a dedicated 5-line synced lyrics view (zero polling when UI is closed).
 *   - Background Super Island (灵动岛 / 超级岛) takeover via o65m_core v1.5.1+
 *     `/tmp/motion_vg.abi`: automatically shows live synced lyric, 0..100%
 *     progress bar, and `[上一首] [暂停/播放] [下一首]` + `×` controls while
 *     playing in the background with the screen on (zero polling when screen off
 *     or dismissed).
 *   - Scans `/data/music/`, `/data/`, and fallback built-in `/resource/misc/media/`
 *     for `.mp3`, `.m4a`, `.aac`, `.ogg`, `.opus`, `.flac`, `.wav` tracks.
 *   - Supports Play/Pause, Prev/Next, Seek +/-15s, List/Single/Once loop modes
 *     with background-safe auto-next timer, wakelock for screen-off playback,
 *     and CanopusConnect BLE L2 remote control (`PING/LIST/PLAY/PAUSE/RESUME/
 *     NEXT/PREV/VOL/MODE/STOP/STATUS/LYRIC`).
 */

#ifndef MP_HOST_TEST
#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "canopus_target_config.h"
#include "canopus_veneer.h"
#define O65M_MVG_CLIENT_ONLY
#include "../o65m-core-o65m/o65m_motion_vg.h"
#endif

#include <stddef.h>
#include <stdint.h>

#define MP_MODULE_ID       "music_player"
#define MP_MODULE_VERSION  "1.2.0"
#define MP_CFG_FILE        "player_cfg.bin"

#define MP_MAX_TRACKS      48u
#define MP_NAME_MAX        64u
#define MP_PATH_MAX        128u
#define MP_SEEK_STEP_MS    15000u
#define MP_POLL_MS         500u
#define MP_NUTTX_DTYPE_DIR 4u

/* Synced LRC lyrics static limits (bounded .bss, zero malloc) */
#define MP_LRC_MAX_LINES   192u
#define MP_LRC_TEXT_POOL   10240u
#define MP_LRC_READ_BUF    12288u
#define MP_LRC_LINE_CAP    120u
#define MP_LRC_MULTI_TS    16u

/* Verified o65m 3.110.078 Thumb callable addresses (vela_ap.bin base 0x605C0000) */
#define FW_MP_OPEN              0x60d8f3f1u
#define FW_MP_CLOSE             0x60d8f451u
#define FW_MP_SET_EV_CB         0x60d8f4adu
#define FW_MP_PREPARE           0x60d8f4f9u
#define FW_MP_RESET             0x60d8f651u
#define FW_MP_START             0x60d8f77du
#define FW_MP_STOP              0x60d8f7a5u
#define FW_MP_PAUSE             0x60d8f7edu
#define FW_MP_SEEK              0x60d8f80du
#define FW_MP_GET_POS           0x60d8f8a9u
#define FW_MP_GET_DUR           0x60d8f8e9u
#define FW_MP_SET_VOL           0x60d8f929u
#define FW_MP_GET_VOL           0x60d8f965u
#define FW_MEDIA_GRAPH_SEND_CMD 0x60d8f39du

#define FW_WL_CREATE            0x60f0498du
#define FW_WL_ACQUIRE           0x60f04ae1u
#define FW_WL_RELEASE           0x60f04badu

#define FW_NUTTX_OPENDIR        0x605f5d05u
#define FW_NUTTX_READDIR        0x605f5d6du
#define FW_NUTTX_CLOSEDIR       0x605f5d41u

typedef void *(*fn_mp_open_t)(const char *stream_type);
typedef int   (*fn_mp_close_t)(void *h, int pending_stop);
typedef void  (*media_event_cb_t)(void *cookie, int event, int ret, const char *extra);
typedef int   (*fn_mp_set_ev_cb_t)(void *h, void *cookie, media_event_cb_t cb);
typedef int   (*fn_mp_prepare_t)(void *h, const char *url, const char *options);
typedef int   (*fn_mp_simple_t)(void *h);
typedef int   (*fn_mp_seek_t)(void *h, uint32_t msec);
typedef int   (*fn_mp_get_u32_t)(void *h, uint32_t *out);
typedef int   (*fn_mg_send_cmd_t)(const char *target, const char *cmd, const char *arg,
                                  char *res, int res_len);
typedef void *(*fn_wl_create_t)(const char *name);
typedef void  (*fn_wl_op_t)(void *wl);
typedef void *(*fn_nuttx_opendir_t)(const char *name);
typedef void *(*fn_nuttx_readdir_t)(void *dirp);
typedef int   (*fn_nuttx_closedir_t)(void *dirp);

struct o65m_dirent {
    uint8_t d_type;
    char    d_name[1];
};

enum {
    MP_VIEW_MAIN    = 0u,
    MP_VIEW_LIBRARY = 1u,
    MP_VIEW_LYRICS  = 2u,
};

enum {
    MP_MODE_LOOP_ALL = 0u,
    MP_MODE_LOOP_ONE = 1u,
    MP_MODE_ONCE     = 2u,
    MP_MODE_COUNT    = 3u,
};

enum {
    MP_ROUTE_NONE     = 0u,
    MP_ROUTE_INMEDIA1 = 1u, /* amovie_async@InMedia1 -> Q8 af_volume -> VolMedia1 -> pcm0p */
    MP_ROUTE_SPORT    = 2u, /* Sport (InSport)      -> Q8 af_volume -> VolSport  -> pcm0p */
    MP_ROUTE_OFFLOAD  = 3u, /* Music (InMedia0)     -> compress0p (11-step DSP fallback)  */
};

enum {
    EV_PLAY_PAUSE  = 1u,
    EV_PREV        = 2u,
    EV_NEXT        = 3u,
    EV_SEEK_FWD    = 4u,
    EV_SEEK_BACK   = 5u,
    EV_CYCLE_MODE  = 6u,
    EV_STOP        = 7u,
    EV_VOL_UP1     = 8u,
    EV_VOL_DOWN1   = 9u,
    EV_VOL_UP10    = 10u,
    EV_VOL_DOWN10  = 11u,
    EV_REFRESH_POS = 12u,
    EV_OPEN_LIB    = 13u,
    EV_RESCAN_LIB  = 14u,
    EV_LIB_BACK    = 15u,
    EV_OPEN_LYRICS = 16u,
    EV_LYRICS_BACK = 17u,
    EV_TRACK_BASE  = 100u, /* 100 .. 100 + MP_MAX_TRACKS - 1 */
};

/*
 * Strictly monotonic 101-step perceptual Q8 gain table (0..256) matching
 * `af_volume` (`precision=fixed`, `volume_i = (int)(vol * 256.0 + 0.5)`).
 * Curve: q8[0]=0, q8[p]=round(2 + 254 * (p/100)^1.65) with strict monotonicity.
 * Every `k_vol_101_f32[p]` is an exact binary IEEE-754 float32 (`q8[p]/256.0f`).
 */
static const uint16_t k_vol_101_q8[101] = {
      0u,   2u,   3u,   4u,   5u,   6u,   7u,   8u,   9u,  10u,
     11u,  12u,  13u,  14u,  15u,  16u,  17u,  18u,  19u,  20u,
     21u,  22u,  23u,  24u,  26u,  28u,  30u,  31u,  33u,  35u,
     37u,  39u,  41u,  43u,  45u,  47u,  49u,  51u,  53u,  56u,
     58u,  60u,  63u,  65u,  68u,  70u,  73u,  75u,  78u,  80u,
     83u,  86u,  88u,  91u,  94u,  97u, 100u, 102u, 105u, 108u,
    111u, 114u, 117u, 121u, 124u, 127u, 130u, 133u, 136u, 140u,
    143u, 146u, 150u, 153u, 157u, 160u, 164u, 167u, 171u, 174u,
    178u, 181u, 185u, 189u, 192u, 196u, 200u, 204u, 208u, 212u,
    215u, 219u, 223u, 227u, 231u, 235u, 239u, 244u, 248u, 252u,
    256u,
};

static const uint32_t k_vol_101_f32[101] = {
    0x00000000u, 0x3c000000u, 0x3c400000u, 0x3c800000u, 0x3ca00000u,
    0x3cc00000u, 0x3ce00000u, 0x3d000000u, 0x3d100000u, 0x3d200000u,
    0x3d300000u, 0x3d400000u, 0x3d500000u, 0x3d600000u, 0x3d700000u,
    0x3d800000u, 0x3d880000u, 0x3d900000u, 0x3d980000u, 0x3da00000u,
    0x3da80000u, 0x3db00000u, 0x3db80000u, 0x3dc00000u, 0x3dd00000u,
    0x3de00000u, 0x3df00000u, 0x3df80000u, 0x3e040000u, 0x3e0c0000u,
    0x3e140000u, 0x3e1c0000u, 0x3e240000u, 0x3e2c0000u, 0x3e340000u,
    0x3e3c0000u, 0x3e440000u, 0x3e4c0000u, 0x3e540000u, 0x3e600000u,
    0x3e680000u, 0x3e700000u, 0x3e7c0000u, 0x3e820000u, 0x3e880000u,
    0x3e8c0000u, 0x3e920000u, 0x3e960000u, 0x3e9c0000u, 0x3ea00000u,
    0x3ea60000u, 0x3eac0000u, 0x3eb00000u, 0x3eb60000u, 0x3ebc0000u,
    0x3ec20000u, 0x3ec80000u, 0x3ecc0000u, 0x3ed20000u, 0x3ed80000u,
    0x3ede0000u, 0x3ee40000u, 0x3eea0000u, 0x3ef20000u, 0x3ef80000u,
    0x3efe0000u, 0x3f020000u, 0x3f050000u, 0x3f080000u, 0x3f0c0000u,
    0x3f0f0000u, 0x3f120000u, 0x3f160000u, 0x3f190000u, 0x3f1d0000u,
    0x3f200000u, 0x3f240000u, 0x3f270000u, 0x3f2b0000u, 0x3f2e0000u,
    0x3f320000u, 0x3f350000u, 0x3f390000u, 0x3f3d0000u, 0x3f400000u,
    0x3f440000u, 0x3f480000u, 0x3f4c0000u, 0x3f500000u, 0x3f540000u,
    0x3f570000u, 0x3f5b0000u, 0x3f5f0000u, 0x3f630000u, 0x3f670000u,
    0x3f6b0000u, 0x3f6f0000u, 0x3f740000u, 0x3f780000u, 0x3f7c0000u,
    0x3f800000u,
};

struct mp_track {
    char name[MP_NAME_MAX];
    char path[MP_PATH_MAX];
};

struct mp_lrc_line {
    uint32_t time_ms;
    uint16_t off;
    uint16_t len;
};

struct mp_cfg_disk {
    uint32_t magic;
    uint8_t  vol_pct;
    uint8_t  play_mode;
    uint16_t reserved;
};
#define MP_CFG_MAGIC 0x4d503031u /* "MP01" */

/* Standalone LRC state so host unit tests can compile & verify without firmware ABI */
struct mp_lrc_state {
    uint8_t  loaded;
    uint8_t  _pad;
    uint16_t count;
    uint32_t pool_used;
    int32_t  cur_idx;
    struct mp_lrc_line lines[MP_LRC_MAX_LINES];
    char     pool[MP_LRC_TEXT_POOL];
};

static struct mp_lrc_state s_lrc;
static char s_lrc_read_buf[MP_LRC_READ_BUF];

/* ---- Minimal freestanding string helpers (zero libc) ---- */

static uint32_t mp_strlen(const char *s)
{
    uint32_t n = 0u;
    if (s == 0) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t mp_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (dst == 0 || src == 0 || pos >= cap) return pos;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

/*
 * Append UTF-8 string into dst without splitting multi-byte codepoints.
 * Leaves room for "..." when truncated to <= max_bytes.
 */
static uint32_t mp_append_utf8_trunc(char *dst, uint32_t pos, uint32_t cap,
                                     const char *src, uint32_t src_len,
                                     uint32_t max_bytes)
{
    uint32_t limit;
    uint32_t take;
    uint32_t i;
    if (dst == 0 || src == 0 || pos >= cap) return pos;
    if (cap - 1u <= pos) return pos;
    limit = cap - 1u - pos;
    if (max_bytes < limit) limit = max_bytes;
    if (src_len <= limit) {
        for (i = 0u; i < src_len; i++) {
            dst[pos++] = src[i];
        }
        dst[pos] = '\0';
        return pos;
    }
    if (limit <= 3u) {
        for (i = 0u; i < limit; i++) {
            dst[pos++] = '.';
        }
        dst[pos] = '\0';
        return pos;
    }
    take = limit - 3u;
    while (take > 0u && (((uint8_t)src[take] & 0xC0u) == 0x80u)) {
        take--;
    }
    for (i = 0u; i < take; i++) {
        dst[pos++] = src[i];
    }
    dst[pos++] = '.';
    dst[pos++] = '.';
    dst[pos++] = '.';
    dst[pos] = '\0';
    return pos;
}

static uint32_t mp_append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[12];
    uint32_t n = 0u;
    if (val == 0u) return mp_append_str(dst, pos, cap, "0");
    while (val > 0u && n < (uint32_t)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static uint32_t mp_append_mmss(char *dst, uint32_t pos, uint32_t cap, uint32_t ms)
{
    uint32_t total_sec = ms / 1000u;
    uint32_t m = total_sec / 60u;
    uint32_t s = total_sec % 60u;
    pos = mp_append_u32(dst, pos, cap, m);
    pos = mp_append_str(dst, pos, cap, ":");
    if (s < 10u) pos = mp_append_str(dst, pos, cap, "0");
    return mp_append_u32(dst, pos, cap, s);
}

/* ---- Synced LRC lyrics parser (zero libc, zero malloc) ---- */

static void mp_lrc_clear(void)
{
    s_lrc.loaded = 0u;
    s_lrc.count = 0u;
    s_lrc.pool_used = 0u;
    s_lrc.cur_idx = -1;
}

static int mp_is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int mp_is_ws(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static int mp_ascii_eq_ci_n(const char *a, const char *b, uint32_t n)
{
    uint32_t i;
    for (i = 0u; i < n; i++) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return 1;
}

/*
 * Parse LRC timestamp payload inside `[...]`:
 * supports `mm:ss`, `mm:ss.x`, `mm:ss.xx`, `mm:ss.xxx`, `mm:ss:xx`.
 * Returns 1 and writes `*out_ms` on success.
 */
static int mp_lrc_parse_ts(const char *p, uint32_t len, uint32_t *out_ms)
{
    uint32_t i = 0u;
    uint32_t mins = 0u;
    uint32_t secs = 0u;
    uint32_t frac_ms = 0u;
    uint32_t digits = 0u;

    while (i < len && mp_is_digit(p[i])) {
        mins = mins * 10u + (uint32_t)(p[i] - '0');
        digits++;
        i++;
    }
    if (digits == 0u || i >= len || p[i] != ':') return 0;
    i++;

    digits = 0u;
    while (i < len && mp_is_digit(p[i])) {
        secs = secs * 10u + (uint32_t)(p[i] - '0');
        digits++;
        i++;
    }
    if (digits == 0u || secs >= 60u) return 0;

    if (i < len && (p[i] == '.' || p[i] == ':')) {
        uint32_t fdigits = 0u;
        uint32_t scale = 100u;
        i++;
        while (i < len && mp_is_digit(p[i])) {
            if (fdigits < 3u) {
                frac_ms += (uint32_t)(p[i] - '0') * scale;
                scale /= 10u;
            }
            fdigits++;
            i++;
        }
        if (fdigits == 0u) return 0;
    }

    if (i != len) return 0;
    *out_ms = (mins * 60u + secs) * 1000u + frac_ms;
    return 1;
}

/* Parse signed decimal integer (for `[offset:±NNN]`). */
static int mp_lrc_parse_offset(const char *p, uint32_t len, int32_t *out_ms)
{
    uint32_t i = 0u;
    int neg = 0;
    uint32_t val = 0u;
    uint32_t digits = 0u;

    while (i < len && mp_is_ws(p[i])) i++;
    if (i < len && (p[i] == '-' || p[i] == '+')) {
        neg = (p[i] == '-');
        i++;
    }
    while (i < len && mp_is_digit(p[i])) {
        if (val < 10000000u) {
            val = val * 10u + (uint32_t)(p[i] - '0');
        }
        digits++;
        i++;
    }
    while (i < len && mp_is_ws(p[i])) i++;
    if (digits == 0u || i != len) return 0;
    *out_ms = neg ? -(int32_t)val : (int32_t)val;
    return 1;
}

/* Copy cleaned lyric line (stripping inline `<mm:ss.xx>` tags) into dst. */
static uint32_t mp_lrc_clean_text(char *dst, uint32_t cap, const char *src, uint32_t len)
{
    uint32_t s = 0u;
    uint32_t e = len;
    uint32_t out = 0u;
    uint32_t i;

    while (s < e && mp_is_ws(src[s])) s++;
    while (e > s && mp_is_ws(src[e - 1u])) e--;

    for (i = s; i < e && out + 1u < cap; ) {
        if (src[i] == '<' && i + 1u < e && mp_is_digit(src[i + 1u])) {
            uint32_t j = i + 1u;
            while (j < e && src[j] != '>' && (mp_is_digit(src[j]) || src[j] == ':' || src[j] == '.')) {
                j++;
            }
            if (j < e && src[j] == '>') {
                i = j + 1u;
                continue;
            }
        }
        dst[out++] = src[i++];
    }

    while (out > 0u && mp_is_ws(dst[out - 1u])) out--;
    /* Ensure we never cut in the middle of a UTF-8 sequence if truncated */
    if (i < e && out > 0u) {
        while (out > 0u && (((uint8_t)dst[out] & 0xC0u) == 0x80u)) {
            out--;
        }
    }
    dst[out] = '\0';
    return out;
}

/*
 * Parse LRC buffer into `s_lrc`.
 * Supports UTF-8 BOM, `[offset:±ms]`, metadata tags, multi-timestamp chorus lines,
 * inline enhanced-LRC `<mm:ss.xx>` tags, and stable ascending timestamp sort.
 * Standard LRC offset rule: positive `[offset:+500]` shifts lyric display 500 ms
 * earlier (`effective_ms = max(0, raw_ms - offset_ms)`).
 */
static void mp_parse_lrc(const char *buf, uint32_t len)
{
    uint32_t pos = 0u;
    int32_t offset_ms = 0;
    uint32_t line_ts[MP_LRC_MULTI_TS];
    char clean[MP_LRC_LINE_CAP];
    uint32_t i;

    mp_lrc_clear();
    if (buf == 0 || len == 0u) return;

    /* Strip UTF-8 BOM */
    if (len >= 3u &&
        (uint8_t)buf[0] == 0xEFu &&
        (uint8_t)buf[1] == 0xBBu &&
        (uint8_t)buf[2] == 0xBFu) {
        pos = 3u;
    }

    while (pos < len) {
        uint32_t line_start = pos;
        uint32_t line_end = pos;
        uint32_t p;
        uint32_t ts_count = 0u;
        uint32_t clean_len;
        uint16_t pool_off;

        while (line_end < len && buf[line_end] != '\n') line_end++;
        pos = (line_end < len) ? (line_end + 1u) : line_end;

        p = line_start;
        while (p < line_end && mp_is_ws(buf[p])) p++;

        while (p < line_end && buf[p] == '[') {
            uint32_t close = p + 1u;
            uint32_t tlen;
            uint32_t ts_ms = 0u;
            while (close < line_end && buf[close] != ']') close++;
            if (close >= line_end) break;

            tlen = close - (p + 1u);
            if (tlen >= 7u && mp_ascii_eq_ci_n(buf + p + 1u, "offset:", 7u)) {
                int32_t parsed_off = 0;
                if (mp_lrc_parse_offset(buf + p + 8u, tlen - 7u, &parsed_off)) {
                    offset_ms = parsed_off;
                }
            } else if (mp_lrc_parse_ts(buf + p + 1u, tlen, &ts_ms)) {
                if (ts_count < MP_LRC_MULTI_TS) {
                    line_ts[ts_count++] = ts_ms;
                }
            } else if ((tlen >= 3u && mp_ascii_eq_ci_n(buf + p + 1u, "ti:", 3u)) ||
                       (tlen >= 3u && mp_ascii_eq_ci_n(buf + p + 1u, "ar:", 3u)) ||
                       (tlen >= 3u && mp_ascii_eq_ci_n(buf + p + 1u, "al:", 3u)) ||
                       (tlen >= 3u && mp_ascii_eq_ci_n(buf + p + 1u, "by:", 3u)) ||
                       (tlen >= 3u && mp_ascii_eq_ci_n(buf + p + 1u, "re:", 3u)) ||
                       (tlen >= 3u && mp_ascii_eq_ci_n(buf + p + 1u, "ve:", 3u))) {
                /* Skip standard LRC metadata line */
                ts_count = 0u;
                p = line_end;
                break;
            } else {
                /* Unknown bracket tag: stop parsing leading tags */
                break;
            }
            p = close + 1u;
        }

        if (ts_count == 0u || p >= line_end) continue;
        clean_len = mp_lrc_clean_text(clean, MP_LRC_LINE_CAP, buf + p, line_end - p);
        if (clean_len == 0u) continue;
        if (s_lrc.count >= MP_LRC_MAX_LINES) break;
        if (s_lrc.pool_used + clean_len + 1u > MP_LRC_TEXT_POOL) continue;

        pool_off = (uint16_t)s_lrc.pool_used;
        for (i = 0u; i < clean_len; i++) {
            s_lrc.pool[s_lrc.pool_used++] = clean[i];
        }
        s_lrc.pool[s_lrc.pool_used++] = '\0';

        for (i = 0u; i < ts_count && s_lrc.count < MP_LRC_MAX_LINES; i++) {
            int64_t adj = (int64_t)line_ts[i] - (int64_t)offset_ms;
            if (adj < 0) adj = 0;
            s_lrc.lines[s_lrc.count].time_ms = (uint32_t)adj;
            s_lrc.lines[s_lrc.count].off = pool_off;
            s_lrc.lines[s_lrc.count].len = (uint16_t)clean_len;
            s_lrc.count++;
        }
    }

    /* Stable insertion sort by timestamp ascending */
    for (i = 1u; i < (uint32_t)s_lrc.count; i++) {
        struct mp_lrc_line key = s_lrc.lines[i];
        uint32_t j = i;
        while (j > 0u && s_lrc.lines[j - 1u].time_ms > key.time_ms) {
            s_lrc.lines[j] = s_lrc.lines[j - 1u];
            j--;
        }
        s_lrc.lines[j] = key;
    }

    s_lrc.loaded = (s_lrc.count > 0u) ? 1u : 0u;
    s_lrc.cur_idx = -1;
}

/* Return index of active lyric line for `pos_ms`, or -1 if none/before first timestamp. */
static int32_t mp_lrc_find_index(uint32_t pos_ms)
{
    int32_t lo = 0;
    int32_t hi = (int32_t)s_lrc.count - 1;
    int32_t ans = -1;
    if (s_lrc.count == 0u) return -1;
    if (pos_ms < s_lrc.lines[0].time_ms) return -1;
    while (lo <= hi) {
        int32_t mid = lo + (hi - lo) / 2;
        if (s_lrc.lines[mid].time_ms <= pos_ms) {
            ans = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return ans;
}

static const char *mp_lrc_line_text(int32_t idx, uint32_t *out_len)
{
    if (idx < 0 || idx >= (int32_t)s_lrc.count) {
        if (out_len != 0) *out_len = 0u;
        return "";
    }
    if (out_len != 0) *out_len = (uint32_t)s_lrc.lines[idx].len;
    return &s_lrc.pool[s_lrc.lines[idx].off];
}

/* Build `<stem>` and `<dir>` from a full track path (no libc). */
static void mp_split_dir_stem(const char *path,
                              char *dir_out, uint32_t dir_cap,
                              char *stem_out, uint32_t stem_cap)
{
    uint32_t plen = mp_strlen(path);
    int32_t last_slash = -1;
    int32_t last_dot = -1;
    uint32_t i;
    uint32_t name_start;
    uint32_t stem_end;
    uint32_t dpos = 0u;
    uint32_t spos = 0u;

    for (i = 0u; i < plen; i++) {
        if (path[i] == '/') last_slash = (int32_t)i;
    }
    if (last_slash >= 0) {
        for (i = 0u; i < (uint32_t)last_slash && dpos + 1u < dir_cap; i++) {
            dir_out[dpos++] = path[i];
        }
        name_start = (uint32_t)last_slash + 1u;
    } else {
        name_start = 0u;
    }
    dir_out[dpos] = '\0';

    for (i = name_start; i < plen; i++) {
        if (path[i] == '.') last_dot = (int32_t)i;
    }
    stem_end = (last_dot > (int32_t)name_start) ? (uint32_t)last_dot : plen;
    for (i = name_start; i < stem_end && spos + 1u < stem_cap; i++) {
        stem_out[spos++] = path[i];
    }
    stem_out[spos] = '\0';
}

/* Compute clamped 0..100 progress percentage using pure 32-bit math (no __aeabi_uldivmod). */
static int32_t mp_calc_progress_pct(uint32_t pos_ms, uint32_t dur_ms)
{
    if (dur_ms == 0u) return 0;
    if (pos_ms >= dur_ms) return 100;
    while (pos_ms > 42949672u) { /* UINT32_MAX / 100u */
        pos_ms >>= 1;
        dur_ms >>= 1;
        if (dur_ms == 0u) return 100;
    }
    return (int32_t)((pos_ms * 100u) / dur_ms);
}

/*
 * Format Super Island strings for local media takeover.
 * Never emits glyphs missing from watch MiSans font (e.g. U+266A, U+25B6, U+2016).
 */
static void mp_format_island_texts(const char *track_path, uint8_t playing,
                                   uint32_t pos_ms, uint32_t dur_ms,
                                   int32_t lrc_idx,
                                   char *title_out, uint32_t title_cap,
                                   char *compact_out, uint32_t compact_cap,
                                   char *sub_out, uint32_t sub_cap)
{
    char dir_tmp[4];
    uint32_t pos;

    if (title_out != 0 && title_cap > 0u) {
        title_out[0] = '\0';
        if (track_path != 0 && track_path[0] != '\0') {
            mp_split_dir_stem(track_path, dir_tmp, (uint32_t)sizeof(dir_tmp),
                              title_out, title_cap);
        }
        if (title_out[0] == '\0') {
            (void)mp_append_str(title_out, 0u, title_cap, "本地音乐");
        }
    }

    if (compact_out != 0 && compact_cap > 0u) compact_out[0] = '\0';
    if (sub_out != 0 && sub_cap > 0u) sub_out[0] = '\0';

    if (s_lrc.count > 0u && lrc_idx >= 0) {
        uint32_t lyr_len = 0u;
        const char *txt = mp_lrc_line_text(lrc_idx, &lyr_len);
        if (compact_out != 0 && compact_cap > 0u) {
            if (playing) {
                (void)mp_append_utf8_trunc(compact_out, 0u, compact_cap, txt, lyr_len, 48u);
            } else {
                pos = mp_append_str(compact_out, 0u, compact_cap, "已暂停");
                (void)pos;
            }
        }
        if (sub_out != 0 && sub_cap > 0u) {
            pos = 0u;
            if (!playing) {
                pos = mp_append_str(sub_out, pos, sub_cap, "[已暂停] ");
            }
            (void)mp_append_utf8_trunc(sub_out, pos, sub_cap, txt, lyr_len, 92u);
        }
    } else if (s_lrc.count > 0u) {
        if (compact_out != 0 && compact_cap > 0u) {
            (void)mp_append_str(compact_out, 0u, compact_cap,
                                (title_out != 0) ? title_out : "本地音乐");
        }
        if (sub_out != 0 && sub_cap > 0u) {
            pos = mp_append_str(sub_out, 0u, sub_cap, playing ? "间奏 · " : "已暂停 · ");
            pos = mp_append_mmss(sub_out, pos, sub_cap, pos_ms);
            pos = mp_append_str(sub_out, pos, sub_cap, " / ");
            (void)mp_append_mmss(sub_out, pos, sub_cap, dur_ms);
        }
    } else {
        if (compact_out != 0 && compact_cap > 0u) {
            (void)mp_append_str(compact_out, 0u, compact_cap,
                                (title_out != 0) ? title_out : "本地音乐");
        }
        if (sub_out != 0 && sub_cap > 0u) {
            pos = mp_append_str(sub_out, 0u, sub_cap, playing ? "扬声器播放中 · " : "已暂停 · ");
            pos = mp_append_mmss(sub_out, pos, sub_cap, pos_ms);
            pos = mp_append_str(sub_out, pos, sub_cap, " / ");
            (void)mp_append_mmss(sub_out, pos, sub_cap, dur_ms);
        }
    }
}

#ifndef MP_HOST_TEST

static struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;
    uint8_t  inited;
    uint8_t  ui_open;
    uint8_t  ui_view;

    /* Persistent mediad handle, route & wakelock */
    void    *mp;
    void    *wl;
    uint8_t  route;
    uint8_t  wl_held;
    uint8_t  playing;
    uint8_t  paused;
    uint8_t  play_mode;
    uint8_t  vol_pct;
    uint8_t  cfg_dirty;
    int32_t  vol_readback_pct;
    int      last_rc;
    volatile int     last_event;
    volatile int     last_ret;
    volatile uint8_t need_auto_next;

    int32_t  poll_timer_id;
    int32_t  fg_timer_id;
    uint32_t last_pos_ms;
    uint32_t last_dur_ms;
    uint32_t ui_last_sec;
    uint32_t lrc_track_idx;

    /* Super Island (o65m_core) background takeover state */
    uint32_t island_pill_id;
    uint8_t  island_dismissed;
    volatile uint8_t island_dirty;
    uint8_t  island_last_playing;
    int32_t  island_last_prog;
    int32_t  island_last_lrc_idx;
    uint32_t island_last_track_idx;
    uint32_t island_last_sec;

    /* Scanned track library */
    uint32_t track_count;
    uint32_t cur_index;
    uint8_t  has_user_tracks;
    struct mp_track tracks[MP_MAX_TRACKS];

    /* Scratch buffers in .bss */
    char     ui_status_buf[88];
    char     ui_prog_buf[48];
    char     ui_vol_buf[48];
    char     ui_mode_buf[48];
    char     ui_lib_sub[48];
    char     ui_lrc_sub[56];
    char     ui_lrc_line_buf[96];
    char     ui_lrc_hdr_buf[96];
    char     ui_lrc_rows[5][96];
    char     island_title_buf[64];
    char     island_compact_buf[64];
    char     island_sub_buf[128];
    char     lrc_dir_buf[MP_PATH_MAX];
    char     lrc_stem_buf[MP_NAME_MAX];
    char     lrc_path_buf[MP_PATH_MAX];
    char     cmd_buf[128];
    char     resp_buf[460];
} s_pl;

static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui);

static int mp_streq(const char *a, const char *b)
{
    uint32_t i = 0u;
    if (a == 0 || b == 0) return 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static int mp_starts_with(const char *s, const char *pfx)
{
    uint32_t i = 0u;
    if (s == 0 || pfx == 0) return 0;
    while (pfx[i] != '\0') {
        if (s[i] != pfx[i]) return 0;
        i++;
    }
    return 1;
}

static int mp_ends_with_ci(const char *s, const char *sfx)
{
    uint32_t slen = mp_strlen(s);
    uint32_t flen = mp_strlen(sfx);
    uint32_t i;
    if (flen > slen) return 0;
    for (i = 0u; i < flen; i++) {
        char a = s[slen - flen + i];
        char b = sfx[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static uint32_t mp_append_i32(char *dst, uint32_t pos, uint32_t cap, int32_t val)
{
    if (val < 0) {
        pos = mp_append_str(dst, pos, cap, "-");
        return mp_append_u32(dst, pos, cap, (uint32_t)(-(val + 1)) + 1u);
    }
    return mp_append_u32(dst, pos, cap, (uint32_t)val);
}

static uint32_t mp_parse_u32(const char *s)
{
    uint32_t v = 0u;
    if (s == 0) return 0u;
    while (*s == ' ' || *s == '\t') s++;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return v;
}

/* ---- Route & hard-float Q8 volume control ---- */

static const char *mp_route_short(uint8_t route)
{
    switch (route) {
    case MP_ROUTE_INMEDIA1: return "PCM256";
    case MP_ROUTE_SPORT:    return "Sport256";
    case MP_ROUTE_OFFLOAD:  return "Offload10";
    default:                return "未连接";
    }
}

static const char *mp_route_id(uint8_t route)
{
    switch (route) {
    case MP_ROUTE_INMEDIA1: return "pcm256";
    case MP_ROUTE_SPORT:    return "sport";
    case MP_ROUTE_OFFLOAD:  return "offload";
    default:                return "none";
    }
}

static int call_mp_set_volume_bits(void *handle, uint32_t f32_bits)
{
    register void *r0 __asm__("r0") = handle;
    register uint32_t r1 __asm__("r1") = f32_bits;
    register uint32_t r2 __asm__("r2") = FW_MP_SET_VOL;
    /*
     * Enforce 8-byte SP alignment before calling media_player_set_volume():
     * firmware converts s0->d0 and passes double to variadic snprintf("%f").
     * If SP is only 4-byte aligned, va_arg(double) misreads (saved_r3, low_d0),
     * causing wild volume jumps and 100% (low_d0==0) dropping straight to 0%.
     */
    __asm__ volatile(
        "mov r3, sp\n\t"
        "bic r12, r3, #7\n\t"
        "mov sp, r12\n\t"
        "push {r3, lr}\n\t"
        ".inst.w 0xee001a10\n\t" /* vmov s0, r1 */
        "blx r2\n\t"
        "pop {r3, lr}\n\t"
        "mov sp, r3\n\t"
        : "+r"(r0), "+r"(r1), "+r"(r2)
        :
        : "r3", "r12", "memory", "cc"
    );
    return (int)(intptr_t)r0;
}

/*
 * Set the downstream serial policy volume filter (`VolMedia1` / `VolSport`)
 * temporarily to unity gain (`1.0`, 0 dB headroom) without altering persistent
 * `persist.media.MediaVolume`, so `media_player_set_volume()` drives the full
 * 256-step Q8 range on Filter #1 (`volume=precision=fixed`).
 */
static void mp_apply_unity_filter_gain(void)
{
    fn_mg_send_cmd_t fn_mg_cmd = (fn_mg_send_cmd_t)(uintptr_t)FW_MEDIA_GRAPH_SEND_CMD;
    if (s_pl.route == MP_ROUTE_INMEDIA1) {
        (void)fn_mg_cmd("VolMedia1", "volume", "1", 0, 0);
    } else if (s_pl.route == MP_ROUTE_SPORT) {
        (void)fn_mg_cmd("VolSport", "volume", "1", 0, 0);
    }
}

static void mp_apply_volume(void)
{
    int rc;
    if (s_pl.vol_pct > 100u) s_pl.vol_pct = 100u;
    if (s_pl.mp == 0) return;
    rc = call_mp_set_volume_bits(s_pl.mp, k_vol_101_f32[s_pl.vol_pct]);
    s_pl.vol_readback_pct = (rc == 0) ? (int32_t)s_pl.vol_pct : -1;
}

/* ---- Lyrics file loader ---- */

static int mp_try_load_lrc_file(const struct canopus_context_v1 *ctx, const char *path)
{
    int32_t fd;
    uint32_t total = 0u;
    int32_t n;

    if (ctx == 0 || ctx->fs == 0 || ctx->fs->open == 0 ||
        ctx->fs->read == 0 || ctx->fs->close == 0) {
        return 0;
    }
    fd = ctx->fs->open(ctx, path, CANOPUS_FS_READ);
    if (fd < 0) return 0;

    while (total + 1u < MP_LRC_READ_BUF) {
        uint32_t want = MP_LRC_READ_BUF - 1u - total;
        n = ctx->fs->read(ctx, fd, s_lrc_read_buf + total, want);
        if (n <= 0) break;
        total += (uint32_t)n;
    }
    (void)ctx->fs->close(ctx, fd);
    if (total == 0u) return 0;

    s_lrc_read_buf[total] = '\0';
    mp_parse_lrc(s_lrc_read_buf, total);
    return (s_lrc.count > 0u) ? 1 : 0;
}

static void mp_load_lyrics_for_index(const struct canopus_context_v1 *ctx, uint32_t idx)
{
    uint32_t p;
    if (idx >= s_pl.track_count) {
        mp_lrc_clear();
        s_pl.lrc_track_idx = 0xFFFFFFFFu;
        return;
    }
    mp_lrc_clear();
    s_pl.lrc_track_idx = idx;
    if (ctx == 0) return;

    mp_split_dir_stem(s_pl.tracks[idx].path,
                      s_pl.lrc_dir_buf, (uint32_t)sizeof(s_pl.lrc_dir_buf),
                      s_pl.lrc_stem_buf, (uint32_t)sizeof(s_pl.lrc_stem_buf));
    if (s_pl.lrc_stem_buf[0] == '\0') return;

    /* 1. <dir>/<stem>.lrc */
    if (s_pl.lrc_dir_buf[0] != '\0') {
        s_pl.lrc_path_buf[0] = '\0';
        p = mp_append_str(s_pl.lrc_path_buf, 0u, sizeof(s_pl.lrc_path_buf), s_pl.lrc_dir_buf);
        p = mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), "/");
        p = mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), s_pl.lrc_stem_buf);
        (void)mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), ".lrc");
        if (mp_try_load_lrc_file(ctx, s_pl.lrc_path_buf)) return;

        /* 2. <dir>/<stem>.LRC */
        s_pl.lrc_path_buf[0] = '\0';
        p = mp_append_str(s_pl.lrc_path_buf, 0u, sizeof(s_pl.lrc_path_buf), s_pl.lrc_dir_buf);
        p = mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), "/");
        p = mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), s_pl.lrc_stem_buf);
        (void)mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), ".LRC");
        if (mp_try_load_lrc_file(ctx, s_pl.lrc_path_buf)) return;
    }

    /* 3. /data/lyrics/<stem>.lrc */
    s_pl.lrc_path_buf[0] = '\0';
    p = mp_append_str(s_pl.lrc_path_buf, 0u, sizeof(s_pl.lrc_path_buf), "/data/lyrics/");
    p = mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), s_pl.lrc_stem_buf);
    (void)mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), ".lrc");
    if (mp_try_load_lrc_file(ctx, s_pl.lrc_path_buf)) return;

    /* 4. /data/<stem>.lrc */
    s_pl.lrc_path_buf[0] = '\0';
    p = mp_append_str(s_pl.lrc_path_buf, 0u, sizeof(s_pl.lrc_path_buf), "/data/");
    p = mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), s_pl.lrc_stem_buf);
    (void)mp_append_str(s_pl.lrc_path_buf, p, sizeof(s_pl.lrc_path_buf), ".lrc");
    (void)mp_try_load_lrc_file(ctx, s_pl.lrc_path_buf);
}

/* ---- Persistent config ---- */

static void mp_load_cfg(const struct canopus_context_v1 *ctx)
{
    struct mp_cfg_disk cfg;
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->read_all == 0) return;
    if (ctx->fs->read_all(ctx, MP_CFG_FILE, &cfg, (uint32_t)sizeof(cfg)) == (int32_t)sizeof(cfg) &&
        cfg.magic == MP_CFG_MAGIC) {
        if (cfg.vol_pct <= 100u) s_pl.vol_pct = cfg.vol_pct;
        if (cfg.play_mode < MP_MODE_COUNT) s_pl.play_mode = cfg.play_mode;
    }
}

static void mp_save_cfg(const struct canopus_context_v1 *ctx)
{
    struct mp_cfg_disk cfg;
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->write_all == 0) return;
    cfg.magic = MP_CFG_MAGIC;
    cfg.vol_pct = s_pl.vol_pct;
    cfg.play_mode = s_pl.play_mode;
    cfg.reserved = 0u;
    (void)ctx->fs->write_all(ctx, MP_CFG_FILE, &cfg, (uint32_t)sizeof(cfg));
}

/* ---- Wakelock ---- */

static void mp_hold_wakelock(void)
{
    if (s_pl.wl == 0) {
        fn_wl_create_t fn_create = (fn_wl_create_t)(uintptr_t)FW_WL_CREATE;
        s_pl.wl = fn_create("music_player");
    }
    if (s_pl.wl != 0 && !s_pl.wl_held) {
        fn_wl_op_t fn_acq = (fn_wl_op_t)(uintptr_t)FW_WL_ACQUIRE;
        fn_acq(s_pl.wl);
        s_pl.wl_held = 1u;
    }
}

static void mp_release_wakelock(void)
{
    if (s_pl.wl != 0 && s_pl.wl_held) {
        fn_wl_op_t fn_rel = (fn_wl_op_t)(uintptr_t)FW_WL_RELEASE;
        fn_rel(s_pl.wl);
        s_pl.wl_held = 0u;
    }
}

/* ---- Music library scanner ---- */

static int mp_is_audio_file(const char *name)
{
    if (name == 0 || name[0] == '\0' || name[0] == '.') return 0;
    return mp_ends_with_ci(name, ".mp3") ||
           mp_ends_with_ci(name, ".m4a") ||
           mp_ends_with_ci(name, ".aac") ||
           mp_ends_with_ci(name, ".ogg") ||
           mp_ends_with_ci(name, ".opus") ||
           mp_ends_with_ci(name, ".flac") ||
           mp_ends_with_ci(name, ".wav");
}

static void mp_scan_dir(const char *dir_path, int is_user)
{
    fn_nuttx_opendir_t fn_od = (fn_nuttx_opendir_t)(uintptr_t)FW_NUTTX_OPENDIR;
    fn_nuttx_readdir_t fn_rd = (fn_nuttx_readdir_t)(uintptr_t)FW_NUTTX_READDIR;
    fn_nuttx_closedir_t fn_cd = (fn_nuttx_closedir_t)(uintptr_t)FW_NUTTX_CLOSEDIR;
    void *dirp;
    struct o65m_dirent *de;

    dirp = fn_od(dir_path);
    if (dirp == 0) return;

    while ((de = (struct o65m_dirent *)fn_rd(dirp)) != 0 && s_pl.track_count < MP_MAX_TRACKS) {
        const char *leaf = de->d_name;
        struct mp_track *t;
        uint32_t pos = 0u;
        if (de->d_type == MP_NUTTX_DTYPE_DIR) continue;
        if (!mp_is_audio_file(leaf)) continue;
        if (mp_strlen(dir_path) + mp_strlen(leaf) + 2u >= MP_PATH_MAX) continue;

        t = &s_pl.tracks[s_pl.track_count];
        t->name[0] = '\0';
        (void)mp_append_str(t->name, 0u, MP_NAME_MAX, leaf);

        t->path[0] = '\0';
        pos = mp_append_str(t->path, pos, MP_PATH_MAX, dir_path);
        pos = mp_append_str(t->path, pos, MP_PATH_MAX, "/");
        (void)mp_append_str(t->path, pos, MP_PATH_MAX, leaf);

        s_pl.track_count++;
        if (is_user) s_pl.has_user_tracks = 1u;
    }
    (void)fn_cd(dirp);
}

static void mp_scan_library(void)
{
    s_pl.track_count = 0u;
    s_pl.has_user_tracks = 0u;
    s_pl.lrc_track_idx = 0xFFFFFFFFu;

    /* 1. User music directories first */
    mp_scan_dir("/data/music", 1);
    mp_scan_dir("/data", 1);

    /* 2. Built-in system MP3s as instant demo fallback if no user tracks found */
    if (s_pl.track_count == 0u) {
        mp_scan_dir("/resource/misc/media", 0);
    }

    if (s_pl.track_count == 0u) {
        s_pl.cur_index = 0u;
        mp_lrc_clear();
    } else if (s_pl.cur_index >= s_pl.track_count) {
        s_pl.cur_index = 0u;
    }
}

/* ---- mediad persistent handle engine ---- */

static void on_media_event(void *cookie, int event, int ret, const char *extra)
{
    (void)cookie;
    (void)extra;
    s_pl.last_event = event;
    s_pl.last_ret = ret;
    if (event == 6) { /* COMPLETED */
        s_pl.playing = 0u;
        s_pl.paused = 0u;
        s_pl.need_auto_next = 1u;
    } else if (event == 4) { /* STOPPED */
        s_pl.playing = 0u;
        s_pl.paused = 0u;
    }
}

static void mp_stop_and_close(void)
{
    if (s_pl.mp != 0) {
        fn_mp_simple_t fn_stop = (fn_mp_simple_t)(uintptr_t)FW_MP_STOP;
        fn_mp_simple_t fn_reset = (fn_mp_simple_t)(uintptr_t)FW_MP_RESET;
        fn_mp_set_ev_cb_t fn_cb = (fn_mp_set_ev_cb_t)(uintptr_t)FW_MP_SET_EV_CB;
        fn_mp_close_t fn_close = (fn_mp_close_t)(uintptr_t)FW_MP_CLOSE;
        (void)fn_stop(s_pl.mp);
        (void)fn_reset(s_pl.mp);
        (void)fn_cb(s_pl.mp, 0, 0);
        (void)fn_close(s_pl.mp, 0);
        s_pl.mp = 0;
    }
    s_pl.route = MP_ROUTE_NONE;
    s_pl.playing = 0u;
    s_pl.paused = 0u;
    s_pl.need_auto_next = 0u;
    s_pl.last_pos_ms = 0u;
    s_pl.last_dur_ms = 0u;
    s_pl.ui_last_sec = 0xFFFFFFFFu;
    s_lrc.cur_idx = -1;
    s_pl.island_dirty = 1u;
    mp_release_wakelock();
}

static int mp_ensure_handle(void)
{
    fn_mp_open_t fn_open = (fn_mp_open_t)(uintptr_t)FW_MP_OPEN;
    fn_mp_set_ev_cb_t fn_cb = (fn_mp_set_ev_cb_t)(uintptr_t)FW_MP_SET_EV_CB;
    fn_mp_simple_t fn_stop = (fn_mp_simple_t)(uintptr_t)FW_MP_STOP;
    fn_mp_simple_t fn_reset = (fn_mp_simple_t)(uintptr_t)FW_MP_RESET;

    if (s_pl.mp != 0) {
        if (s_pl.playing || s_pl.paused) {
            (void)fn_stop(s_pl.mp);
        }
        if (fn_reset(s_pl.mp) == 0) {
            s_pl.playing = 0u;
            s_pl.paused = 0u;
            s_pl.last_pos_ms = 0u;
            s_pl.last_dur_ms = 0u;
            s_pl.ui_last_sec = 0xFFFFFFFFu;
            return 0;
        }
        mp_stop_and_close();
    }

    /*
     * Bypass `Music` -> `InMedia0` (`/dev/audio/compress0p`, 11-step DSP volume).
     * Direct filter open picks `InMedia1` -> `af_volume` (256-step Q8 software gain).
     */
    s_pl.mp = fn_open("amovie_async@InMedia1");
    if (s_pl.mp != 0) {
        s_pl.route = MP_ROUTE_INMEDIA1;
    } else {
        s_pl.mp = fn_open("Sport");
        if (s_pl.mp != 0) {
            s_pl.route = MP_ROUTE_SPORT;
        } else {
            s_pl.mp = fn_open("Music");
            if (s_pl.mp != 0) {
                s_pl.route = MP_ROUTE_OFFLOAD;
            }
        }
    }
    if (s_pl.mp == 0) {
        s_pl.route = MP_ROUTE_NONE;
        return -10;
    }
    (void)fn_cb(s_pl.mp, &s_pl, on_media_event);
    return 0;
}

static void mp_poll_progress(void)
{
    uint32_t pos_ms = 0u;
    uint32_t dur_ms = 0u;
    if (s_pl.mp == 0) return;
    if (s_pl.playing || s_pl.paused) {
        fn_mp_get_u32_t fn_pos = (fn_mp_get_u32_t)(uintptr_t)FW_MP_GET_POS;
        if (fn_pos(s_pl.mp, &pos_ms) == 0) s_pl.last_pos_ms = pos_ms;
        if (s_pl.last_dur_ms == 0u) {
            fn_mp_get_u32_t fn_dur = (fn_mp_get_u32_t)(uintptr_t)FW_MP_GET_DUR;
            if (fn_dur(s_pl.mp, &dur_ms) == 0) s_pl.last_dur_ms = dur_ms;
        }
    }
}

static int mp_play_index(uint32_t idx)
{
    fn_mp_prepare_t fn_prep = (fn_mp_prepare_t)(uintptr_t)FW_MP_PREPARE;
    fn_mp_simple_t fn_start = (fn_mp_simple_t)(uintptr_t)FW_MP_START;
    fn_mp_simple_t fn_reset = (fn_mp_simple_t)(uintptr_t)FW_MP_RESET;
    int rc;

    if (s_pl.track_count == 0u) {
        s_pl.last_rc = -2;
        return -2;
    }
    idx = idx % s_pl.track_count;
    s_pl.cur_index = idx;
    s_pl.need_auto_next = 0u;

    mp_load_lyrics_for_index(s_pl.ctx, idx);

    mp_hold_wakelock();
    rc = mp_ensure_handle();
    if (rc < 0) {
        mp_release_wakelock();
        s_pl.last_rc = rc;
        return rc;
    }

    s_pl.last_event = 0;
    s_pl.last_ret = 0;
    rc = fn_prep(s_pl.mp, s_pl.tracks[idx].path, 0);
    if (rc < 0) {
        mp_stop_and_close();
        mp_hold_wakelock();
        rc = mp_ensure_handle();
        if (rc == 0) {
            rc = fn_prep(s_pl.mp, s_pl.tracks[idx].path, 0);
        }
        if (rc < 0) {
            s_pl.last_rc = rc;
            if (s_pl.mp != 0) (void)fn_reset(s_pl.mp);
            mp_release_wakelock();
            return rc;
        }
    }

    mp_apply_unity_filter_gain();
    mp_apply_volume();
    rc = fn_start(s_pl.mp);
    s_pl.last_rc = rc;
    if (rc < 0) {
        (void)fn_reset(s_pl.mp);
        mp_release_wakelock();
        return rc;
    }

    s_pl.playing = 1u;
    s_pl.paused = 0u;
    s_pl.last_pos_ms = 0u;
    s_pl.last_dur_ms = 0u;
    s_pl.ui_last_sec = 0u;
    s_lrc.cur_idx = mp_lrc_find_index(0u);
    return 0;
}

static void mp_toggle_play_pause(void)
{
    if (s_pl.track_count == 0u) {
        mp_scan_library();
        if (s_pl.track_count == 0u) return;
    }
    if (s_pl.mp != 0 && s_pl.playing && !s_pl.paused) {
        fn_mp_simple_t fn_pause = (fn_mp_simple_t)(uintptr_t)FW_MP_PAUSE;
        s_pl.last_rc = fn_pause(s_pl.mp);
        if (s_pl.last_rc == 0) {
            s_pl.paused = 1u;
            s_pl.playing = 0u;
            mp_release_wakelock();
        }
    } else if (s_pl.mp != 0 && s_pl.paused) {
        fn_mp_simple_t fn_start = (fn_mp_simple_t)(uintptr_t)FW_MP_START;
        mp_hold_wakelock();
        mp_apply_unity_filter_gain();
        mp_apply_volume();
        s_pl.last_rc = fn_start(s_pl.mp);
        if (s_pl.last_rc == 0) {
            s_pl.paused = 0u;
            s_pl.playing = 1u;
        } else {
            mp_release_wakelock();
        }
    } else {
        (void)mp_play_index(s_pl.cur_index);
    }
}

static void mp_seek_delta(int32_t delta_ms)
{
    fn_mp_seek_t fn_seek = (fn_mp_seek_t)(uintptr_t)FW_MP_SEEK;
    int32_t target;
    if (s_pl.mp == 0 || (!s_pl.playing && !s_pl.paused)) return;
    mp_poll_progress();
    target = (int32_t)s_pl.last_pos_ms + delta_ms;
    if (target < 0) target = 0;
    if (s_pl.last_dur_ms > 0u && (uint32_t)target > s_pl.last_dur_ms) {
        target = (int32_t)s_pl.last_dur_ms;
    }
    s_pl.last_rc = fn_seek(s_pl.mp, (uint32_t)target);
    if (s_pl.last_rc == 0) {
        s_pl.last_pos_ms = (uint32_t)target;
        s_pl.ui_last_sec = s_pl.last_pos_ms / 1000u;
        s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
    }
}

static void mp_refresh_ui_if_open(void)
{
    if (s_pl.ui_open && s_pl.ui_ctx != 0 && s_pl.ctx != 0) {
        (void)render_ui(s_pl.ctx, s_pl.ui_ctx);
    }
}

/* ---- Super Island (o65m_core) background takeover bridge (foreground LVGL thread only) ---- */

static void mp_sync_island(const struct canopus_context_v1 *ctx, int force);

static void mp_clear_island(const struct canopus_context_v1 *ctx)
{
    const o65m_mvg_api_v1_t *mvg = o65m_mvg_discover_api(ctx);
    if (mvg != 0 && o65m_mvg_has_media_island(mvg) && s_pl.island_pill_id != 0u) {
        (void)mvg->clear_media_island(s_pl.island_pill_id);
    }
    s_pl.island_pill_id = 0u;
    s_pl.island_dirty = 0u;
    s_pl.island_last_prog = -2;
    s_pl.island_last_lrc_idx = -2;
    s_pl.island_last_track_idx = 0xFFFFFFFFu;
    s_pl.island_last_sec = 0xFFFFFFFFu;
}

static void mp_on_island_event(uint32_t pill_id, uint32_t event, void *user_data)
{
    (void)user_data;
    if (s_pl.island_pill_id != 0u && pill_id != s_pl.island_pill_id) return;

    switch (event) {
    case O65M_MVG_PILL_EV_DISMISS:
        s_pl.island_dismissed = 1u;
        s_pl.island_pill_id = 0u;
        return;
    case O65M_MVG_PILL_EV_MEDIA_PREV:
        if (s_pl.track_count > 0u) {
            uint32_t prev = (s_pl.cur_index == 0u) ? (s_pl.track_count - 1u) : (s_pl.cur_index - 1u);
            s_pl.island_dismissed = 0u;
            (void)mp_play_index(prev);
            mp_sync_island(s_pl.ctx, 1);
        }
        return;
    case O65M_MVG_PILL_EV_MEDIA_NEXT:
        if (s_pl.track_count > 0u) {
            s_pl.island_dismissed = 0u;
            (void)mp_play_index((s_pl.cur_index + 1u) % s_pl.track_count);
            mp_sync_island(s_pl.ctx, 1);
        }
        return;
    case O65M_MVG_PILL_EV_MEDIA_PLAY:
        mp_toggle_play_pause();
        mp_sync_island(s_pl.ctx, 1);
        return;
    case O65M_MVG_PILL_EV_TAP:
    default:
        return;
    }
}

static void mp_sync_island(const struct canopus_context_v1 *ctx, int force)
{
    int32_t prog;
    uint32_t cur_sec;
    int32_t cur_lrc;
    int need_sec_tick;
    const o65m_mvg_api_v1_t *mvg;
    o65m_mvg_media_opts_t opts;
    int32_t rc;

    if (s_pl.ui_open || (!s_pl.playing && !s_pl.paused) || s_pl.track_count == 0u) {
        if (s_pl.island_pill_id != 0u || s_pl.island_dirty) {
            mp_clear_island(ctx);
        }
        return;
    }
    if (s_pl.island_dismissed) return;

    prog = mp_calc_progress_pct(s_pl.last_pos_ms, s_pl.last_dur_ms);
    cur_sec = s_pl.last_pos_ms / 1000u;
    cur_lrc = s_lrc.cur_idx;
    need_sec_tick = (s_lrc.count == 0u || cur_lrc < 0) && (cur_sec != s_pl.island_last_sec);

    if (!force && !s_pl.island_dirty && s_pl.island_pill_id != 0u &&
        s_pl.cur_index == s_pl.island_last_track_idx &&
        s_pl.playing == s_pl.island_last_playing &&
        cur_lrc == s_pl.island_last_lrc_idx &&
        prog == s_pl.island_last_prog &&
        !need_sec_tick) {
        return;
    }

    mvg = o65m_mvg_discover_api(ctx);
    if (mvg == 0 || !o65m_mvg_has_media_island(mvg)) {
        s_pl.island_pill_id = 0u;
        return;
    }

    mp_format_island_texts(s_pl.tracks[s_pl.cur_index].path,
                           s_pl.playing,
                           s_pl.last_pos_ms, s_pl.last_dur_ms,
                           cur_lrc,
                           s_pl.island_title_buf, (uint32_t)sizeof(s_pl.island_title_buf),
                           s_pl.island_compact_buf, (uint32_t)sizeof(s_pl.island_compact_buf),
                           s_pl.island_sub_buf, (uint32_t)sizeof(s_pl.island_sub_buf));

    opts.struct_size  = (uint32_t)sizeof(opts);
    opts.title        = s_pl.island_title_buf;
    opts.compact_text = s_pl.island_compact_buf;
    opts.subtitle     = s_pl.island_sub_buf;
    opts.playing      = s_pl.playing;
    opts.reserved[0]  = 0u;
    opts.reserved[1]  = 0u;
    opts.reserved[2]  = 0u;
    opts.progress_pct = prog;
    opts.accent_rgb   = 0xA78BFAu;
    opts.cb           = mp_on_island_event;
    opts.user_data    = 0;

    rc = mvg->update_media_island(&opts);
    if (rc > 0) {
        s_pl.island_pill_id        = (uint32_t)rc;
        s_pl.island_dirty          = 0u;
        s_pl.island_last_playing   = s_pl.playing;
        s_pl.island_last_prog      = prog;
        s_pl.island_last_lrc_idx   = cur_lrc;
        s_pl.island_last_track_idx = s_pl.cur_index;
        s_pl.island_last_sec       = cur_sec;
    } else if (rc == 0) {
        /* Deferred (another non-media pill is active); retry on next foreground tick */
        s_pl.island_pill_id = 0u;
        s_pl.island_dirty   = 1u;
    } else {
        s_pl.island_pill_id = 0u;
    }
}

/* ---- Split timers: background (auto-next only) & foreground (UI / Super Island) ---- */

static void mp_on_poll_tick(const struct canopus_context_v1 *ctx,
                            int32_t timer_id, void *user_data)
{
    (void)ctx;
    (void)timer_id;
    (void)user_data;

    if (!s_pl.need_auto_next) return;
    s_pl.need_auto_next = 0u;
    if (s_pl.track_count == 0u) {
        mp_release_wakelock();
        s_pl.island_dirty = 1u;
        return;
    }
    if (s_pl.play_mode == MP_MODE_LOOP_ONE) {
        (void)mp_play_index(s_pl.cur_index);
    } else if (s_pl.play_mode == MP_MODE_LOOP_ALL) {
        (void)mp_play_index((s_pl.cur_index + 1u) % s_pl.track_count);
    } else {
        mp_release_wakelock();
    }
    s_pl.island_dismissed = 0u;
    s_pl.island_dirty = 1u;
}

static void mp_on_fg_tick(const struct canopus_context_v1 *ctx,
                          int32_t timer_id, void *user_data)
{
    (void)timer_id;
    (void)user_data;

    if (s_pl.ui_open) {
        if (s_pl.island_dirty) {
            s_pl.island_dirty = 0u;
            mp_refresh_ui_if_open();
        }
        if (!s_pl.playing) return;
        mp_poll_progress();
        {
            int32_t new_lrc = mp_lrc_find_index(s_pl.last_pos_ms);
            uint32_t new_sec = s_pl.last_pos_ms / 1000u;
            if (s_pl.ui_view == MP_VIEW_LYRICS) {
                if (new_lrc != s_lrc.cur_idx || new_sec != s_pl.ui_last_sec) {
                    s_lrc.cur_idx = new_lrc;
                    s_pl.ui_last_sec = new_sec;
                    mp_refresh_ui_if_open();
                }
            } else if (s_pl.ui_view == MP_VIEW_MAIN) {
                if (new_lrc != s_lrc.cur_idx ||
                    (s_pl.ui_last_sec == 0xFFFFFFFFu) ||
                    (new_sec / 2u) != (s_pl.ui_last_sec / 2u)) {
                    s_lrc.cur_idx = new_lrc;
                    s_pl.ui_last_sec = new_sec;
                    mp_refresh_ui_if_open();
                }
            }
        }
        return;
    }

    /* Background playback with screen ON: drive Super Island lyrics & progress */
    if (!s_pl.playing && !s_pl.paused) {
        if (s_pl.island_pill_id != 0u || s_pl.island_dirty) {
            mp_clear_island(ctx);
        }
        return;
    }
    if (s_pl.island_dismissed) return;

    if (s_pl.playing) {
        mp_poll_progress();
        s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
    }
    mp_sync_island(ctx, 0);
}

static void mp_start_poll_timer(const struct canopus_context_v1 *ctx)
{
    if (ctx == 0 || ctx->time == 0 ||
        ctx->time->timer_create == 0 || ctx->time->timer_start == 0) {
        return;
    }
    if (s_pl.poll_timer_id < 0) {
        s_pl.poll_timer_id = ctx->time->timer_create(ctx, MP_POLL_MS, 1, mp_on_poll_tick, 0);
        if (s_pl.poll_timer_id >= 0) {
            if (canopus_services_has(ctx, CANOPUS_SVC_TIME, 2u) &&
                ctx->time->timer_set_background != 0) {
                (void)ctx->time->timer_set_background(ctx, s_pl.poll_timer_id, 1);
            }
            (void)ctx->time->timer_start(ctx, s_pl.poll_timer_id);
        }
    }
    if (s_pl.fg_timer_id < 0) {
        s_pl.fg_timer_id = ctx->time->timer_create(ctx, MP_POLL_MS, 1, mp_on_fg_tick, 0);
        if (s_pl.fg_timer_id >= 0) {
            (void)ctx->time->timer_start(ctx, s_pl.fg_timer_id);
        }
    }
}

static void mp_stop_poll_timer(const struct canopus_context_v1 *ctx)
{
    if (ctx != 0 && ctx->time != 0) {
        if (s_pl.fg_timer_id >= 0) {
            if (ctx->time->timer_stop != 0) {
                (void)ctx->time->timer_stop(ctx, s_pl.fg_timer_id);
            }
            if (ctx->time->timer_destroy != 0) {
                (void)ctx->time->timer_destroy(ctx, s_pl.fg_timer_id);
            }
        }
        if (s_pl.poll_timer_id >= 0) {
            if (ctx->time->timer_stop != 0) {
                (void)ctx->time->timer_stop(ctx, s_pl.poll_timer_id);
            }
            if (ctx->time->timer_destroy != 0) {
                (void)ctx->time->timer_destroy(ctx, s_pl.poll_timer_id);
            }
        }
    }
    s_pl.fg_timer_id = -1;
    s_pl.poll_timer_id = -1;
}

/* ---- CanopusConnect BLE L2 remote control ---- */

static void mp_send_text(const struct canopus_context_v1 *ctx, const char *msg)
{
    uint32_t len;
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0 || msg == 0) return;
    len = mp_strlen(msg);
    if (len > CANOPUS_CONNECT_DATA_MAX) len = CANOPUS_CONNECT_DATA_MAX;
    (void)ctx->connect->send(ctx, CANOPUS_CONNECT_TEXT, msg, len);
}

static void mp_on_connect_msg(const struct canopus_context_v1 *ctx,
                              uint32_t kind, const void *data, uint32_t len,
                              void *user_data)
{
    uint32_t i = 0u;
    const char *src;
    (void)user_data;

    if (kind != CANOPUS_CONNECT_TEXT || data == 0 || len == 0u) {
        mp_send_text(ctx, "ERR TEXT_ONLY");
        return;
    }

    src = (const char *)data;
    while (i < len && i + 1u < (uint32_t)sizeof(s_pl.cmd_buf)) {
        char c = src[i];
        if (c == '\r' || c == '\n') break;
        s_pl.cmd_buf[i++] = c;
    }
    while (i > 0u && (s_pl.cmd_buf[i - 1u] == ' ' || s_pl.cmd_buf[i - 1u] == '\t')) i--;
    s_pl.cmd_buf[i] = '\0';

    if (mp_streq(s_pl.cmd_buf, "PING")) {
        mp_send_text(ctx, "PONG " MP_MODULE_ID " " MP_MODULE_VERSION);
    } else if (mp_streq(s_pl.cmd_buf, "LIST")) {
        uint32_t pos = 0u;
        uint32_t k;
        mp_scan_library();
        s_pl.resp_buf[0] = '\0';
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), "TRACKS ");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.track_count);
        for (k = 0u; k < s_pl.track_count; k++) {
            if (pos + mp_strlen(s_pl.tracks[k].name) + 10u >= (uint32_t)sizeof(s_pl.resp_buf)) break;
            pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), "\n");
            pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), k);
            pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " ");
            pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.tracks[k].name);
        }
        mp_send_text(ctx, s_pl.resp_buf);
    } else if (mp_starts_with(s_pl.cmd_buf, "PLAY ")) {
        uint32_t idx = mp_parse_u32(s_pl.cmd_buf + 5u);
        if (s_pl.track_count == 0u) mp_scan_library();
        if (mp_play_index(idx) == 0) {
            s_pl.island_dismissed = 0u;
            mp_send_text(ctx, "OK PLAYING");
        } else {
            mp_send_text(ctx, "ERR PLAY_FAIL");
        }
        s_pl.island_dirty = 1u;
    } else if (mp_streq(s_pl.cmd_buf, "PAUSE") || mp_streq(s_pl.cmd_buf, "RESUME")) {
        mp_toggle_play_pause();
        mp_send_text(ctx, s_pl.playing ? "OK PLAYING" : "OK PAUSED");
        s_pl.island_dirty = 1u;
    } else if (mp_streq(s_pl.cmd_buf, "NEXT")) {
        if (s_pl.track_count > 0u) (void)mp_play_index((s_pl.cur_index + 1u) % s_pl.track_count);
        s_pl.island_dismissed = 0u;
        mp_send_text(ctx, "OK NEXT");
        s_pl.island_dirty = 1u;
    } else if (mp_streq(s_pl.cmd_buf, "PREV")) {
        if (s_pl.track_count > 0u) {
            uint32_t prev = (s_pl.cur_index == 0u) ? (s_pl.track_count - 1u) : (s_pl.cur_index - 1u);
            (void)mp_play_index(prev);
        }
        s_pl.island_dismissed = 0u;
        mp_send_text(ctx, "OK PREV");
        s_pl.island_dirty = 1u;
    } else if (mp_starts_with(s_pl.cmd_buf, "VOL ")) {
        uint32_t v = mp_parse_u32(s_pl.cmd_buf + 4u);
        if (v > 100u) v = 100u;
        s_pl.vol_pct = (uint8_t)v;
        mp_apply_volume();
        mp_save_cfg(ctx);
        mp_send_text(ctx, "OK VOL");
        s_pl.island_dirty = 1u;
    } else if (mp_starts_with(s_pl.cmd_buf, "MODE ")) {
        uint32_t m = mp_parse_u32(s_pl.cmd_buf + 5u) % MP_MODE_COUNT;
        s_pl.play_mode = (uint8_t)m;
        mp_save_cfg(ctx);
        mp_send_text(ctx, "OK MODE");
        s_pl.island_dirty = 1u;
    } else if (mp_streq(s_pl.cmd_buf, "STOP")) {
        mp_stop_and_close();
        mp_send_text(ctx, "OK STOPPED");
        s_pl.island_dirty = 1u;
    } else if (mp_streq(s_pl.cmd_buf, "LYRIC")) {
        if (s_lrc.count == 0u) {
            mp_send_text(ctx, "LYRIC NONE");
        } else {
            uint32_t pos = 0u;
            uint32_t lyr_len = 0u;
            int32_t cur = mp_lrc_find_index(s_pl.last_pos_ms);
            s_lrc.cur_idx = cur;
            s_pl.resp_buf[0] = '\0';
            pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), "LYRIC ");
            pos = mp_append_i32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), cur);
            pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), "/");
            pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), (uint32_t)s_lrc.count);
            if (cur >= 0) {
                const char *txt = mp_lrc_line_text(cur, &lyr_len);
                pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " ");
                (void)mp_append_utf8_trunc(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf),
                                           txt, lyr_len, 120u);
            }
            mp_send_text(ctx, s_pl.resp_buf);
        }
    } else if (mp_streq(s_pl.cmd_buf, "STATUS")) {
        uint32_t pos = 0u;
        const char *st = s_pl.playing ? "playing" : (s_pl.paused ? "paused" : "stopped");
        s_pl.resp_buf[0] = '\0';
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), "STATUS ");
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), st);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " idx=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.cur_index);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), "/");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.track_count);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " vol=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.vol_pct);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " q8=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), (uint32_t)k_vol_101_q8[s_pl.vol_pct]);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " mode=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.play_mode);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " route=");
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), mp_route_id(s_pl.route));
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " lrc=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), (uint32_t)s_lrc.count);
        if (s_pl.track_count > 0u) {
            pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " ");
            (void)mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf),
                                s_pl.tracks[s_pl.cur_index].name);
        }
        mp_send_text(ctx, s_pl.resp_buf);
    } else {
        mp_send_text(ctx, "ERR UNKNOWN_CMD");
    }
}

/* ---- Native Canopus Manager UI ---- */

static const char *mp_mode_label(uint8_t mode)
{
    switch (mode) {
    case MP_MODE_LOOP_ONE: return "单曲循环";
    case MP_MODE_ONCE:     return "顺序单次";
    default:               return "列表循环";
    }
}

static int32_t add_status(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *value)
{
    struct canopus_ui_status_row_props_v1 props = {
        sizeof(props), label, mp_strlen(label), value, mp_strlen(value)
    };
    return ctx->ui->status_row(tree, key, &props);
}

static int32_t add_action(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *detail,
                          uint32_t event_id, uint8_t enabled)
{
    struct canopus_ui_action_row_props_v1 props = {
        sizeof(props), label, mp_strlen(label), detail, mp_strlen(detail), event_id, enabled
    };
    return ctx->ui->action_row(tree, key, &props);
}

static int32_t add_text(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                        uint32_t key, const char *text, uint32_t style)
{
    if (ctx->ui->text != 0) {
        struct canopus_ui_text_props_v1 props = {
            sizeof(props), text, mp_strlen(text), style
        };
        return ctx->ui->text(tree, key, &props);
    }
    return add_status(ctx, tree, key,
                      (style == CANOPUS_UI_TEXT_TITLE) ? "▶" : " ", text);
}

static void mp_format_main_lyric(void)
{
    s_pl.ui_lrc_line_buf[0] = '\0';
    if (s_lrc.count == 0u) {
        (void)mp_append_str(s_pl.ui_lrc_line_buf, 0u, sizeof(s_pl.ui_lrc_line_buf),
                            "未找到同名 .lrc");
        return;
    }
    if (s_lrc.cur_idx < 0) {
        (void)mp_append_str(s_pl.ui_lrc_line_buf, 0u, sizeof(s_pl.ui_lrc_line_buf),
                            "♪ ...");
        return;
    }
    {
        uint32_t lyr_len = 0u;
        const char *txt = mp_lrc_line_text(s_lrc.cur_idx, &lyr_len);
        (void)mp_append_utf8_trunc(s_pl.ui_lrc_line_buf, 0u, sizeof(s_pl.ui_lrc_line_buf),
                                   txt, lyr_len, 84u);
    }
}

static int32_t render_lyrics_ui(const struct canopus_context_v1 *ctx,
                                struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    uint32_t pos = 0u;
    uint8_t has_tracks = (s_pl.track_count > 0u) ? 1u : 0u;
    int32_t rc;
    int32_t i;

    s_pl.ui_lrc_hdr_buf[0] = '\0';
    if (has_tracks) {
        pos = mp_append_utf8_trunc(s_pl.ui_lrc_hdr_buf, 0u, sizeof(s_pl.ui_lrc_hdr_buf),
                                   s_pl.tracks[s_pl.cur_index].name,
                                   mp_strlen(s_pl.tracks[s_pl.cur_index].name), 48u);
    } else {
        pos = mp_append_str(s_pl.ui_lrc_hdr_buf, 0u, sizeof(s_pl.ui_lrc_hdr_buf), "无音频");
    }
    pos = mp_append_str(s_pl.ui_lrc_hdr_buf, pos, sizeof(s_pl.ui_lrc_hdr_buf), " · ");
    pos = mp_append_mmss(s_pl.ui_lrc_hdr_buf, pos, sizeof(s_pl.ui_lrc_hdr_buf), s_pl.last_pos_ms);
    pos = mp_append_str(s_pl.ui_lrc_hdr_buf, pos, sizeof(s_pl.ui_lrc_hdr_buf), "/");
    (void)mp_append_mmss(s_pl.ui_lrc_hdr_buf, pos, sizeof(s_pl.ui_lrc_hdr_buf), s_pl.last_dur_ms);

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) return rc;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "同步歌词", mp_strlen("同步歌词")
        };
        rc = ctx->ui->navigation_page(tree, 2u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), s_pl.ui_lrc_hdr_buf, mp_strlen(s_pl.ui_lrc_hdr_buf)
        };
        rc = ctx->ui->section(tree, 60u, &sec);
    }

    if (rc == CANOPUS_UI_OK) {
        if (s_lrc.count == 0u) {
            rc = add_text(ctx, tree, 61u, "未找到同名 .lrc 歌词文件", CANOPUS_UI_TEXT_TITLE);
            if (rc == CANOPUS_UI_OK) {
                rc = add_text(ctx, tree, 62u,
                              "支持位置: /data/music/<歌名>.lrc 或 /data/lyrics/<歌名>.lrc",
                              CANOPUS_UI_TEXT_DESCRIPTION);
            }
        } else {
            int32_t cur = s_lrc.cur_idx;
            int32_t start = (cur < 0) ? 0 : (cur - 1);
            if (start < 0) start = 0;
            if (cur < 0) {
                rc = add_text(ctx, tree, 61u, "♪ 等待歌词...", CANOPUS_UI_TEXT_TITLE);
                for (i = 0; i < 4 && (start + i) < (int32_t)s_lrc.count && rc == CANOPUS_UI_OK; i++) {
                    uint32_t lyr_len = 0u;
                    const char *txt = mp_lrc_line_text(start + i, &lyr_len);
                    s_pl.ui_lrc_rows[i][0] = '\0';
                    (void)mp_append_utf8_trunc(s_pl.ui_lrc_rows[i], 0u,
                                               sizeof(s_pl.ui_lrc_rows[i]), txt, lyr_len, 84u);
                    rc = add_text(ctx, tree, 62u + (uint32_t)i, s_pl.ui_lrc_rows[i],
                                  CANOPUS_UI_TEXT_DESCRIPTION);
                }
            } else {
                for (i = 0; i < 5 && (start + i) < (int32_t)s_lrc.count && rc == CANOPUS_UI_OK; i++) {
                    int32_t idx = start + i;
                    uint32_t lyr_len = 0u;
                    uint32_t rp = 0u;
                    const char *txt = mp_lrc_line_text(idx, &lyr_len);
                    s_pl.ui_lrc_rows[i][0] = '\0';
                    if (idx == cur) {
                        rp = mp_append_str(s_pl.ui_lrc_rows[i], 0u,
                                           sizeof(s_pl.ui_lrc_rows[i]), "▶ ");
                    }
                    (void)mp_append_utf8_trunc(s_pl.ui_lrc_rows[i], rp,
                                               sizeof(s_pl.ui_lrc_rows[i]), txt, lyr_len, 80u);
                    rc = add_text(ctx, tree, 61u + (uint32_t)i, s_pl.ui_lrc_rows[i],
                                  (idx == cur) ? CANOPUS_UI_TEXT_TITLE : CANOPUS_UI_TEXT_DESCRIPTION);
                }
            }
        }
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "播放控制", mp_strlen("播放控制")
        };
        rc = ctx->ui->section(tree, 70u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 71u,
                        s_pl.playing ? "暂停播放" : (s_pl.paused ? "继续播放" : "开始播放"),
                        "扬声器播放 / 暂停", EV_PLAY_PAUSE, has_tracks);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 72u, "下一曲", "切换下一首音频", EV_NEXT, has_tracks);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 73u, "上一曲", "切换上一首音频", EV_PREV, has_tracks);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 74u, "返回播放器", "回到控制主页", EV_LYRICS_BACK, 1u);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc != CANOPUS_UI_OK) {
        ctx->ui->tree_abort(tree);
        return rc;
    }
    return ctx->ui->tree_commit(tree);
}

static int32_t render_library_ui(const struct canopus_context_v1 *ctx,
                                 struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    uint32_t i;
    uint32_t show_count = s_pl.track_count;
    int32_t rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) return rc;

    /* Respect CANOPUS_UI_MAX_NODES=32: page(1) + section(1) + 2 actions + <=28 tracks */
    if (show_count > 28u) show_count = 28u;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "本地曲库", mp_strlen("本地曲库")
        };
        rc = ctx->ui->navigation_page(tree, 3u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *sec_title = s_pl.has_user_tracks
            ? "/data/music 与 /data 曲库"
            : "内置示例曲库 (放歌到 /data/music)";
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), sec_title, mp_strlen(sec_title)
        };
        rc = ctx->ui->section(tree, 50u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 51u, "重新扫描曲库", "扫描 /data/music 与 /data",
                        EV_RESCAN_LIB, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 52u, "返回播放器", "回到控制主页", EV_LIB_BACK, 1u);
    }
    for (i = 0u; i < show_count && rc == CANOPUS_UI_OK; i++) {
        const char *sub = (i == s_pl.cur_index && (s_pl.playing || s_pl.paused))
            ? (s_pl.playing ? "正在播放" : "已暂停")
            : s_pl.tracks[i].path;
        rc = add_action(ctx, tree, 100u + i, s_pl.tracks[i].name, sub,
                        EV_TRACK_BASE + i, 1u);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc != CANOPUS_UI_OK) {
        ctx->ui->tree_abort(tree);
        return rc;
    }
    return ctx->ui->tree_commit(tree);
}

static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    uint32_t pos;
    uint8_t has_tracks = (s_pl.track_count > 0u) ? 1u : 0u;
    uint8_t can_seek = (s_pl.mp != 0 && (s_pl.playing || s_pl.paused)) ? 1u : 0u;
    const char *cur_name = has_tracks ? s_pl.tracks[s_pl.cur_index].name : "无音频文件";
    int32_t rc;

    if (ctx == 0 || ctx->ui == 0 || ui == 0) return -1;
    if (s_pl.ui_view == MP_VIEW_LIBRARY) {
        return render_library_ui(ctx, ui);
    }
    if (s_pl.ui_view == MP_VIEW_LYRICS) {
        return render_lyrics_ui(ctx, ui);
    }

    s_pl.ui_status_buf[0] = '\0';
    pos = 0u;
    if (s_pl.playing) {
        pos = mp_append_str(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf), "播放中 · ");
    } else if (s_pl.paused) {
        pos = mp_append_str(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf), "已暂停 · ");
    } else {
        pos = mp_append_str(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf), "已停止 · ");
    }
    pos = mp_append_str(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf),
                        mp_mode_label(s_pl.play_mode));
    if (s_pl.route != MP_ROUTE_NONE) {
        pos = mp_append_str(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf), " · ");
        pos = mp_append_str(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf),
                            mp_route_short(s_pl.route));
    }
    if (s_pl.last_rc < 0) {
        pos = mp_append_str(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf), " rc=");
        (void)mp_append_i32(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf), s_pl.last_rc);
    }

    s_pl.ui_prog_buf[0] = '\0';
    pos = 0u;
    pos = mp_append_mmss(s_pl.ui_prog_buf, pos, sizeof(s_pl.ui_prog_buf), s_pl.last_pos_ms);
    pos = mp_append_str(s_pl.ui_prog_buf, pos, sizeof(s_pl.ui_prog_buf), " / ");
    pos = mp_append_mmss(s_pl.ui_prog_buf, pos, sizeof(s_pl.ui_prog_buf), s_pl.last_dur_ms);
    if (has_tracks) {
        pos = mp_append_str(s_pl.ui_prog_buf, pos, sizeof(s_pl.ui_prog_buf), " (");
        pos = mp_append_u32(s_pl.ui_prog_buf, pos, sizeof(s_pl.ui_prog_buf), s_pl.cur_index + 1u);
        pos = mp_append_str(s_pl.ui_prog_buf, pos, sizeof(s_pl.ui_prog_buf), "/");
        pos = mp_append_u32(s_pl.ui_prog_buf, pos, sizeof(s_pl.ui_prog_buf), s_pl.track_count);
        (void)mp_append_str(s_pl.ui_prog_buf, pos, sizeof(s_pl.ui_prog_buf), ")");
    }

    s_pl.ui_vol_buf[0] = '\0';
    pos = 0u;
    pos = mp_append_u32(s_pl.ui_vol_buf, pos, sizeof(s_pl.ui_vol_buf), s_pl.vol_pct);
    pos = mp_append_str(s_pl.ui_vol_buf, pos, sizeof(s_pl.ui_vol_buf), "% (Q8 ");
    pos = mp_append_u32(s_pl.ui_vol_buf, pos, sizeof(s_pl.ui_vol_buf),
                        (uint32_t)k_vol_101_q8[s_pl.vol_pct]);
    (void)mp_append_str(s_pl.ui_vol_buf, pos, sizeof(s_pl.ui_vol_buf), "/256)");

    mp_format_main_lyric();

    s_pl.ui_mode_buf[0] = '\0';
    pos = mp_append_str(s_pl.ui_mode_buf, 0u, sizeof(s_pl.ui_mode_buf), "当前: ");
    pos = mp_append_str(s_pl.ui_mode_buf, pos, sizeof(s_pl.ui_mode_buf),
                        mp_mode_label(s_pl.play_mode));
    (void)mp_append_str(s_pl.ui_mode_buf, pos, sizeof(s_pl.ui_mode_buf), " (点此切换)");

    s_pl.ui_lib_sub[0] = '\0';
    pos = mp_append_str(s_pl.ui_lib_sub, 0u, sizeof(s_pl.ui_lib_sub), "共 ");
    pos = mp_append_u32(s_pl.ui_lib_sub, pos, sizeof(s_pl.ui_lib_sub), s_pl.track_count);
    (void)mp_append_str(s_pl.ui_lib_sub, pos, sizeof(s_pl.ui_lib_sub),
                        s_pl.has_user_tracks ? " 首本地歌曲" : " 首系统示例");

    s_pl.ui_lrc_sub[0] = '\0';
    if (s_lrc.count > 0u) {
        pos = mp_append_str(s_pl.ui_lrc_sub, 0u, sizeof(s_pl.ui_lrc_sub), "共 ");
        pos = mp_append_u32(s_pl.ui_lrc_sub, pos, sizeof(s_pl.ui_lrc_sub), (uint32_t)s_lrc.count);
        (void)mp_append_str(s_pl.ui_lrc_sub, pos, sizeof(s_pl.ui_lrc_sub), " 句 (点此查看)");
    } else {
        (void)mp_append_str(s_pl.ui_lrc_sub, 0u, sizeof(s_pl.ui_lrc_sub),
                            "放同名 .lrc 到 /data/music");
    }

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) return rc;

    /* 22 nodes total (strictly <= CANOPUS_UI_MAX_NODES=32) */
    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "音乐播放器", mp_strlen("音乐播放器")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "扬声器 · 256 档无极精调", mp_strlen("扬声器 · 256 档无极精调")
        };
        rc = ctx->ui->section(tree, 2u, &sec);
    }
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 3u, "当前曲目", cur_name);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 4u, "播放状态", s_pl.ui_status_buf);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 5u, "播放进度", s_pl.ui_prog_buf);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 6u, "100档音量", s_pl.ui_vol_buf);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 7u, "实时歌词", s_pl.ui_lrc_line_buf);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "播放控制", mp_strlen("播放控制")
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 11u,
                        s_pl.playing ? "暂停播放" : (s_pl.paused ? "继续播放" : "开始播放"),
                        "扬声器播放 / 暂停", EV_PLAY_PAUSE, has_tracks);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 12u, "同步歌词", s_pl.ui_lrc_sub, EV_OPEN_LYRICS, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 13u, "下一曲", "切换下一首音频", EV_NEXT, has_tracks);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 14u, "上一曲", "切换上一首音频", EV_PREV, has_tracks);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 15u, "选歌 / 曲库列表", s_pl.ui_lib_sub, EV_OPEN_LIB, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 16u, "快进 +15 秒", "跳转进度", EV_SEEK_FWD, can_seek);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 17u, "快退 -15 秒", "回退进度", EV_SEEK_BACK, can_seek);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 18u, "播放模式", s_pl.ui_mode_buf, EV_CYCLE_MODE, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 19u, "音量 +1% (精调)", "逐级 Q8 增益", EV_VOL_UP1, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 20u, "音量 -1% (精调)", "逐级 Q8 增益", EV_VOL_DOWN1, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 21u, "音量 +10%", "快速调大", EV_VOL_UP10, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 22u, "音量 -10%", "快速调小", EV_VOL_DOWN10, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 23u, "刷新播放进度", "读取当前时间", EV_REFRESH_POS, can_seek);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 24u, "停止并释放", "关闭扬声器会话", EV_STOP, 1u);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc != CANOPUS_UI_OK) {
        ctx->ui->tree_abort(tree);
        return rc;
    }
    return ctx->ui->tree_commit(tree);
}

static int32_t ui_on_open(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    s_pl.ctx = ctx;
    s_pl.ui_ctx = ui;
    s_pl.ui_open = 1u;
    s_pl.ui_view = MP_VIEW_MAIN;
    s_pl.ui_last_sec = 0xFFFFFFFFu;
    s_pl.island_dismissed = 0u;
    mp_clear_island(ctx);
    if (s_pl.track_count == 0u) {
        mp_scan_library();
    }
    if (s_pl.track_count > 0u && s_pl.lrc_track_idx != s_pl.cur_index) {
        mp_load_lyrics_for_index(ctx, s_pl.cur_index);
    }
    if (s_pl.playing || s_pl.paused) {
        mp_poll_progress();
        s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
        s_pl.ui_last_sec = s_pl.last_pos_ms / 1000u;
    }
    return render_ui(ctx, ui);
}

static int32_t ui_on_event(const struct canopus_context_v1 *ctx,
                           struct canopus_ui_context_v1 *ui,
                           const struct canopus_ui_event_v1 *event, void *user_data)
{
    (void)user_data;
    if (event == 0) return CANOPUS_UI_ERR_ARGUMENT;
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) {
        return CANOPUS_UI_OK;
    }

    s_pl.ctx = ctx;
    s_pl.ui_ctx = ui;

    if (event->event_id >= EV_TRACK_BASE &&
        event->event_id < EV_TRACK_BASE + MP_MAX_TRACKS) {
        uint32_t idx = event->event_id - EV_TRACK_BASE;
        if (idx < s_pl.track_count) {
            (void)mp_play_index(idx);
            s_pl.ui_view = MP_VIEW_MAIN;
        }
        return render_ui(ctx, ui);
    }

    switch (event->event_id) {
    case EV_PLAY_PAUSE:
        mp_toggle_play_pause();
        break;
    case EV_NEXT:
        if (s_pl.track_count > 0u) {
            (void)mp_play_index((s_pl.cur_index + 1u) % s_pl.track_count);
        }
        break;
    case EV_PREV:
        if (s_pl.track_count > 0u) {
            uint32_t prev = (s_pl.cur_index == 0u) ? (s_pl.track_count - 1u) : (s_pl.cur_index - 1u);
            (void)mp_play_index(prev);
        }
        break;
    case EV_SEEK_FWD:
        mp_seek_delta((int32_t)MP_SEEK_STEP_MS);
        break;
    case EV_SEEK_BACK:
        mp_seek_delta(-(int32_t)MP_SEEK_STEP_MS);
        break;
    case EV_CYCLE_MODE:
        s_pl.play_mode = (uint8_t)((s_pl.play_mode + 1u) % MP_MODE_COUNT);
        s_pl.cfg_dirty = 1u;
        break;
    case EV_STOP:
        mp_stop_and_close();
        if (s_pl.cfg_dirty) {
            mp_save_cfg(ctx);
            s_pl.cfg_dirty = 0u;
        }
        s_pl.last_rc = 0;
        break;
    case EV_VOL_UP1:
        if (s_pl.vol_pct < 100u) s_pl.vol_pct++;
        mp_apply_volume();
        s_pl.cfg_dirty = 1u;
        break;
    case EV_VOL_DOWN1:
        if (s_pl.vol_pct > 0u) s_pl.vol_pct--;
        mp_apply_volume();
        s_pl.cfg_dirty = 1u;
        break;
    case EV_VOL_UP10:
        s_pl.vol_pct = (s_pl.vol_pct + 10u > 100u) ? 100u : (uint8_t)(s_pl.vol_pct + 10u);
        mp_apply_volume();
        s_pl.cfg_dirty = 1u;
        break;
    case EV_VOL_DOWN10:
        s_pl.vol_pct = (s_pl.vol_pct < 10u) ? 0u : (uint8_t)(s_pl.vol_pct - 10u);
        mp_apply_volume();
        s_pl.cfg_dirty = 1u;
        break;
    case EV_REFRESH_POS:
        mp_poll_progress();
        s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
        s_pl.ui_last_sec = s_pl.last_pos_ms / 1000u;
        break;
    case EV_OPEN_LIB:
        mp_scan_library();
        s_pl.ui_view = MP_VIEW_LIBRARY;
        break;
    case EV_RESCAN_LIB:
        mp_scan_library();
        if (s_pl.track_count > 0u) {
            mp_load_lyrics_for_index(ctx, s_pl.cur_index);
        }
        break;
    case EV_LIB_BACK:
    case EV_LYRICS_BACK:
        s_pl.ui_view = MP_VIEW_MAIN;
        break;
    case EV_OPEN_LYRICS:
        if (s_pl.track_count > 0u && s_pl.lrc_track_idx != s_pl.cur_index) {
            mp_load_lyrics_for_index(ctx, s_pl.cur_index);
        }
        if (s_pl.playing || s_pl.paused) {
            mp_poll_progress();
            s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
            s_pl.ui_last_sec = s_pl.last_pos_ms / 1000u;
        }
        s_pl.ui_view = MP_VIEW_LYRICS;
        break;
    default:
        return CANOPUS_UI_ERR_ARGUMENT;
    }

    return render_ui(ctx, ui);
}

static int32_t ui_on_back(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    if (s_pl.ui_view == MP_VIEW_LIBRARY || s_pl.ui_view == MP_VIEW_LYRICS) {
        s_pl.ui_view = MP_VIEW_MAIN;
        (void)render_ui(ctx, ui);
        return 0;
    }
    return 1;
}

static void ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)user_data;
    if (s_pl.cfg_dirty) {
        mp_save_cfg(ctx);
        s_pl.cfg_dirty = 0u;
    }
    s_pl.ui_open = 0u;
    s_pl.ui_view = MP_VIEW_MAIN;
    s_pl.ui_ctx = 0;
    if (s_pl.playing || s_pl.paused) {
        s_pl.island_dismissed = 0u;
        mp_poll_progress();
        s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
        mp_sync_island(ctx, 1);
    }
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "音乐播放器",
    ui_on_open,
    ui_on_event,
    ui_on_back,
    ui_on_close,
    0, 0u, 0, 0,
};

/* ---- Module lifecycle ---- */

static int32_t mod_prepare(const struct canopus_context_v1 *ctx)
{
    if (!s_pl.inited) {
        s_pl.vol_pct = 80u;
        s_pl.vol_readback_pct = -1;
        s_pl.play_mode = MP_MODE_LOOP_ALL;
        s_pl.poll_timer_id = -1;
        s_pl.fg_timer_id = -1;
        s_pl.ui_last_sec = 0xFFFFFFFFu;
        s_pl.lrc_track_idx = 0xFFFFFFFFu;
        s_pl.island_last_prog = -2;
        s_pl.island_last_lrc_idx = -2;
        s_pl.island_last_track_idx = 0xFFFFFFFFu;
        s_pl.island_last_sec = 0xFFFFFFFFu;
        s_pl.inited = 1u;
    }
    s_pl.ctx = ctx;
    return 0;
}

static int32_t mod_activate(const struct canopus_context_v1 *ctx)
{
    (void)mod_prepare(ctx);
    mp_load_cfg(ctx);
    mp_scan_library();
    mp_start_poll_timer(ctx);
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, &s_ui_entry);
    }
    if (ctx != 0 && ctx->connect != 0 && ctx->connect->listen != 0) {
        (void)ctx->connect->listen(ctx, mp_on_connect_msg, 0);
    }
    return 0;
}

static int32_t mod_deactivate(const struct canopus_context_v1 *ctx)
{
    mp_stop_poll_timer(ctx);
    mp_clear_island(ctx);
    mp_stop_and_close();
    if (ctx != 0 && ctx->connect != 0 && ctx->connect->listen != 0) {
        (void)ctx->connect->listen(ctx, 0, 0);
    }
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, 0);
    }
    return 0;
}

static int32_t mod_stop(const struct canopus_context_v1 *ctx)
{
    return mod_deactivate(ctx);
}

static int32_t mod_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

static const struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    MP_MODULE_ID,
    MP_MODULE_VERSION,
    "o65m-music-player",
    CANOPUS_TARGET_ID,
    mod_prepare,
    mod_activate,
    mod_deactivate,
    mod_stop,
    mod_query,
    0,
    0,
};

CANOPUS_MODULE_ENTRY(s_descriptor)

#endif /* !MP_HOST_TEST */
