/*
 * audio_probe.c (v1.0.1) — Pure-Audio media_player_* Probe for o65m (3.110.078)
 *
 * Verifies Vela mediad synchronous pure-audio pipeline ("Music" -> InMedia1 ->
 * afadext -> VolMedia1 -> amix@mix2 -> /dev/audio/pcm0p) without VPU/MPU hacks.
 *
 * v1.0.1 fixes:
 *   - Standard 16 kHz and 44.1 kHz s16le mono WAV generators (replacing 12 kHz)
 *     using a 4 KB static write buffer and caching existing files to avoid UI stutter.
 *   - 100-step (0%..100%, 1% granularity) hard-float volume control via
 *     media_player_set_volume() called AFTER media_player_prepare(), plus
 *     live media_player_get_volume() readback.
 *   - Skips redundant blocking mediad RPCs after COMPLETED/STOPPED so the UI
 *     stays responsive.
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "canopus_target_config.h"
#include "canopus_veneer.h"

#define PROBE_MODULE_ID      "audio_probe"
#define PROBE_MODULE_VERSION "1.0.3"

#define NUTTX_O_RDONLY 0x0001
#define NUTTX_O_WRONLY 0x0002
#define NUTTX_O_CREAT  0x0004
#define NUTTX_O_TRUNC  0x0020

/* Verified o65m 3.110.078 Thumb callable addresses (vela_ap.bin base 0x605C0000) */
#define FW_MP_OPEN       0x60d8f3f1u
#define FW_MP_CLOSE      0x60d8f451u
#define FW_MP_SET_EV_CB  0x60d8f4adu
#define FW_MP_PREPARE    0x60d8f4f9u
#define FW_MP_RESET      0x60d8f651u
#define FW_MP_START      0x60d8f77du
#define FW_MP_STOP       0x60d8f7a5u
#define FW_MP_PAUSE      0x60d8f7edu
#define FW_MP_IS_PLAYING 0x60d8f875u
#define FW_MP_GET_POS    0x60d8f8a9u
#define FW_MP_GET_DUR    0x60d8f8e9u
#define FW_MP_SET_VOL    0x60d8f929u
#define FW_MP_GET_VOL    0x60d8f965u

#define FW_WL_CREATE     0x60f0498du
#define FW_WL_ACQUIRE    0x60f04ae1u
#define FW_WL_RELEASE    0x60f04badu

typedef void *(*fn_mp_open_t)(const char *stream_type);
typedef int (*fn_mp_close_t)(void *h, int pending_stop);
typedef void (*media_event_cb_t)(void *cookie, int event, int ret, const char *extra);
typedef int (*fn_mp_set_ev_cb_t)(void *h, void *cookie, media_event_cb_t cb);
typedef int (*fn_mp_prepare_t)(void *h, const char *url, const char *options);
typedef int (*fn_mp_simple_t)(void *h);
typedef int (*fn_mp_get_u32_t)(void *h, uint32_t *out);
typedef void *(*fn_wl_create_t)(const char *name);
typedef void (*fn_wl_op_t)(void *wl);
typedef int (*fn_nuttx_open_t)(const char *path, int oflag, ...);
typedef int (*fn_nuttx_write_t)(int fd, const void *buf, uint32_t len);
typedef int (*fn_nuttx_close_t)(int fd);

enum {
    EV_PLAY_MP3_LONG  = 1u,
    EV_PLAY_MP3_SHORT = 2u,
    EV_PLAY_FAC_WAV   = 3u,
    EV_PLAY_SCAN      = 4u,
    EV_CYCLE_STREAM   = 5u,
    EV_PAUSE_RES      = 6u,
    EV_STOP           = 7u,
    EV_VOL_UP10       = 8u,
    EV_VOL_DOWN10     = 9u,
    EV_VOL_UP1        = 10u,
    EV_VOL_DOWN1      = 11u,
    EV_REFRESH        = 12u,
    EV_GEN_WAV_16     = 13u,
};

static const char *const k_streams[] = {
    "Music",
    "Alarm",
    "Ring",
    "Notification",
    "TTS",
};
#define STREAM_COUNT 5u

