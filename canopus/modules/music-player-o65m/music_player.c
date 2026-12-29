/*
 * music_player.c (v1.3.4) — Native Speaker Music Player for REDMI Watch 5 eSIM (o65m)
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
 *     with background-safe auto-next timer,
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
#define MP_MODULE_VERSION  "1.3.4"
#define MP_CFG_FILE        "player_cfg.bin"
#define MP_SYNC_CFG_FILE   "sync_url.txt"
#define MP_SYNC_TMP_PATH   "/data/canopus/mp_sync.tmp"
#define MP_SYNC_DEFAULT_URL "http://127.0.0.1:8768"

#define MP_MAX_TRACKS      96u
#define MP_LIB_PAGE_SIZE   7u
#define MP_SYNC_QUEUE_MAX  48u
#define MP_NAME_MAX        64u
#define MP_PATH_MAX        128u
#define MP_URL_MAX         160u
#define MP_TAG_MAX         64u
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


#ifndef FW_NUTTX_OPEN
#define FW_NUTTX_OPEN           0x60b75ffdu
#endif
#ifndef FW_NUTTX_READ
#define FW_NUTTX_READ           0x60b766cdu
#endif
#ifndef FW_NUTTX_LSEEK
#define FW_NUTTX_LSEEK          0x60b75aa9u
#endif
#ifndef FW_NUTTX_CLOSE
#define FW_NUTTX_CLOSE          0x60b728b5u
#endif
#ifndef FW_NUTTX_UNLINK
#define FW_NUTTX_UNLINK         0x60b778c5u
#endif
#ifndef FW_NUTTX_MKDIR
#define FW_NUTTX_MKDIR          0x60b75b75u
#endif
#define FW_NUTTX_OPENDIR        0x605f5d05u
#define FW_NUTTX_READDIR        0x605f5d6du
#define FW_NUTTX_CLOSEDIR       0x605f5d41u

#define FW_TASK_CREATE          0x605c8811u
#define FW_WAITPID              0x605c569du
#define FW_CURL_MAIN            0x60769255u

/* Verified A2DP connection state byte (vela_ap.bin @ 0x609fb2cc: 2=connected, 0=disconnected) */
#define FW_A2DP_STATE_ADDR      0x61b8a25au

/* Verified LVGL v9 Thumb-2 addresses for full-screen player overlay */
#define FW_LV_LAYER_TOP                0x609b91d9u
#define FW_LV_OBJ_CREATE               0x609ae2b9u
#define FW_LV_OBJ_DELETE               0x609b6d41u
#define FW_LV_OBJ_SET_SIZE             0x609af875u
#define FW_LV_OBJ_ALIGN                0x609afaadu
#define FW_LV_OBJ_ADD_FLAG             0x609ae2d9u
#define FW_LV_OBJ_CLEAR_FLAG           0x609ae385u
#define FW_LV_OBJ_ADD_EVENT_CB         0x609af391u
#define FW_LV_OBJ_SET_LOCAL_STYLE_PROP 0x609b53b1u
#define FW_LV_OBJ_REMOVE_STYLE_ALL     0x609b50d1u
#define FW_LV_OBJ_GET_SCROLL_Y         0x609b22f5u
#define FW_LV_OBJ_SCROLL_TO_Y          0x609b375du
#ifndef FW_LV_LABEL_CREATE
#define FW_LV_LABEL_CREATE             0x60aa3509u
#endif
#ifndef FW_LV_LABEL_SET_TEXT
#define FW_LV_LABEL_SET_TEXT           0x60aa40b5u
#endif
#ifndef FW_LV_LABEL_SET_LONG_MODE
#define FW_LV_LABEL_SET_LONG_MODE      0x60aa41d1u
#endif
#ifndef FW_LV_EVENT_GET_CODE
#define FW_LV_EVENT_GET_CODE           0x60a5d931u
#endif
#ifndef FW_LV_EVENT_GET_INDEV
#define FW_LV_EVENT_GET_INDEV          0x609af4b1u
#endif
#ifndef FW_LV_INDEV_GET_POINT
#define FW_LV_INDEV_GET_POINT          0x60a0a9b5u
#endif
#ifndef FW_LVX_STYLE_APPLY
#define FW_LVX_STYLE_APPLY             0x60b4a5bdu
#endif
#define MP_STYLE_CJK_24                0x61ba5290u
#define MP_STYLE_CJK_28                0x61ba5404u
#define MP_STYLE_CJK_32                0x61ba52c0u

#define MP_LV_SCREEN_W          432
#define MP_LV_SCREEN_H          514
#define MP_LV_ALIGN_TOP_LEFT    1u
#define MP_LV_ALIGN_TOP_MID     2u
#define MP_LV_ALIGN_TOP_RIGHT   3u
#define MP_LV_ALIGN_BOTTOM_MID  5u
#define MP_LV_ALIGN_LEFT_MID    7u
#define MP_LV_ALIGN_RIGHT_MID   8u
#define MP_LV_ALIGN_CENTER      9u
#define MP_LV_FLAG_HIDDEN       1u
#define MP_LV_FLAG_CLICKABLE    (1u << 1)
#define MP_LV_FLAG_SCROLLABLE   (1u << 4)
#define MP_LV_EVENT_PRESSED     1u
#define MP_LV_EVENT_CLICKED     7u
#define MP_LV_EVENT_RELEASED    8u
#define MP_LV_EVENT_SCROLL      12u
#define MP_LV_STYLE_WIDTH       1u
#define MP_LV_STYLE_RADIUS      12u
#define MP_LV_STYLE_BG_COLOR    28u
#define MP_LV_STYLE_BG_OPA      29u
#define MP_LV_STYLE_TEXT_COLOR  88u
#define MP_LV_STYLE_TEXT_ALIGN  94u
#define MP_LV_TEXT_ALIGN_CENTER 2u
#define MP_LV_LABEL_LONG_WRAP   0u

#define MP_NUTTX_O_RDONLY       0x0001
#define MP_NUTTX_SEEK_END       2
#define MP_NUTTX_WNOHANG        1
#define MP_CURL_TASK_PRIO       60
#define MP_CURL_TASK_STACK      20480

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
typedef int   (*fn_nuttx_open_t)(const char *path, int oflag, ...);
typedef int   (*fn_nuttx_read_t)(int fd, void *buf, uint32_t nbytes);
typedef int64_t (*fn_nuttx_lseek_t)(int fd, int64_t offset, int whence);
typedef int   (*fn_nuttx_close_t)(int fd);
typedef int   (*fn_nuttx_unlink_t)(const char *path);
typedef int   (*fn_nuttx_mkdir_t)(const char *path, uint32_t mode);
typedef void *(*fn_nuttx_opendir_t)(const char *name);
typedef void *(*fn_nuttx_readdir_t)(void *dirp);
typedef int   (*fn_nuttx_closedir_t)(void *dirp);
typedef int   (*fn_mp_main_t)(int argc, char *argv[]);
typedef int   (*fn_task_create_t)(const char *name, int priority, int stack_size,
                                  fn_mp_main_t entry, char *const argv[]);
typedef int   (*fn_waitpid_t)(int pid, int *status, int options);

typedef void *(*fn_lv_layer_top_t)(void *disp);
typedef void *(*fn_lv_obj_create_t)(void *parent, const void *copy);
typedef void  (*fn_lv_obj_delete_t)(void *obj);
typedef void  (*fn_lv_obj_set_size_t)(void *obj, int32_t w, int32_t h);
typedef void  (*fn_lv_obj_align_t)(void *obj, uint32_t align, int32_t x, int32_t y);
typedef void  (*fn_lv_obj_flag_t)(void *obj, uint32_t flag);
typedef void  (*fn_lv_obj_add_event_cb_t)(void *obj, void (*cb)(void *), uint32_t filter, void *ud);
typedef void  (*fn_lv_obj_set_local_style_prop_t)(void *obj, uint32_t prop, uint32_t val, uint32_t sel);
typedef void  (*fn_lv_obj_remove_style_all_t)(void *obj);
typedef int32_t (*fn_lv_obj_get_scroll_y_t)(const void *obj);
typedef void  (*fn_lv_obj_scroll_to_y_t)(void *obj, int32_t y, uint32_t anim_en);
typedef void *(*fn_lv_label_create_t)(void *parent, const void *copy);
typedef void  (*fn_lv_label_set_text_t)(void *label, const char *text);
typedef void  (*fn_lv_label_set_long_mode_t)(void *label, uint32_t mode);
typedef uint32_t (*fn_lv_event_get_code_t)(void *ev);
typedef void *(*fn_lv_event_get_indev_t)(void *ev);
typedef void  (*fn_lv_indev_get_point_t)(const void *indev, int32_t *pt);
typedef void  (*fn_lvx_style_apply_t)(void *obj, const void *style, uint32_t opa, uint32_t sel);

struct o65m_dirent {
    uint8_t d_type;
    char    d_name[1];
};

enum {
    MP_VIEW_MAIN    = 0u,
    MP_VIEW_LIBRARY = 1u,
    MP_VIEW_LYRICS  = 2u,
    MP_VIEW_SYNC    = 3u,
};

enum {
    MP_MODE_LOOP_ALL = 0u,
    MP_MODE_LOOP_ONE = 1u,
    MP_MODE_SHUFFLE  = 2u,
    MP_MODE_ONCE     = 3u,
    MP_MODE_COUNT    = 4u,
};

enum {
    MP_ROUTE_NONE     = 0u,
    MP_ROUTE_INMEDIA1 = 1u, /* amovie_async@InMedia1 -> Q8 af_volume -> VolMedia1 -> pcm0p */
    MP_ROUTE_SPORT    = 2u, /* Sport (InSport)      -> Q8 af_volume -> VolSport  -> pcm0p */
    MP_ROUTE_OFFLOAD  = 3u, /* Music (InMedia0)     -> compress0p (11-step DSP fallback)  */
};

