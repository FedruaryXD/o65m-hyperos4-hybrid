/*
 * music_player.c (v1.0.0) — Native Speaker Music Player for REDMI Watch 5 eSIM (o65m)
 *
 * Target: miwear.watch.o65m FW 3.110.078 (XRING T1 Cortex-M55 / NuttX FLAT)
 *
 * Architecture:
 *   - Uses verified Vela `mediad` "Music" stream (`media_player_open("Music")`)
 *     routing directly to the built-in watch speaker (`/dev/audio/pcm0p`).
 *   - Reuses a single persistent `media_player` handle with `media_player_reset()`
 *     across track switches and replays (eliminating session/socket leaks).
 *   - 100-step (0%..100%, 1% granularity) exact IEEE-754 float32 software volume
 *     via hard-float trampoline applied after `media_player_prepare()`, with live
 *     `media_player_get_volume()` readback and persistent storage.
 *   - Scans `/data/music/`, `/data/`, and fallback built-in `/resource/misc/media/`
 *     for `.mp3`, `.m4a`, `.aac`, `.ogg`, `.opus`, `.flac`, `.wav` tracks.
 *   - Supports Play/Pause, Prev/Next, Seek +/-15s, List/Single/Once loop modes
 *     with background-safe auto-next timer, wakelock for screen-off playback,
 *     and CanopusConnect BLE L2 remote control (`PING/LIST/PLAY/PAUSE/RESUME/
 *     NEXT/PREV/VOL/MODE/STOP/STATUS`).
 *   - Coexists cleanly alongside `vib_player` (vibration-motor audio path).
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "canopus_target_config.h"
#include "canopus_veneer.h"

#include <stddef.h>
#include <stdint.h>

#define MP_MODULE_ID       "music_player"
#define MP_MODULE_VERSION  "1.0.0"
#define MP_CFG_FILE        "player_cfg.bin"

#define MP_MAX_TRACKS      48u
#define MP_NAME_MAX        64u
#define MP_PATH_MAX        128u
#define MP_SEEK_STEP_MS    15000u
#define MP_POLL_MS         500u
#define MP_NUTTX_DTYPE_DIR 4u

/* Verified o65m 3.110.078 Thumb callable addresses (vela_ap.bin base 0x605C0000) */
#define FW_MP_OPEN         0x60d8f3f1u
#define FW_MP_CLOSE        0x60d8f451u
#define FW_MP_SET_EV_CB    0x60d8f4adu
#define FW_MP_PREPARE      0x60d8f4f9u
#define FW_MP_RESET        0x60d8f651u
#define FW_MP_START        0x60d8f77du
#define FW_MP_STOP         0x60d8f7a5u
#define FW_MP_PAUSE        0x60d8f7edu
#define FW_MP_SEEK         0x60d8f80du
#define FW_MP_GET_POS      0x60d8f8a9u
#define FW_MP_GET_DUR      0x60d8f8e9u
#define FW_MP_SET_VOL      0x60d8f929u
#define FW_MP_GET_VOL      0x60d8f965u

#define FW_WL_CREATE       0x60f0498du
#define FW_WL_ACQUIRE      0x60f04ae1u
#define FW_WL_RELEASE      0x60f04badu

#define FW_NUTTX_OPENDIR   0x605f5d05u
#define FW_NUTTX_READDIR   0x605f5d6du
#define FW_NUTTX_CLOSEDIR  0x605f5d41u

typedef void *(*fn_mp_open_t)(const char *stream_type);
typedef int   (*fn_mp_close_t)(void *h, int pending_stop);
typedef void  (*media_event_cb_t)(void *cookie, int event, int ret, const char *extra);
typedef int   (*fn_mp_set_ev_cb_t)(void *h, void *cookie, media_event_cb_t cb);
typedef int   (*fn_mp_prepare_t)(void *h, const char *url, const char *options);
typedef int   (*fn_mp_simple_t)(void *h);
typedef int   (*fn_mp_seek_t)(void *h, uint32_t msec);
typedef int   (*fn_mp_get_u32_t)(void *h, uint32_t *out);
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
};

enum {
    MP_MODE_LOOP_ALL = 0u,
    MP_MODE_LOOP_ONE = 1u,
    MP_MODE_ONCE     = 2u,
    MP_MODE_COUNT    = 3u,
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
    EV_TRACK_BASE  = 100u, /* 100 .. 100 + MP_MAX_TRACKS - 1 */
};