/* Exact IEEE-754 float32 bit patterns for 0.00..1.00 (101 steps, zero libgcc) */
static const uint32_t k_vol_101_f32[101] = {
    0x00000000u, 0x3c23d70au, 0x3ca3d70au, 0x3cf5c28fu, 0x3d23d70au,
    0x3d4ccccdu, 0x3d75c28fu, 0x3d8f5c29u, 0x3da3d70au, 0x3db851ecu,
    0x3dcccccdu, 0x3de147aeu, 0x3df5c28fu, 0x3e051eb8u, 0x3e0f5c29u,
    0x3e19999au, 0x3e23d70au, 0x3e2e147bu, 0x3e3851ecu, 0x3e428f5cu,
    0x3e4ccccdu, 0x3e570a3du, 0x3e6147aeu, 0x3e6b851fu, 0x3e75c28fu,
    0x3e800000u, 0x3e851eb8u, 0x3e8a3d71u, 0x3e8f5c29u, 0x3e947ae1u,
    0x3e99999au, 0x3e9eb852u, 0x3ea3d70au, 0x3ea8f5c3u, 0x3eae147bu,
    0x3eb33333u, 0x3eb851ecu, 0x3ebd70a4u, 0x3ec28f5cu, 0x3ec7ae14u,
    0x3ecccccdu, 0x3ed1eb85u, 0x3ed70a3du, 0x3edc28f6u, 0x3ee147aeu,
    0x3ee66666u, 0x3eeb851fu, 0x3ef0a3d7u, 0x3ef5c28fu, 0x3efae148u,
    0x3f000000u, 0x3f028f5cu, 0x3f051eb8u, 0x3f07ae14u, 0x3f0a3d71u,
    0x3f0ccccdu, 0x3f0f5c29u, 0x3f11eb85u, 0x3f147ae1u, 0x3f170a3du,
    0x3f19999au, 0x3f1c28f6u, 0x3f1eb852u, 0x3f2147aeu, 0x3f23d70au,
    0x3f266666u, 0x3f28f5c3u, 0x3f2b851fu, 0x3f2e147bu, 0x3f30a3d7u,
    0x3f333333u, 0x3f35c28fu, 0x3f3851ecu, 0x3f3ae148u, 0x3f3d70a4u,
    0x3f400000u, 0x3f428f5cu, 0x3f451eb8u, 0x3f47ae14u, 0x3f4a3d71u,
    0x3f4ccccdu, 0x3f4f5c29u, 0x3f51eb85u, 0x3f547ae1u, 0x3f570a3du,
    0x3f59999au, 0x3f5c28f6u, 0x3f5eb852u, 0x3f6147aeu, 0x3f63d70au,
    0x3f666666u, 0x3f68f5c3u, 0x3f6b851fu, 0x3f6e147bu, 0x3f70a3d7u,
    0x3f733333u, 0x3f75c28fu, 0x3f7851ecu, 0x3f7ae148u, 0x3f7d70a4u,
    0x3f800000u,
};

static const char *const k_candidates[] = {
    "/data/test.mp3",
    "/data/music.mp3",
    "/data/test.m4a",
    "/data/test.ogg",
    "/resource/misc/media/Latona-15s.mp3",
    "/resource/misc/media/Sunrise.mp3",
    "/xr_vendor/audio/1k_3s.wav",
    "/data/test_16k.wav",
    "/data/test.wav",
};

/* 4 KB static WAV write buffer to minimize synchronous Flash write() calls */
static int16_t s_wav_chunk[2048];

static struct {
    void    *mp;
    void    *wl;
    uint8_t  wl_held;
    uint8_t  paused;
    uint8_t  stream_idx; /* 0=Music, 1=Alarm, 2=Ring, 3=Notification, 4=TTS */
    uint8_t  mp_stream_idx;
    uint8_t  vol_pct; /* 0..100 => 0%..100% (1% stepless granularity) */
    int      vol_set_rc;
    int      vol_get_rc;
    int32_t  vol_readback_pct; /* -1 if unread */
    volatile int last_event;
    volatile int last_ret;
    volatile uint32_t ev_count;
    uint32_t play_count;
    int      last_rc;
    uint32_t last_pos_ms;
    uint32_t last_dur_ms;
    char     active_path[64];
} s_probe = {
    0, 0, 0u, 0u, 0u, 0xffu, 80u, 0, 0, -1, 0, 0, 0u, 0u, 0, 0u, 0u, ""
};