enum {
    EV_PLAY_PAUSE       = 1u,
    EV_PREV             = 2u,
    EV_NEXT             = 3u,
    EV_SEEK_FWD         = 4u,
    EV_SEEK_BACK        = 5u,
    EV_CYCLE_MODE       = 6u,
    EV_STOP             = 7u,
    EV_VOL_UP1          = 8u,
    EV_VOL_DOWN1        = 9u,
    EV_VOL_UP10         = 10u,
    EV_VOL_DOWN10       = 11u,
    EV_REFRESH_POS      = 12u,
    EV_OPEN_LIB         = 13u,
    EV_RESCAN_LIB       = 14u,
    EV_LIB_BACK         = 15u,
    EV_OPEN_LYRICS      = 16u,
    EV_LYRICS_BACK      = 17u,
    EV_OPEN_FULLSCREEN  = 18u,
    EV_CYCLE_SLEEP      = 19u,
    EV_LIB_PREV_PAGE    = 20u,
    EV_LIB_NEXT_PAGE    = 21u,
    EV_OPEN_SYNC        = 22u,
    EV_SYNC_START       = 23u,
    EV_SYNC_SUBNET      = 24u,
    EV_SYNC_OCT_P100    = 25u,
    EV_SYNC_OCT_P10     = 26u,
    EV_SYNC_OCT_P1      = 27u,
    EV_SYNC_OCT_M10     = 28u,
    EV_SYNC_OCT_M1      = 29u,
    EV_SYNC_BACK        = 30u,
    EV_TRACK_BASE       = 100u, /* 100 .. 100 + MP_MAX_TRACKS - 1 */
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
#define MP_CFG_MAGIC    0x4d503031u /* "MP01" */
#define MP_CFG_MAGIC_V2 0x4d503032u /* "MP02" */

struct mp_cfg_disk_v2 {
    uint32_t magic;
    uint8_t  vol_pct;
    uint8_t  play_mode;
    uint16_t reserved;
    uint32_t last_pos_ms;
    char     last_track_name[MP_NAME_MAX];
};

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
    if (i < e && out > 0u && (((uint8_t)src[i] & 0xC0u) == 0x80u)) {
        while (out > 0u && (((uint8_t)dst[out - 1u] & 0xC0u) == 0x80u)) {
            out--;
        }
        if (out > 0u && ((uint8_t)dst[out - 1u] >= 0xC0u)) {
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

static int mp_is_syncable_file(const char *name)
{
    return mp_is_audio_file(name) ||
           (name != 0 && name[0] != '\0' && name[0] != '.' && mp_ends_with_ci(name, ".lrc"));
}

/* xorshift32 shuffle picker: never repeats cur_index when count > 1. */
static uint32_t mp_pick_shuffle_index(uint32_t cur_index, uint32_t count, uint32_t *rng_state)
{
    uint32_t x;
    uint32_t next;
    if (count <= 1u) return 0u;
    x = (rng_state != 0 && *rng_state != 0u) ? *rng_state : 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    if (rng_state != 0) *rng_state = x;
    next = x % count;
    if (next == cur_index) {
        next = (next + 1u) % count;
    }
    return next;
}

/* RFC 3986 percent-encoder for UTF-8 filenames in HTTP sync URLs. */
static uint32_t mp_url_encode(const char *src, char *dst, uint32_t cap)
{
    static const char k_hex[] = "0123456789ABCDEF";
    uint32_t i = 0u;
    uint32_t pos = 0u;
    if (dst == 0 || cap == 0u) return 0u;
    dst[0] = '\0';
    if (src == 0) return 0u;
    while (src[i] != '\0' && pos + 1u < cap) {
        uint8_t c = (uint8_t)src[i++];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[pos++] = (char)c;
        } else {
            if (pos + 4u > cap) break;
            dst[pos++] = '%';
            dst[pos++] = k_hex[(c >> 4) & 0x0Fu];
            dst[pos++] = k_hex[c & 0x0Fu];
        }
    }
    dst[pos] = '\0';
    return pos;
}

/* Parse `<size>\t<filename>` manifest line with strict path-traversal rejection. */
static int mp_parse_sync_manifest_line(const char *line, uint32_t len,
                                       uint32_t *size_out, char *name_out, uint32_t name_cap)
{
    uint32_t i = 0u;
    uint32_t sz = 0u;
    uint32_t digits = 0u;
    uint32_t npos = 0u;
    uint32_t nstart;
    uint32_t nend;

    if (line == 0 || name_out == 0 || name_cap == 0u) return 0;
    name_out[0] = '\0';
    if (size_out != 0) *size_out = 0u;

    while (i < len && mp_is_digit(line[i])) {
        sz = sz * 10u + (uint32_t)(line[i] - '0');
        digits++;
        i++;
    }
    if (digits == 0u || i >= len || line[i] != '\t') return 0;
    i++;
    nstart = i;
    nend = len;
    while (nend > nstart && (line[nend - 1u] == '\r' || line[nend - 1u] == '\n' ||
                             line[nend - 1u] == ' ' || line[nend - 1u] == '\t')) {
        nend--;
    }
    if (nend <= nstart || (nend - nstart) >= name_cap) return 0;

    for (i = nstart; i < nend; i++) {
        char c = line[i];
        if (c == '/' || c == '\\' || (uint8_t)c < 32u || (uint8_t)c == 127u) return 0;
        if (c == '.' && i + 1u < nend && line[i + 1u] == '.') return 0;
        name_out[npos++] = c;
    }
    name_out[npos] = '\0';
    if (!mp_is_syncable_file(name_out)) {
        name_out[0] = '\0';
        return 0;
    }
    if (size_out != 0) *size_out = sz;
    return 1;
}

/* Emit a Unicode codepoint as UTF-8 into dst (zero libc). */
static uint32_t mp_emit_utf8(char *dst, uint32_t pos, uint32_t cap, uint32_t cp)
{
    if (cp == 0u || cp < 0x20u || cp == 0x7Fu) return pos;
    if (cp < 0x80u) {
        if (pos + 2u <= cap) dst[pos++] = (char)cp;
    } else if (cp < 0x800u) {
        if (pos + 3u <= cap) {
            dst[pos++] = (char)(0xC0u | (cp >> 6));
            dst[pos++] = (char)(0x80u | (cp & 0x3Fu));
        }
    } else if (cp < 0x10000u) {
        if (pos + 4u <= cap) {
            dst[pos++] = (char)(0xE0u | (cp >> 12));
            dst[pos++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            dst[pos++] = (char)(0x80u | (cp & 0x3Fu));
        }
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static uint32_t mp_copy_id3_text(const uint8_t *p, uint32_t len, char *out, uint32_t cap)
{
    uint8_t enc;
    uint32_t i;
    uint32_t pos = 0u;
    if (out == 0 || cap == 0u) return 0u;
    out[0] = '\0';
    if (p == 0 || len < 2u) return 0u;
    enc = p[0];
    p++;
    len--;
    if (enc == 0u) { /* ISO-8859-1 */
        for (i = 0u; i < len && p[i] != 0u && pos + 1u < cap; i++) {
            pos = mp_emit_utf8(out, pos, cap, (uint32_t)p[i]);
        }
    } else if (enc == 1u || enc == 2u) { /* UTF-16 (with/without BOM) */
        int be = (enc == 2u);
        i = 0u;
        if (enc == 1u && len >= 2u) {
            if (p[0] == 0xFFu && p[1] == 0xFEu) { be = 0; i = 2u; }
            else if (p[0] == 0xFEu && p[1] == 0xFFu) { be = 1; i = 2u; }
        }
        while (i + 1u < len && pos + 1u < cap) {
            uint32_t u = be ? (((uint32_t)p[i] << 8) | p[i + 1u])
                            : (((uint32_t)p[i + 1u] << 8) | p[i]);
            i += 2u;
            if (u == 0u) break;
            if (u >= 0xD800u && u <= 0xDBFFu && i + 1u < len) {
                i += 2u; /* skip surrogate pair for compact BMP tag display */
                continue;
            }
            pos = mp_emit_utf8(out, pos, cap, u);
        }
    } else if (enc == 3u) { /* UTF-8 */
        uint32_t take = 0u;
        while (take < len && p[take] != 0u && p[take] != '\r' && p[take] != '\n') take++;
        pos = mp_append_utf8_trunc(out, 0u, cap, (const char *)p, take, cap - 1u);
    }
    return pos;
}

static uint32_t mp_read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static uint32_t mp_read_le32(const uint8_t *p)
{
    return ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[1] << 8)  | (uint32_t)p[0];
}

static uint32_t mp_read_synchsafe32(const uint8_t *p)
{
    return (((uint32_t)(p[0] & 0x7Fu)) << 21) | (((uint32_t)(p[1] & 0x7Fu)) << 14) |
           (((uint32_t)(p[2] & 0x7Fu)) << 7)  | ((uint32_t)(p[3] & 0x7Fu));
}

/*
 * Zero-libc bounded audio tag parser:
 *   - ID3v2.3 / ID3v2.4: TIT2 (title), TPE1 (artist)
 *   - FLAC VORBIS_COMMENT: TITLE=, ARTIST=
 */
static int mp_parse_audio_tags(const uint8_t *buf, uint32_t len,
                               char *title_out, uint32_t title_cap,
                               char *artist_out, uint32_t artist_cap)
{
    int found = 0;
    if (title_out != 0 && title_cap > 0u) title_out[0] = '\0';
    if (artist_out != 0 && artist_cap > 0u) artist_out[0] = '\0';
    if (buf == 0 || len < 10u) return 0;

    if (buf[0] == 'I' && buf[1] == 'D' && buf[2] == '3' &&
        (buf[3] == 3u || buf[3] == 4u)) {
        uint8_t ver = buf[3];
        uint8_t flags = buf[5];
        uint32_t tag_sz = mp_read_synchsafe32(buf + 6);
        uint32_t end = 10u + tag_sz;
        uint32_t off = 10u;
        if (end > len) end = len;
        if (flags & 0x40u) { /* skip extended header */
            uint32_t ex;
            if (end - off < 4u) return 0;
            if (ver == 4u) {
                ex = mp_read_synchsafe32(buf + off);
            } else {
                uint32_t raw_ex = mp_read_be32(buf + off);
                if (raw_ex > 0xFFFFFFFFu - 4u) return 0;
                ex = 4u + raw_ex;
            }
            if (ex > end - off) return 0;
            off += ex;
        }
        while (end - off >= 10u) {
            uint32_t fsz;
            if (buf[off] == 0u) break; /* padding */
            fsz = (ver == 4u) ? mp_read_synchsafe32(buf + off + 4u) : mp_read_be32(buf + off + 4u);
            if (fsz == 0u || fsz > end - (off + 10u)) break;
            if (buf[off] == 'T' && buf[off + 1u] == 'I' && buf[off + 2u] == 'T' && buf[off + 3u] == '2') {
                if (title_out != 0 && title_cap > 0u &&
                    mp_copy_id3_text(buf + off + 10u, fsz, title_out, title_cap) > 0u) {
                    found = 1;
                }
            } else if (buf[off] == 'T' && buf[off + 1u] == 'P' && buf[off + 2u] == 'E' && buf[off + 3u] == '1') {
                if (artist_out != 0 && artist_cap > 0u &&
                    mp_copy_id3_text(buf + off + 10u, fsz, artist_out, artist_cap) > 0u) {
                    found = 1;
                }
            }
            off += 10u + fsz;
            if (title_out != 0 && title_out[0] != '\0' &&
                artist_out != 0 && artist_out[0] != '\0') {
                break;
            }
        }
        return found;
    }

    if (buf[0] == 'f' && buf[1] == 'L' && buf[2] == 'a' && buf[3] == 'C') {
        uint32_t off = 4u;
        while (off + 4u <= len) {
            uint8_t is_last = (buf[off] & 0x80u) != 0u;
            uint8_t btype = buf[off] & 0x7Fu;
            uint32_t bsz = ((uint32_t)buf[off + 1u] << 16) |
                           ((uint32_t)buf[off + 2u] << 8)  |
                           (uint32_t)buf[off + 3u];
            off += 4u;
            if (off + bsz > len) break;
            if (btype == 4u && bsz >= 8u) { /* VORBIS_COMMENT */
                uint32_t p = off;
                uint32_t bend = off + bsz;
                uint32_t vlen = mp_read_le32(buf + p);
                uint32_t count;
                uint32_t k;
                p += 4u;
                if (bend - p < 4u || vlen > bend - p - 4u) break;
                p += vlen;
                count = mp_read_le32(buf + p);
                p += 4u;
                for (k = 0u; k < count && bend - p >= 4u; k++) {
                    uint32_t clen = mp_read_le32(buf + p);
                    const char *cs;
                    p += 4u;
                    if (clen > bend - p) break;
                    cs = (const char *)(buf + p);
                    if (clen > 6u && mp_ascii_eq_ci_n(cs, "TITLE=", 6u) &&
                        title_out != 0 && title_cap > 0u) {
                        (void)mp_append_utf8_trunc(title_out, 0u, title_cap, cs + 6u, clen - 6u, title_cap - 1u);
                        found = 1;
                    } else if (clen > 7u && mp_ascii_eq_ci_n(cs, "ARTIST=", 7u) &&
                               artist_out != 0 && artist_cap > 0u) {
                        (void)mp_append_utf8_trunc(artist_out, 0u, artist_cap, cs + 7u, clen - 7u, artist_cap - 1u);
                        found = 1;
                    }
                    p += clen;
                }
                break;
            }
            off += bsz;
            if (is_last) break;
        }
        return found;
    }

    return 0;
}

#ifndef MP_HOST_TEST

static struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;
    const o65m_mvg_api_v1_t         *mvg_api;
    uint8_t  inited;
    uint8_t  mvg_checked;
    uint8_t  ui_open;
    uint8_t  ui_view;

    /* Persistent mediad handle & route */
    void    *mp;
    uint8_t  route;
    uint8_t  playing;
    uint8_t  paused;
    uint8_t  play_mode;
    uint8_t  vol_pct;
    uint8_t  core_last_vol;
    uint8_t  cfg_dirty;
    int32_t  vol_readback_pct;
    int      last_rc;
    volatile int     last_event;
    volatile int     last_ret;
    volatile uint8_t need_auto_next;

    uint8_t  shutting_down;
    int32_t  poll_timer_id;
    int32_t  fg_timer_id;
    uint32_t last_pos_ms;
    uint32_t last_dur_ms;
    uint32_t ui_last_sec;
    uint32_t lrc_track_idx;
    uint32_t shuffle_rng;
    uint32_t lib_page;

    /* Resume playback, sleep timer & Bluetooth A2DP auto-pause */
    uint8_t  resume_pending;
    uint32_t resume_pos_ms;
    char     resume_name[MP_NAME_MAX];
    uint8_t  sleep_preset_idx; /* 0=off, 1=15m, 2=30m, 3=60m */
    uint32_t sleep_end_ms;
    uint8_t  last_a2dp_state;
    uint8_t  bt_auto_paused;

    /* Parsed metadata tags for current track */
    char     cur_tag_title[MP_TAG_MAX];
    char     cur_tag_artist[MP_TAG_MAX];

    /* Super Island (o65m_core) background takeover state */
    uint32_t island_pill_id;
    uint8_t  island_dismissed;
    volatile uint8_t island_dirty;
    uint8_t  island_last_playing;
    int32_t  island_last_prog;
    int32_t  island_last_lrc_idx;
    uint32_t island_last_track_idx;
    uint32_t island_last_sec;
    uint8_t  island_last_vol;

    /* Full-screen native LVGL player overlay */
    uint8_t  fs_open;
    uint8_t  fs_close_pending;
    uint8_t  fs_syncing_scroll;
    uint8_t  fs_touch_active;
    int32_t  fs_touch_x;
    int32_t  fs_touch_y;
    void    *fs_root;
    void    *fs_title_lbl;
    void    *fs_sub_lbl;
    void    *fs_lrc_prev_lbl;
    void    *fs_lrc_cur_lbl;
    void    *fs_lrc_next_lbl;
    void    *fs_prog_fill;
    void    *fs_pos_lbl;
    void    *fs_dur_lbl;
    void    *fs_vol_wheel;
    void    *fs_vol_fill;
    void    *fs_vol_lbl;
    void    *fs_mode_lbl;
    void    *fs_play_lbl;
    void    *fs_sleep_lbl;

    /* WatchMusic HTTP sync state (bt-net / LAN curl_main) */
    uint8_t  sync_active;
    uint8_t  sync_phase; /* 0=idle, 1=manifest, 2=file, 3=cooldown */
    uint8_t  sync_need_rescan;
    int      sync_pid;
    uint32_t sync_total;
    uint32_t sync_idx;
    uint32_t sync_ok;
    uint32_t sync_fail;
    uint32_t sync_skip;
    uint8_t  sync_subnet_idx;
    uint8_t  sync_last_oct;
    char     sync_base_url[MP_URL_MAX];
    char     sync_queue[MP_SYNC_QUEUE_MAX][MP_NAME_MAX];
    char     sync_dst_path[MP_PATH_MAX];
    char     sync_url_buf[MP_URL_MAX + MP_NAME_MAX * 3u];
    char     sync_enc_buf[MP_NAME_MAX * 3u];
    char     sync_status_buf[96];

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
    char     ui_sleep_buf[48];
    char     ui_lib_sub[48];
    char     ui_lrc_sub[56];
    char     ui_lrc_line_buf[96];
    char     ui_lrc_hdr_buf[96];
    char     ui_lrc_rows[5][96];
    char     island_title_buf[64];
    char     island_compact_buf[64];
    char     island_sub_buf[128];
    char     fs_title_buf[64];
    char     fs_sub_buf[96];
    char     fs_lrc_prev_buf[96];
    char     fs_lrc_cur_buf[128];
    char     fs_lrc_next_buf[96];
    char     fs_pos_buf[16];
    char     fs_dur_buf[16];
    char     fs_vol_buf[24];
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
#ifdef CANOPUS_HOST
    (void)handle;
    (void)f32_bits;
    return -1;
#else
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
#endif
}

/*
 * Set the downstream serial policy volume filter (`VolMedia1` / `VolSport`)
 * temporarily to unity gain (`1.0`, 0 dB headroom) without altering persistent
 * `persist.media.MediaVolume`, so `media_player_set_volume()` drives the full
 * 256-step Q8 range on Filter #1 (`volume=precision=fixed`).
 */
static void mp_fs_sync_vol_ui(void);
static void mp_sync_timers(const struct canopus_context_v1 *ctx);
static uint32_t mp_now_ms(const struct canopus_context_v1 *ctx);

static const o65m_mvg_api_v1_t *mp_get_mvg_api(const struct canopus_context_v1 *ctx)
{
    if (s_pl.mvg_api != 0 &&
        s_pl.mvg_api->magic == O65M_MVG_ABI_MAGIC &&
        s_pl.mvg_api->version == O65M_MVG_ABI_VERSION) {
        return s_pl.mvg_api;
    }
    /* Cache misses too. Retry on the next page open or activation. */
    if (!s_pl.mvg_api && s_pl.mvg_checked) return 0;
    s_pl.mvg_checked = 1u;
    s_pl.mvg_api = o65m_mvg_discover_api(ctx);
    return s_pl.mvg_api;
}

static void mp_apply_unity_filter_gain(void)
{
    const o65m_mvg_api_v1_t *mvg = mp_get_mvg_api(s_pl.ctx);
    if (mvg != 0 && o65m_mvg_has_media_volume(mvg)) {
        /*
         * When o65m_core v1.5.4+ owns the system 100-step Q8 volume on
         * VolMedia1/VolSport, keep Filter #1 (media_player) at unity gain
         * (1.0f) so there is zero double-attenuation and external volume
         * changes in o65m_core or video_player take effect immediately.
         */
        if (s_pl.mp != 0 &&
            (s_pl.route == MP_ROUTE_INMEDIA1 || s_pl.route == MP_ROUTE_SPORT)) {
            (void)call_mp_set_volume_bits(s_pl.mp, k_vol_101_f32[100]);
        }
        return;
    }
    {
        fn_mg_send_cmd_t fn_mg_cmd = (fn_mg_send_cmd_t)(uintptr_t)FW_MEDIA_GRAPH_SEND_CMD;
        if (s_pl.route == MP_ROUTE_INMEDIA1) {
            (void)fn_mg_cmd("VolMedia1", "volume", "1", 0, 0);
        } else if (s_pl.route == MP_ROUTE_SPORT) {
            (void)fn_mg_cmd("VolSport", "volume", "1", 0, 0);
        }
    }
}

static void mp_sync_vol_from_core(const struct canopus_context_v1 *ctx)
{
    const o65m_mvg_api_v1_t *mvg = mp_get_mvg_api(ctx);
    uint32_t cv;
    if (mvg == 0 || !o65m_mvg_has_media_volume(mvg)) return;
    cv = mvg->get_media_volume();
    if (cv > 100u) cv = 100u;
    if (s_pl.core_last_vol == 255u) {
        s_pl.core_last_vol = (uint8_t)cv;
        return;
    }
    if ((uint8_t)cv != s_pl.core_last_vol) {
        s_pl.core_last_vol = (uint8_t)cv;
        s_pl.vol_pct = (uint8_t)cv;
        s_pl.vol_readback_pct = (int32_t)cv;
        s_pl.cfg_dirty = 1u;
        s_pl.island_dirty = 1u;
        if (s_pl.mp != 0 && s_pl.route == MP_ROUTE_OFFLOAD) {
            (void)call_mp_set_volume_bits(s_pl.mp, k_vol_101_f32[s_pl.vol_pct]);
        }
        /* Auto-next can run screen-off. The foreground tick paints volume. */
    }
}

static void mp_apply_volume(void)
{
    const o65m_mvg_api_v1_t *mvg;
    int rc;
    if (s_pl.vol_pct > 100u) s_pl.vol_pct = 100u;
    mvg = mp_get_mvg_api(s_pl.ctx);
    if (mvg != 0 && o65m_mvg_has_media_volume(mvg)) {
        int32_t mrc = mvg->set_media_volume((uint32_t)s_pl.vol_pct, O65M_VOL_MASK_ALL_MEDIA);
        s_pl.core_last_vol = s_pl.vol_pct;
        if (s_pl.mp != 0 && s_pl.route == MP_ROUTE_OFFLOAD) {
            rc = call_mp_set_volume_bits(s_pl.mp, k_vol_101_f32[s_pl.vol_pct]);
            s_pl.vol_readback_pct = (rc == 0) ? (int32_t)s_pl.vol_pct : -1;
        } else {
            s_pl.vol_readback_pct = (mrc == 0) ? (int32_t)s_pl.vol_pct : -1;
        }
        return;
    }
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

/* ---- Audio metadata tag loader (reuses s_lrc_read_buf before LRC load) ---- */

static void mp_load_tags_for_index(const struct canopus_context_v1 *ctx, uint32_t idx)
{
    int32_t fd;
    int32_t n;
    s_pl.cur_tag_title[0] = '\0';
    s_pl.cur_tag_artist[0] = '\0';
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->open == 0 ||
        ctx->fs->read == 0 || ctx->fs->close == 0 || idx >= s_pl.track_count) {
        return;
    }
    fd = ctx->fs->open(ctx, s_pl.tracks[idx].path, CANOPUS_FS_READ);
    if (fd < 0) return;
    n = ctx->fs->read(ctx, fd, s_lrc_read_buf, 4096u);
    (void)ctx->fs->close(ctx, fd);
    if (n > 10) {
        (void)mp_parse_audio_tags((const uint8_t *)s_lrc_read_buf, (uint32_t)n,
                                  s_pl.cur_tag_title, (uint32_t)sizeof(s_pl.cur_tag_title),
                                  s_pl.cur_tag_artist, (uint32_t)sizeof(s_pl.cur_tag_artist));
    }
}

/* ---- Persistent config v2 (backward-compatible with v1) ---- */

static void mp_load_cfg(const struct canopus_context_v1 *ctx)
{
    struct mp_cfg_disk_v2 cfg2;
    int32_t n;
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->read_all == 0) return;
    n = ctx->fs->read_all(ctx, MP_CFG_FILE, &cfg2, (uint32_t)sizeof(cfg2));
    if (n == (int32_t)sizeof(cfg2) && cfg2.magic == MP_CFG_MAGIC_V2) {
        if (cfg2.vol_pct <= 100u) s_pl.vol_pct = cfg2.vol_pct;
        if (cfg2.play_mode < MP_MODE_COUNT) s_pl.play_mode = cfg2.play_mode;
        s_pl.resume_pos_ms = cfg2.last_pos_ms;
        s_pl.resume_name[0] = '\0';
        cfg2.last_track_name[MP_NAME_MAX - 1u] = '\0';
        (void)mp_append_str(s_pl.resume_name, 0u, (uint32_t)sizeof(s_pl.resume_name),
                            cfg2.last_track_name);
        if (s_pl.resume_name[0] != '\0' && s_pl.resume_pos_ms > 3000u) {
            s_pl.resume_pending = 1u;
        }
    } else if (n >= (int32_t)sizeof(struct mp_cfg_disk) && cfg2.magic == MP_CFG_MAGIC) {
        if (cfg2.vol_pct <= 100u) s_pl.vol_pct = cfg2.vol_pct;
        if (cfg2.play_mode < MP_MODE_COUNT) s_pl.play_mode = cfg2.play_mode;
    }

    s_pl.sync_base_url[0] = '\0';
    n = ctx->fs->read_all(ctx, MP_SYNC_CFG_FILE, s_pl.sync_base_url,
                          (uint32_t)sizeof(s_pl.sync_base_url) - 1u);
    if (n > 0 && (uint32_t)n < sizeof(s_pl.sync_base_url)) {
        s_pl.sync_base_url[n] = '\0';
        uint32_t sl = mp_strlen(s_pl.sync_base_url);
        while (sl > 0u && (s_pl.sync_base_url[sl - 1u] == '\r' ||
                           s_pl.sync_base_url[sl - 1u] == '\n' ||
                           s_pl.sync_base_url[sl - 1u] == ' ' ||
                           s_pl.sync_base_url[sl - 1u] == '/')) {
            s_pl.sync_base_url[--sl] = '\0';
        }
    }
    if (!mp_starts_with(s_pl.sync_base_url, "http://")) {
        s_pl.sync_base_url[0] = '\0';
        (void)mp_append_str(s_pl.sync_base_url, 0u, (uint32_t)sizeof(s_pl.sync_base_url),
                            MP_SYNC_DEFAULT_URL);
    }
}

static void mp_save_cfg(const struct canopus_context_v1 *ctx)
{
    struct mp_cfg_disk_v2 cfg;
    uint32_t i;
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->write_all == 0) return;
    cfg.magic = MP_CFG_MAGIC_V2;
    cfg.vol_pct = s_pl.vol_pct;
    cfg.play_mode = s_pl.play_mode;
    cfg.reserved = 0u;
    cfg.last_pos_ms = s_pl.last_pos_ms;
    for (i = 0u; i < MP_NAME_MAX; i++) cfg.last_track_name[i] = '\0';
    if (s_pl.track_count > 0u && s_pl.cur_index < s_pl.track_count) {
        (void)mp_append_str(cfg.last_track_name, 0u, MP_NAME_MAX,
                            s_pl.tracks[s_pl.cur_index].name);
    }
    (void)ctx->fs->write_all(ctx, MP_CFG_FILE, &cfg, (uint32_t)sizeof(cfg));
}

static void mp_save_sync_url(const struct canopus_context_v1 *ctx)
{
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->write_all == 0) return;
    (void)ctx->fs->write_all(ctx, MP_SYNC_CFG_FILE, s_pl.sync_base_url,
                             mp_strlen(s_pl.sync_base_url));
}