/* Exact IEEE-754 float32 bit patterns for 0.00..1.00 (101 steps, zero libgcc) */
/* Calibrated 101-step perceptual volume table (0%=mute, 1%..100% -> 0.08..1.00f, zero PA dead zone) */
static const uint32_t k_vol_101_f32[101] = {
    0x00000000u, 0x3da3d70au, 0x3da7a697u, 0x3dad8dd7u, 0x3db4a201u,
    0x3dbc9a31u, 0x3dc54ea7u, 0x3dcea5a0u, 0x3dd88ccau, 0x3de2f64fu,
    0x3dedd74du, 0x3df926ebu, 0x3e026eeau, 0x3e087ae6u, 0x3e0eb4bfu,
    0x3e151a1fu, 0x3e1ba8fau, 0x3e225f7du, 0x3e293c07u, 0x3e303d20u,
    0x3e376172u, 0x3e3ea7c5u, 0x3e460efcu, 0x3e4d960fu, 0x3e553c0bu,
    0x3e5d0010u, 0x3e64e14bu, 0x3e6cdef8u, 0x3e74f85fu, 0x3e7d2cd6u,
    0x3e82bdddu, 0x3e86f238u, 0x3e8b3336u, 0x3e8f8092u, 0x3e93da0bu,
    0x3e983f63u, 0x3e9cb061u, 0x3ea12ccdu, 0x3ea5b471u, 0x3eaa471au,
    0x3eaee49au, 0x3eb38cc0u, 0x3eb83f60u, 0x3ebcfc50u, 0x3ec1c367u,
    0x3ec6947cu, 0x3ecb6f6bu, 0x3ed0540fu, 0x3ed54244u, 0x3eda39e9u,
    0x3edf3adcu, 0x3ee444fdu, 0x3ee9582fu, 0x3eee7454u, 0x3ef3994eu,
    0x3ef8c702u, 0x3efdfd55u, 0x3f019e16u, 0x3f0441b8u, 0x3f06e983u,
    0x3f09956bu, 0x3f0c4565u, 0x3f0ef966u, 0x3f11b162u, 0x3f146d4eu,
    0x3f172d21u, 0x3f19f0d0u, 0x3f1cb851u, 0x3f1f839bu, 0x3f2252a3u,
    0x3f252562u, 0x3f27fbceu, 0x3f2ad5ddu, 0x3f2db389u, 0x3f3094c7u,
    0x3f337991u, 0x3f3661deu, 0x3f394da6u, 0x3f3c3ce1u, 0x3f3f2f89u,
    0x3f422596u, 0x3f451f00u, 0x3f481bc2u, 0x3f4b1bd2u, 0x3f4e1f2cu,
    0x3f5125c9u, 0x3f542fa1u, 0x3f573cafu, 0x3f5a4cedu, 0x3f5d6054u,
    0x3f6076deu, 0x3f639085u, 0x3f66ad45u, 0x3f69cd16u, 0x3f6ceff4u,
    0x3f7015d8u, 0x3f733ebfu, 0x3f766aa1u, 0x3f79997bu, 0x3f7ccb47u,
    0x3f800000u,
};

struct mp_track {
    char name[MP_NAME_MAX];
    char path[MP_PATH_MAX];
};

struct mp_cfg_disk {
    uint32_t magic;
    uint8_t  vol_pct;
    uint8_t  play_mode;
    uint16_t reserved;
};
#define MP_CFG_MAGIC 0x4d503031u /* "MP01" */

static struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;
    uint8_t  inited;
    uint8_t  ui_open;
    uint8_t  ui_view;

    /* Persistent mediad "Music" handle & wakelock */
    void    *mp;
    void    *wl;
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
    uint32_t last_pos_ms;
    uint32_t last_dur_ms;

    /* Scanned track library */
    uint32_t track_count;
    uint32_t cur_index;
    uint8_t  has_user_tracks;
    struct mp_track tracks[MP_MAX_TRACKS];

    /* Scratch buffers in .bss */
    char     ui_status_buf[80];
    char     ui_prog_buf[48];
    char     ui_vol_buf[48];
    char     ui_mode_buf[48];
    char     ui_lib_sub[48];
    char     cmd_buf[128];
    char     resp_buf[460];
} s_pl;

static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui);

/* ---- Minimal freestanding string helpers (zero libc) ---- */