/*
 * Safe soft-float -> hard-float trampoline for media_player_set_volume(h, float).
 * Loads IEEE-754 bits into s0 via raw Thumb-2 encoding of `vmov s0, r1` (0xee00 0x1a10)
 * and calls 0x60d8f929 without requiring -mfloat-abi=hard.
 */
static int call_mp_set_volume_bits(void *handle, uint32_t f32_bits)
{
    register void *r0 __asm__("r0") = handle;
    register uint32_t r1 __asm__("r1") = f32_bits;
    register uint32_t r2 __asm__("r2") = FW_MP_SET_VOL;
    __asm__ volatile(
        ".inst.w 0xee001a10\n\t" /* vmov s0, r1 */
        "blx r2\n\t"
        : "+r"(r0), "+r"(r1), "+r"(r2)
        :
        : "r3", "r12", "lr", "memory", "cc"
    );
    return (int)(intptr_t)r0;
}

static int32_t f32_bits_to_pct(uint32_t bits)
{
    uint32_t exp;
    uint32_t mant;
    uint32_t val_q23;
    uint32_t pct;
    if ((bits >> 31) != 0u) return 0;
    exp = (bits >> 23) & 0xffu;
    if (exp < 119u) return 0;
    if (exp >= 127u) return 100;
    mant = (1u << 23) | (bits & 0x7fffffu);
    val_q23 = mant >> (127u - exp);
    pct = (((val_q23 >> 8) * 100u) + (1u << 14)) >> 15;
    if (pct > 100u) pct = 100u;
    return (int32_t)pct;
}

static void apply_and_read_volume(void)
{
    fn_mp_get_u32_t fn_get_vol = (fn_mp_get_u32_t)(uintptr_t)FW_MP_GET_VOL;
    uint32_t raw_bits = 0u;
    if (s_probe.mp == 0) return;
    s_probe.vol_set_rc = call_mp_set_volume_bits(s_probe.mp, k_vol_101_f32[s_probe.vol_pct]);
    s_probe.vol_get_rc = fn_get_vol(s_probe.mp, &raw_bits);
    if (s_probe.vol_get_rc == 0) {
        s_probe.vol_readback_pct = f32_bits_to_pct(raw_bits);
    } else {
        s_probe.vol_readback_pct = -1;
    }
}

static uint32_t str_len(const char *s)
{
    uint32_t n = 0u;
    while (s[n] != '\0') n++;
    return n;
}