/* The o65m wakelock_create(level, tag) accepts only display levels 6/26.
 * Leave screen-off audio power management to mediad. */

/* ---- Music library scanner ---- */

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
    } else {
        if (s_pl.resume_pending && s_pl.resume_name[0] != '\0') {
            uint32_t k;
            for (k = 0u; k < s_pl.track_count; k++) {
                if (mp_streq(s_pl.tracks[k].name, s_pl.resume_name)) {
                    s_pl.cur_index = k;
                    break;
                }
            }
        }
        if (s_pl.cur_index >= s_pl.track_count) {
            s_pl.cur_index = 0u;
        }
    }
}

#include "music_sleep.inc.c"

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

static void mp_close_handle(void)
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
    mp_sync_timers(s_pl.ctx);
}

static void mp_stop_and_close(void)
{
    mp_cancel_sleep();
    mp_close_handle();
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
        mp_close_handle();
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
    int rc;

    if (s_pl.track_count == 0u) {
        s_pl.last_rc = -2;
        return -2;
    }
    /* An idle deadline may expire between two background ticks. */
    if (!s_pl.playing && !s_pl.paused && !s_pl.need_auto_next && s_pl.sleep_end_ms)
        (void)mp_sleep_due(mp_now_ms(s_pl.ctx));
    idx = idx % s_pl.track_count;
    s_pl.cur_index = idx;
    s_pl.need_auto_next = 0u;
    s_pl.bt_auto_paused = 0u;

    /* Load ID3v2/FLAC tags first (reuses s_lrc_read_buf), then load synced LRC */
    mp_load_tags_for_index(s_pl.ctx, idx);
    mp_load_lyrics_for_index(s_pl.ctx, idx);

    rc = mp_ensure_handle();
    if (rc < 0) {
        s_pl.last_rc = rc;
        return rc;
    }

    s_pl.last_event = 0;
    s_pl.last_ret = 0;
    rc = fn_prep(s_pl.mp, s_pl.tracks[idx].path, 0);
    if (rc < 0) {
        mp_close_handle();
        rc = mp_ensure_handle();
        if (rc == 0) {
            rc = fn_prep(s_pl.mp, s_pl.tracks[idx].path, 0);
        }
        if (rc < 0) {
            s_pl.last_rc = rc;
            mp_close_handle();
            return rc;
        }
    }

    mp_sync_vol_from_core(s_pl.ctx);
    mp_apply_unity_filter_gain();
    mp_apply_volume();
    rc = fn_start(s_pl.mp);
    s_pl.last_rc = rc;
    if (rc < 0) {
        mp_close_handle();
        return rc;
    }

    s_pl.playing = 1u;
    s_pl.paused = 0u;
    s_pl.last_pos_ms = 0u;
    s_pl.last_dur_ms = 0u;
    s_pl.ui_last_sec = 0u;

    if (s_pl.resume_pending && mp_streq(s_pl.tracks[idx].name, s_pl.resume_name) &&
        s_pl.resume_pos_ms > 3000u) {
        fn_mp_seek_t fn_seek = (fn_mp_seek_t)(uintptr_t)FW_MP_SEEK;
        if (fn_seek(s_pl.mp, s_pl.resume_pos_ms) == 0) {
            s_pl.last_pos_ms = s_pl.resume_pos_ms;
            s_pl.ui_last_sec = s_pl.last_pos_ms / 1000u;
        }
        s_pl.resume_pending = 0u;
    } else {
        s_pl.resume_pending = 0u;
    }

    s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
    mp_sync_timers(s_pl.ctx);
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
            mp_save_cfg(s_pl.ctx);
            mp_sync_timers(s_pl.ctx);
        }
    } else if (s_pl.mp != 0 && s_pl.paused) {
        fn_mp_simple_t fn_start = (fn_mp_simple_t)(uintptr_t)FW_MP_START;
        mp_sync_vol_from_core(s_pl.ctx);
        mp_apply_unity_filter_gain();
        mp_apply_volume();
        s_pl.last_rc = fn_start(s_pl.mp);
        if (s_pl.last_rc == 0) {
            s_pl.paused = 0u;
            s_pl.playing = 1u;
            s_pl.bt_auto_paused = 0u;
            mp_sync_timers(s_pl.ctx);
        } else {
            mp_sync_timers(s_pl.ctx);
        }
    } else {
        (void)mp_play_index(s_pl.cur_index);
    }
}