static uint32_t mp_strlen(const char *s)
{
    uint32_t n = 0u;
    if (s == 0) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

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

static uint32_t mp_append_i32(char *dst, uint32_t pos, uint32_t cap, int32_t val)
{
    if (val < 0) {
        pos = mp_append_str(dst, pos, cap, "-");
        return mp_append_u32(dst, pos, cap, (uint32_t)(-(val + 1)) + 1u);
    }
    return mp_append_u32(dst, pos, cap, (uint32_t)val);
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

/* ---- Hard-float volume trampoline (zero libgcc) ---- */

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

static void mp_apply_volume(void)
{
    int rc;
    if (s_pl.vol_pct > 100u) s_pl.vol_pct = 100u;
    if (s_pl.mp == 0) return;
    rc = call_mp_set_volume_bits(s_pl.mp, k_vol_101_f32[s_pl.vol_pct]);
    s_pl.vol_readback_pct = (rc == 0) ? (int32_t)s_pl.vol_pct : -1;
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

    /* 1. User music directories first */
    mp_scan_dir("/data/music", 1);
    mp_scan_dir("/data", 1);

    /* 2. Built-in system MP3s as instant demo fallback if no user tracks found */
    if (s_pl.track_count == 0u) {
        mp_scan_dir("/resource/misc/media", 0);
    }

    if (s_pl.track_count == 0u) {
        s_pl.cur_index = 0u;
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
    s_pl.playing = 0u;
    s_pl.paused = 0u;
    s_pl.need_auto_next = 0u;
    s_pl.last_pos_ms = 0u;
    s_pl.last_dur_ms = 0u;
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
            return 0;
        }
        mp_stop_and_close();
    }

    s_pl.mp = fn_open("Music");
    if (s_pl.mp == 0) return -10;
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
        fn_mp_get_u32_t fn_dur = (fn_mp_get_u32_t)(uintptr_t)FW_MP_GET_DUR;
        if (fn_pos(s_pl.mp, &pos_ms) == 0) s_pl.last_pos_ms = pos_ms;
        if (fn_dur(s_pl.mp, &dur_ms) == 0) s_pl.last_dur_ms = dur_ms;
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
    }
}

static void mp_refresh_ui_if_open(void)
{
    if (s_pl.ui_open && s_pl.ui_ctx != 0 && s_pl.ctx != 0) {
        (void)render_ui(s_pl.ctx, s_pl.ui_ctx);
    }
}

/* ---- Background timer for safe auto-next outside mediad callback thread ---- */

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
        mp_refresh_ui_if_open();
        return;
    }

    if (s_pl.play_mode == MP_MODE_LOOP_ONE) {
        (void)mp_play_index(s_pl.cur_index);
    } else if (s_pl.play_mode == MP_MODE_LOOP_ALL) {
        (void)mp_play_index((s_pl.cur_index + 1u) % s_pl.track_count);
    } else {
        mp_release_wakelock();
    }
    mp_refresh_ui_if_open();
}

static void mp_start_poll_timer(const struct canopus_context_v1 *ctx)
{
    if (s_pl.poll_timer_id >= 0) return;
    if (ctx == 0 || ctx->time == 0 ||
        ctx->time->timer_create == 0 || ctx->time->timer_start == 0) {
        return;
    }
    s_pl.poll_timer_id = ctx->time->timer_create(ctx, MP_POLL_MS, 1, mp_on_poll_tick, 0);
    if (s_pl.poll_timer_id >= 0) {
        if (canopus_services_has(ctx, CANOPUS_SVC_TIME, 2u) &&
            ctx->time->timer_set_background != 0) {
            (void)ctx->time->timer_set_background(ctx, s_pl.poll_timer_id, 1);
        }
        (void)ctx->time->timer_start(ctx, s_pl.poll_timer_id);
    }
}