static uint32_t append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static uint32_t append_i32(char *dst, uint32_t pos, uint32_t cap, int32_t val)
{
    char tmp[16];
    uint32_t n = 0u;
    uint32_t u;
    if (val < 0) {
        pos = append_str(dst, pos, cap, "-");
        u = (uint32_t)(-(val + 1)) + 1u;
    } else {
        u = (uint32_t)val;
    }
    if (u == 0u) return append_str(dst, pos, cap, "0");
    while (u > 0u && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static int file_exists(const char *path)
{
    fn_nuttx_open_t fn_open = (fn_nuttx_open_t)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
    fn_nuttx_close_t fn_close = (fn_nuttx_close_t)(uintptr_t)CANOPUS_SUP_NUTTX_CLOSE;
    int fd = fn_open(path, NUTTX_O_RDONLY, 0);
    if (fd >= 0) {
        fn_close(fd);
        return 1;
    }
    return 0;
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

/* Generate 2-second s16le mono 440 Hz triangle-wave WAV using 4 KB buffered writes */
static int ensure_test_wav(const char *path, uint32_t sample_rate)
{
    fn_nuttx_open_t fn_open = (fn_nuttx_open_t)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
    fn_nuttx_write_t fn_write = (fn_nuttx_write_t)(uintptr_t)CANOPUS_SUP_NUTTX_WRITE;
    fn_nuttx_close_t fn_close = (fn_nuttx_close_t)(uintptr_t)CANOPUS_SUP_NUTTX_CLOSE;

    const uint32_t total_samples = sample_rate * 2u; /* 2.0 s */
    const uint32_t data_bytes = total_samples * 2u;
    const uint32_t half_sr = sample_rate / 2u;
    uint8_t hdr[44];
    int fd;
    uint32_t idx = 0u;
    uint32_t phase = 0u;

    if (file_exists(path)) {
        return 0;
    }

    fd = fn_open(path, NUTTX_O_WRONLY | NUTTX_O_CREAT | NUTTX_O_TRUNC, 0666);
    if (fd < 0) return fd;

    hdr[0] = 'R'; hdr[1] = 'I'; hdr[2] = 'F'; hdr[3] = 'F';
    put_le32(hdr + 4, 36u + data_bytes);
    hdr[8] = 'W'; hdr[9] = 'A'; hdr[10] = 'V'; hdr[11] = 'E';
    hdr[12] = 'f'; hdr[13] = 'm'; hdr[14] = 't'; hdr[15] = ' ';
    put_le32(hdr + 16, 16u);          /* PCM chunk size */
    put_le16(hdr + 20, 1u);           /* PCM format */
    put_le16(hdr + 22, 1u);           /* Mono */
    put_le32(hdr + 24, sample_rate);
    put_le32(hdr + 28, sample_rate * 2u);
    put_le16(hdr + 32, 2u);           /* Block align */
    put_le16(hdr + 34, 16u);          /* Bits per sample */
    hdr[36] = 'd'; hdr[37] = 'a'; hdr[38] = 't'; hdr[39] = 'a';
    put_le32(hdr + 40, data_bytes);

    if (fn_write(fd, hdr, 44u) != 44) {
        fn_close(fd);
        return -1;
    }

    while (idx < total_samples) {
        uint32_t n = total_samples - idx;
        uint32_t i;
        if (n > 2048u) n = 2048u;
        for (i = 0u; i < n; i++) {
            /* Triangle wave in [-16000, +16000] */
            int32_t val;
            if (phase < half_sr) {
                val = (int32_t)((phase * 32000u) / half_sr) - 16000;
            } else {
                val = 16000 - (int32_t)(((phase - half_sr) * 32000u) / half_sr);
            }
            s_wav_chunk[i] = (int16_t)val;
            phase += 440u;
            if (phase >= sample_rate) phase -= sample_rate;
        }
        if (fn_write(fd, s_wav_chunk, n * 2u) != (int)(n * 2u)) {
            fn_close(fd);
            return -2;
        }
        idx += n;
    }

    fn_close(fd);
    return 0;
}

static void hold_wakelock(void)
{
    if (s_probe.wl == 0) {
        fn_wl_create_t fn_create = (fn_wl_create_t)(uintptr_t)FW_WL_CREATE;
        s_probe.wl = fn_create("audio_probe");
    }
    if (s_probe.wl != 0 && !s_probe.wl_held) {
        fn_wl_op_t fn_acq = (fn_wl_op_t)(uintptr_t)FW_WL_ACQUIRE;
        fn_acq(s_probe.wl);
        s_probe.wl_held = 1u;
    }
}

static void release_wakelock(void)
{
    if (s_probe.wl != 0 && s_probe.wl_held) {
        fn_wl_op_t fn_rel = (fn_wl_op_t)(uintptr_t)FW_WL_RELEASE;
        fn_rel(s_probe.wl);
        s_probe.wl_held = 0u;
    }
}

static void on_media_event(void *cookie, int event, int ret, const char *extra)
{
    (void)cookie;
    (void)extra;
    s_probe.last_event = event;
    s_probe.last_ret = ret;
    s_probe.ev_count++;
    if (event == 4 || event == 6) { /* STOPPED or COMPLETED */
        s_probe.paused = 0u;
    }
}

static void stop_and_close(void)
{
    if (s_probe.mp != 0) {
        fn_mp_simple_t fn_stop = (fn_mp_simple_t)(uintptr_t)FW_MP_STOP;
        fn_mp_simple_t fn_reset = (fn_mp_simple_t)(uintptr_t)FW_MP_RESET;
        fn_mp_set_ev_cb_t fn_cb = (fn_mp_set_ev_cb_t)(uintptr_t)FW_MP_SET_EV_CB;
        fn_mp_close_t fn_close = (fn_mp_close_t)(uintptr_t)FW_MP_CLOSE;
        (void)fn_stop(s_probe.mp);
        (void)fn_reset(s_probe.mp);
        (void)fn_cb(s_probe.mp, 0, 0);
        (void)fn_close(s_probe.mp, 0);
        s_probe.mp = 0;
    }
    s_probe.mp_stream_idx = 0xffu;
    s_probe.paused = 0u;
    s_probe.last_pos_ms = 0u;
    s_probe.last_dur_ms = 0u;
    release_wakelock();
}

static int ensure_player_ready(void)
{
    fn_mp_open_t fn_open = (fn_mp_open_t)(uintptr_t)FW_MP_OPEN;
    fn_mp_set_ev_cb_t fn_cb = (fn_mp_set_ev_cb_t)(uintptr_t)FW_MP_SET_EV_CB;
    fn_mp_simple_t fn_stop = (fn_mp_simple_t)(uintptr_t)FW_MP_STOP;
    fn_mp_simple_t fn_reset = (fn_mp_simple_t)(uintptr_t)FW_MP_RESET;
    uint8_t want_idx = (uint8_t)(s_probe.stream_idx % STREAM_COUNT);

    /* Reuse existing mediad session on same stream via stop()+reset() to avoid
     * leaking sockets / event listeners across repeated open()/close() cycles. */
    if (s_probe.mp != 0 && s_probe.mp_stream_idx == want_idx) {
        if (s_probe.last_event != 4 && s_probe.last_event != 6) {
            (void)fn_stop(s_probe.mp);
        }
        if (fn_reset(s_probe.mp) == 0) {
            s_probe.paused = 0u;
            s_probe.last_pos_ms = 0u;
            s_probe.last_dur_ms = 0u;
            return 0;
        }
        /* Reset failed: tear down and reopen fresh */
        stop_and_close();
    } else if (s_probe.mp != 0) {
        stop_and_close();
    }

    s_probe.mp = fn_open(k_streams[want_idx]);
    if (s_probe.mp == 0) {
        return -10;
    }
    s_probe.mp_stream_idx = want_idx;
    (void)fn_cb(s_probe.mp, &s_probe, on_media_event);
    return 0;
}

static int start_file(const char *path)
{
    fn_mp_prepare_t fn_prep = (fn_mp_prepare_t)(uintptr_t)FW_MP_PREPARE;
    fn_mp_simple_t fn_start = (fn_mp_simple_t)(uintptr_t)FW_MP_START;
    fn_mp_simple_t fn_reset = (fn_mp_simple_t)(uintptr_t)FW_MP_RESET;
    int rc;

    hold_wakelock();
    rc = ensure_player_ready();
    if (rc < 0) {
        release_wakelock();
        s_probe.last_rc = rc;
        return rc;
    }

    s_probe.last_event = 0;
    s_probe.last_ret = 0;
    rc = fn_prep(s_probe.mp, path, 0);
    if (rc < 0) {
        /* Retry once on a fresh handle in case mediad recycled the session */
        stop_and_close();
        hold_wakelock();
        rc = ensure_player_ready();
        if (rc == 0) {
            rc = fn_prep(s_probe.mp, path, 0);
        }
        if (rc < 0) {
            s_probe.last_rc = rc;
            if (s_probe.mp != 0) (void)fn_reset(s_probe.mp);
            release_wakelock();
            return rc;
        }
    }

    /* Apply volume AFTER prepare() so VolMedia1 filter is initialized */
    apply_and_read_volume();

    rc = fn_start(s_probe.mp);
    s_probe.last_rc = rc;
    if (rc < 0) {
        (void)fn_reset(s_probe.mp);
        release_wakelock();
        return rc;
    }

    s_probe.paused = 0u;
    s_probe.play_count++;
    (void)append_str(s_probe.active_path, 0u, sizeof(s_probe.active_path), path);
    return 0;
}

static const char *find_first_audio_file(void)
{
    uint32_t i;
    for (i = 0u; i < (uint32_t)(sizeof(k_candidates) / sizeof(k_candidates[0])); i++) {
        if (file_exists(k_candidates[i])) return k_candidates[i];
    }
    return 0;
}

static const char *event_name(int ev)
{
    switch (ev) {
    case 0: return "NOP";
    case 1: return "PREPARED";
    case 2: return "STARTED";
    case 3: return "PAUSED";
    case 4: return "STOPPED";
    case 5: return "SEEKED";
    case 6: return "COMPLETED";
    default: return "OTHER";
    }
}

static int32_t add_status(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *value)
{
    struct canopus_ui_status_row_props_v1 props = {
        sizeof(props), label, str_len(label), value, str_len(value)
    };
    return ctx->ui->status_row(tree, key, &props);
}

static int32_t add_action(const struct canopus_context_v1 *ctx, struct canopus_ui_tree_v1 *tree,
                          uint32_t key, const char *label, const char *detail, uint32_t event_id)
{
    struct canopus_ui_action_row_props_v1 props = {
        sizeof(props), label, str_len(label), detail, str_len(detail), event_id, 1u
    };
    return ctx->ui->action_row(tree, key, &props);
}

static void poll_mediad_progress(void)
{
    uint32_t pos_ms = 0u;
    uint32_t dur_ms = 0u;
    if (s_probe.mp == 0) return;
    {
        fn_mp_get_u32_t fn_pos = (fn_mp_get_u32_t)(uintptr_t)FW_MP_GET_POS;
        fn_mp_get_u32_t fn_dur = (fn_mp_get_u32_t)(uintptr_t)FW_MP_GET_DUR;
        if (fn_pos(s_probe.mp, &pos_ms) == 0) s_probe.last_pos_ms = pos_ms;
        if (fn_dur(s_probe.mp, &dur_ms) == 0) s_probe.last_dur_ms = dur_ms;
    }
}

static int32_t render(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    char sec_buf[40];
    char state_buf[56];
    char pos_buf[40];
    char vol_buf[40];
    char stream_detail[48];
    const char *cur_stream = k_streams[s_probe.stream_idx % STREAM_COUNT];
    uint32_t pos_ms = s_probe.last_pos_ms;
    uint32_t dur_ms = s_probe.last_dur_ms;
    uint32_t p;
    int32_t rc;

    p = 0u;
    p = append_str(sec_buf, p, sizeof(sec_buf), "mediad [");
    p = append_str(sec_buf, p, sizeof(sec_buf), cur_stream);
    (void)append_str(sec_buf, p, sizeof(sec_buf), "] 状态");

    p = 0u;
    p = append_str(stream_detail, p, sizeof(stream_detail), "当前: ");
    p = append_str(stream_detail, p, sizeof(stream_detail), cur_stream);
    (void)append_str(stream_detail, p, sizeof(stream_detail), " (点此切换)");

    p = 0u;
    p = append_str(state_buf, p, sizeof(state_buf), event_name(s_probe.last_event));
    p = append_str(state_buf, p, sizeof(state_buf), " rc=");
    p = append_i32(state_buf, p, sizeof(state_buf), s_probe.last_rc);
    p = append_str(state_buf, p, sizeof(state_buf), " #");
    p = append_i32(state_buf, p, sizeof(state_buf), (int32_t)s_probe.play_count);
    p = append_str(state_buf, p, sizeof(state_buf), " ret=");
    (void)append_i32(state_buf, p, sizeof(state_buf), s_probe.last_ret);

    p = 0u;
    p = append_i32(pos_buf, p, sizeof(pos_buf), (int32_t)pos_ms);
    p = append_str(pos_buf, p, sizeof(pos_buf), " / ");
    p = append_i32(pos_buf, p, sizeof(pos_buf), (int32_t)dur_ms);
    (void)append_str(pos_buf, p, sizeof(pos_buf), " ms");

    p = 0u;
    p = append_i32(vol_buf, p, sizeof(vol_buf), (int32_t)s_probe.vol_pct);
    p = append_str(vol_buf, p, sizeof(vol_buf), "%");
    if (s_probe.vol_readback_pct >= 0) {
        p = append_str(vol_buf, p, sizeof(vol_buf), " (读回 ");
        p = append_i32(vol_buf, p, sizeof(vol_buf), s_probe.vol_readback_pct);
        (void)append_str(vol_buf, p, sizeof(vol_buf), "%)");
    } else if (s_probe.vol_set_rc != 0) {
        p = append_str(vol_buf, p, sizeof(vol_buf), " (set=");
        p = append_i32(vol_buf, p, sizeof(vol_buf), s_probe.vol_set_rc);
        (void)append_str(vol_buf, p, sizeof(vol_buf), ")");
    }

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK) return rc;

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "音频探针", str_len("音频探针")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), sec_buf, str_len(sec_buf)
        };
        rc = ctx->ui->section(tree, 2u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_status(ctx, tree, 3u, "当前文件",
                        s_probe.active_path[0] ? s_probe.active_path : "未播放");
    }
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 4u, "事件 / 状态", state_buf);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 5u, "播放进度", pos_buf);
    if (rc == CANOPUS_UI_OK) rc = add_status(ctx, tree, 6u, "100档音量", vol_buf);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "MP3 与音频流测试", str_len("MP3 与音频流测试")
        };
        rc = ctx->ui->section(tree, 7u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 8u, "播放内置 MP3 (15秒)", "Latona-15s.mp3 (免写入)", EV_PLAY_MP3_LONG);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 9u, "播放内置 MP3 (铃声)", "Sunrise.mp3 (免写入)", EV_PLAY_MP3_SHORT);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 18u, "切换音频流", stream_detail, EV_CYCLE_STREAM);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 19u, "播放产测 1kHz WAV", "/xr_vendor/audio/1k_3s.wav", EV_PLAY_FAC_WAV);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 10u, "扫描播放 /data/test.*", "优先 mp3/m4a/ogg", EV_PLAY_SCAN);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 11u, s_probe.paused ? "恢复播放" : "暂停播放",
                        "pause / start", EV_PAUSE_RES);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 12u, "停止并释放", "stop + close", EV_STOP);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 13u, "音量 +1% (精调)", "0..100 连续浮点", EV_VOL_UP1);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 14u, "音量 -1% (精调)", "0..100 连续浮点", EV_VOL_DOWN1);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 15u, "音量 +10%", "快速调节", EV_VOL_UP10);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 16u, "音量 -10%", "快速调节", EV_VOL_DOWN10);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 17u, "刷新进度", "手动查询 pos / dur", EV_REFRESH);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = add_action(ctx, tree, 20u, "生成 16kHz WAV", "/data/test_16k.wav", EV_GEN_WAV_16);
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);

    if (rc != CANOPUS_UI_OK) {
        ctx->ui->tree_abort(tree);
        return rc;
    }
    return ctx->ui->tree_commit(tree);
}