static void mp_seek_delta(int32_t delta_ms)
{
    fn_mp_seek_t fn_seek = (fn_mp_seek_t)(uintptr_t)FW_MP_SEEK;
    int64_t target;
    if (s_pl.mp == 0 || (!s_pl.playing && !s_pl.paused)) return;
    mp_poll_progress();
    target = (int64_t)s_pl.last_pos_ms + delta_ms;
    if (target > UINT32_MAX) target = UINT32_MAX;
    if (target < 0) target = 0;
    if (s_pl.last_dur_ms > 0u && (uint32_t)target > s_pl.last_dur_ms) {
        target = s_pl.last_dur_ms;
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

/* ---- Sleep timer & Bluetooth A2DP state helpers ---- */

static uint32_t mp_now_ms(const struct canopus_context_v1 *ctx)
{
    if (ctx != 0 && ctx->time != 0 && ctx->time->monotonic_ms != 0) {
        return ctx->time->monotonic_ms(ctx);
    }
    return 0u;
}

static uint32_t mp_sleep_preset_min(uint8_t idx)
{
    switch (idx) {
    case 1u: return 15u;
    case 2u: return 30u;
    case 3u: return 60u;
    default: return 0u;
    }
}

static void mp_set_sleep_minutes(const struct canopus_context_v1 *ctx, uint32_t mins)
{
    if (mins == 0u) {
        mp_cancel_sleep();
        mp_sync_timers(ctx);
        return;
    }
    if (mins <= 15u) s_pl.sleep_preset_idx = 1u;
    else if (mins <= 30u) s_pl.sleep_preset_idx = 2u;
    else s_pl.sleep_preset_idx = 3u;
    s_pl.sleep_end_ms = mp_now_ms(ctx) + mins * 60000u;
    if (s_pl.sleep_end_ms == 0u) s_pl.sleep_end_ms = 1u;
    mp_sync_timers(ctx);
}

static void mp_cycle_sleep_preset(const struct canopus_context_v1 *ctx)
{
    uint8_t next = (uint8_t)((s_pl.sleep_preset_idx + 1u) & 3u);
    mp_set_sleep_minutes(ctx, mp_sleep_preset_min(next));
}

static uint32_t mp_sleep_remaining_min(const struct canopus_context_v1 *ctx)
{
    int32_t rem;
    if (s_pl.sleep_end_ms == 0u) return 0u;
    rem = (int32_t)(s_pl.sleep_end_ms - mp_now_ms(ctx));
    if (rem <= 0) return 0u;
    return ((uint32_t)rem + 59999u) / 60000u;
}

static uint8_t mp_read_a2dp_state(void)
{
    return *(const volatile uint8_t *)(uintptr_t)FW_A2DP_STATE_ADDR;
}

static const char *mp_mode_label(uint8_t mode)
{
    switch (mode) {
    case MP_MODE_LOOP_ONE: return "单曲循环";
    case MP_MODE_SHUFFLE:  return "随机播放";
    case MP_MODE_ONCE:     return "顺序单次";
    default:               return "列表循环";
    }
}

static const char *mp_mode_short(uint8_t mode)
{
    switch (mode) {
    case MP_MODE_LOOP_ONE: return "单曲";
    case MP_MODE_SHUFFLE:  return "随机";
    case MP_MODE_ONCE:     return "单次";
    default:               return "列表";
    }
}

/* ---- WatchMusic HTTP sync engine (bt-net / LAN curl_main) ---- */

static uint32_t mp_vfs_file_size(const char *path)
{
    fn_nuttx_open_t fn_open = (fn_nuttx_open_t)(uintptr_t)FW_NUTTX_OPEN;
    fn_nuttx_lseek_t fn_lseek = (fn_nuttx_lseek_t)(uintptr_t)FW_NUTTX_LSEEK;
    fn_nuttx_close_t fn_close = (fn_nuttx_close_t)(uintptr_t)FW_NUTTX_CLOSE;
    int fd;
    int64_t sz;
    fd = fn_open(path, MP_NUTTX_O_RDONLY, 0);
    if (fd < 0) return 0xFFFFFFFFu;
    sz = fn_lseek(fd, 0, MP_NUTTX_SEEK_END);
    (void)fn_close(fd);
    if (sz < 0) return 0xFFFFFFFFu;
    return (uint32_t)sz;
}

static void mp_build_sync_preset_url(void)
{
    uint32_t pos = 0u;
    s_pl.sync_base_url[0] = '\0';
    if (s_pl.sync_subnet_idx == 0u) {
        (void)mp_append_str(s_pl.sync_base_url, 0u, (uint32_t)sizeof(s_pl.sync_base_url),
                            MP_SYNC_DEFAULT_URL);
        return;
    }
    pos = mp_append_str(s_pl.sync_base_url, pos, (uint32_t)sizeof(s_pl.sync_base_url), "http://192.168.");
    if (s_pl.sync_subnet_idx == 1u) pos = mp_append_str(s_pl.sync_base_url, pos, (uint32_t)sizeof(s_pl.sync_base_url), "1.");
    else if (s_pl.sync_subnet_idx == 2u) pos = mp_append_str(s_pl.sync_base_url, pos, (uint32_t)sizeof(s_pl.sync_base_url), "31.");
    else pos = mp_append_str(s_pl.sync_base_url, pos, (uint32_t)sizeof(s_pl.sync_base_url), "0.");
    pos = mp_append_u32(s_pl.sync_base_url, pos, (uint32_t)sizeof(s_pl.sync_base_url), s_pl.sync_last_oct);
    (void)mp_append_str(s_pl.sync_base_url, pos, (uint32_t)sizeof(s_pl.sync_base_url), ":8768");
}

static int mp_launch_sync_manifest(void)
{
    static char *argv_m[12];
    uint32_t ai = 0u;
    uint32_t pos;
    int pid;

    s_pl.sync_url_buf[0] = '\0';
    pos = mp_append_str(s_pl.sync_url_buf, 0u, (uint32_t)sizeof(s_pl.sync_url_buf), s_pl.sync_base_url);
    (void)mp_append_str(s_pl.sync_url_buf, pos, (uint32_t)sizeof(s_pl.sync_url_buf), "/music_manifest.txt");

    argv_m[ai++] = (char *)(uintptr_t)"-s";
    argv_m[ai++] = (char *)(uintptr_t)"-f";
    argv_m[ai++] = (char *)(uintptr_t)"--connect-timeout";
    argv_m[ai++] = (char *)(uintptr_t)"10";
    argv_m[ai++] = (char *)(uintptr_t)"--max-time";
    argv_m[ai++] = (char *)(uintptr_t)"20";
    argv_m[ai++] = (char *)(uintptr_t)"-o";
    argv_m[ai++] = (char *)(uintptr_t)MP_SYNC_TMP_PATH;
    argv_m[ai++] = s_pl.sync_url_buf;
    argv_m[ai++] = 0;

    pid = ((fn_task_create_t)(uintptr_t)FW_TASK_CREATE)(
        "mp_sync_m", MP_CURL_TASK_PRIO, MP_CURL_TASK_STACK,
        (fn_mp_main_t)(uintptr_t)FW_CURL_MAIN, argv_m);
    if (pid <= 0) return -1;
    s_pl.sync_pid = pid;
    s_pl.sync_phase = 1u;
    return 0;
}

static int mp_launch_sync_file(const char *fname)
{
    static char *argv_f[12];
    uint32_t ai = 0u;
    uint32_t pos;
    int pid;

    (void)mp_url_encode(fname, s_pl.sync_enc_buf, (uint32_t)sizeof(s_pl.sync_enc_buf));
    s_pl.sync_url_buf[0] = '\0';
    pos = mp_append_str(s_pl.sync_url_buf, 0u, (uint32_t)sizeof(s_pl.sync_url_buf), s_pl.sync_base_url);
    pos = mp_append_str(s_pl.sync_url_buf, pos, (uint32_t)sizeof(s_pl.sync_url_buf), "/music/");
    (void)mp_append_str(s_pl.sync_url_buf, pos, (uint32_t)sizeof(s_pl.sync_url_buf), s_pl.sync_enc_buf);

    s_pl.sync_dst_path[0] = '\0';
    pos = mp_append_str(s_pl.sync_dst_path, 0u, (uint32_t)sizeof(s_pl.sync_dst_path), "/data/music/");
    (void)mp_append_str(s_pl.sync_dst_path, pos, (uint32_t)sizeof(s_pl.sync_dst_path), fname);

    argv_f[ai++] = (char *)(uintptr_t)"-s";
    argv_f[ai++] = (char *)(uintptr_t)"-f";
    argv_f[ai++] = (char *)(uintptr_t)"--connect-timeout";
    argv_f[ai++] = (char *)(uintptr_t)"15";
    argv_f[ai++] = (char *)(uintptr_t)"--max-time";
    argv_f[ai++] = (char *)(uintptr_t)"300";
    argv_f[ai++] = (char *)(uintptr_t)"-o";
    argv_f[ai++] = s_pl.sync_dst_path;
    argv_f[ai++] = s_pl.sync_url_buf;
    argv_f[ai++] = 0;

    pid = ((fn_task_create_t)(uintptr_t)FW_TASK_CREATE)(
        "mp_sync_f", MP_CURL_TASK_PRIO, MP_CURL_TASK_STACK,
        (fn_mp_main_t)(uintptr_t)FW_CURL_MAIN, argv_f);
    if (pid <= 0) return -1;
    s_pl.sync_pid = pid;
    s_pl.sync_phase = 2u;
    return 0;
}

static char s_sync_manifest_buf[4096];

static void mp_parse_downloaded_manifest(void)
{
    fn_nuttx_open_t fn_open = (fn_nuttx_open_t)(uintptr_t)FW_NUTTX_OPEN;
    fn_nuttx_read_t fn_read = (fn_nuttx_read_t)(uintptr_t)FW_NUTTX_READ;
    fn_nuttx_close_t fn_close = (fn_nuttx_close_t)(uintptr_t)FW_NUTTX_CLOSE;
    fn_nuttx_unlink_t fn_unlink = (fn_nuttx_unlink_t)(uintptr_t)FW_NUTTX_UNLINK;
    fn_nuttx_mkdir_t fn_mkdir = (fn_nuttx_mkdir_t)(uintptr_t)FW_NUTTX_MKDIR;
    int fd;
    uint32_t total = 0u;
    int n;
    uint32_t pos = 0u;

    (void)fn_mkdir("/data/music", 0755u);
    s_pl.sync_total = 0u;
    s_pl.sync_idx = 0u;
    s_pl.sync_ok = 0u;
    s_pl.sync_fail = 0u;
    s_pl.sync_skip = 0u;

    fd = fn_open(MP_SYNC_TMP_PATH, MP_NUTTX_O_RDONLY, 0);
    if (fd < 0) return;
    while (total + 1u < (uint32_t)sizeof(s_sync_manifest_buf)) {
        n = fn_read(fd, s_sync_manifest_buf + total, (uint32_t)sizeof(s_sync_manifest_buf) - 1u - total);
        if (n <= 0) break;
        total += (uint32_t)n;
    }
    (void)fn_close(fd);
    (void)fn_unlink(MP_SYNC_TMP_PATH);
    s_sync_manifest_buf[total] = '\0';

    while (pos < total && s_pl.sync_total < MP_SYNC_QUEUE_MAX) {
        uint32_t ls = pos;
        uint32_t le = pos;
        uint32_t sz = 0u;
        char fname[MP_NAME_MAX];
        while (le < total && s_sync_manifest_buf[le] != '\n') le++;
        pos = (le < total) ? (le + 1u) : le;
        if (mp_parse_sync_manifest_line(s_sync_manifest_buf + ls, le - ls, &sz, fname, MP_NAME_MAX)) {
            uint32_t p;
            s_pl.sync_dst_path[0] = '\0';
            p = mp_append_str(s_pl.sync_dst_path, 0u, (uint32_t)sizeof(s_pl.sync_dst_path), "/data/music/");
            (void)mp_append_str(s_pl.sync_dst_path, p, (uint32_t)sizeof(s_pl.sync_dst_path), fname);
            if (mp_vfs_file_size(s_pl.sync_dst_path) == sz) {
                s_pl.sync_skip++;
                continue;
            }
            s_pl.sync_queue[s_pl.sync_total][0] = '\0';
            (void)mp_append_str(s_pl.sync_queue[s_pl.sync_total], 0u, MP_NAME_MAX, fname);
            s_pl.sync_total++;
        }
    }
}

static int mp_start_sync(const char *override_url)
{
    if (s_pl.sync_active) return -1;
    if (override_url != 0 && mp_starts_with(override_url, "http://")) {
        s_pl.sync_base_url[0] = '\0';
        (void)mp_append_str(s_pl.sync_base_url, 0u, (uint32_t)sizeof(s_pl.sync_base_url), override_url);
        mp_save_sync_url(s_pl.ctx);
    }
    s_pl.sync_active = 1u;
    s_pl.sync_total = 0u;
    s_pl.sync_idx = 0u;
    s_pl.sync_ok = 0u;
    s_pl.sync_fail = 0u;
    s_pl.sync_skip = 0u;
    mp_sync_timers(s_pl.ctx);
    if (s_pl.poll_timer_id < 0 || mp_launch_sync_manifest() != 0) {
        s_pl.sync_active = 0u;
        s_pl.sync_phase = 0u;
        mp_sync_timers(s_pl.ctx);
        return -2;
    }
    s_pl.island_dirty = 1u;
    mp_sync_timers(s_pl.ctx);
    return 0;
}

static void mp_poll_sync_task(void)
{
    if (!s_pl.sync_active) return;
    if (s_pl.sync_phase == 3u) {
        if (s_pl.sync_idx >= s_pl.sync_total) {
            s_pl.sync_active = 0u;
            s_pl.sync_phase = 0u;
            s_pl.sync_need_rescan = 1u;
            s_pl.island_dirty = 1u;
            return;
        }
        if (mp_launch_sync_file(s_pl.sync_queue[s_pl.sync_idx]) != 0) {
            s_pl.sync_fail++;
            s_pl.sync_idx++;
        }
        return;
    }
    if (s_pl.sync_pid > 0) {
        int st = 0;
        int wr = ((fn_waitpid_t)(uintptr_t)FW_WAITPID)(s_pl.sync_pid, &st, MP_NUTTX_WNOHANG);
        if (wr == 0) return; /* still running */
        s_pl.sync_pid = -1;
        if (s_pl.sync_phase == 1u) {
            if (wr > 0 && st == 0) mp_parse_downloaded_manifest();
            if (s_pl.sync_total == 0u) {
                s_pl.sync_active = 0u;
                s_pl.sync_phase = 0u;
                s_pl.sync_need_rescan = 1u;
                s_pl.island_dirty = 1u;
                return;
            }
            s_pl.sync_phase = 3u;
        } else if (s_pl.sync_phase == 2u) {
            if (wr > 0 && st == 0) {
                s_pl.sync_ok++;
            } else {
                /* Clean up partial/corrupt file so library scan never picks it up */
                if (s_pl.sync_dst_path[0] != '\0') {
                    (void)((fn_nuttx_unlink_t)(uintptr_t)FW_NUTTX_UNLINK)(s_pl.sync_dst_path);
                }
                s_pl.sync_fail++;
            }
            s_pl.sync_idx++;
            s_pl.sync_phase = 3u;
            s_pl.island_dirty = 1u;
        }
    }
}

/* ---- Full-Screen Native LVGL Player Overlay (Crown Volume + Tap Seek + Lyrics) ---- */

static void mp_clear_island(const struct canopus_context_v1 *ctx);
static void mp_sync_island(const struct canopus_context_v1 *ctx, int force);
static void mp_open_fullscreen(const struct canopus_context_v1 *ctx);
static void mp_close_fullscreen(const struct canopus_context_v1 *ctx);
static void mp_update_fullscreen(void);

static void mp_fs_sync_vol_ui(void)
{
    uint32_t pos;
    int32_t fw;
    if (!s_pl.fs_open) return;
    s_pl.fs_vol_buf[0] = '\0';
    pos = mp_append_str(s_pl.fs_vol_buf, 0u, (uint32_t)sizeof(s_pl.fs_vol_buf), "音量 ");
    pos = mp_append_u32(s_pl.fs_vol_buf, pos, (uint32_t)sizeof(s_pl.fs_vol_buf), s_pl.vol_pct);
    (void)mp_append_str(s_pl.fs_vol_buf, pos, (uint32_t)sizeof(s_pl.fs_vol_buf), "%");
    if (s_pl.fs_vol_lbl != 0) {
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_vol_lbl, s_pl.fs_vol_buf);
    }
    if (s_pl.fs_vol_fill != 0) {
        fw = (160 * (int32_t)s_pl.vol_pct) / 100;
        if (s_pl.vol_pct > 0u && fw < 6) fw = 6;
        ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(s_pl.fs_vol_fill, fw, 6);
    }
    if (s_pl.fs_vol_wheel != 0 && !s_pl.fs_syncing_scroll) {
        int32_t target_y = (int32_t)(100u - s_pl.vol_pct) * 6;
        s_pl.fs_syncing_scroll = 1u;
        ((fn_lv_obj_scroll_to_y_t)(uintptr_t)FW_LV_OBJ_SCROLL_TO_Y)(s_pl.fs_vol_wheel, target_y, 0u);
        s_pl.fs_syncing_scroll = 0u;
    }
}

static void mp_update_fullscreen(void)
{
    uint32_t pos;
    int32_t pct;
    int32_t cur;
    uint32_t sl_min;
    const char *title_src;
    const char *artist_src;
    if (!s_pl.fs_open || s_pl.fs_root == 0) return;

    if (s_pl.track_count > 0u) {
        if (s_pl.cur_tag_title[0] != '\0') {
            title_src = s_pl.cur_tag_title;
        } else {
            char dtmp[4];
            s_pl.fs_title_buf[0] = '\0';
            mp_split_dir_stem(s_pl.tracks[s_pl.cur_index].path, dtmp, 4u,
                              s_pl.fs_title_buf, (uint32_t)sizeof(s_pl.fs_title_buf));
            title_src = s_pl.fs_title_buf;
        }
    } else {
        title_src = "无本地音频";
    }
    if (title_src != s_pl.fs_title_buf) {
        s_pl.fs_title_buf[0] = '\0';
        (void)mp_append_utf8_trunc(s_pl.fs_title_buf, 0u, (uint32_t)sizeof(s_pl.fs_title_buf),
                                   title_src, mp_strlen(title_src), 30u);
    }
    if (s_pl.fs_title_lbl != 0) {
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_title_lbl, s_pl.fs_title_buf);
    }

    s_pl.fs_sub_buf[0] = '\0';
    pos = 0u;
    artist_src = (s_pl.cur_tag_artist[0] != '\0') ? s_pl.cur_tag_artist
                 : ((mp_read_a2dp_state() == 2u) ? "蓝牙耳机" : "手表扬声器");
    pos = mp_append_utf8_trunc(s_pl.fs_sub_buf, pos, (uint32_t)sizeof(s_pl.fs_sub_buf),
                               artist_src, mp_strlen(artist_src), 24u);
    pos = mp_append_str(s_pl.fs_sub_buf, pos, (uint32_t)sizeof(s_pl.fs_sub_buf),
                        s_pl.playing ? " · 播放中" : (s_pl.paused ? " · 已暂停" : " · 已停止"));
    sl_min = mp_sleep_remaining_min(s_pl.ctx);
    if (sl_min > 0u) {
        pos = mp_append_str(s_pl.fs_sub_buf, pos, (uint32_t)sizeof(s_pl.fs_sub_buf), " · ");
        pos = mp_append_u32(s_pl.fs_sub_buf, pos, (uint32_t)sizeof(s_pl.fs_sub_buf), sl_min);
        (void)mp_append_str(s_pl.fs_sub_buf, pos, (uint32_t)sizeof(s_pl.fs_sub_buf), "分");
    }
    if (s_pl.fs_sub_lbl != 0) {
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_sub_lbl, s_pl.fs_sub_buf);
    }

    /* 3-line synced lyrics stage */
    cur = s_lrc.cur_idx;
    s_pl.fs_lrc_prev_buf[0] = '\0';
    s_pl.fs_lrc_cur_buf[0] = '\0';
    s_pl.fs_lrc_next_buf[0] = '\0';
    if (s_lrc.count == 0u) {
        (void)mp_append_str(s_pl.fs_lrc_cur_buf, 0u, (uint32_t)sizeof(s_pl.fs_lrc_cur_buf),
                            "暂无同步歌词");
        (void)mp_append_str(s_pl.fs_lrc_next_buf, 0u, (uint32_t)sizeof(s_pl.fs_lrc_next_buf),
                            "放同名 .lrc 到 /data/music");
    } else if (cur < 0) {
        uint32_t nl = 0u;
        const char *nt = mp_lrc_line_text(0, &nl);
        (void)mp_append_str(s_pl.fs_lrc_cur_buf, 0u, (uint32_t)sizeof(s_pl.fs_lrc_cur_buf),
                            "间奏 · 等待歌词");
        (void)mp_append_utf8_trunc(s_pl.fs_lrc_next_buf, 0u, (uint32_t)sizeof(s_pl.fs_lrc_next_buf),
                                   nt, nl, 48u);
    } else {
        uint32_t ll = 0u;
        const char *lt;
        if (cur > 0) {
            lt = mp_lrc_line_text(cur - 1, &ll);
            (void)mp_append_utf8_trunc(s_pl.fs_lrc_prev_buf, 0u, (uint32_t)sizeof(s_pl.fs_lrc_prev_buf),
                                       lt, ll, 48u);
        }
        lt = mp_lrc_line_text(cur, &ll);
        (void)mp_append_utf8_trunc(s_pl.fs_lrc_cur_buf, 0u, (uint32_t)sizeof(s_pl.fs_lrc_cur_buf),
                                   lt, ll, 96u);
        if (cur + 1 < (int32_t)s_lrc.count) {
            lt = mp_lrc_line_text(cur + 1, &ll);
            (void)mp_append_utf8_trunc(s_pl.fs_lrc_next_buf, 0u, (uint32_t)sizeof(s_pl.fs_lrc_next_buf),
                                       lt, ll, 48u);
        }
    }
    if (s_pl.fs_lrc_prev_lbl != 0)
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_lrc_prev_lbl, s_pl.fs_lrc_prev_buf);
    if (s_pl.fs_lrc_cur_lbl != 0)
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_lrc_cur_lbl, s_pl.fs_lrc_cur_buf);
    if (s_pl.fs_lrc_next_lbl != 0)
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_lrc_next_lbl, s_pl.fs_lrc_next_buf);

    pct = mp_calc_progress_pct(s_pl.last_pos_ms, s_pl.last_dur_ms);
    if (s_pl.fs_prog_fill != 0) {
        int32_t fw = (360 * pct) / 100;
        if (pct > 0 && fw < 6) fw = 6;
        ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(s_pl.fs_prog_fill, fw, 6);
    }
    s_pl.fs_pos_buf[0] = '\0';
    (void)mp_append_mmss(s_pl.fs_pos_buf, 0u, (uint32_t)sizeof(s_pl.fs_pos_buf), s_pl.last_pos_ms);
    s_pl.fs_dur_buf[0] = '\0';
    (void)mp_append_mmss(s_pl.fs_dur_buf, 0u, (uint32_t)sizeof(s_pl.fs_dur_buf), s_pl.last_dur_ms);
    if (s_pl.fs_pos_lbl != 0)
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_pos_lbl, s_pl.fs_pos_buf);
    if (s_pl.fs_dur_lbl != 0)
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_dur_lbl, s_pl.fs_dur_buf);

    if (s_pl.fs_play_lbl != 0)
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(
            s_pl.fs_play_lbl, s_pl.playing ? "暂停" : "播放");
    if (s_pl.fs_mode_lbl != 0)
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(
            s_pl.fs_mode_lbl, mp_mode_short(s_pl.play_mode));
    if (s_pl.fs_sleep_lbl != 0) {
        if (sl_min > 0u) {
            s_pl.ui_sleep_buf[0] = '\0';
            pos = mp_append_u32(s_pl.ui_sleep_buf, 0u, (uint32_t)sizeof(s_pl.ui_sleep_buf), sl_min);
            (void)mp_append_str(s_pl.ui_sleep_buf, pos, (uint32_t)sizeof(s_pl.ui_sleep_buf), "分");
            ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_sleep_lbl, s_pl.ui_sleep_buf);
        } else {
            ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(s_pl.fs_sleep_lbl, "定时");
        }
    }
    mp_fs_sync_vol_ui();
}