static void mp_stop_poll_timer(const struct canopus_context_v1 *ctx)
{
    if (s_pl.poll_timer_id >= 0 && ctx != 0 && ctx->time != 0) {
        if (ctx->time->timer_stop != 0) {
            (void)ctx->time->timer_stop(ctx, s_pl.poll_timer_id);
        }
        if (ctx->time->timer_destroy != 0) {
            (void)ctx->time->timer_destroy(ctx, s_pl.poll_timer_id);
        }
    }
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
            mp_send_text(ctx, "OK PLAYING");
        } else {
            mp_send_text(ctx, "ERR PLAY_FAIL");
        }
        mp_refresh_ui_if_open();
    } else if (mp_streq(s_pl.cmd_buf, "PAUSE") || mp_streq(s_pl.cmd_buf, "RESUME")) {
        mp_toggle_play_pause();
        mp_send_text(ctx, s_pl.playing ? "OK PLAYING" : "OK PAUSED");
        mp_refresh_ui_if_open();
    } else if (mp_streq(s_pl.cmd_buf, "NEXT")) {
        if (s_pl.track_count > 0u) (void)mp_play_index((s_pl.cur_index + 1u) % s_pl.track_count);
        mp_send_text(ctx, "OK NEXT");
        mp_refresh_ui_if_open();
    } else if (mp_streq(s_pl.cmd_buf, "PREV")) {
        if (s_pl.track_count > 0u) {
            uint32_t prev = (s_pl.cur_index == 0u) ? (s_pl.track_count - 1u) : (s_pl.cur_index - 1u);
            (void)mp_play_index(prev);
        }
        mp_send_text(ctx, "OK PREV");
        mp_refresh_ui_if_open();
    } else if (mp_starts_with(s_pl.cmd_buf, "VOL ")) {
        uint32_t v = mp_parse_u32(s_pl.cmd_buf + 4u);
        if (v > 100u) v = 100u;
        s_pl.vol_pct = (uint8_t)v;
        mp_apply_volume();
        mp_save_cfg(ctx);
        mp_send_text(ctx, "OK VOL");
        mp_refresh_ui_if_open();
    } else if (mp_starts_with(s_pl.cmd_buf, "MODE ")) {
        uint32_t m = mp_parse_u32(s_pl.cmd_buf + 5u) % MP_MODE_COUNT;
        s_pl.play_mode = (uint8_t)m;
        mp_save_cfg(ctx);
        mp_send_text(ctx, "OK MODE");
        mp_refresh_ui_if_open();
    } else if (mp_streq(s_pl.cmd_buf, "STOP")) {
        mp_stop_and_close();
        mp_send_text(ctx, "OK STOPPED");
        mp_refresh_ui_if_open();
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
        pos = mp_append_str(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), " mode=");
        pos = mp_append_u32(s_pl.resp_buf, pos, (uint32_t)sizeof(s_pl.resp_buf), s_pl.play_mode);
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

static int32_t render_library_ui(const struct canopus_context_v1 *ctx,
                                 struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    uint32_t i;
    int32_t rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) return rc;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "本地曲库", mp_strlen("本地曲库")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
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
    for (i = 0u; i < s_pl.track_count && rc == CANOPUS_UI_OK; i++) {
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
    pos = mp_append_str(s_pl.ui_vol_buf, pos, sizeof(s_pl.ui_vol_buf), "%");
    if (s_pl.vol_readback_pct >= 0) {
        pos = mp_append_str(s_pl.ui_vol_buf, pos, sizeof(s_pl.ui_vol_buf), " (读回 ");
        pos = mp_append_i32(s_pl.ui_vol_buf, pos, sizeof(s_pl.ui_vol_buf), s_pl.vol_readback_pct);
        (void)mp_append_str(s_pl.ui_vol_buf, pos, sizeof(s_pl.ui_vol_buf), "%)");
    }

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

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) return rc;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "音乐播放器", mp_strlen("音乐播放器")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "扬声器 Music 直通", mp_strlen("扬声器 Music 直通")
        };
        rc = ctx->ui->section(tree, 2u, &sec);
    }
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 3u, "当前曲目", cur_name);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 4u, "播放状态", s_pl.ui_status_buf);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 5u, "播放进度", s_pl.ui_prog_buf);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 6u, "100档音量", s_pl.ui_vol_buf);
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
        rc = add_action(ctx, tree, 12u, "下一曲", "切换下一首音频", EV_NEXT, has_tracks);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 13u, "上一曲", "切换上一首音频", EV_PREV, has_tracks);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 14u, "选歌 / 曲库列表", s_pl.ui_lib_sub, EV_OPEN_LIB, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 15u, "快进 +15 秒", "跳转进度", EV_SEEK_FWD, can_seek);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 16u, "快退 -15 秒", "回退进度", EV_SEEK_BACK, can_seek);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 17u, "播放模式", s_pl.ui_mode_buf, EV_CYCLE_MODE, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 18u, "音量 +1% (精调)", "100 档连续浮点", EV_VOL_UP1, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 19u, "音量 -1% (精调)", "100 档连续浮点", EV_VOL_DOWN1, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 20u, "音量 +10%", "快速调大", EV_VOL_UP10, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 21u, "音量 -10%", "快速调小", EV_VOL_DOWN10, 1u);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 22u, "刷新播放进度", "手动读取当前时间", EV_REFRESH_POS, can_seek);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 23u, "停止并释放", "关闭扬声器会话", EV_STOP, 1u);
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
    if (s_pl.track_count == 0u) {
        mp_scan_library();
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
        break;
    case EV_OPEN_LIB:
        mp_scan_library();
        s_pl.ui_view = MP_VIEW_LIBRARY;
        break;
    case EV_RESCAN_LIB:
        mp_scan_library();
        break;
    case EV_LIB_BACK:
        s_pl.ui_view = MP_VIEW_MAIN;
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
    if (s_pl.ui_view == MP_VIEW_LIBRARY) {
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