static int32_t on_open(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui,
                       void *user_data)
{
    (void)user_data;
    return render(ctx, ui);
}

static int32_t on_event(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui,
                        const struct canopus_ui_event_v1 *event, void *user_data)
{
    (void)user_data;
    if (event == 0) return CANOPUS_UI_ERR_ARGUMENT;

    switch (event->event_id) {
    case EV_PLAY_MP3_LONG: {
        const char *p = "/resource/misc/media/Latona-15s.mp3";
        if (!file_exists(p)) p = "/resource/misc/media/Sunrise.mp3";
        if (!file_exists(p)) p = "/resource/misc/media/Bells-1s.mp3";
        if (file_exists(p)) {
            (void)start_file(p);
        } else {
            s_probe.last_rc = -2;
            (void)append_str(s_probe.active_path, 0u, sizeof(s_probe.active_path), "无内置 MP3");
        }
        break;
    }
    case EV_PLAY_MP3_SHORT: {
        const char *p = "/resource/misc/media/Sunrise.mp3";
        if (!file_exists(p)) p = "/resource/misc/media/Bells-1s.mp3";
        if (file_exists(p)) {
            (void)start_file(p);
        } else {
            s_probe.last_rc = -2;
            (void)append_str(s_probe.active_path, 0u, sizeof(s_probe.active_path), "无内置短铃声");
        }
        break;
    }
    case EV_PLAY_FAC_WAV: {
        const char *p = "/xr_vendor/audio/1k_3s.wav";
        if (file_exists(p)) {
            (void)start_file(p);
        } else {
            s_probe.last_rc = -2;
            (void)append_str(s_probe.active_path, 0u, sizeof(s_probe.active_path), "无产测 WAV");
        }
        break;
    }
    case EV_CYCLE_STREAM:
        stop_and_close();
        s_probe.stream_idx = (uint8_t)((s_probe.stream_idx + 1u) % STREAM_COUNT);
        s_probe.last_rc = 0;
        break;
    case EV_GEN_WAV_16:
        s_probe.last_rc = ensure_test_wav("/data/test_16k.wav", 16000u);
        if (s_probe.last_rc == 0) {
            (void)start_file("/data/test_16k.wav");
        }
        break;
    case EV_PLAY_SCAN: {
        const char *found = find_first_audio_file();
        if (found != 0) {
            (void)start_file(found);
        } else {
            s_probe.last_rc = -2;
            (void)append_str(s_probe.active_path, 0u, sizeof(s_probe.active_path),
                             "无 /data/test.*");
        }
        break;
    }
    case EV_PAUSE_RES:
        if (s_probe.mp != 0) {
            if (!s_probe.paused) {
                fn_mp_simple_t fn_pause = (fn_mp_simple_t)(uintptr_t)FW_MP_PAUSE;
                s_probe.last_rc = fn_pause(s_probe.mp);
                s_probe.paused = 1u;
            } else {
                fn_mp_simple_t fn_start = (fn_mp_simple_t)(uintptr_t)FW_MP_START;
                s_probe.last_rc = fn_start(s_probe.mp);
                s_probe.paused = 0u;
            }
        }
        break;
    case EV_STOP:
        stop_and_close();
        s_probe.last_rc = 0;
        break;
    case EV_VOL_UP1:
        if (s_probe.vol_pct < 100u) s_probe.vol_pct++;
        apply_and_read_volume();
        break;
    case EV_VOL_DOWN1:
        if (s_probe.vol_pct > 0u) s_probe.vol_pct--;
        apply_and_read_volume();
        break;
    case EV_VOL_UP10:
        s_probe.vol_pct = (s_probe.vol_pct + 10u > 100u) ? 100u : (uint8_t)(s_probe.vol_pct + 10u);
        apply_and_read_volume();
        break;
    case EV_VOL_DOWN10:
        s_probe.vol_pct = (s_probe.vol_pct < 10u) ? 0u : (uint8_t)(s_probe.vol_pct - 10u);
        apply_and_read_volume();
        break;
    case EV_REFRESH:
        poll_mediad_progress();
        break;
    default:
        return CANOPUS_UI_ERR_ARGUMENT;
    }

    return render(ctx, ui);
}

static int32_t on_back(const struct canopus_context_v1 *ctx, struct canopus_ui_context_v1 *ui,
                       void *user_data)
{
    (void)ctx; (void)ui; (void)user_data;
    return 1;
}

static void on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx; (void)user_data;
}

static const struct canopus_ui_entry_v1 s_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "音频探针",
    on_open,
    on_event,
    on_back,
    on_close,
    0, 0, 0, 0,
};

static int32_t mod_prepare(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    return 0;
}

static int32_t mod_activate(const struct canopus_context_v1 *ctx)
{
    if (ctx == 0 || ctx->ui == 0) return -1;
    return ctx->ui->set_entry(ctx, &s_entry);
}

static int32_t mod_deactivate(const struct canopus_context_v1 *ctx)
{
    stop_and_close();
    if (ctx != 0 && ctx->ui != 0) {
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
    PROBE_MODULE_ID,
    PROBE_MODULE_VERSION,
    "o65m-audio-probe",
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