static void mp_fs_on_root_touch(void *ev)
{
    uint32_t code = ((fn_lv_event_get_code_t)(uintptr_t)FW_LV_EVENT_GET_CODE)(ev);
    void *indev = ((fn_lv_event_get_indev_t)(uintptr_t)FW_LV_EVENT_GET_INDEV)(ev);
    int32_t pt[2];
    if (indev == 0) return;
    pt[0] = 0; pt[1] = 0;
    ((fn_lv_indev_get_point_t)(uintptr_t)FW_LV_INDEV_GET_POINT)(indev, pt);
    if (code == MP_LV_EVENT_PRESSED) {
        s_pl.fs_touch_active = 1u;
        s_pl.fs_touch_x = pt[0];
        s_pl.fs_touch_y = pt[1];
    } else if (code == MP_LV_EVENT_RELEASED && s_pl.fs_touch_active) {
        int32_t dx = pt[0] - s_pl.fs_touch_x;
        int32_t dy = pt[1] - s_pl.fs_touch_y;
        s_pl.fs_touch_active = 0u;
        if (dy < 0) dy = -dy;
        if (dx >= 80 && dy < 60) {
            /* Defer lv_obj_del to next fg tick to avoid synchronous self-delete UAF */
            s_pl.fs_close_pending = 1u;
        }
    }
}

static void mp_fs_on_close(void *ev) { (void)ev; s_pl.fs_close_pending = 1u; }

static void mp_fs_on_seek(void *ev)
{
    void *indev;
    int32_t pt[2];
    int32_t pct;
    uint32_t target;
    (void)ev;
    if (s_pl.mp == 0 || s_pl.last_dur_ms == 0u || (!s_pl.playing && !s_pl.paused)) return;
    indev = ((fn_lv_event_get_indev_t)(uintptr_t)FW_LV_EVENT_GET_INDEV)(ev);
    if (indev == 0) return;
    pt[0] = 0; pt[1] = 0;
    ((fn_lv_indev_get_point_t)(uintptr_t)FW_LV_INDEV_GET_POINT)(indev, pt);
    pct = ((pt[0] - 36) * 100) / 360;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    {
        uint32_t d = s_pl.last_dur_ms;
        uint32_t p = (uint32_t)pct;
        if (d > 42949672u) target = (d / 100u) * p;
        else target = (d * p) / 100u;
    }
    if (((fn_mp_seek_t)(uintptr_t)FW_MP_SEEK)(s_pl.mp, target) == 0) {
        s_pl.last_pos_ms = target;
        s_pl.ui_last_sec = target / 1000u;
        s_lrc.cur_idx = mp_lrc_find_index(target);
        mp_update_fullscreen();
    }
}

static void mp_fs_on_vol_scroll(void *ev)
{
    int32_t sy;
    int32_t v;
    (void)ev;
    if (!s_pl.fs_open || s_pl.fs_vol_wheel == 0 || s_pl.fs_syncing_scroll) return;
    sy = ((fn_lv_obj_get_scroll_y_t)(uintptr_t)FW_LV_OBJ_GET_SCROLL_Y)(s_pl.fs_vol_wheel);
    v = 100 - (sy / 6);
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if ((uint8_t)v != s_pl.vol_pct) {
        s_pl.vol_pct = (uint8_t)v;
        mp_apply_volume();
        s_pl.cfg_dirty = 1u;
        s_pl.fs_syncing_scroll = 1u;
        mp_fs_sync_vol_ui();
        s_pl.fs_syncing_scroll = 0u;
    }
}

static void mp_fs_on_vol_dn(void *ev)
{
    (void)ev;
    s_pl.vol_pct = (s_pl.vol_pct < 5u) ? 0u : (uint8_t)(s_pl.vol_pct - 5u);
    mp_apply_volume();
    s_pl.cfg_dirty = 1u;
    mp_fs_sync_vol_ui();
}

static void mp_fs_on_vol_up(void *ev)
{
    (void)ev;
    s_pl.vol_pct = (s_pl.vol_pct + 5u > 100u) ? 100u : (uint8_t)(s_pl.vol_pct + 5u);
    mp_apply_volume();
    s_pl.cfg_dirty = 1u;
    mp_fs_sync_vol_ui();
}

static void mp_fs_on_prev(void *ev)
{
    (void)ev;
    if (s_pl.track_count > 0u) {
        uint32_t prev = (s_pl.cur_index == 0u) ? (s_pl.track_count - 1u) : (s_pl.cur_index - 1u);
        (void)mp_play_index(prev);
        mp_update_fullscreen();
    }
}

static void mp_fs_on_next(void *ev)
{
    (void)ev;
    if (s_pl.track_count > 0u) {
        uint32_t next = (s_pl.play_mode == MP_MODE_SHUFFLE)
            ? mp_pick_shuffle_index(s_pl.cur_index, s_pl.track_count, &s_pl.shuffle_rng)
            : ((s_pl.cur_index + 1u) % s_pl.track_count);
        (void)mp_play_index(next);
        mp_update_fullscreen();
    }
}

static void mp_fs_on_play(void *ev) { (void)ev; mp_toggle_play_pause(); mp_update_fullscreen(); }

static void mp_fs_on_mode(void *ev)
{
    (void)ev;
    s_pl.play_mode = (uint8_t)((s_pl.play_mode + 1u) % MP_MODE_COUNT);
    s_pl.cfg_dirty = 1u;
    mp_update_fullscreen();
}

static void mp_fs_on_sleep(void *ev)
{
    (void)ev;
    mp_cycle_sleep_preset(s_pl.ctx);
    mp_update_fullscreen();
}

static void *mp_fs_make_btn(void *parent, int32_t w, int32_t h, uint32_t align,
                            int32_t x, int32_t y, uint32_t bg_rgb, uint32_t bg_opa,
                            const char *text, void (*cb)(void *), void **out_lbl)
{
    void *btn = ((fn_lv_obj_create_t)(uintptr_t)FW_LV_OBJ_CREATE)(parent, 0);
    void *lbl;
    if (btn == 0) return 0;
    ((fn_lv_obj_remove_style_all_t)(uintptr_t)FW_LV_OBJ_REMOVE_STYLE_ALL)(btn);
    ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(btn, w, h);
    ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(btn, align, x, y);
    ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(btn, MP_LV_STYLE_RADIUS, (uint32_t)(h / 2), 0u);
    ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(btn, MP_LV_STYLE_BG_COLOR, bg_rgb, 0u);
    ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(btn, MP_LV_STYLE_BG_OPA, bg_opa, 0u);
    ((fn_lv_obj_flag_t)(uintptr_t)FW_LV_OBJ_ADD_FLAG)(btn, MP_LV_FLAG_CLICKABLE);
    if (cb != 0) {
        ((fn_lv_obj_add_event_cb_t)(uintptr_t)FW_LV_OBJ_ADD_EVENT_CB)(btn, cb, MP_LV_EVENT_CLICKED, 0);
    }
    lbl = ((fn_lv_label_create_t)(uintptr_t)FW_LV_LABEL_CREATE)(btn, 0);
    if (lbl != 0) {
        ((fn_lvx_style_apply_t)(uintptr_t)FW_LVX_STYLE_APPLY)(lbl, (const void *)(uintptr_t)MP_STYLE_CJK_24, 255u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(lbl, MP_LV_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
        ((fn_lv_label_set_text_t)(uintptr_t)FW_LV_LABEL_SET_TEXT)(lbl, text);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(lbl, MP_LV_ALIGN_CENTER, 0, 0);
    }
    if (out_lbl != 0) *out_lbl = lbl;
    return btn;
}

static void mp_fs_on_delete(void *event)
{
    (void)event;
    if (!s_pl.fs_root) return; /* explicit close already owns cleanup */
    s_pl.fs_root = 0;
    mp_close_fullscreen(s_pl.ctx);
}

static void mp_open_fullscreen(const struct canopus_context_v1 *ctx)
{
    void *top, *root, *wheel, *spacer, *seek_hit, *seek_bg, *seek_fill, *vbg, *vfill;
    if (s_pl.fs_open && s_pl.fs_root != 0) {
        mp_update_fullscreen();
        return;
    }
    mp_clear_island(ctx);
    if (s_pl.track_count == 0u) mp_scan_library();
    if (s_pl.track_count > 0u && s_pl.lrc_track_idx != s_pl.cur_index) {
        mp_load_tags_for_index(ctx, s_pl.cur_index);
        mp_load_lyrics_for_index(ctx, s_pl.cur_index);
    }
    if (s_pl.playing || s_pl.paused) {
        mp_poll_progress();
        s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
    }

    top = ((fn_lv_layer_top_t)(uintptr_t)FW_LV_LAYER_TOP)(0);
    if (top == 0) return;
    root = ((fn_lv_obj_create_t)(uintptr_t)FW_LV_OBJ_CREATE)(top, 0);
    if (root == 0) return;
    s_pl.fs_root = root;
    s_pl.fs_open = 1u;
    ((fn_lv_obj_add_event_cb_t)(uintptr_t)FW_LV_OBJ_ADD_EVENT_CB)(
        root, mp_fs_on_delete, 35u /* LV_EVENT_DELETE */, 0);
    mp_sync_timers(ctx);
    if (s_pl.fg_timer_id < 0) {
        mp_close_fullscreen(ctx);
        return;
    }

    ((fn_lv_obj_remove_style_all_t)(uintptr_t)FW_LV_OBJ_REMOVE_STYLE_ALL)(root);
    ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(root, MP_LV_SCREEN_W, MP_LV_SCREEN_H);
    ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(root, MP_LV_ALIGN_CENTER, 0, 0);
    ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(root, MP_LV_STYLE_BG_COLOR, 0x070B12u, 0u);
    ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(root, MP_LV_STYLE_BG_OPA, 248u, 0u);
    ((fn_lv_obj_flag_t)(uintptr_t)FW_LV_OBJ_CLEAR_FLAG)(root, MP_LV_FLAG_SCROLLABLE);
    ((fn_lv_obj_flag_t)(uintptr_t)FW_LV_OBJ_ADD_FLAG)(root, MP_LV_FLAG_CLICKABLE);
    ((fn_lv_obj_add_event_cb_t)(uintptr_t)FW_LV_OBJ_ADD_EVENT_CB)(root, mp_fs_on_root_touch, MP_LV_EVENT_PRESSED, 0);
    ((fn_lv_obj_add_event_cb_t)(uintptr_t)FW_LV_OBJ_ADD_EVENT_CB)(root, mp_fs_on_root_touch, MP_LV_EVENT_RELEASED, 0);

    /* Close button top-right */
    (void)mp_fs_make_btn(root, 44, 44, MP_LV_ALIGN_TOP_RIGHT, -18, 20, 0x1E2634u, 220u, "×", mp_fs_on_close, 0);

    /* Track title & subtitle */
    s_pl.fs_title_lbl = ((fn_lv_label_create_t)(uintptr_t)FW_LV_LABEL_CREATE)(root, 0);
    if (s_pl.fs_title_lbl != 0) {
        ((fn_lvx_style_apply_t)(uintptr_t)FW_LVX_STYLE_APPLY)(s_pl.fs_title_lbl, (const void *)(uintptr_t)MP_STYLE_CJK_32, 255u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_title_lbl, MP_LV_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_title_lbl, MP_LV_STYLE_WIDTH, 320u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_title_lbl, MP_LV_STYLE_TEXT_ALIGN, MP_LV_TEXT_ALIGN_CENTER, 0u);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(s_pl.fs_title_lbl, MP_LV_ALIGN_TOP_MID, 0, 34);
    }
    s_pl.fs_sub_lbl = ((fn_lv_label_create_t)(uintptr_t)FW_LV_LABEL_CREATE)(root, 0);
    if (s_pl.fs_sub_lbl != 0) {
        ((fn_lvx_style_apply_t)(uintptr_t)FW_LVX_STYLE_APPLY)(s_pl.fs_sub_lbl, (const void *)(uintptr_t)MP_STYLE_CJK_24, 255u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_sub_lbl, MP_LV_STYLE_TEXT_COLOR, 0x8EA3BFu, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_sub_lbl, MP_LV_STYLE_WIDTH, 350u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_sub_lbl, MP_LV_STYLE_TEXT_ALIGN, MP_LV_TEXT_ALIGN_CENTER, 0u);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(s_pl.fs_sub_lbl, MP_LV_ALIGN_TOP_MID, 0, 76);
    }

    /* 3-line synced lyrics stage */
    s_pl.fs_lrc_prev_lbl = ((fn_lv_label_create_t)(uintptr_t)FW_LV_LABEL_CREATE)(root, 0);
    if (s_pl.fs_lrc_prev_lbl != 0) {
        ((fn_lvx_style_apply_t)(uintptr_t)FW_LVX_STYLE_APPLY)(s_pl.fs_lrc_prev_lbl, (const void *)(uintptr_t)MP_STYLE_CJK_24, 255u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_lrc_prev_lbl, MP_LV_STYLE_TEXT_COLOR, 0x64748Bu, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_lrc_prev_lbl, MP_LV_STYLE_WIDTH, 340u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_lrc_prev_lbl, MP_LV_STYLE_TEXT_ALIGN, MP_LV_TEXT_ALIGN_CENTER, 0u);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(s_pl.fs_lrc_prev_lbl, MP_LV_ALIGN_TOP_MID, 0, 128);
    }
    s_pl.fs_lrc_cur_lbl = ((fn_lv_label_create_t)(uintptr_t)FW_LV_LABEL_CREATE)(root, 0);
    if (s_pl.fs_lrc_cur_lbl != 0) {
        ((fn_lvx_style_apply_t)(uintptr_t)FW_LVX_STYLE_APPLY)(s_pl.fs_lrc_cur_lbl, (const void *)(uintptr_t)MP_STYLE_CJK_28, 255u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_lrc_cur_lbl, MP_LV_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_lrc_cur_lbl, MP_LV_STYLE_WIDTH, 340u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_lrc_cur_lbl, MP_LV_STYLE_TEXT_ALIGN, MP_LV_TEXT_ALIGN_CENTER, 0u);
        ((fn_lv_label_set_long_mode_t)(uintptr_t)FW_LV_LABEL_SET_LONG_MODE)(s_pl.fs_lrc_cur_lbl, MP_LV_LABEL_LONG_WRAP);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(s_pl.fs_lrc_cur_lbl, MP_LV_ALIGN_TOP_MID, 0, 166);
    }
    s_pl.fs_lrc_next_lbl = ((fn_lv_label_create_t)(uintptr_t)FW_LV_LABEL_CREATE)(root, 0);
    if (s_pl.fs_lrc_next_lbl != 0) {
        ((fn_lvx_style_apply_t)(uintptr_t)FW_LVX_STYLE_APPLY)(s_pl.fs_lrc_next_lbl, (const void *)(uintptr_t)MP_STYLE_CJK_24, 255u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_lrc_next_lbl, MP_LV_STYLE_TEXT_COLOR, 0x64748Bu, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_lrc_next_lbl, MP_LV_STYLE_WIDTH, 340u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_lrc_next_lbl, MP_LV_STYLE_TEXT_ALIGN, MP_LV_TEXT_ALIGN_CENTER, 0u);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(s_pl.fs_lrc_next_lbl, MP_LV_ALIGN_TOP_MID, 0, 236);
    }

    /* Invisible right-edge scrollable volume rail (driven by crown / vertical swipe) */
    wheel = ((fn_lv_obj_create_t)(uintptr_t)FW_LV_OBJ_CREATE)(root, 0);
    if (wheel != 0) {
        s_pl.fs_vol_wheel = wheel;
        ((fn_lv_obj_remove_style_all_t)(uintptr_t)FW_LV_OBJ_REMOVE_STYLE_ALL)(wheel);
        ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(wheel, 48, 220);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(wheel, MP_LV_ALIGN_RIGHT_MID, -6, -40);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(wheel, MP_LV_STYLE_BG_COLOR, 0x1E2634u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(wheel, MP_LV_STYLE_BG_OPA, 32u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(wheel, MP_LV_STYLE_RADIUS, 24u, 0u);
        ((fn_lv_obj_flag_t)(uintptr_t)FW_LV_OBJ_ADD_FLAG)(wheel, MP_LV_FLAG_SCROLLABLE);
        ((fn_lv_obj_add_event_cb_t)(uintptr_t)FW_LV_OBJ_ADD_EVENT_CB)(wheel, mp_fs_on_vol_scroll, MP_LV_EVENT_SCROLL, 0);
        spacer = ((fn_lv_obj_create_t)(uintptr_t)FW_LV_OBJ_CREATE)(wheel, 0);
        if (spacer != 0) {
            ((fn_lv_obj_remove_style_all_t)(uintptr_t)FW_LV_OBJ_REMOVE_STYLE_ALL)(spacer);
            ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(spacer, 4, 820);
            ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(spacer, MP_LV_ALIGN_TOP_MID, 0, 0);
        }
    }

    /* Tappable seek bar (x=36..396) */
    seek_hit = ((fn_lv_obj_create_t)(uintptr_t)FW_LV_OBJ_CREATE)(root, 0);
    if (seek_hit != 0) {
        ((fn_lv_obj_remove_style_all_t)(uintptr_t)FW_LV_OBJ_REMOVE_STYLE_ALL)(seek_hit);
        ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(seek_hit, 360, 36);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(seek_hit, MP_LV_ALIGN_TOP_MID, 0, 282);
        ((fn_lv_obj_flag_t)(uintptr_t)FW_LV_OBJ_ADD_FLAG)(seek_hit, MP_LV_FLAG_CLICKABLE);
        ((fn_lv_obj_add_event_cb_t)(uintptr_t)FW_LV_OBJ_ADD_EVENT_CB)(seek_hit, mp_fs_on_seek, MP_LV_EVENT_CLICKED, 0);
        seek_bg = ((fn_lv_obj_create_t)(uintptr_t)FW_LV_OBJ_CREATE)(seek_hit, 0);
        if (seek_bg != 0) {
            ((fn_lv_obj_remove_style_all_t)(uintptr_t)FW_LV_OBJ_REMOVE_STYLE_ALL)(seek_bg);
            ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(seek_bg, 360, 6);
            ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(seek_bg, MP_LV_ALIGN_CENTER, 0, 0);
            ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(seek_bg, MP_LV_STYLE_RADIUS, 3u, 0u);
            ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(seek_bg, MP_LV_STYLE_BG_COLOR, 0xFFFFFFu, 0u);
            ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(seek_bg, MP_LV_STYLE_BG_OPA, 48u, 0u);
            seek_fill = ((fn_lv_obj_create_t)(uintptr_t)FW_LV_OBJ_CREATE)(seek_bg, 0);
            if (seek_fill != 0) {
                s_pl.fs_prog_fill = seek_fill;
                ((fn_lv_obj_remove_style_all_t)(uintptr_t)FW_LV_OBJ_REMOVE_STYLE_ALL)(seek_fill);
                ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(seek_fill, 0, 6);
                ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(seek_fill, MP_LV_ALIGN_LEFT_MID, 0, 0);
                ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(seek_fill, MP_LV_STYLE_RADIUS, 3u, 0u);
                ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(seek_fill, MP_LV_STYLE_BG_COLOR, 0xA78BFAu, 0u);
                ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(seek_fill, MP_LV_STYLE_BG_OPA, 255u, 0u);
            }
        }
    }
    s_pl.fs_pos_lbl = ((fn_lv_label_create_t)(uintptr_t)FW_LV_LABEL_CREATE)(root, 0);
    if (s_pl.fs_pos_lbl != 0) {
        ((fn_lvx_style_apply_t)(uintptr_t)FW_LVX_STYLE_APPLY)(s_pl.fs_pos_lbl, (const void *)(uintptr_t)MP_STYLE_CJK_24, 255u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_pos_lbl, MP_LV_STYLE_TEXT_COLOR, 0x94A3B8u, 0u);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(s_pl.fs_pos_lbl, MP_LV_ALIGN_TOP_LEFT, 36, 316);
    }
    s_pl.fs_dur_lbl = ((fn_lv_label_create_t)(uintptr_t)FW_LV_LABEL_CREATE)(root, 0);
    if (s_pl.fs_dur_lbl != 0) {
        ((fn_lvx_style_apply_t)(uintptr_t)FW_LVX_STYLE_APPLY)(s_pl.fs_dur_lbl, (const void *)(uintptr_t)MP_STYLE_CJK_24, 255u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_dur_lbl, MP_LV_STYLE_TEXT_COLOR, 0x94A3B8u, 0u);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(s_pl.fs_dur_lbl, MP_LV_ALIGN_TOP_RIGHT, -36, 316);
    }

    /* Volume bar row */
    (void)mp_fs_make_btn(root, 68, 38, MP_LV_ALIGN_TOP_LEFT, 36, 354, 0x1E2634u, 220u, "音-", mp_fs_on_vol_dn, 0);
    (void)mp_fs_make_btn(root, 68, 38, MP_LV_ALIGN_TOP_RIGHT, -36, 354, 0x1E2634u, 220u, "音+", mp_fs_on_vol_up, 0);
    vbg = ((fn_lv_obj_create_t)(uintptr_t)FW_LV_OBJ_CREATE)(root, 0);
    if (vbg != 0) {
        ((fn_lv_obj_remove_style_all_t)(uintptr_t)FW_LV_OBJ_REMOVE_STYLE_ALL)(vbg);
        ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(vbg, 160, 6);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(vbg, MP_LV_ALIGN_TOP_MID, 0, 380);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(vbg, MP_LV_STYLE_RADIUS, 3u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(vbg, MP_LV_STYLE_BG_COLOR, 0xFFFFFFu, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(vbg, MP_LV_STYLE_BG_OPA, 40u, 0u);
        vfill = ((fn_lv_obj_create_t)(uintptr_t)FW_LV_OBJ_CREATE)(vbg, 0);
        if (vfill != 0) {
            s_pl.fs_vol_fill = vfill;
            ((fn_lv_obj_remove_style_all_t)(uintptr_t)FW_LV_OBJ_REMOVE_STYLE_ALL)(vfill);
            ((fn_lv_obj_set_size_t)(uintptr_t)FW_LV_OBJ_SET_SIZE)(vfill, 0, 6);
            ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(vfill, MP_LV_ALIGN_LEFT_MID, 0, 0);
            ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(vfill, MP_LV_STYLE_RADIUS, 3u, 0u);
            ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(vfill, MP_LV_STYLE_BG_COLOR, 0x38BDF8u, 0u);
            ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(vfill, MP_LV_STYLE_BG_OPA, 255u, 0u);
        }
    }
    s_pl.fs_vol_lbl = ((fn_lv_label_create_t)(uintptr_t)FW_LV_LABEL_CREATE)(root, 0);
    if (s_pl.fs_vol_lbl != 0) {
        ((fn_lvx_style_apply_t)(uintptr_t)FW_LVX_STYLE_APPLY)(s_pl.fs_vol_lbl, (const void *)(uintptr_t)MP_STYLE_CJK_24, 255u, 0u);
        ((fn_lv_obj_set_local_style_prop_t)(uintptr_t)FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(s_pl.fs_vol_lbl, MP_LV_STYLE_TEXT_COLOR, 0xDCE6F2u, 0u);
        ((fn_lv_obj_align_t)(uintptr_t)FW_LV_OBJ_ALIGN)(s_pl.fs_vol_lbl, MP_LV_ALIGN_TOP_MID, 0, 350);
    }

    /* Bottom transport controls */
    (void)mp_fs_make_btn(root, 68, 50, MP_LV_ALIGN_BOTTOM_MID, -162, -46, 0x1E2634u, 200u, "列表", mp_fs_on_mode, &s_pl.fs_mode_lbl);
    (void)mp_fs_make_btn(root, 72, 50, MP_LV_ALIGN_BOTTOM_MID, -88, -46, 0x1E2634u, 230u, "上曲", mp_fs_on_prev, 0);
    (void)mp_fs_make_btn(root, 96, 56, MP_LV_ALIGN_BOTTOM_MID, 0, -43, 0xA78BFAu, 150u, "播放", mp_fs_on_play, &s_pl.fs_play_lbl);
    (void)mp_fs_make_btn(root, 72, 50, MP_LV_ALIGN_BOTTOM_MID, 88, -46, 0x1E2634u, 230u, "下曲", mp_fs_on_next, 0);
    (void)mp_fs_make_btn(root, 68, 50, MP_LV_ALIGN_BOTTOM_MID, 162, -46, 0x1E2634u, 200u, "定时", mp_fs_on_sleep, &s_pl.fs_sleep_lbl);

    mp_update_fullscreen();
    mp_sync_timers(ctx);
}

static void mp_close_fullscreen(const struct canopus_context_v1 *ctx)
{
    s_pl.fs_close_pending = 0u;
    if (!s_pl.fs_open && s_pl.fs_root == 0) return;
    if (s_pl.cfg_dirty) {
        mp_save_cfg(ctx);
        s_pl.cfg_dirty = 0u;
    }
    if (s_pl.fs_root != 0) {
        void *root = s_pl.fs_root;
        s_pl.fs_root = 0;
        ((fn_lv_obj_delete_t)(uintptr_t)FW_LV_OBJ_DELETE)(root);
    }
    s_pl.fs_root = 0;
    s_pl.fs_title_lbl = 0;
    s_pl.fs_sub_lbl = 0;
    s_pl.fs_lrc_prev_lbl = 0;
    s_pl.fs_lrc_cur_lbl = 0;
    s_pl.fs_lrc_next_lbl = 0;
    s_pl.fs_prog_fill = 0;
    s_pl.fs_pos_lbl = 0;
    s_pl.fs_dur_lbl = 0;
    s_pl.fs_vol_wheel = 0;
    s_pl.fs_vol_fill = 0;
    s_pl.fs_vol_lbl = 0;
    s_pl.fs_mode_lbl = 0;
    s_pl.fs_play_lbl = 0;
    s_pl.fs_sleep_lbl = 0;
    s_pl.fs_open = 0u;
    s_pl.fs_touch_active = 0u;
    if (!s_pl.ui_open && (s_pl.playing || s_pl.paused)) {
        s_pl.island_dismissed = 0u;
        mp_sync_island(ctx, 1);
    }
    mp_sync_timers(ctx);
}

/* ---- Super Island (o65m_core) background takeover bridge (foreground LVGL thread only) ---- */

static void mp_clear_island(const struct canopus_context_v1 *ctx)
{
    const o65m_mvg_api_v1_t *mvg = mp_get_mvg_api(ctx);
    if (mvg != 0 && o65m_mvg_has_media_island(mvg) && s_pl.island_pill_id != 0u) {
        (void)mvg->clear_media_island(s_pl.island_pill_id);
    }
    s_pl.island_pill_id = 0u;
    s_pl.island_dirty = 0u;
    s_pl.island_last_prog = -2;
    s_pl.island_last_lrc_idx = -2;
    s_pl.island_last_track_idx = 0xFFFFFFFFu;
    s_pl.island_last_sec = 0xFFFFFFFFu;
    s_pl.island_last_vol = 255u;
}

static void mp_on_island_event(uint32_t pill_id, uint32_t event, void *user_data)
{
    (void)user_data;
    if (s_pl.island_pill_id != 0u && pill_id != s_pl.island_pill_id) return;

    switch (event) {
    case O65M_MVG_PILL_EV_DISMISS:
        s_pl.island_dismissed = 1u;
        s_pl.island_pill_id = 0u;
        mp_sync_timers(s_pl.ctx);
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
            uint32_t next = (s_pl.play_mode == MP_MODE_SHUFFLE)
                ? mp_pick_shuffle_index(s_pl.cur_index, s_pl.track_count, &s_pl.shuffle_rng)
                : ((s_pl.cur_index + 1u) % s_pl.track_count);
            s_pl.island_dismissed = 0u;
            (void)mp_play_index(next);
            mp_sync_island(s_pl.ctx, 1);
        }
        return;
    case O65M_MVG_PILL_EV_MEDIA_PLAY:
        mp_toggle_play_pause();
        mp_sync_island(s_pl.ctx, 1);
        return;
    case O65M_MVG_PILL_EV_MEDIA_VOL_DOWN:
        s_pl.vol_pct = (s_pl.vol_pct < 5u) ? 0u : (uint8_t)(s_pl.vol_pct - 5u);
        mp_apply_volume();
        s_pl.cfg_dirty = 1u;
        mp_sync_island(s_pl.ctx, 1);
        return;
    case O65M_MVG_PILL_EV_MEDIA_VOL_UP:
        s_pl.vol_pct = (s_pl.vol_pct + 5u > 100u) ? 100u : (uint8_t)(s_pl.vol_pct + 5u);
        mp_apply_volume();
        s_pl.cfg_dirty = 1u;
        mp_sync_island(s_pl.ctx, 1);
        return;
    case O65M_MVG_PILL_EV_TAP:
        mp_open_fullscreen(s_pl.ctx);
        return;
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

    if (s_pl.ui_open || s_pl.fs_open || (!s_pl.playing && !s_pl.paused) || s_pl.track_count == 0u) {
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
        s_pl.vol_pct == s_pl.island_last_vol &&
        !need_sec_tick) {
        return;
    }

    mvg = mp_get_mvg_api(ctx);
    if (mvg == 0 || !o65m_mvg_has_media_island(mvg)) {
        s_pl.island_pill_id = 0u;
        s_pl.island_dirty = 0u;
        return;
    }

    mp_format_island_texts(s_pl.tracks[s_pl.cur_index].path,
                           s_pl.playing,
                           s_pl.last_pos_ms, s_pl.last_dur_ms,
                           cur_lrc,
                           s_pl.island_title_buf, (uint32_t)sizeof(s_pl.island_title_buf),
                           s_pl.island_compact_buf, (uint32_t)sizeof(s_pl.island_compact_buf),
                           s_pl.island_sub_buf, (uint32_t)sizeof(s_pl.island_sub_buf));
    if (s_pl.cur_tag_title[0] != '\0') {
        s_pl.island_title_buf[0] = '\0';
        (void)mp_append_str(s_pl.island_title_buf, 0u, (uint32_t)sizeof(s_pl.island_title_buf),
                            s_pl.cur_tag_title);
        if (s_lrc.count == 0u || cur_lrc < 0) {
            s_pl.island_compact_buf[0] = '\0';
            (void)mp_append_str(s_pl.island_compact_buf, 0u, (uint32_t)sizeof(s_pl.island_compact_buf),
                                s_pl.cur_tag_title);
        }
    }

    opts.struct_size  = (uint32_t)sizeof(opts);
    opts.title        = s_pl.island_title_buf;
    opts.compact_text = s_pl.island_compact_buf;
    opts.subtitle     = s_pl.island_sub_buf;
    opts.playing      = s_pl.playing;
    opts.vol_valid    = 1u;
    opts.vol_pct      = s_pl.vol_pct;
    opts.reserved0    = 0u;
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
        s_pl.island_last_vol       = s_pl.vol_pct;
    } else {
        s_pl.island_pill_id = 0u;
        s_pl.island_dirty = 0u;
    }
}

/* ---- Split timers: background (auto-next / A2DP / sleep / sync) & foreground (UI / Island) ---- */

static void mp_on_poll_tick(const struct canopus_context_v1 *ctx,
                            int32_t timer_id, void *user_data)
{
    uint8_t cur_a2dp;
    (void)timer_id;
    (void)user_data;

    /* 1. Bluetooth A2DP disconnect auto-pause */
    cur_a2dp = mp_read_a2dp_state();
    if (s_pl.last_a2dp_state == 2u && cur_a2dp == 0u && s_pl.playing && s_pl.mp != 0) {
        fn_mp_simple_t fn_pause = (fn_mp_simple_t)(uintptr_t)FW_MP_PAUSE;
        if (fn_pause(s_pl.mp) == 0) {
            s_pl.paused = 1u;
            s_pl.playing = 0u;
            s_pl.bt_auto_paused = 1u;
            mp_save_cfg(ctx);
            s_pl.island_dirty = 1u;
        }
    }
    s_pl.last_a2dp_state = cur_a2dp;

    /* 2. Sleep timer check */
    if (s_pl.sleep_end_ms && mp_sleep_due(mp_now_ms(ctx))) {
        mp_stop_and_close();
        mp_save_cfg(ctx);
    }

    /* 3. Non-blocking HTTP music sync task poll */
    mp_poll_sync_task();

    /* 4. Background auto-next */
    if (s_pl.need_auto_next) {
        s_pl.need_auto_next = 0u;
        if (s_pl.track_count == 0u) {
            s_pl.island_dirty = 1u;
        } else if (s_pl.play_mode == MP_MODE_LOOP_ONE) {
            (void)mp_play_index(s_pl.cur_index);
        } else if (s_pl.play_mode == MP_MODE_SHUFFLE) {
            uint32_t next = mp_pick_shuffle_index(s_pl.cur_index, s_pl.track_count, &s_pl.shuffle_rng);
            (void)mp_play_index(next);
        } else if (s_pl.play_mode == MP_MODE_LOOP_ALL) {
            (void)mp_play_index((s_pl.cur_index + 1u) % s_pl.track_count);
        }
        s_pl.island_dismissed = 0u;
        s_pl.island_dirty = 1u;
    }

    mp_sync_timers(ctx);
}

static int mp_need_fg_timer(void)
{
    if (s_pl.fs_open || s_pl.fs_close_pending || s_pl.sync_need_rescan) {
        return 1;
    }
    if (s_pl.ui_open) return s_pl.playing || s_pl.island_dirty;
    if ((s_pl.island_pill_id && !s_pl.paused) || (s_pl.island_dirty && !s_pl.island_dismissed)) {
        return 1;
    }
    if (s_pl.playing && !s_pl.island_dismissed &&
        (!s_pl.mvg_checked || o65m_mvg_has_media_island(s_pl.mvg_api))) {
        return 1;
    }
    return 0;
}

static void mp_destroy_timer(const struct canopus_context_v1 *ctx, int32_t *timer_id)
{
    if (*timer_id < 0) return;
    if (ctx != 0 && ctx->time != 0) {
        if (ctx->time->timer_stop != 0) {
            (void)ctx->time->timer_stop(ctx, *timer_id);
        }
        if (ctx->time->timer_destroy != 0) {
            (void)ctx->time->timer_destroy(ctx, *timer_id);
        }
    }
    *timer_id = -1;
}

static void mp_on_fg_tick(const struct canopus_context_v1 *ctx,
                          int32_t timer_id, void *user_data)
{
    (void)timer_id;
    (void)user_data;

    if (s_pl.fs_close_pending) {
        mp_close_fullscreen(ctx);
    }

    if (s_pl.sync_need_rescan) {
        s_pl.sync_need_rescan = 0u;
        mp_scan_library();
        if (s_pl.track_count > 0u) {
            mp_load_tags_for_index(ctx, s_pl.cur_index);
            mp_load_lyrics_for_index(ctx, s_pl.cur_index);
        }
        s_pl.island_dirty = 1u;
    }

    if (s_pl.fs_open || s_pl.ui_open || s_pl.playing || s_pl.paused) {
        mp_sync_vol_from_core(ctx);
    }

    if (s_pl.fs_open) {
        if (s_pl.playing) {
            mp_poll_progress();
            s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
        }
        mp_update_fullscreen();
        return;
    }

    if (s_pl.ui_open) {
        if (s_pl.island_dirty) {
            s_pl.island_dirty = 0u;
            mp_refresh_ui_if_open();
        }
        if (!s_pl.playing) {
            mp_sync_timers(ctx);
            return;
        }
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
        mp_sync_timers(ctx);
        return;
    }
    if (s_pl.island_dismissed) {
        mp_sync_timers(ctx);
        return;
    }

    if (s_pl.playing) {
        mp_poll_progress();
        s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
    }
    mp_sync_island(ctx, 0);
    mp_sync_timers(ctx);
}

static void mp_sync_timers(const struct canopus_context_v1 *ctx)
{
    if (s_pl.shutting_down) return;
    int need_bg = mp_need_bg_timer();
    int need_fg = mp_need_fg_timer();

    if (ctx == 0) ctx = s_pl.ctx;

    if (!need_bg) {
        mp_destroy_timer(ctx, &s_pl.poll_timer_id);
    } else if (s_pl.poll_timer_id < 0 && ctx != 0 && ctx->time != 0 &&
               ctx->time->timer_create != 0 && ctx->time->timer_start != 0) {
        s_pl.poll_timer_id = ctx->time->timer_create(ctx, MP_POLL_MS, 1, mp_on_poll_tick, 0);
        if (s_pl.poll_timer_id >= 0) {
            if (canopus_services_has(ctx, CANOPUS_SVC_TIME, 2u) &&
                ctx->time->timer_set_background != 0) {
                (void)ctx->time->timer_set_background(ctx, s_pl.poll_timer_id, 1);
            }
            if (ctx->time->timer_start(ctx, s_pl.poll_timer_id) != 0)
                mp_destroy_timer(ctx, &s_pl.poll_timer_id);
        }
    }

    if (!need_fg) {
        mp_destroy_timer(ctx, &s_pl.fg_timer_id);
    } else if (s_pl.fg_timer_id < 0 && ctx != 0 && ctx->time != 0 &&
               ctx->time->timer_create != 0 && ctx->time->timer_start != 0) {
        s_pl.fg_timer_id = ctx->time->timer_create(ctx, MP_POLL_MS, 1, mp_on_fg_tick, 0);
        if (s_pl.fg_timer_id >= 0) {
            if (ctx->time->timer_start(ctx, s_pl.fg_timer_id) != 0)
                mp_destroy_timer(ctx, &s_pl.fg_timer_id);
        }
    }
}

static void mp_stop_poll_timer(const struct canopus_context_v1 *ctx)
{
    mp_destroy_timer(ctx, &s_pl.fg_timer_id);
    mp_destroy_timer(ctx, &s_pl.poll_timer_id);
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
    } else if (mp_starts_with(s_pl.cmd_buf, "SLEEP ")) {
        uint32_t mins = mp_parse_u32(s_pl.cmd_buf + 6u);
        if (mins > 240u) mins = 240u;
        mp_set_sleep_minutes(ctx, mins);
        mp_send_text(ctx, "OK SLEEP");
        s_pl.island_dirty = 1u;
    } else if (mp_starts_with(s_pl.cmd_buf, "SET_SYNC_URL ")) {
        const char *u = s_pl.cmd_buf + 13u;
        if (mp_starts_with(u, "http://")) {
            s_pl.sync_base_url[0] = '\0';
            (void)mp_append_str(s_pl.sync_base_url, 0u, (uint32_t)sizeof(s_pl.sync_base_url), u);
            mp_save_sync_url(ctx);
            mp_send_text(ctx, "OK SYNC_URL");
        } else {
            mp_send_text(ctx, "ERR BAD_URL");
        }
    } else if (mp_streq(s_pl.cmd_buf, "SYNC") || mp_starts_with(s_pl.cmd_buf, "SYNC ")) {
        const char *u = mp_starts_with(s_pl.cmd_buf, "SYNC ") ? (s_pl.cmd_buf + 5u) : 0;
        if (mp_start_sync(u) == 0) {
            mp_send_text(ctx, "OK SYNC_STARTED");
        } else {
            mp_send_text(ctx, "ERR SYNC_BUSY_OR_FAIL");
        }
    } else if (mp_streq(s_pl.cmd_buf, "SYNC_STATUS")) {
        uint32_t pos = 0u;
        s_pl.resp_buf[0] = '\0';
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), "SYNC ");
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf),
                            s_pl.sync_active ? "running" : "idle");
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " ");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.sync_idx);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), "/");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.sync_total);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " ok=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.sync_ok);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " skip=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.sync_skip);
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " fail=");
        (void)mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.sync_fail);
        mp_send_text(ctx, s_pl.resp_buf);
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
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " sleep=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), mp_sleep_remaining_min(ctx));
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " a2dp=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), mp_read_a2dp_state());
        if (s_pl.track_count > 0u) {
            pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " ");
            (void)mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf),
                                s_pl.tracks[s_pl.cur_index].name);
        }
        mp_send_text(ctx, s_pl.resp_buf);
    } else {
        mp_send_text(ctx, "ERR UNKNOWN_CMD");
    }
    mp_sync_timers(ctx);
}

/* ---- Native Canopus Manager UI ---- */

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

static int32_t render_sync_ui(const struct canopus_context_v1 *ctx,
                              struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    uint32_t pos = 0u;
    int32_t rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) return rc;

    s_pl.sync_status_buf[0] = '\0';
    if (s_pl.sync_active) {
        pos = mp_append_str(s_pl.sync_status_buf, 0u, (uint32_t)sizeof(s_pl.sync_status_buf), "同步中 ");
        pos = mp_append_u32(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), s_pl.sync_idx);
        pos = mp_append_str(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), "/");
        pos = mp_append_u32(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), s_pl.sync_total);
        pos = mp_append_str(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), " 成功:");
        (void)mp_append_u32(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), s_pl.sync_ok);
    } else if (s_pl.sync_ok > 0u || s_pl.sync_skip > 0u || s_pl.sync_fail > 0u) {
        pos = mp_append_str(s_pl.sync_status_buf, 0u, (uint32_t)sizeof(s_pl.sync_status_buf), "完成 成功:");
        pos = mp_append_u32(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), s_pl.sync_ok);
        pos = mp_append_str(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), " 跳过:");
        pos = mp_append_u32(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), s_pl.sync_skip);
        pos = mp_append_str(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), " 失败:");
        (void)mp_append_u32(s_pl.sync_status_buf, pos, (uint32_t)sizeof(s_pl.sync_status_buf), s_pl.sync_fail);
    } else {
        (void)mp_append_str(s_pl.sync_status_buf, 0u, (uint32_t)sizeof(s_pl.sync_status_buf), "就绪 · 同步 /music_manifest.txt");
    }

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "同步歌曲与歌词", mp_strlen("同步歌曲与歌词")
        };
        rc = ctx->ui->navigation_page(tree, 4u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "bt-net / 局域网中转站", mp_strlen("bt-net / 局域网中转站")
        };
        rc = ctx->ui->section(tree, 80u, &sec);
    }
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 81u, "服务地址", s_pl.sync_base_url);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 82u, "同步状态", s_pl.sync_status_buf);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "操作", mp_strlen("操作")
        };
        rc = ctx->ui->section(tree, 83u, &sec);
    }
    if (rc == CANOPUS_UI_OK) rc = add_action(ctx, tree, 84u, "一键同步全部歌曲与歌词", "自动跳过已存在文件", EV_SYNC_START, s_pl.sync_active ? 0u : 1u);
    if (rc == CANOPUS_UI_OK) rc = add_action(ctx, tree, 85u, "切换网段", "Termux / 192.168.1 / 31 / 0", EV_SYNC_SUBNET, 1u);
    if (rc == CANOPUS_UI_OK) rc = add_action(ctx, tree, 86u, "末位 IP +100", "调整电脑局域网 IP", EV_SYNC_OCT_P100, 1u);
    if (rc == CANOPUS_UI_OK) rc = add_action(ctx, tree, 87u, "末位 IP +10", "调整电脑局域网 IP", EV_SYNC_OCT_P10, 1u);
    if (rc == CANOPUS_UI_OK) rc = add_action(ctx, tree, 88u, "末位 IP +1", "调整电脑局域网 IP", EV_SYNC_OCT_P1, 1u);
    if (rc == CANOPUS_UI_OK) rc = add_action(ctx, tree, 89u, "末位 IP -10", "调整电脑局域网 IP", EV_SYNC_OCT_M10, 1u);
    if (rc == CANOPUS_UI_OK) rc = add_action(ctx, tree, 90u, "末位 IP -1", "调整电脑局域网 IP", EV_SYNC_OCT_M1, 1u);
    if (rc == CANOPUS_UI_OK) rc = add_action(ctx, tree, 91u, "返回播放器", "回到控制主页", EV_SYNC_BACK, 1u);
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
    uint32_t total_pages = (s_pl.track_count == 0u) ? 1u : ((s_pl.track_count + MP_LIB_PAGE_SIZE - 1u) / MP_LIB_PAGE_SIZE);
    uint32_t start;
    uint32_t end;
    int32_t rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) return rc;

    if (s_pl.lib_page >= total_pages) s_pl.lib_page = 0u;
    start = s_pl.lib_page * MP_LIB_PAGE_SIZE;
    end = start + MP_LIB_PAGE_SIZE;
    if (end > s_pl.track_count) end = s_pl.track_count;

    /* Budget for 7 full name/path pairs plus controls in the 1536-byte UI pool. */
    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "本地曲库", mp_strlen("本地曲库")
        };
        rc = ctx->ui->navigation_page(tree, 3u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        uint32_t sp = 0u;
        s_pl.ui_lib_sub[0] = '\0';
        sp = mp_append_str(s_pl.ui_lib_sub, sp, sizeof(s_pl.ui_lib_sub),
                           s_pl.has_user_tracks ? "本地曲库 " : "系统示例 ");
        sp = mp_append_u32(s_pl.ui_lib_sub, sp, sizeof(s_pl.ui_lib_sub), s_pl.lib_page + 1u);
        sp = mp_append_str(s_pl.ui_lib_sub, sp, sizeof(s_pl.ui_lib_sub), "/");
        (void)mp_append_u32(s_pl.ui_lib_sub, sp, sizeof(s_pl.ui_lib_sub), total_pages);
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), s_pl.ui_lib_sub, mp_strlen(s_pl.ui_lib_sub)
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
    if (rc == CANOPUS_UI_OK && total_pages > 1u) {
        rc = add_action(ctx, tree, 53u, "上一页", "向前翻页", EV_LIB_PREV_PAGE, s_pl.lib_page > 0u ? 1u : 0u);
    }
    if (rc == CANOPUS_UI_OK && total_pages > 1u) {
        rc = add_action(ctx, tree, 54u, "下一页", "向后翻页", EV_LIB_NEXT_PAGE, (s_pl.lib_page + 1u < total_pages) ? 1u : 0u);
    }
    for (i = start; i < end && rc == CANOPUS_UI_OK; i++) {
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
    uint32_t sl_min;
    uint8_t has_tracks = (s_pl.track_count > 0u) ? 1u : 0u;
    uint8_t can_seek = (s_pl.mp != 0 && (s_pl.playing || s_pl.paused)) ? 1u : 0u;
    const char *cur_name = has_tracks
        ? (s_pl.cur_tag_title[0] != '\0' ? s_pl.cur_tag_title : s_pl.tracks[s_pl.cur_index].name)
        : "无音频文件";
    int32_t rc;

    if (ctx == 0 || ctx->ui == 0 || ui == 0) return -1;
    if (s_pl.ui_view == MP_VIEW_LIBRARY) {
        return render_library_ui(ctx, ui);
    }
    if (s_pl.ui_view == MP_VIEW_LYRICS) {
        return render_lyrics_ui(ctx, ui);
    }
    if (s_pl.ui_view == MP_VIEW_SYNC) {
        return render_sync_ui(ctx, ui);
    }

    s_pl.ui_status_buf[0] = '\0';
    pos = 0u;
    if (s_pl.playing) {
        pos = mp_append_str(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf), "播放中 · ");
    } else if (s_pl.paused) {
        pos = mp_append_str(s_pl.ui_status_buf, pos, sizeof(s_pl.ui_status_buf),
                            s_pl.bt_auto_paused ? "耳机断开暂停 · " : "已暂停 · ");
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

    sl_min = mp_sleep_remaining_min(ctx);
    s_pl.ui_sleep_buf[0] = '\0';
    if (sl_min > 0u) {
        pos = mp_append_str(s_pl.ui_sleep_buf, 0u, sizeof(s_pl.ui_sleep_buf), "剩余 ");
        pos = mp_append_u32(s_pl.ui_sleep_buf, pos, sizeof(s_pl.ui_sleep_buf), sl_min);
        (void)mp_append_str(s_pl.ui_sleep_buf, pos, sizeof(s_pl.ui_sleep_buf), " 分钟后停止");
    } else {
        (void)mp_append_str(s_pl.ui_sleep_buf, 0u, sizeof(s_pl.ui_sleep_buf), "关闭 (点此切换 15/30/60分)");
    }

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

    /* 24 nodes total (strictly <= CANOPUS_UI_MAX_NODES=32) */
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
        rc = add_action(ctx, tree, 9u, "全屏播放页 (表冠调音)", "大字歌词 · 点按进度条", EV_OPEN_FULLSCREEN, 1u);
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
        rc = add_action(ctx, tree, 25u, "同步歌曲与歌词 (bt-net)", "从中转站一键拉取", EV_OPEN_SYNC, 1u);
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
        rc = add_action(ctx, tree, 26u, "睡眠定时", s_pl.ui_sleep_buf, EV_CYCLE_SLEEP, 1u);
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
    s_pl.mvg_checked = 0u;
    mp_sync_vol_from_core(ctx);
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
    mp_sync_timers(ctx);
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
    case EV_OPEN_FULLSCREEN:
        mp_open_fullscreen(ctx);
        break;
    case EV_CYCLE_SLEEP:
        mp_cycle_sleep_preset(ctx);
        break;
    case EV_LIB_PREV_PAGE:
        if (s_pl.lib_page > 0u) s_pl.lib_page--;
        break;
    case EV_LIB_NEXT_PAGE:
        s_pl.lib_page++;
        break;
    case EV_OPEN_SYNC:
        s_pl.ui_view = MP_VIEW_SYNC;
        break;
    case EV_SYNC_START:
        (void)mp_start_sync(0);
        break;
    case EV_SYNC_SUBNET:
        s_pl.sync_subnet_idx = (uint8_t)((s_pl.sync_subnet_idx + 1u) & 3u);
        mp_build_sync_preset_url();
        mp_save_sync_url(ctx);
        break;
    case EV_SYNC_OCT_P100:
        if (s_pl.sync_subnet_idx == 0u) s_pl.sync_subnet_idx = 1u;
        s_pl.sync_last_oct = (uint8_t)((s_pl.sync_last_oct + 100u > 254u) ? 254u : (s_pl.sync_last_oct + 100u));
        mp_build_sync_preset_url();
        mp_save_sync_url(ctx);
        break;
    case EV_SYNC_OCT_P10:
        if (s_pl.sync_subnet_idx == 0u) s_pl.sync_subnet_idx = 1u;
        s_pl.sync_last_oct = (uint8_t)((s_pl.sync_last_oct + 10u > 254u) ? 254u : (s_pl.sync_last_oct + 10u));
        mp_build_sync_preset_url();
        mp_save_sync_url(ctx);
        break;
    case EV_SYNC_OCT_P1:
        if (s_pl.sync_subnet_idx == 0u) s_pl.sync_subnet_idx = 1u;
        s_pl.sync_last_oct = (uint8_t)((s_pl.sync_last_oct + 1u > 254u) ? 254u : (s_pl.sync_last_oct + 1u));
        mp_build_sync_preset_url();
        mp_save_sync_url(ctx);
        break;
    case EV_SYNC_OCT_M10:
        if (s_pl.sync_subnet_idx == 0u) s_pl.sync_subnet_idx = 1u;
        s_pl.sync_last_oct = (uint8_t)((s_pl.sync_last_oct <= 11u) ? 1u : (s_pl.sync_last_oct - 10u));
        mp_build_sync_preset_url();
        mp_save_sync_url(ctx);
        break;
    case EV_SYNC_OCT_M1:
        if (s_pl.sync_subnet_idx == 0u) s_pl.sync_subnet_idx = 1u;
        s_pl.sync_last_oct = (uint8_t)((s_pl.sync_last_oct <= 2u) ? 1u : (s_pl.sync_last_oct - 1u));
        mp_build_sync_preset_url();
        mp_save_sync_url(ctx);
        break;
    case EV_LIB_BACK:
    case EV_LYRICS_BACK:
    case EV_SYNC_BACK:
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
    if (s_pl.ui_view == MP_VIEW_LIBRARY || s_pl.ui_view == MP_VIEW_LYRICS ||
        s_pl.ui_view == MP_VIEW_SYNC) {
        s_pl.ui_view = MP_VIEW_MAIN;
        (void)render_ui(ctx, ui);
        return 0;
    }
    return 1;
}

static void ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)user_data;
    if (s_pl.cfg_dirty || s_pl.playing || s_pl.paused) {
        mp_save_cfg(ctx);
        s_pl.cfg_dirty = 0u;
    }
    s_pl.ui_open = 0u;
    s_pl.ui_view = MP_VIEW_MAIN;
    s_pl.ui_ctx = 0;
    if (s_pl.fs_open) {
        mp_close_fullscreen(ctx);
        return;
    }
    if (s_pl.playing || s_pl.paused) {
        s_pl.island_dismissed = 0u;
        mp_poll_progress();
        s_lrc.cur_idx = mp_lrc_find_index(s_pl.last_pos_ms);
        mp_sync_island(ctx, 1);
    }
    mp_sync_timers(ctx);
}

static void ui_on_pause(const struct canopus_context_v1 *ctx, uint32_t route, void *user_data)
{
    (void)route;
    (void)user_data;
    s_pl.ui_ctx = 0;
    s_pl.ui_open = 0u;
    mp_close_fullscreen(ctx);
    mp_sync_timers(ctx);
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "音乐播放器",
    ui_on_open,
    ui_on_event,
    ui_on_back,
    ui_on_close,
    0, 0u, 0, ui_on_pause,
};

/* ---- Module lifecycle ---- */

static int32_t mod_prepare(const struct canopus_context_v1 *ctx)
{
    if (!s_pl.inited) {
        s_pl.vol_pct = 80u;
        s_pl.core_last_vol = 255u;
        s_pl.vol_readback_pct = -1;
        s_pl.play_mode = MP_MODE_LOOP_ALL;
        s_pl.poll_timer_id = -1;
        s_pl.fg_timer_id = -1;
        s_pl.sync_pid = -1;
        s_pl.sync_last_oct = 100u;
        s_pl.shuffle_rng = 0x13579BDFu;
        s_pl.ui_last_sec = 0xFFFFFFFFu;
        s_pl.lrc_track_idx = 0xFFFFFFFFu;
        s_pl.island_last_prog = -2;
        s_pl.island_last_lrc_idx = -2;
        s_pl.island_last_track_idx = 0xFFFFFFFFu;
        s_pl.island_last_sec = 0xFFFFFFFFu;
        s_pl.island_last_vol = 255u;
        s_pl.last_a2dp_state = mp_read_a2dp_state();
        s_pl.inited = 1u;
    }
    s_pl.ctx = ctx;
    return 0;
}

static int32_t mod_activate(const struct canopus_context_v1 *ctx)
{
    (void)mod_prepare(ctx);
    s_pl.shutting_down = 0u;
    s_pl.mvg_checked = 0u;
    mp_load_cfg(ctx);
    {
        const o65m_mvg_api_v1_t *mvg = mp_get_mvg_api(ctx);
        if (mvg != 0 && o65m_mvg_has_media_volume(mvg)) {
            (void)mvg->set_media_volume((uint32_t)s_pl.vol_pct, O65M_VOL_MASK_ALL_MEDIA);
            s_pl.core_last_vol = s_pl.vol_pct;
        }
    }
    mp_scan_library();
    mp_sync_timers(ctx);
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
    if (s_pl.shutting_down) return 0;
    s_pl.shutting_down = 1u;
    s_pl.ui_open = 0u;
    s_pl.ui_ctx = 0;
    s_pl.sync_need_rescan = 0u;
    mp_stop_poll_timer(ctx);
    if (s_pl.sync_pid > 0) {
        int st = 0;
        /* Wait for curl sync task before module .text/.bss unloads */
        (void)((fn_waitpid_t)(uintptr_t)FW_WAITPID)(s_pl.sync_pid, &st, 0);
        s_pl.sync_pid = -1;
    }
    s_pl.sync_active = 0u;
    s_pl.sync_phase = 0u;
    mp_save_cfg(ctx);
    mp_stop_and_close();
    mp_close_fullscreen(ctx);
    mp_clear_island(ctx);
    s_pl.mvg_api = 0;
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
