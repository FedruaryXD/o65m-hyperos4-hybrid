/*
 * rec_export.c - High-Speed bt-net & CanopusConnect Voice Recording Exporter
 *                for REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 *
 * Target: miwear.watch.o65m FW 3.110.078 (XRING T1 Cortex-M55 / NuttX FLAT)
 *
 * Exports stock recorder audio files from /data/app/recorder (Ogg Opus, 16 kHz mono,
 * named %lld / %lld-%02d with no extension) via two modes:
 *
 * v1.2.1:
 *   - Unthrottled plain-HTTP bt-net PUT push (removes 120 KB/s cap on read-only
 *     Flash uploads, adds `-H "Expect:"` to skip 100-continue RTT stall, and
 *     tightens batch poll interval from 1000 ms to 200 ms while keeping prio 60).
 * v1.2.0:
 *   - High-speed bt-net HTTP PUT push (100-150+ KB/s, 5-7x+ faster than BLE L2):
 *     * Native Canopus Manager UI ("录音导出") for 1-tap export on the watch,
 *       plus CanopusConnect commands: GET_URL / SET_URL / PUSH / PUSH_ALL / PUSH_STATUS.
 *     * Spawns low-priority background NuttX `curl -T` task (prio 60, stack 16 KB)
 *       polled by a background-safe timer so uploads finish smoothly even with
 *       screen off and never freeze the watch UI.
 *     * Default target: `http://127.0.0.1:8768` (pairs with zero-dependency
 *       `rec_export_server/rec_server.py` in Android Termux over bt-net, or PC).
 *   - Preserves 100% of v1.1.1 CanopusConnect BLE L2 (channel 0x43) features:
 *     * Zero-deadlock GETM burst pump (10 ms background timer, 6-chunk burst,
 *       contiguous pipeline extension up to 24 chunks).
 *     * Pure 32-bit Ogg/Opus 48 kHz granule duration parser in LIST.
 *     * 64-bit off_t NuttX lseek ABI (CONFIG_FS_LARGEFILE=y).
 */

#include "canopus_module_entry.h"
#include "canopus_ui.h"

#include <stddef.h>
#include <stdint.h>

#define O65M_MVG_CLIENT_ONLY
#include "../o65m-core-o65m/o65m_motion_vg.h"

#define REC_MODULE_ID        "rec_export"
#define REC_MODULE_VERSION   "1.7.2"
#define REC_FEEDBACK_URL     "https://canopus-store-o65m.pages.dev/api/feedback/upload"
#define REC_FW_VERSION_PATH   "/quickapp/.fw_version"
#define REC_FW_ROM_REV_PATH   "/quickapp/.rom_rev"
#define REC_FW_RCS_PATH       "/etc/init.d/rcS"
#define REC_FW_U_SH_PATH      "/quickapp/u.sh"
#define REC_CORE_VER_TMP_PATH "/tmp/o65m_core_ver.txt"
#define REC_CANOPUS_REG_PATH  "/data/canopus/registry.bin"
#define REC_REG_MAGIC_CRD1    0x31524443u
#define REC_REG_HEADER_SIZE   16u
#define REC_REG_SLOT_SIZE     48u
#define REC_REG_SLOT_COUNT    16u
#define REC_REG_SIZE          (REC_REG_HEADER_SIZE + REC_REG_SLOT_COUNT * REC_REG_SLOT_SIZE)
#define REC_RCS_CHUNK         512u
#define REC_RCS_OVERLAP       32u
#define REC_CA_BUNDLE_PATH   "/resource/misc/ssl/curl/ca-certificates.crt"
#define REC_FB_MAX_FILE_BYTES (25u * 1024u * 1024u)
#define REC_FB_MASK_CRASH    0x01u
#define REC_FB_MASK_POWER    0x02u
#define REC_FB_MASK_CANOPUS  0x04u
#define REC_PROBE_TMP_PATH   "/data/canopus/rec_probe.tmp"
#define REC_MUSIC_LIST_TMP   "/data/canopus/rec_music_list.tmp"
#define REC_MUSIC_DIR_PATH   "/data/music"
#define REC_MUSIC_ENC_MAX    240u
#define REC_DIR_PATH         "/data/app/recorder"
#define LOG_CRASH_DIR        "/data/log"
#define LOG_POWER_DIR        "/data/log/power"
#define LOG_CANOPUS_DIR      "/data/canopus"
#define LOG_AUDIO_PROBE_PATH "/data/audio_probe.log"
#define LOG_PFX_CRASH        "log_crash_"
#define LOG_PFX_POWER        "log_power_"
#define LOG_PFX_CANOPUS      "log_canopus_"
#define NUTTX_DTYPE_DIR      4u
#define REC_URL_CFG_FILE     "server_url.txt"
#define REC_FAIL_LIST_FILE   "failed_list.txt"
#define REC_DEFAULT_URL      "http://127.0.0.1:8768"

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID    "redmi-watch-5-esim-3.110.078"
#endif

#define REC_MAX_CHUNK_DATA   464u
#define REC_HDR_SIZE         12u
#define REC_FLAG_EOF         0x0001u
#define REC_MAX_BURST_CHUNKS 6u
#define REC_MAX_PUMP_REM     24u
#define REC_PUMP_INTERVAL_MS 25u
#define REC_NAME_MAX         96u
#define REC_PATH_MAX         160u
#define REC_URL_MAX          160u
#define REC_TEXT_RESP_MAX    472u
#define REC_LINES_BUF_MAX    416u
#define REC_PUSH_QUEUE_MAX   64u
#define REC_FAIL_FILE_MAX    (REC_PUSH_QUEUE_MAX * (REC_NAME_MAX + 1u))

/* Verified o65m 3.110.078 NuttX VFS Thumb-2 entry points */
#ifndef FW_NUTTX_OPEN
#define FW_NUTTX_OPEN        0x60b75ffdu
#endif
#ifndef FW_NUTTX_READ
#define FW_NUTTX_READ        0x60b766cdu
#endif
#ifndef FW_NUTTX_LSEEK
#define FW_NUTTX_LSEEK       0x60b75aa9u
#endif
#ifndef FW_NUTTX_CLOSE
#define FW_NUTTX_CLOSE       0x60b728b5u
#endif
#ifndef FW_NUTTX_UNLINK
#define FW_NUTTX_UNLINK      0x60b778c5u
#endif
#ifndef FW_NUTTX_OPENDIR
#define FW_NUTTX_OPENDIR     0x605f5d05u
#endif
#ifndef FW_NUTTX_READDIR
#define FW_NUTTX_READDIR     0x605f5d6du
#endif
#ifndef FW_NUTTX_CLOSEDIR
#define FW_NUTTX_CLOSEDIR    0x605f5d41u
#endif

/* Verified o65m 3.110.078 NuttX task_create / waitpid / curl_main */
#define FW_TASK_CREATE       0x605c8811u
#define FW_WAITPID           0x605c569du
#define FW_CURL_MAIN         0x60769255u

/* Verified o65m 3.110.078 background recorder (mediad) & wakelock APIs */
#define FW_MEDIA_SESSION_CMD 0x60effe95u /* miwear_media_session_cmd(void *req) */
#define FW_WL_CREATE         0x60f0498du /* wakelock_create(const char *name) */
#define FW_WL_ACQUIRE        0x60f04ae1u /* wakelock_acquire(void *wl) */
#define FW_WL_RELEASE        0x60f04badu /* wakelock_release(void *wl) */
#define FW_NUTTX_TIME        0x6060777du /* int64_t time(int64_t *tloc) */
#ifndef FW_NUTTX_MKDIR
#define FW_NUTTX_MKDIR       0x60b75b75u /* int mkdir(const char *path, uint32_t mode) */
#endif
#define FW_STOCK_REC_STATE   0x61b8d3b0u /* uint8_t[3]: [expect, current, busy]; current 1..3 = stock active */

#define REC_MEDIA_CMD_START    0x26u /* open + prepare + start */
#define REC_MEDIA_CMD_PAUSE    0x22u
#define REC_MEDIA_CMD_RESUME   0x27u
#define REC_MEDIA_CMD_STOP     0x24u /* stop + close */
#define REC_MEDIA_EVT_CLOSE    0x24u
#define REC_MEDIA_EVT_START    0x34u
#define REC_MEDIA_EVT_PAUSE    0x35u
#define REC_MEDIA_EVT_COMPLETE 0x38u
#define REC_SESSION_SIZE       0x4a0u
#define REC_OPUS_OPTIONS       "format=opus:sample_rate=16000:ch_layout=mono:compression_level=1"
#define BG_REC_TIMER_MS        1000u

typedef enum {
    BG_REC_IDLE      = 0,
    BG_REC_STARTING  = 1,
    BG_REC_RECORDING = 2,
    BG_REC_PAUSED    = 3,
    BG_REC_STOPPING  = 4,
} bg_rec_state_t;

#define NUTTX_O_RDONLY       0x0001
#define NUTTX_SEEK_SET       0
#define NUTTX_SEEK_END       2
#define NUTTX_WNOHANG        1

#define CURL_TASK_PRIO       60
#define CURL_TASK_STACK      20480
#define CURL_HTTPS_TASK_STACK 28672
#define CURL_POLL_MS         500u

/* Canopus Manager UI views & event IDs */
#define REC_VIEW_MAIN        0u
#define REC_VIEW_EDIT_IP     1u
#define REC_VIEW_FEEDBACK    2u

#define EV_PUSH_ALL          401u
#define EV_REFRESH_LIST      402u
#define EV_RESET_URL         403u
#define EV_OPEN_IP_EDITOR    404u
#define EV_PUSH_FAILED       405u
#define EV_PUSH_LOGS         406u
#define EV_CANCEL_PUSH       407u
#define EV_OPEN_FEEDBACK     408u
#define EV_PULL_MUSIC        409u
#define EV_FB_TOGGLE_CRASH   420u
#define EV_FB_TOGGLE_POWER   421u
#define EV_FB_TOGGLE_CANOPUS 422u
#define EV_FB_UPLOAD_NOW     423u
#define EV_IP_CYCLE_SUBNET   410u
#define EV_IP_NEXT_OCT       411u
#define EV_IP_ADD_100        412u
#define EV_IP_ADD_10         413u
#define EV_IP_ADD_1          414u
#define EV_IP_SUB_1          415u
#define EV_IP_SUB_10         416u
#define EV_IP_ZERO_OCT       417u
#define EV_IP_SAVE           418u
#define EV_IP_CANCEL         419u
#define EV_BGREC_START_OR_TOGGLE 430u
#define EV_BGREC_STOP        431u

#define CALL_FW(type, addr)  ((type)(uintptr_t)(addr))

typedef int      (*nuttx_open_fn)(const char *path, int oflags, ...);
typedef int32_t  (*nuttx_read_fn)(int fd, void *buf, uint32_t nbytes);
/* o65m NuttX off_t is 64-bit (CONFIG_FS_LARGEFILE=y); under AAPCS32 offset passes in r2:r3 */
typedef int64_t  (*nuttx_lseek_fn)(int fd, int64_t offset, int whence);
typedef int      (*nuttx_close_fn)(int fd);
typedef int      (*nuttx_unlink_fn)(const char *pathname);
typedef void    *(*nuttx_opendir_fn)(const char *name);
typedef void    *(*nuttx_readdir_fn)(void *dirp);
typedef int      (*nuttx_closedir_fn)(void *dirp);

typedef int (*fn_main_t)(int argc, char *argv[]);
typedef int (*fn_task_create_t)(const char *name, int priority, int stack_size,
                                fn_main_t entry, char *const argv[]);
typedef int (*fn_waitpid_t)(int pid, int *stat_loc, int options);
typedef void  (*fn_media_session_cmd_t)(void *req);
typedef void *(*fn_wl_create_t)(const char *name);
typedef void  (*fn_wl_op_t)(void *wl);
typedef int64_t (*fn_nuttx_time_t)(int64_t *tloc);
typedef int   (*fn_nuttx_mkdir_t)(const char *pathname, uint32_t mode);

/* NuttX struct dirent layout on o65m: d_type at +0, d_name at +1 */
struct o65m_dirent {
    uint8_t d_type;
    char    d_name[1];
};

typedef enum {
    REC_PUSH_IDLE    = 0,
    REC_PUSH_RUNNING = 1,
    REC_PUSH_DONE    = 2,
    REC_PUSH_ERROR   = 3,
} rec_push_state_t;

typedef enum {
    REC_PHASE_NONE       = 0,
    REC_PHASE_PROBE      = 1,
    REC_PHASE_UPLOAD     = 2,
    REC_PHASE_MUSIC_LIST = 3,
    REC_PHASE_MUSIC_DL   = 4,
} rec_push_phase_t;

/*
 * All medium/large scratch buffers live in static .bss instead of the UI owner
 * task stack so every handler stays under ~100 B of stack.
 */
struct rec_state {
    uint8_t  inited;
    uint8_t  pump_active;
    uint8_t  ui_open;
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;

    /* BLE L2 0x43 active file handle & GETM burst pump */
    int      open_fd;
    uint32_t open_size;
    int32_t  pump_timer_id;
    uint32_t pump_offset;
    uint32_t pump_rem;
    char     open_name[REC_NAME_MAX];
    char     path_buf[REC_PATH_MAX];
    uint8_t  tx_buf[REC_HDR_SIZE + REC_MAX_CHUNK_DATA];
    char     text_buf[REC_TEXT_RESP_MAX + 1u];
    char     lines_buf[REC_LINES_BUF_MAX];
    char     cmd_buf[256];

    /* Cached directory scan summary for UI */
    uint32_t scan_count;
    uint32_t scan_total_bytes;
    uint32_t scan_log_count;
    uint32_t scan_log_bytes;
    uint32_t scan_crash_count;
    uint32_t scan_crash_bytes;
    uint32_t scan_power_count;
    uint32_t scan_power_bytes;
    uint32_t scan_canopus_count;
    uint32_t scan_canopus_bytes;
    char     ui_files_buf[96];
    char     ui_logs_buf[96];
    char     ui_stat_buf[128];
    char     log_vname_buf[REC_NAME_MAX];
    char     log_path_buf[REC_PATH_MAX];

    /* High-speed bt-net HTTP push state */
    char             server_url[REC_URL_MAX];
    char             push_base_url[REC_URL_MAX];
    char             push_queue[REC_PUSH_QUEUE_MAX][REC_NAME_MAX];
    uint32_t         push_total;
    uint32_t         push_index;
    uint32_t         push_ok;
    uint32_t         push_fail;
    rec_push_state_t push_state;
    int32_t          curl_pid;
    int32_t          curl_timer_id;
    uint8_t          push_cooldown;
    uint8_t          push_phase;
    uint32_t         push_skipped;
    uint32_t         cur_file_size;
    uint32_t         cur_resume_off;
    char             curl_src_path[REC_PATH_MAX];
    char             curl_dst_url[REC_URL_MAX + REC_NAME_MAX + 224u];
    char             curl_offset_str[16];
    char             curl_maxtime_str[16];
    char             probe_buf[64];

    /* Persistent failed-export retry queue */
    char             fail_queue[REC_PUSH_QUEUE_MAX][REC_NAME_MAX];
    uint32_t         fail_count;
    char             ui_retry_sub[96];

    /* On-watch IPv4 receiver editor state (no debug bridge required) */
    uint8_t          ui_view;
    uint8_t          ip_oct[4];
    uint8_t          ip_sel;
    uint16_t         ip_port;
    char             ui_ip_preview[96];
    char             ui_ip_subnet_sub[64];
    char             ui_ip_oct_sub[64];
    char             ui_ip_url_buf[64];

    /* BleNet one-click feedback log upload state */
    uint8_t          fb_sel_mask;
    uint8_t          push_is_feedback;
    uint8_t          push_is_music;
    char             fb_batch_id[24];
    char             fb_fw_ver[48];
    char             fb_core_ver[24];
    char             ui_fb_sum_buf[96];
    char             ui_fb_crash_sub[64];
    char             ui_fb_power_sub[64];
    char             ui_fb_canopus_sub[64];

    /* Background & screen-off recording state (native mediad Opus 16kHz) */
    volatile uint8_t  bg_state;
    volatile uint8_t  bg_dirty;
    volatile uint32_t bg_handle;
    uint32_t          bg_elapsed_ms;
    uint32_t          bg_seg_start_ms;
    int32_t           bg_timer_id;
    uint32_t          bg_pill_id;
    void             *bg_wl;
    uint8_t           bg_wl_held;
    uint8_t           bg_seq_in_sec;
    uint32_t          bg_last_epoch;
    char              bg_cur_name[REC_NAME_MAX];
    char              bg_last_saved[REC_NAME_MAX];
    uint32_t          bg_last_saved_sec;
    char              bg_err_msg[64];
    char              ui_bg_stat_buf[112];
    char              bg_pill_title[48];
    char              bg_pill_sub[112];
};

static struct rec_state g_rec;
static uint8_t s_bg_session[REC_SESSION_SIZE] __attribute__((aligned(4)));
static char s_fail_io_buf[REC_FAIL_FILE_MAX];
static char s_music_enc_queue[REC_PUSH_QUEUE_MAX][REC_MUSIC_ENC_MAX];
static uint32_t s_music_size_queue[REC_PUSH_QUEUE_MAX];
static char s_music_list_buf[8192];

static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui);
static void rec_start_next_push(void);
static void rec_start_next_music_dl(void);
static void rec_on_curl_poll(const struct canopus_context_v1 *ctx,
                             int32_t timer_id, void *user_data);

/* ---- Minimal freestanding helpers (zero external libc symbols) ---- */

static uint32_t rec_strlen(const char *s)
{
    uint32_t n = 0u;
    if (s == 0) {
        return 0u;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int rec_streq(const char *a, const char *b)
{
    uint32_t i = 0u;
    if (a == 0 || b == 0) {
        return 0;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        i++;
    }
    return a[i] == b[i];
}

static int rec_starts_with(const char *s, const char *prefix)
{
    uint32_t i = 0u;
    if (s == 0 || prefix == 0) {
        return 0;
    }
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) {
            return 0;
        }
        i++;
    }
    return 1;
}

static int rec_ends_with(const char *s, const char *suffix)
{
    uint32_t slen;
    uint32_t suflen;
    uint32_t i;
    if (s == 0 || suffix == 0) {
        return 0;
    }
    slen = rec_strlen(s);
    suflen = rec_strlen(suffix);
    if (suflen > slen) {
        return 0;
    }
    for (i = 0u; i < suflen; i++) {
        char a = s[slen - suflen + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

static void rec_copy_str(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (dst == 0 || cap == 0u) {
        return;
    }
    if (src != 0) {
        while (src[i] != '\0' && i + 1u < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static uint32_t rec_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (dst == 0 || src == 0 || pos >= cap) {
        return pos;
    }
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t rec_append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[12];
    uint32_t n = 0u;
    if (val == 0u) {
        tmp[n++] = '0';
    } else {
        while (val > 0u && n < (uint32_t)sizeof(tmp)) {
            tmp[n++] = (char)('0' + (val % 10u));
            val /= 10u;
        }
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    if (pos < cap) {
        dst[pos] = '\0';
    }
    return pos;
}

static uint32_t rec_parse_u32(const char *s, const char **end_out)
{
    uint32_t v = 0u;
    if (s == 0) {
        if (end_out != 0) {
            *end_out = 0;
        }
        return 0u;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    if (end_out != 0) {
        *end_out = s;
    }
    return v;
}

static uint16_t rec_crc16_ccitt(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0xFFFFu;
    uint32_t i;
    for (i = 0u; i < len; i++) {
        uint32_t b;
        crc ^= (uint16_t)((uint16_t)data[i] << 8u);
        for (b = 0u; b < 8u; b++) {
            if ((crc & 0x8000u) != 0u) {
                crc = (uint16_t)((crc << 1u) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1u);
            }
        }
    }
    return crc;
}

static void rec_put_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8u) & 0xFFu);
}

static void rec_put_u32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8u) & 0xFFu);
    p[2] = (uint8_t)((v >> 16u) & 0xFFu);
    p[3] = (uint8_t)((v >> 24u) & 0xFFu);
}

static uint32_t rec_get_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8u) |
           ((uint32_t)p[2] << 16u) |
           ((uint32_t)p[3] << 24u);
}

/* ---- NuttX VFS wrappers ---- */

static int vfs_open_ro(const char *path)
{
    nuttx_open_fn fn = (nuttx_open_fn)(uintptr_t)FW_NUTTX_OPEN;
    return fn(path, NUTTX_O_RDONLY);
}

static int32_t vfs_read(int fd, void *buf, uint32_t nbytes)
{
    nuttx_read_fn fn = (nuttx_read_fn)(uintptr_t)FW_NUTTX_READ;
    return fn(fd, buf, nbytes);
}

static int64_t vfs_lseek(int fd, int64_t offset, int whence)
{
    nuttx_lseek_fn fn = (nuttx_lseek_fn)(uintptr_t)FW_NUTTX_LSEEK;
    return fn(fd, offset, whence);
}

static int vfs_close(int fd)
{
    nuttx_close_fn fn = (nuttx_close_fn)(uintptr_t)FW_NUTTX_CLOSE;
    return fn(fd);
}

static int vfs_unlink(const char *path)
{
    nuttx_unlink_fn fn = (nuttx_unlink_fn)(uintptr_t)FW_NUTTX_UNLINK;
    return fn(path);
}

static void *vfs_opendir(const char *path)
{
    nuttx_opendir_fn fn = (nuttx_opendir_fn)(uintptr_t)FW_NUTTX_OPENDIR;
    return fn(path);
}

static struct o65m_dirent *vfs_readdir(void *dirp)
{
    nuttx_readdir_fn fn = (nuttx_readdir_fn)(uintptr_t)FW_NUTTX_READDIR;
    return (struct o65m_dirent *)fn(dirp);
}

static int vfs_closedir(void *dirp)
{
    nuttx_closedir_fn fn = (nuttx_closedir_fn)(uintptr_t)FW_NUTTX_CLOSEDIR;
    return fn(dirp);
}

/* ---- URL & Path helpers ---- */

static int rec_is_valid_url(const char *url)
{
    uint32_t i = 0u;
    if (url == 0) {
        return 0;
    }
    if (!rec_starts_with(url, "http://") && !rec_starts_with(url, "https://")) {
        return 0;
    }
    while (url[i] != '\0') {
        char c = url[i];
        if (c <= ' ' || c == '"' || c == '\'' || c == '\r' || c == '\n') {
            return 0;
        }
        if (i + 1u >= REC_URL_MAX) {
            return 0;
        }
        i++;
    }
    return i >= 10u;
}

static void rec_normalize_url(char *dst, uint32_t cap, const char *src)
{
    uint32_t len;
    rec_copy_str(dst, cap, src);
    len = rec_strlen(dst);
    while (len > 0u && (dst[len - 1u] == '/' || dst[len - 1u] == '\r' ||
                        dst[len - 1u] == '\n' || dst[len - 1u] == ' ')) {
        dst[--len] = '\0';
    }
}

static void rec_load_server_url(const struct canopus_context_v1 *ctx)
{
    static char cfg_buf[REC_URL_MAX];
    int32_t n;

    rec_copy_str(g_rec.server_url, REC_URL_MAX, REC_DEFAULT_URL);
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->read_all == 0) {
        return;
    }
    n = ctx->fs->read_all(ctx, REC_URL_CFG_FILE, cfg_buf, (uint32_t)sizeof(cfg_buf) - 1u);
    if (n > 0) {
        cfg_buf[n] = '\0';
        rec_normalize_url(cfg_buf, (uint32_t)sizeof(cfg_buf), cfg_buf);
        if (rec_is_valid_url(cfg_buf)) {
            rec_copy_str(g_rec.server_url, REC_URL_MAX, cfg_buf);
        }
    }
}

static int rec_save_server_url(const struct canopus_context_v1 *ctx, const char *raw_url)
{
    static char norm[REC_URL_MAX];
    rec_normalize_url(norm, (uint32_t)sizeof(norm), raw_url);
    if (!rec_is_valid_url(norm)) {
        return -1;
    }
    rec_copy_str(g_rec.server_url, REC_URL_MAX, norm);
    if (ctx != 0 && ctx->fs != 0 && ctx->fs->write_all != 0) {
        (void)ctx->fs->write_all(ctx, REC_URL_CFG_FILE, g_rec.server_url,
                                 rec_strlen(g_rec.server_url));
    }
    return 0;
}

static void rec_ensure_init(const struct canopus_context_v1 *ctx)
{
    if (!g_rec.inited) {
        g_rec.open_fd = -1;
        g_rec.open_size = 0u;
        g_rec.open_name[0] = '\0';
        g_rec.pump_timer_id = -1;
        g_rec.pump_active = 0u;
        g_rec.pump_offset = 0u;
        g_rec.pump_rem = 0u;
        g_rec.curl_pid = -1;
        g_rec.curl_timer_id = -1;
        g_rec.push_cooldown = 0u;
        g_rec.push_phase = REC_PHASE_NONE;
        g_rec.push_skipped = 0u;
        g_rec.cur_file_size = 0u;
        g_rec.cur_resume_off = 0u;
        g_rec.push_state = REC_PUSH_IDLE;
        g_rec.push_total = 0u;
        g_rec.push_index = 0u;
        g_rec.push_ok = 0u;
        g_rec.push_fail = 0u;
        g_rec.fail_count = 0u;
        g_rec.ui_retry_sub[0] = '\0';
        g_rec.scan_count = 0u;
        g_rec.scan_total_bytes = 0u;
        g_rec.fb_sel_mask = REC_FB_MASK_CRASH | REC_FB_MASK_POWER | REC_FB_MASK_CANOPUS;
        g_rec.push_is_feedback = 0u;
    g_rec.push_is_music = 0u;
        g_rec.fb_batch_id[0] = '\0';
        g_rec.fb_fw_ver[0] = '\0';
        g_rec.fb_core_ver[0] = '\0';
        g_rec.scan_log_count = 0u;
        g_rec.scan_log_bytes = 0u;
        g_rec.ui_open = 0u;
        g_rec.ui_ctx = 0;
        g_rec.bg_state = BG_REC_IDLE;
        g_rec.bg_dirty = 0u;
        g_rec.bg_handle = 0u;
        g_rec.bg_timer_id = -1;
        g_rec.bg_pill_id = 0u;
        g_rec.bg_wl = 0;
        g_rec.bg_wl_held = 0u;
        rec_copy_str(g_rec.server_url, REC_URL_MAX, REC_DEFAULT_URL);
        g_rec.inited = 1u;
    }
    if (ctx != 0) {
        g_rec.ctx = ctx;
    }
}

static void rec_pump_stop(const struct canopus_context_v1 *ctx)
{
    g_rec.pump_active = 0u;
    g_rec.pump_rem = 0u;
    if (g_rec.pump_timer_id >= 0 && ctx != 0 && ctx->time != 0 &&
        ctx->time->timer_stop != 0) {
        (void)ctx->time->timer_stop(ctx, g_rec.pump_timer_id);
    }
}

static void rec_pump_destroy(const struct canopus_context_v1 *ctx)
{
    rec_pump_stop(ctx);
    if (g_rec.pump_timer_id >= 0 && ctx != 0 && ctx->time != 0 &&
        ctx->time->timer_destroy != 0) {
        (void)ctx->time->timer_destroy(ctx, g_rec.pump_timer_id);
        g_rec.pump_timer_id = -1;
    }
}

static void rec_close_active(const struct canopus_context_v1 *ctx)
{
    rec_ensure_init(ctx);
    rec_pump_stop(ctx);
    if (g_rec.open_fd >= 0) {
        (void)vfs_close(g_rec.open_fd);
        g_rec.open_fd = -1;
    }
    g_rec.open_size = 0u;
    g_rec.open_name[0] = '\0';
}

/*
 * Stock o65m recorder names files "%lld" or "%lld-%02d" (no extension) and
 * skips ".", "..", "flag.bin", and "flagtmp.bin".
 */
static int rec_is_safe_name(const char *name, int allow_flag_bin)
{
    uint32_t i = 0u;
    if (name == 0 || name[0] == '\0' || name[0] == '.') {
        return 0;
    }
    while (name[i] != '\0') {
        char c = name[i];
        if (c == '/' || c == '\\' || c == ' ' || c == '\r' || c == '\n' || c == '\t') {
            return 0;
        }
        if (c == '.' && name[i + 1u] == '.') {
            return 0;
        }
        if (i + 1u >= REC_NAME_MAX) {
            return 0;
        }
        i++;
    }
    if (rec_streq(name, "flag.bin")) {
        return allow_flag_bin ? 1 : 0;
    }
    if (rec_streq(name, "flagtmp.bin")) {
        return 0;
    }
    return 1;
}

static int rec_is_log_name(const char *name)
{
    if (name == 0) {
        return 0;
    }
    if (rec_starts_with(name, LOG_PFX_CRASH) && name[10] != '\0') {
        return 1;
    }
    if (rec_starts_with(name, LOG_PFX_POWER) && name[10] != '\0') {
        return 1;
    }
    if (rec_starts_with(name, LOG_PFX_CANOPUS) && name[12] != '\0') {
        return 1;
    }
    return 0;
}

static int rec_is_canopus_log_leaf(const char *leaf)
{
    if (!rec_is_safe_name(leaf, 0)) {
        return 0;
    }
    if (rec_streq(leaf, "rec_probe.tmp")) {
        return 0;
    }
    return rec_ends_with(leaf, ".log") ||
           rec_ends_with(leaf, ".txt") ||
           rec_ends_with(leaf, ".dirty");
}

static int rec_build_path(char *out, uint32_t cap, const char *name)
{
    uint32_t pos = 0u;
    if (rec_starts_with(name, LOG_PFX_CRASH) && name[10] != '\0') {
        const char *leaf = name + 10u;
        if (!rec_is_safe_name(leaf, 0)) {
            return 0;
        }
        pos = rec_append_str(out, pos, cap, LOG_CRASH_DIR);
        pos = rec_append_str(out, pos, cap, "/");
        pos = rec_append_str(out, pos, cap, leaf);
        return pos + 1u < cap;
    }
    if (rec_starts_with(name, LOG_PFX_POWER) && name[10] != '\0') {
        const char *leaf = name + 10u;
        if (!rec_is_safe_name(leaf, 0)) {
            return 0;
        }
        pos = rec_append_str(out, pos, cap, LOG_POWER_DIR);
        pos = rec_append_str(out, pos, cap, "/");
        pos = rec_append_str(out, pos, cap, leaf);
        return pos + 1u < cap;
    }
    if (rec_starts_with(name, LOG_PFX_CANOPUS) && name[12] != '\0') {
        const char *leaf = name + 12u;
        if (!rec_is_canopus_log_leaf(leaf)) {
            return 0;
        }
        if (rec_streq(leaf, "audio_probe.log")) {
            pos = rec_append_str(out, pos, cap, LOG_AUDIO_PROBE_PATH);
            return pos + 1u < cap;
        }
        pos = rec_append_str(out, pos, cap, LOG_CANOPUS_DIR);
        pos = rec_append_str(out, pos, cap, "/");
        pos = rec_append_str(out, pos, cap, leaf);
        return pos + 1u < cap;
    }
    pos = rec_append_str(out, pos, cap, REC_DIR_PATH);
    pos = rec_append_str(out, pos, cap, "/");
    pos = rec_append_str(out, pos, cap, name);
    return pos + 1u < cap;
}

static uint32_t rec_file_size(const char *path)
{
    int fd = vfs_open_ro(path);
    int64_t sz;
    if (fd < 0) {
        return 0u;
    }
    sz = vfs_lseek(fd, 0, NUTTX_SEEK_END);
    (void)vfs_close(fd);
    return sz > 0 ? (uint32_t)sz : 0u;
}

/* ---- Persistent failed-recording queue (failed_list.txt in module storage) ---- */

static void rec_save_failed_list(const struct canopus_context_v1 *ctx)
{
    uint32_t pos = 0u;
    uint32_t i;

    if (ctx == 0 || ctx->fs == 0 || ctx->fs->write_all == 0) {
        return;
    }
    s_fail_io_buf[0] = '\0';
    for (i = 0u; i < g_rec.fail_count && i < REC_PUSH_QUEUE_MAX; i++) {
        pos = rec_append_str(s_fail_io_buf, pos, (uint32_t)sizeof(s_fail_io_buf),
                             g_rec.fail_queue[i]);
        pos = rec_append_str(s_fail_io_buf, pos, (uint32_t)sizeof(s_fail_io_buf), "\n");
    }
    (void)ctx->fs->write_all(ctx, REC_FAIL_LIST_FILE, s_fail_io_buf, pos);
}

static int32_t rec_fail_find(const char *name)
{
    uint32_t i;
    if (name == 0 || name[0] == '\0') {
        return -1;
    }
    for (i = 0u; i < g_rec.fail_count && i < REC_PUSH_QUEUE_MAX; i++) {
        if (rec_streq(g_rec.fail_queue[i], name)) {
            return (int32_t)i;
        }
    }
    return -1;
}

static void rec_fail_add(const char *name)
{
    if (!rec_is_safe_name(name, 0)) {
        return;
    }
    if (rec_fail_find(name) >= 0) {
        return;
    }
    if (g_rec.fail_count >= REC_PUSH_QUEUE_MAX) {
        return;
    }
    rec_copy_str(g_rec.fail_queue[g_rec.fail_count], REC_NAME_MAX, name);
    g_rec.fail_count++;
    rec_save_failed_list(g_rec.ctx);
}

static void rec_fail_remove(const char *name)
{
    int32_t idx = rec_fail_find(name);
    uint32_t i;
    if (idx < 0) {
        return;
    }
    for (i = (uint32_t)idx; i + 1u < g_rec.fail_count; i++) {
        rec_copy_str(g_rec.fail_queue[i], REC_NAME_MAX, g_rec.fail_queue[i + 1u]);
    }
    g_rec.fail_count--;
    g_rec.fail_queue[g_rec.fail_count][0] = '\0';
    rec_save_failed_list(g_rec.ctx);
}

static void rec_fail_prune_missing(void)
{
    uint32_t i = 0u;
    int changed = 0;

    while (i < g_rec.fail_count) {
        if (!rec_build_path(g_rec.path_buf, REC_PATH_MAX, g_rec.fail_queue[i]) ||
            rec_file_size(g_rec.path_buf) == 0u) {
            uint32_t j;
            for (j = i; j + 1u < g_rec.fail_count; j++) {
                rec_copy_str(g_rec.fail_queue[j], REC_NAME_MAX, g_rec.fail_queue[j + 1u]);
            }
            g_rec.fail_count--;
            g_rec.fail_queue[g_rec.fail_count][0] = '\0';
            changed = 1;
        } else {
            i++;
        }
    }
    if (changed) {
        rec_save_failed_list(g_rec.ctx);
    }
}

static void rec_load_failed_list(const struct canopus_context_v1 *ctx)
{
    int32_t n;
    uint32_t i = 0u;
    uint32_t raw_lines = 0u;

    g_rec.fail_count = 0u;
    if (ctx == 0 || ctx->fs == 0 || ctx->fs->read_all == 0) {
        return;
    }
    n = ctx->fs->read_all(ctx, REC_FAIL_LIST_FILE, s_fail_io_buf,
                          (uint32_t)sizeof(s_fail_io_buf) - 1u);
    if (n <= 0) {
        return;
    }
    s_fail_io_buf[n] = '\0';

    while (i < (uint32_t)n && g_rec.fail_count < REC_PUSH_QUEUE_MAX) {
        uint32_t start;
        char saved;
        while (i < (uint32_t)n && (s_fail_io_buf[i] == '\r' || s_fail_io_buf[i] == '\n' ||
                                   s_fail_io_buf[i] == ' ' || s_fail_io_buf[i] == '\t')) {
            i++;
        }
        if (i >= (uint32_t)n) {
            break;
        }
        start = i;
        while (i < (uint32_t)n && s_fail_io_buf[i] != '\r' && s_fail_io_buf[i] != '\n') {
            i++;
        }
        saved = s_fail_io_buf[i];
        s_fail_io_buf[i] = '\0';
        raw_lines++;
        if (rec_is_safe_name(&s_fail_io_buf[start], 0) &&
            rec_fail_find(&s_fail_io_buf[start]) < 0 &&
            rec_build_path(g_rec.path_buf, REC_PATH_MAX, &s_fail_io_buf[start]) &&
            rec_file_size(g_rec.path_buf) > 0u) {
            rec_copy_str(g_rec.fail_queue[g_rec.fail_count], REC_NAME_MAX, &s_fail_io_buf[start]);
            g_rec.fail_count++;
        }
        s_fail_io_buf[i] = saved;
        if (i < (uint32_t)n) {
            i++;
        }
    }
    if (raw_lines != g_rec.fail_count) {
        rec_save_failed_list(ctx);
    }
}

typedef void (*rec_log_enum_cb_t)(const char *vname, uint32_t size, void *ud);

static void rec_enum_log_dir(const char *dir_path,
                             const char *vprefix,
                             int canopus_filter,
                             rec_log_enum_cb_t cb,
                             void *ud)
{
    void *dirp;
    struct o65m_dirent *de;

    dirp = vfs_opendir(dir_path);
    if (dirp == 0) {
        return;
    }
    while ((de = vfs_readdir(dirp)) != 0) {
        const char *leaf = de->d_name;
        uint32_t vpos = 0u;
        uint32_t ppos = 0u;
        uint32_t sz;
        if (de->d_type == NUTTX_DTYPE_DIR) {
            continue;
        }
        if (!rec_is_safe_name(leaf, 0)) {
            continue;
        }
        if (canopus_filter) {
            if (!rec_is_canopus_log_leaf(leaf)) {
                continue;
            }
        } else if (rec_streq(leaf, "power")) {
            continue;
        }
        if (rec_strlen(vprefix) + rec_strlen(leaf) + 1u >= REC_NAME_MAX) {
            continue;
        }
        g_rec.log_path_buf[0] = '\0';
        ppos = rec_append_str(g_rec.log_path_buf, ppos, REC_PATH_MAX, dir_path);
        ppos = rec_append_str(g_rec.log_path_buf, ppos, REC_PATH_MAX, "/");
        ppos = rec_append_str(g_rec.log_path_buf, ppos, REC_PATH_MAX, leaf);
        if (ppos + 1u >= REC_PATH_MAX) {
            continue;
        }
        sz = rec_file_size(g_rec.log_path_buf);
        if (sz == 0u) {
            continue;
        }
        g_rec.log_vname_buf[0] = '\0';
        vpos = rec_append_str(g_rec.log_vname_buf, vpos, REC_NAME_MAX, vprefix);
        (void)rec_append_str(g_rec.log_vname_buf, vpos, REC_NAME_MAX, leaf);
        cb(g_rec.log_vname_buf, sz, ud);
    }
    (void)vfs_closedir(dirp);
}

static void rec_enum_logs_masked(uint8_t mask, rec_log_enum_cb_t cb, void *ud)
{
    if (mask & REC_FB_MASK_CRASH) {
        rec_enum_log_dir(LOG_CRASH_DIR, LOG_PFX_CRASH, 0, cb, ud);
    }
    if (mask & REC_FB_MASK_POWER) {
        rec_enum_log_dir(LOG_POWER_DIR, LOG_PFX_POWER, 0, cb, ud);
    }
    if (mask & REC_FB_MASK_CANOPUS) {
        uint32_t probe_sz;
        rec_enum_log_dir(LOG_CANOPUS_DIR, LOG_PFX_CANOPUS, 1, cb, ud);
        probe_sz = rec_file_size(LOG_AUDIO_PROBE_PATH);
        if (probe_sz > 0u) {
            cb("log_canopus_audio_probe.log", probe_sz, ud);
        }
    }
}

static void rec_enum_all_logs(rec_log_enum_cb_t cb, void *ud)
{
    rec_enum_logs_masked(REC_FB_MASK_CRASH | REC_FB_MASK_POWER | REC_FB_MASK_CANOPUS, cb, ud);
}

struct rec_log_scan_acc {
    uint32_t count;
    uint32_t bytes;
};

static void rec_log_scan_cb(const char *vname, uint32_t size, void *ud)
{
    struct rec_log_scan_acc *acc = (struct rec_log_scan_acc *)ud;
    (void)vname;
    acc->count++;
    acc->bytes += size;
}

static void rec_scan_summary(void)
{
    void *dirp;
    struct o65m_dirent *de;
    uint32_t count = 0u;
    uint32_t bytes = 0u;
    struct rec_log_scan_acc lacc;

    dirp = vfs_opendir(REC_DIR_PATH);
    if (dirp != 0) {
        while ((de = vfs_readdir(dirp)) != 0) {
            const char *name = de->d_name;
            if (!rec_is_safe_name(name, 0)) {
                continue;
            }
            count++;
            if (rec_build_path(g_rec.path_buf, REC_PATH_MAX, name)) {
                bytes += rec_file_size(g_rec.path_buf);
            }
        }
        (void)vfs_closedir(dirp);
    }
    g_rec.scan_count = count;
    g_rec.scan_total_bytes = bytes;

    lacc.count = 0u;
    lacc.bytes = 0u;
    rec_enum_logs_masked(REC_FB_MASK_CRASH, rec_log_scan_cb, &lacc);
    g_rec.scan_crash_count = lacc.count;
    g_rec.scan_crash_bytes = lacc.bytes;

    lacc.count = 0u;
    lacc.bytes = 0u;
    rec_enum_logs_masked(REC_FB_MASK_POWER, rec_log_scan_cb, &lacc);
    g_rec.scan_power_count = lacc.count;
    g_rec.scan_power_bytes = lacc.bytes;

    lacc.count = 0u;
    lacc.bytes = 0u;
    rec_enum_logs_masked(REC_FB_MASK_CANOPUS, rec_log_scan_cb, &lacc);
    g_rec.scan_canopus_count = lacc.count;
    g_rec.scan_canopus_bytes = lacc.bytes;

    g_rec.scan_log_count = g_rec.scan_crash_count + g_rec.scan_power_count + g_rec.scan_canopus_count;
    g_rec.scan_log_bytes = g_rec.scan_crash_bytes + g_rec.scan_power_bytes + g_rec.scan_canopus_bytes;
}

/*
 * Pure 32-bit Ogg/Opus duration parser (zero 64-bit division / zero __aeabi_uldivmod).
 * Reuses g_rec.tx_buf (476 B) so stack usage is near zero.
 * Ogg Opus always uses a 48 kHz granule clock regardless of input sample rate.
 */
static uint32_t rec_parse_ogg_duration_sec(int fd, uint32_t file_size)
{
    uint32_t tail_len;
    int64_t seek_pos;
    int32_t n;
    uint32_t i;
    const uint8_t *buf = g_rec.tx_buf;

    if (file_size < 27u) {
        return 0u;
    }
    tail_len = (uint32_t)sizeof(g_rec.tx_buf);
    if (tail_len > file_size) {
        tail_len = file_size;
    }
    seek_pos = (int64_t)(file_size - tail_len);
    if (vfs_lseek(fd, seek_pos, NUTTX_SEEK_SET) < 0) {
        return 0u;
    }
    n = vfs_read(fd, g_rec.tx_buf, tail_len);
    if (n < 14) {
        return 0u;
    }

    for (i = (uint32_t)n - 14u;; i--) {
        if (buf[i] == (uint8_t)'O' &&
            buf[i + 1u] == (uint8_t)'g' &&
            buf[i + 2u] == (uint8_t)'g' &&
            buf[i + 3u] == (uint8_t)'S') {
            uint32_t gp_lo = rec_get_u32_le(&buf[i + 6u]);
            uint32_t gp_hi = rec_get_u32_le(&buf[i + 10u]);
            if (!(gp_lo == 0xFFFFFFFFu && gp_hi == 0xFFFFFFFFu) &&
                (gp_lo != 0u || gp_hi != 0u)) {
                uint32_t sec_lo = (gp_lo <= 0xFFFFFFFFu - 24000u)
                    ? ((gp_lo + 24000u) / 48000u)
                    : (gp_lo / 48000u);
                uint32_t sec = sec_lo + gp_hi * 89478u;
                return sec > 0u ? sec : 1u;
            }
        }
        if (i == 0u) {
            break;
        }
    }
    return 0u;
}

static void rec_file_info(const char *path, uint32_t *size_out, uint32_t *dur_out)
{
    int fd;
    int64_t sz;
    uint32_t fsz;

    *size_out = 0u;
    *dur_out = 0u;
    fd = vfs_open_ro(path);
    if (fd < 0) {
        return;
    }
    sz = vfs_lseek(fd, 0, NUTTX_SEEK_END);
    if (sz > 0) {
        fsz = (uint32_t)sz;
        *size_out = fsz;
        *dur_out = rec_parse_ogg_duration_sec(fd, fsz);
    }
    (void)vfs_close(fd);
}

static void rec_send_text(const struct canopus_context_v1 *ctx, const char *msg)
{
    uint32_t len;
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0 || msg == 0) {
        return;
    }
    len = rec_strlen(msg);
    if (len > CANOPUS_CONNECT_DATA_MAX) {
        len = CANOPUS_CONNECT_DATA_MAX;
    }
    (void)ctx->connect->send(ctx, CANOPUS_CONNECT_TEXT, msg, len);
}

static int32_t rec_send_chunk_frame(const struct canopus_context_v1 *ctx,
                                    uint32_t offset,
                                    uint32_t got,
                                    uint16_t flags)
{
    uint16_t crc = rec_crc16_ccitt(&g_rec.tx_buf[REC_HDR_SIZE], got);
    g_rec.tx_buf[0] = (uint8_t)'R';
    g_rec.tx_buf[1] = (uint8_t)'E';
    rec_put_u16_le(&g_rec.tx_buf[2], flags);
    rec_put_u32_le(&g_rec.tx_buf[4], offset);
    rec_put_u16_le(&g_rec.tx_buf[8], (uint16_t)got);
    rec_put_u16_le(&g_rec.tx_buf[10], crc);
    return ctx->connect->send(ctx, CANOPUS_CONNECT_BINARY, g_rec.tx_buf, REC_HDR_SIZE + got);
}

/* ---- High-Speed bt-net Background curl -T Push Engine ---- */

static void rec_stop_curl_timer(void)
{
    if (g_rec.curl_timer_id >= 0 && g_rec.ctx != 0 && g_rec.ctx->time != 0) {
        (void)g_rec.ctx->time->timer_stop(g_rec.ctx, g_rec.curl_timer_id);
        (void)g_rec.ctx->time->timer_destroy(g_rec.ctx, g_rec.curl_timer_id);
    }
    g_rec.curl_timer_id = -1;
}

static void rec_refresh_ui_if_open(void)
{
    if (g_rec.ui_open && g_rec.ui_ctx != 0 && g_rec.ctx != 0) {
        (void)render_ui(g_rec.ctx, g_rec.ui_ctx);
    }
}

/* ---- Background & Screen-Off Recording Engine (native mediad Opus 16kHz) ---- */

static uint32_t rec_bg_now_ms(const struct canopus_context_v1 *ctx)
{
    if (ctx != 0 && ctx->time != 0 && ctx->time->monotonic_ms != 0) {
        return ctx->time->monotonic_ms(ctx);
    }
    return 0u;
}

static void rec_bg_hold_wakelock(void)
{
    if (g_rec.bg_wl == 0) {
        g_rec.bg_wl = CALL_FW(fn_wl_create_t, FW_WL_CREATE)("rec_bg");
    }
    if (g_rec.bg_wl != 0 && !g_rec.bg_wl_held) {
        CALL_FW(fn_wl_op_t, FW_WL_ACQUIRE)(g_rec.bg_wl);
        g_rec.bg_wl_held = 1u;
    }
}

static void rec_bg_release_wakelock(void)
{
    if (g_rec.bg_wl != 0 && g_rec.bg_wl_held) {
        CALL_FW(fn_wl_op_t, FW_WL_RELEASE)(g_rec.bg_wl);
        g_rec.bg_wl_held = 0u;
    }
}

static uint32_t rec_bg_total_ms(const struct canopus_context_v1 *ctx)
{
    uint32_t ms = g_rec.bg_elapsed_ms;
    if (g_rec.bg_state == BG_REC_RECORDING || g_rec.bg_state == BG_REC_STARTING) {
        uint32_t now = rec_bg_now_ms(ctx);
        if (now >= g_rec.bg_seg_start_ms) {
            ms += (now - g_rec.bg_seg_start_ms);
        }
    }
    return ms;
}

static uint32_t rec_bg_append_mmss(char *dst, uint32_t pos, uint32_t cap, uint32_t sec)
{
    uint32_t mm = sec / 60u;
    uint32_t ss = sec % 60u;
    if (mm < 10u) pos = rec_append_str(dst, pos, cap, "0");
    pos = rec_append_u32(dst, pos, cap, mm);
    pos = rec_append_str(dst, pos, cap, ":");
    if (ss < 10u) pos = rec_append_str(dst, pos, cap, "0");
    return rec_append_u32(dst, pos, cap, ss);
}

static void rec_bg_stop_timer(const struct canopus_context_v1 *ctx)
{
    if (g_rec.bg_timer_id >= 0 && ctx != 0 && ctx->time != 0 &&
        ctx->time->timer_stop != 0) {
        (void)ctx->time->timer_stop(ctx, g_rec.bg_timer_id);
    }
}

static void rec_bg_destroy_timer(const struct canopus_context_v1 *ctx)
{
    rec_bg_stop_timer(ctx);
    if (g_rec.bg_timer_id >= 0 && ctx != 0 && ctx->time != 0 &&
        ctx->time->timer_destroy != 0) {
        (void)ctx->time->timer_destroy(ctx, g_rec.bg_timer_id);
        g_rec.bg_timer_id = -1;
    }
}

static void rec_bg_dismiss_island(const struct canopus_context_v1 *ctx)
{
    if (g_rec.bg_pill_id != 0u) {
        const o65m_mvg_api_v1_t *mvg = o65m_mvg_discover_api(ctx);
        if (mvg != 0 && o65m_mvg_has_pill_ex(mvg)) {
            (void)mvg->dismiss_pill(g_rec.bg_pill_id);
        }
        g_rec.bg_pill_id = 0u;
    }
}

static int rec_bg_stop(const struct canopus_context_v1 *ctx);

static void rec_bg_pill_cb(uint32_t pill_id, uint32_t event, void *user_data)
{
    (void)user_data;
    if (pill_id != g_rec.bg_pill_id) {
        return;
    }
    if (event == O65M_MVG_PILL_EV_TAP) {
        g_rec.bg_pill_id = 0u;
        (void)rec_bg_stop(g_rec.ctx);
        rec_refresh_ui_if_open();
    } else if (event == O65M_MVG_PILL_EV_DISMISS || event == O65M_MVG_PILL_EV_EXPIRED) {
        g_rec.bg_pill_id = 0u;
    }
}

static void rec_bg_sync_island(const struct canopus_context_v1 *ctx)
{
    const o65m_mvg_api_v1_t *mvg;
    uint32_t sec;
    uint32_t pos = 0u;

    if (g_rec.bg_state == BG_REC_IDLE) {
        rec_bg_dismiss_island(ctx);
        return;
    }
    mvg = o65m_mvg_discover_api(ctx);
    if (mvg == 0 || !o65m_mvg_has_pill_ex(mvg)) {
        return;
    }

    sec = rec_bg_total_ms(ctx) / 1000u;
    g_rec.bg_pill_title[0] = '\0';
    if (g_rec.bg_state == BG_REC_PAUSED) {
        pos = rec_append_str(g_rec.bg_pill_title, 0u, (uint32_t)sizeof(g_rec.bg_pill_title), "录音暂停 ");
    } else {
        pos = rec_append_str(g_rec.bg_pill_title, 0u, (uint32_t)sizeof(g_rec.bg_pill_title), "后台录音 ");
    }
    (void)rec_bg_append_mmss(g_rec.bg_pill_title, pos, (uint32_t)sizeof(g_rec.bg_pill_title), sec);

    g_rec.bg_pill_sub[0] = '\0';
    pos = rec_append_str(g_rec.bg_pill_sub, 0u, (uint32_t)sizeof(g_rec.bg_pill_sub),
                         (g_rec.bg_state == BG_REC_PAUSED)
                             ? "已暂停，可回模块继续或点下方停止保存\n文件: "
                             : "息屏录制中，点下方按钮立即停止并保存\n文件: ");
    (void)rec_append_str(g_rec.bg_pill_sub, pos, (uint32_t)sizeof(g_rec.bg_pill_sub), g_rec.bg_cur_name);

    if (g_rec.bg_pill_id != 0u) {
        if (mvg->update_pill_text(g_rec.bg_pill_id, g_rec.bg_pill_title, g_rec.bg_pill_sub) == 0) {
            return;
        }
        g_rec.bg_pill_id = 0u;
    }
    {
        o65m_mvg_pill_opts_t opts;
        opts.title = g_rec.bg_pill_title;
        opts.subtitle = g_rec.bg_pill_sub;
        opts.duration_ms = 0u;
        opts.accent_rgb = (g_rec.bg_state == BG_REC_PAUSED) ? 0xF59E0Bu : 0xEF4444u;
        opts.cb = rec_bg_pill_cb;
        opts.user_data = 0;
        {
            int32_t pid = mvg->show_pill_ex(&opts);
            if (pid > 0) {
                g_rec.bg_pill_id = (uint32_t)pid;
            }
        }
    }
}

/* Called on mediad callback thread: NEVER touch LVGL or Canopus UI here! */
static void rec_bg_media_cb(const void *evt)
{
    uint32_t h;
    uint8_t cmd;
    if (evt == 0) {
        return;
    }
    h = *(const uint32_t *)((const uint8_t *)evt + 0x04u);
    cmd = *(const uint8_t *)((const uint8_t *)evt + 0x08u);
    if (h != 0u) {
        g_rec.bg_handle = h;
        *(uint32_t *)(s_bg_session + 0x04u) = h;
    }
    if (cmd == REC_MEDIA_EVT_START) {
        if (g_rec.bg_state == BG_REC_STARTING || g_rec.bg_state == BG_REC_PAUSED) {
            g_rec.bg_state = BG_REC_RECORDING;
            g_rec.bg_dirty = 1u;
        }
    } else if (cmd == REC_MEDIA_EVT_PAUSE) {
        if (g_rec.bg_state == BG_REC_RECORDING) {
            g_rec.bg_state = BG_REC_PAUSED;
            g_rec.bg_dirty = 1u;
        }
    } else if (cmd == REC_MEDIA_EVT_CLOSE || cmd == REC_MEDIA_EVT_COMPLETE) {
        g_rec.bg_handle = 0u;
        *(uint32_t *)(s_bg_session + 0x04u) = 0u;
        g_rec.bg_state = BG_REC_IDLE;
        g_rec.bg_dirty = 1u;
        /* Release wakelock immediately so screen-off error/completion cannot block deep sleep */
        rec_bg_release_wakelock();
    }
}

static void rec_bg_on_timer(const struct canopus_context_v1 *ctx, int32_t timer_id, void *ud)
{
    uint32_t now;
    (void)timer_id;
    (void)ud;
    if (ctx == 0) {
        ctx = g_rec.ctx;
    }
    if (g_rec.bg_state == BG_REC_IDLE) {
        rec_bg_release_wakelock();
        rec_bg_stop_timer(ctx);
        rec_bg_dismiss_island(ctx);
        rec_scan_summary();
        rec_refresh_ui_if_open();
        return;
    }
    now = rec_bg_now_ms(ctx);
    if (g_rec.bg_state == BG_REC_STARTING) {
        uint32_t waited = (now >= g_rec.bg_seg_start_ms) ? (now - g_rec.bg_seg_start_ms) : 0u;
        if (g_rec.bg_handle != 0u && waited >= 1500u) {
            g_rec.bg_state = BG_REC_RECORDING;
        } else if (g_rec.bg_handle == 0u && waited >= 5000u) {
            g_rec.bg_state = BG_REC_IDLE;
            rec_copy_str(g_rec.bg_err_msg, (uint32_t)sizeof(g_rec.bg_err_msg), "启动失败，请重试");
            rec_bg_release_wakelock();
            rec_bg_stop_timer(ctx);
            rec_bg_dismiss_island(ctx);
            rec_refresh_ui_if_open();
            return;
        }
    }
    g_rec.bg_dirty = 0u;
    rec_bg_sync_island(ctx);
    if (g_rec.ui_open && g_rec.ui_ctx != 0 && g_rec.ui_view == REC_VIEW_MAIN) {
        (void)render_ui(ctx, g_rec.ui_ctx);
    }
}

static void rec_bg_ensure_timer(const struct canopus_context_v1 *ctx)
{
    if (ctx == 0 || ctx->time == 0 || ctx->time->timer_create == 0 || ctx->time->timer_start == 0) {
        return;
    }
    if (g_rec.bg_timer_id < 0) {
        /* Foreground LVGL-safe timer: pauses automatically during screen-off while mediad records */
        int32_t tid = ctx->time->timer_create(ctx, BG_REC_TIMER_MS, 1, rec_bg_on_timer, 0);
        if (tid < 0) {
            return;
        }
        g_rec.bg_timer_id = tid;
    }
    (void)ctx->time->timer_start(ctx, g_rec.bg_timer_id);
}

static int rec_bg_start(const struct canopus_context_v1 *ctx)
{
    uint8_t stock_mode;
    int64_t ep;
    uint32_t ep32;
    uint32_t pos = 0u;
    uint32_t i;

    rec_ensure_init(ctx);
    g_rec.bg_err_msg[0] = '\0';
    if (g_rec.bg_state != BG_REC_IDLE) {
        return 0;
    }
    stock_mode = *(const volatile uint8_t *)(uintptr_t)(FW_STOCK_REC_STATE + 1u);
    if (stock_mode >= 1u && stock_mode <= 3u) {
        rec_copy_str(g_rec.bg_err_msg, (uint32_t)sizeof(g_rec.bg_err_msg),
                     "系统录音机正在录音，请先停止");
        return -1;
    }

    (void)CALL_FW(fn_nuttx_mkdir_t, FW_NUTTX_MKDIR)(REC_DIR_PATH, 0755u);

    ep = CALL_FW(fn_nuttx_time_t, FW_NUTTX_TIME)(0);
    if (ep > 0) {
        ep32 = (uint32_t)ep;
    } else {
        ep32 = rec_bg_now_ms(ctx) / 1000u;
    }
    if (ep32 == g_rec.bg_last_epoch) {
        g_rec.bg_seq_in_sec = (uint8_t)((g_rec.bg_seq_in_sec < 99u) ? (g_rec.bg_seq_in_sec + 1u) : 1u);
    } else {
        g_rec.bg_last_epoch = ep32;
        g_rec.bg_seq_in_sec = 1u;
    }

    g_rec.bg_cur_name[0] = '\0';
    pos = rec_append_u32(g_rec.bg_cur_name, 0u, REC_NAME_MAX, ep32);
    pos = rec_append_str(g_rec.bg_cur_name, pos, REC_NAME_MAX, "-");
    if (g_rec.bg_seq_in_sec < 10u) {
        pos = rec_append_str(g_rec.bg_cur_name, pos, REC_NAME_MAX, "0");
    }
    (void)rec_append_u32(g_rec.bg_cur_name, pos, REC_NAME_MAX, (uint32_t)g_rec.bg_seq_in_sec);

    for (i = 0u; i < REC_SESSION_SIZE; i++) {
        s_bg_session[i] = 0u;
    }
    *(uint32_t *)(s_bg_session + 0x04u) = 0u;
    s_bg_session[0x08u] = REC_MEDIA_CMD_START;
    *(const char **)(s_bg_session + 0x0cu) = "Capture";
    *(const char **)(s_bg_session + 0x10u) = "Record";
    s_bg_session[0x14u] = 0u;
    pos = rec_append_str((char *)(s_bg_session + 0x15u), 0u, 64u, REC_DIR_PATH "/");
    (void)rec_append_str((char *)(s_bg_session + 0x15u), pos, 64u, g_rec.bg_cur_name);
    rec_copy_str((char *)(s_bg_session + 0x55u), 128u, REC_OPUS_OPTIONS);
    *(void **)(s_bg_session + 0xd8u) = (void *)rec_bg_media_cb;

    rec_bg_hold_wakelock();
    g_rec.bg_handle = 0u;
    g_rec.bg_elapsed_ms = 0u;
    g_rec.bg_seg_start_ms = rec_bg_now_ms(ctx);
    g_rec.bg_state = BG_REC_STARTING;
    g_rec.bg_dirty = 1u;

    CALL_FW(fn_media_session_cmd_t, FW_MEDIA_SESSION_CMD)(s_bg_session);
    rec_bg_ensure_timer(ctx);
    rec_bg_sync_island(ctx);
    return 0;
}

static int rec_bg_pause(const struct canopus_context_v1 *ctx)
{
    uint32_t now;
    if (g_rec.bg_state != BG_REC_RECORDING &&
        !(g_rec.bg_state == BG_REC_STARTING && g_rec.bg_handle != 0u)) {
        return -1;
    }
    if (g_rec.bg_handle == 0u) {
        return -2;
    }
    now = rec_bg_now_ms(ctx);
    if (now >= g_rec.bg_seg_start_ms) {
        g_rec.bg_elapsed_ms += (now - g_rec.bg_seg_start_ms);
    }
    *(uint32_t *)(s_bg_session + 0x04u) = g_rec.bg_handle;
    s_bg_session[0x08u] = REC_MEDIA_CMD_PAUSE;
    CALL_FW(fn_media_session_cmd_t, FW_MEDIA_SESSION_CMD)(s_bg_session);
    g_rec.bg_state = BG_REC_PAUSED;
    rec_bg_release_wakelock();
    rec_bg_sync_island(ctx);
    return 0;
}

static int rec_bg_resume(const struct canopus_context_v1 *ctx)
{
    if (g_rec.bg_state != BG_REC_PAUSED || g_rec.bg_handle == 0u) {
        return -1;
    }
    rec_bg_hold_wakelock();
    g_rec.bg_seg_start_ms = rec_bg_now_ms(ctx);
    *(uint32_t *)(s_bg_session + 0x04u) = g_rec.bg_handle;
    s_bg_session[0x08u] = REC_MEDIA_CMD_RESUME;
    CALL_FW(fn_media_session_cmd_t, FW_MEDIA_SESSION_CMD)(s_bg_session);
    g_rec.bg_state = BG_REC_RECORDING;
    rec_bg_sync_island(ctx);
    return 0;
}

static int rec_bg_stop(const struct canopus_context_v1 *ctx)
{
    if (g_rec.bg_state == BG_REC_IDLE && g_rec.bg_handle == 0u) {
        rec_bg_release_wakelock();
        rec_bg_stop_timer(ctx);
        rec_bg_dismiss_island(ctx);
        return 0;
    }
    g_rec.bg_last_saved_sec = rec_bg_total_ms(ctx) / 1000u;
    rec_copy_str(g_rec.bg_last_saved, REC_NAME_MAX, g_rec.bg_cur_name);
    g_rec.bg_state = BG_REC_STOPPING;
    if (g_rec.bg_handle != 0u) {
        *(uint32_t *)(s_bg_session + 0x04u) = g_rec.bg_handle;
        s_bg_session[0x08u] = REC_MEDIA_CMD_STOP;
        CALL_FW(fn_media_session_cmd_t, FW_MEDIA_SESSION_CMD)(s_bg_session);
    }
    g_rec.bg_handle = 0u;
    *(uint32_t *)(s_bg_session + 0x04u) = 0u;
    g_rec.bg_state = BG_REC_IDLE;
    g_rec.bg_dirty = 0u;
    g_rec.bg_elapsed_ms = 0u;
    rec_bg_release_wakelock();
    rec_bg_stop_timer(ctx);
    rec_bg_dismiss_island(ctx);
    rec_scan_summary();
    return 0;
}

static void rec_ensure_curl_timer(void)
{
    if (g_rec.curl_timer_id >= 0) {
        return;
    }
    if (g_rec.ctx != 0 && g_rec.ctx->time != 0 &&
        g_rec.ctx->time->timer_create != 0 && g_rec.ctx->time->timer_start != 0) {
        int32_t tid = g_rec.ctx->time->timer_create(
            g_rec.ctx, CURL_POLL_MS, 1, rec_on_curl_poll, 0);
        if (tid >= 0) {
            g_rec.curl_timer_id = tid;
            if (canopus_services_has(g_rec.ctx, CANOPUS_SVC_TIME, 2u) &&
                g_rec.ctx->time->timer_set_background != 0) {
                (void)g_rec.ctx->time->timer_set_background(g_rec.ctx, tid, 1);
            }
            (void)g_rec.ctx->time->timer_start(g_rec.ctx, tid);
        }
    }
}

static int rec_parse_probe_file(uint32_t *offset_out)
{
    int fd;
    int32_t n;

    *offset_out = 0u;
    fd = vfs_open_ro(REC_PROBE_TMP_PATH);
    if (fd < 0) {
        return 0;
    }
    n = vfs_read(fd, g_rec.probe_buf, (uint32_t)sizeof(g_rec.probe_buf) - 1u);
    (void)vfs_close(fd);
    (void)vfs_unlink(REC_PROBE_TMP_PATH);
    if (n <= 0) {
        return 0;
    }
    g_rec.probe_buf[n] = '\0';

    if (rec_starts_with(g_rec.probe_buf, "DONE")) {
        return 2;
    }
    if (rec_starts_with(g_rec.probe_buf, "PARTIAL ")) {
        uint32_t off = rec_parse_u32(g_rec.probe_buf + 8u, 0);
        if (off > 0u && off < g_rec.cur_file_size) {
            *offset_out = off;
            return 1;
        }
    }
    return 0;
}

static int rec_launch_upload_task(void)
{
    /* Populate argv from SHF_STRINGS literals (.rodata.str1.1) so ASCII flag
     * bytes never land in .data and trigger Canopus elf-verifier. */
    static char *argv_curl[22];
    const char *fname;
    uint32_t pos = 0u;
    uint32_t rem;
    uint32_t max_time;
    uint32_t ai = 0u;
    int task_stack = CURL_TASK_STACK;
    int pid;

    if (g_rec.push_index >= g_rec.push_total) {
        return -1;
    }
    fname = g_rec.push_queue[g_rec.push_index];

    rem = (g_rec.cur_file_size > g_rec.cur_resume_off)
              ? (g_rec.cur_file_size - g_rec.cur_resume_off)
              : g_rec.cur_file_size;
    max_time = (rem / 20000u) + 120u;
    if (max_time < 300u) {
        max_time = 300u;
    } else if (max_time > 7200u) {
        max_time = 7200u;
    }
    g_rec.curl_maxtime_str[0] = '\0';
    (void)rec_append_u32(g_rec.curl_maxtime_str, 0u, (uint32_t)sizeof(g_rec.curl_maxtime_str),
                         max_time);

    g_rec.curl_dst_url[0] = '\0';
    if (g_rec.push_is_feedback) {
        const char *cat = "canopus";
        if (rec_starts_with(fname, LOG_PFX_CRASH)) {
            cat = "crash";
        } else if (rec_starts_with(fname, LOG_PFX_POWER)) {
            cat = "power";
        }
        pos = rec_append_str(g_rec.curl_dst_url, 0u, (uint32_t)sizeof(g_rec.curl_dst_url),
                             REC_FEEDBACK_URL);
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             "/");
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             fname);
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             "?batch=");
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             g_rec.fb_batch_id);
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             "&category=");
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             cat);
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             "&source=watch&firmware=");
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             g_rec.fb_fw_ver[0] ? g_rec.fb_fw_ver : "3.110.078");
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             "&core_version=");
        (void)rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             g_rec.fb_core_ver[0] ? g_rec.fb_core_ver : "none");
        task_stack = CURL_HTTPS_TASK_STACK;
    } else {
        pos = rec_append_str(g_rec.curl_dst_url, 0u, (uint32_t)sizeof(g_rec.curl_dst_url),
                             g_rec.push_base_url);
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             "/upload/");
        (void)rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             fname);
        if (rec_starts_with(g_rec.curl_dst_url, "https://")) {
            task_stack = CURL_HTTPS_TASK_STACK;
        }
    }

    argv_curl[ai++] = (char *)(uintptr_t)"-s";
    argv_curl[ai++] = (char *)(uintptr_t)"-f";
    if (rec_starts_with(g_rec.curl_dst_url, "https://")) {
        argv_curl[ai++] = (char *)(uintptr_t)"--cacert";
        argv_curl[ai++] = (char *)(uintptr_t)REC_CA_BUNDLE_PATH;
    }
    argv_curl[ai++] = (char *)(uintptr_t)"--connect-timeout";
    argv_curl[ai++] = (char *)(uintptr_t)"20";
    argv_curl[ai++] = (char *)(uintptr_t)"--max-time";
    argv_curl[ai++] = g_rec.curl_maxtime_str;
    argv_curl[ai++] = (char *)(uintptr_t)"--limit-rate";
    argv_curl[ai++] = (char *)(uintptr_t)"100k";
    argv_curl[ai++] = (char *)(uintptr_t)"-H";
    argv_curl[ai++] = (char *)(uintptr_t)"Expect:";
    if (!g_rec.push_is_feedback && g_rec.cur_resume_off > 0u) {
        g_rec.curl_offset_str[0] = '\0';
        (void)rec_append_u32(g_rec.curl_offset_str, 0u, (uint32_t)sizeof(g_rec.curl_offset_str),
                             g_rec.cur_resume_off);
        argv_curl[ai++] = (char *)(uintptr_t)"-C";
        argv_curl[ai++] = g_rec.curl_offset_str;
    }
    argv_curl[ai++] = (char *)(uintptr_t)"-T";
    argv_curl[ai++] = g_rec.curl_src_path;
    argv_curl[ai++] = g_rec.curl_dst_url;
    argv_curl[ai++] = 0;

    pid = CALL_FW(fn_task_create_t, FW_TASK_CREATE)(
        g_rec.push_is_feedback ? "rec_fb" : "rec_push",
        CURL_TASK_PRIO,
        task_stack,
        (fn_main_t)(uintptr_t)FW_CURL_MAIN,
        argv_curl);
    if (pid <= 0) {
        return -1;
    }

    g_rec.curl_pid = pid;
    g_rec.push_phase = REC_PHASE_UPLOAD;
    g_rec.push_cooldown = 0u;
    g_rec.push_state = REC_PUSH_RUNNING;
    rec_ensure_curl_timer();
    return 0;
}

static void rec_on_curl_poll(const struct canopus_context_v1 *ctx,
                             int32_t timer_id, void *user_data)
{
    int status = 0;
    int pid;
    const char *cur_name;
    (void)ctx;
    (void)timer_id;
    (void)user_data;

    /* Inter-file cooldown tick: let NuttX TCP/IOB/bt-net TX buffers drain
     * cleanly before spawning the next curl task. */
    if (g_rec.push_cooldown > 0u) {
        g_rec.push_cooldown--;
        if (g_rec.push_cooldown == 0u && g_rec.push_state == REC_PUSH_RUNNING) {
            if (g_rec.push_index < g_rec.push_total) {
                if (g_rec.push_is_music) {
                    rec_start_next_music_dl();
                } else {
                    rec_start_next_push();
                }
            } else {
                g_rec.push_phase = REC_PHASE_NONE;
                g_rec.push_state = (g_rec.push_fail == 0u) ? REC_PUSH_DONE : REC_PUSH_ERROR;
                rec_stop_curl_timer();
            }
            rec_refresh_ui_if_open();
        }
        return;
    }

    if (g_rec.curl_pid <= 0) {
        rec_stop_curl_timer();
        return;
    }

    pid = CALL_FW(fn_waitpid_t, FW_WAITPID)(g_rec.curl_pid, &status, NUTTX_WNOHANG);
    if (pid == 0) {
        return;
    }

    g_rec.curl_pid = -1;
    cur_name = (g_rec.push_index < g_rec.push_total)
                   ? g_rec.push_queue[g_rec.push_index]
                   : 0;

    if (g_rec.push_phase == REC_PHASE_MUSIC_LIST) {
        if (pid > 0 && status == 0) {
            int fd = vfs_open_ro(REC_MUSIC_LIST_TMP);
            int32_t n = 0;
            uint32_t count = 0u;
            if (fd >= 0) {
                n = vfs_read(fd, s_music_list_buf, (uint32_t)(sizeof(s_music_list_buf) - 1u));
                (void)vfs_close(fd);
            }
            (void)vfs_unlink(REC_MUSIC_LIST_TMP);
            if (n > 0) {
                uint32_t off = 0u;
                uint32_t total_n = (uint32_t)n;
                s_music_list_buf[total_n] = '\0';
                while (off < total_n && count < REC_PUSH_QUEUE_MAX) {
                    uint32_t line_start = off;
                    uint32_t line_end = off;
                    uint32_t t1 = 0u, t2 = 0u;
                    uint32_t fsz = 0u;
                    uint32_t k;
                    while (line_end < total_n &&
                           s_music_list_buf[line_end] != '\n' &&
                           s_music_list_buf[line_end] != '\r') {
                        line_end++;
                    }
                    off = line_end;
                    while (off < total_n &&
                           (s_music_list_buf[off] == '\n' || s_music_list_buf[off] == '\r')) {
                        off++;
                    }
                    if (line_end <= line_start) {
                        continue;
                    }
                    /* Parse: <size>\t<encoded_name>\t<raw_name> */
                    k = line_start;
                    while (k < line_end && s_music_list_buf[k] != '\t') {
                        char c = s_music_list_buf[k];
                        if (c >= '0' && c <= '9') {
                            fsz = fsz * 10u + (uint32_t)(c - '0');
                        }
                        k++;
                    }
                    if (k >= line_end) continue;
                    t1 = k + 1u;
                    k = t1;
                    while (k < line_end && s_music_list_buf[k] != '\t') {
                        k++;
                    }
                    if (k >= line_end) continue;
                    t2 = k + 1u;
                    {
                        uint32_t enc_len = (t2 - 1u) - t1;
                        uint32_t raw_len = line_end - t2;
                        if (enc_len == 0u || enc_len >= REC_MUSIC_ENC_MAX ||
                            raw_len == 0u || raw_len >= REC_NAME_MAX) {
                            continue;
                        }
                        /* Reject path traversal */
                        {
                            uint32_t bad = 0u;
                            uint32_t j;
                            for (j = 0u; j < raw_len; j++) {
                                char rc = s_music_list_buf[t2 + j];
                                if (rc == '/' || rc == '\\' || (uint8_t)rc < 0x20u) {
                                    bad = 1u;
                                    break;
                                }
                                if (rc == '.' && j + 1u < raw_len && s_music_list_buf[t2 + j + 1u] == '.') {
                                    bad = 1u;
                                    break;
                                }
                            }
                            if (bad || s_music_list_buf[t2] == '.') continue;
                        }
                        for (k = 0u; k < enc_len; k++) {
                            s_music_enc_queue[count][k] = s_music_list_buf[t1 + k];
                        }
                        s_music_enc_queue[count][enc_len] = '\0';
                        for (k = 0u; k < raw_len; k++) {
                            g_rec.push_queue[count][k] = s_music_list_buf[t2 + k];
                        }
                        g_rec.push_queue[count][raw_len] = '\0';
                        s_music_size_queue[count] = fsz;
                        count++;
                    }
                }
            }
            g_rec.push_total = count;
            g_rec.push_index = 0u;
            g_rec.push_phase = REC_PHASE_NONE;
            if (count == 0u) {
                g_rec.push_state = REC_PUSH_DONE;
                rec_stop_curl_timer();
            } else {
                rec_start_next_music_dl();
            }
        } else {
            (void)vfs_unlink(REC_MUSIC_LIST_TMP);
            g_rec.push_fail = 1u;
            g_rec.push_phase = REC_PHASE_NONE;
            g_rec.push_state = REC_PUSH_ERROR;
            rec_stop_curl_timer();
        }
        rec_refresh_ui_if_open();
        return;
    }

    if (g_rec.push_phase == REC_PHASE_MUSIC_DL) {
        if (pid > 0 && status == 0) {
            g_rec.push_ok++;
        } else {
            g_rec.push_fail++;
            if (g_rec.curl_src_path[0] != '\0') {
                (void)vfs_unlink(g_rec.curl_src_path);
            }
        }
        g_rec.push_index++;
        g_rec.push_phase = REC_PHASE_NONE;
        if (g_rec.push_index < g_rec.push_total) {
            g_rec.push_cooldown = 1u;
        } else {
            g_rec.push_state = (g_rec.push_fail == 0u) ? REC_PUSH_DONE : REC_PUSH_ERROR;
            rec_stop_curl_timer();
        }
        rec_refresh_ui_if_open();
        return;
    }

    if (g_rec.push_phase == REC_PHASE_PROBE) {
        uint32_t resume_off = 0u;
        int probe_rc = 0;

        if (pid > 0 && status == 0) {
            probe_rc = rec_parse_probe_file(&resume_off);
        } else {
            (void)vfs_unlink(REC_PROBE_TMP_PATH);
        }

        if (probe_rc == 2) {
            /* Already completely uploaded on server: skip immediately. */
            g_rec.push_ok++;
            g_rec.push_skipped++;
            if (cur_name != 0) {
                rec_fail_remove(cur_name);
            }
            g_rec.push_index++;
            g_rec.cur_resume_off = 0u;
            if (g_rec.push_index < g_rec.push_total) {
                rec_start_next_push();
            } else {
                g_rec.push_phase = REC_PHASE_NONE;
                g_rec.push_state = (g_rec.push_fail == 0u) ? REC_PUSH_DONE : REC_PUSH_ERROR;
                rec_stop_curl_timer();
            }
            rec_refresh_ui_if_open();
            return;
        }

        g_rec.cur_resume_off = (probe_rc == 1) ? resume_off : 0u;
        if (rec_launch_upload_task() != 0) {
            g_rec.push_fail++;
            if (cur_name != 0) {
                rec_fail_add(cur_name);
            }
            g_rec.push_index++;
            if (g_rec.push_index < g_rec.push_total) {
                g_rec.push_cooldown = 1u;
            } else {
                g_rec.push_phase = REC_PHASE_NONE;
                g_rec.push_state = (g_rec.push_fail == 0u) ? REC_PUSH_DONE : REC_PUSH_ERROR;
                rec_stop_curl_timer();
            }
        }
        rec_refresh_ui_if_open();
        return;
    }

    if (pid > 0 && status == 0) {
        g_rec.push_ok++;
        if (cur_name != 0) {
            rec_fail_remove(cur_name);
        }
    } else {
        g_rec.push_fail++;
        if (cur_name != 0 && !g_rec.push_is_feedback) {
            rec_fail_add(cur_name);
        }
    }
    g_rec.push_index++;
    g_rec.cur_resume_off = 0u;
    g_rec.push_phase = REC_PHASE_NONE;

    if (g_rec.push_index < g_rec.push_total) {
        /* Wait 1 full poll interval (500 ms) before starting next file,
         * reusing the existing periodic timer without destroying it mid-callback. */
        g_rec.push_cooldown = 1u;
    } else {
        g_rec.push_state = (g_rec.push_fail == 0u) ? REC_PUSH_DONE : REC_PUSH_ERROR;
        rec_stop_curl_timer();
    }
    rec_refresh_ui_if_open();
}

static void rec_start_next_push(void)
{
    static char *argv_probe[12];
    const char *fname;
    uint32_t pos = 0u;
    uint32_t fsz;
    int pid;

    while (g_rec.push_index < g_rec.push_total) {
        fname = g_rec.push_queue[g_rec.push_index];
        if (!rec_build_path(g_rec.curl_src_path, (uint32_t)sizeof(g_rec.curl_src_path), fname)) {
            g_rec.push_fail++;
            if (!g_rec.push_is_feedback) rec_fail_add(fname);
            g_rec.push_index++;
            continue;
        }
        fsz = rec_file_size(g_rec.curl_src_path);
        if (fsz == 0u) {
            g_rec.push_fail++;
            if (!g_rec.push_is_feedback) rec_fail_add(fname);
            g_rec.push_index++;
            continue;
        }

        if (g_rec.push_is_feedback && fsz > REC_FB_MAX_FILE_BYTES) {
            g_rec.push_skipped++;
            g_rec.push_index++;
            continue;
        }
        g_rec.cur_file_size = fsz;
        g_rec.cur_resume_off = 0u;
        if (g_rec.push_is_feedback) {
            if (rec_launch_upload_task() == 0) {
                return;
            }
            g_rec.push_fail++;
            g_rec.push_index++;
            continue;
        }
        (void)vfs_unlink(REC_PROBE_TMP_PATH);

        g_rec.curl_dst_url[0] = '\0';
        pos = rec_append_str(g_rec.curl_dst_url, 0u, (uint32_t)sizeof(g_rec.curl_dst_url),
                             g_rec.push_base_url);
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             "/upload_status/");
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             fname);
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             "?size=");
        (void)rec_append_u32(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             fsz);

        argv_probe[0] = (char *)(uintptr_t)"-s";
        argv_probe[1] = (char *)(uintptr_t)"-f";
        argv_probe[2] = (char *)(uintptr_t)"--connect-timeout";
        argv_probe[3] = (char *)(uintptr_t)"8";
        argv_probe[4] = (char *)(uintptr_t)"--max-time";
        argv_probe[5] = (char *)(uintptr_t)"10";
        argv_probe[6] = (char *)(uintptr_t)"-o";
        argv_probe[7] = (char *)(uintptr_t)REC_PROBE_TMP_PATH;
        argv_probe[8] = g_rec.curl_dst_url;
        argv_probe[9] = 0;

        pid = CALL_FW(fn_task_create_t, FW_TASK_CREATE)(
            "rec_probe",
            CURL_TASK_PRIO,
            CURL_TASK_STACK,
            (fn_main_t)(uintptr_t)FW_CURL_MAIN,
            argv_probe);
        if (pid > 0) {
            g_rec.curl_pid = pid;
            g_rec.push_phase = REC_PHASE_PROBE;
            g_rec.push_cooldown = 0u;
            g_rec.push_state = REC_PUSH_RUNNING;
            rec_ensure_curl_timer();
            return;
        }

        /* Fallback to direct full upload if probe task spawn fails */
        if (rec_launch_upload_task() == 0) {
            return;
        }
        g_rec.push_fail++;
        rec_fail_add(fname);
        g_rec.push_index++;
    }

    g_rec.push_phase = REC_PHASE_NONE;
    g_rec.push_state = (g_rec.push_fail == 0u) ? REC_PUSH_DONE : REC_PUSH_ERROR;
    rec_stop_curl_timer();
}

static int rec_begin_push_single(const char *name, const char *override_url)
{
    if (g_rec.push_state == REC_PUSH_RUNNING || g_rec.curl_pid > 0) {
        return -1; /* BUSY */
    }
    if (!rec_is_safe_name(name, 0)) {
        return -2; /* BAD_NAME */
    }
    if (!rec_build_path(g_rec.path_buf, REC_PATH_MAX, name) ||
        rec_file_size(g_rec.path_buf) == 0u) {
        return -3; /* NOT_FOUND */
    }
    if (override_url != 0 && override_url[0] != '\0') {
        rec_normalize_url(g_rec.push_base_url, REC_URL_MAX, override_url);
        if (!rec_is_valid_url(g_rec.push_base_url)) {
            return -4; /* BAD_URL */
        }
    } else {
        rec_copy_str(g_rec.push_base_url, REC_URL_MAX, g_rec.server_url);
    }

    rec_copy_str(g_rec.push_queue[0], REC_NAME_MAX, name);
    g_rec.push_is_feedback = 0u;
    g_rec.push_is_music = 0u;
    g_rec.push_total = 1u;
    g_rec.push_index = 0u;
    g_rec.push_ok = 0u;
    g_rec.push_fail = 0u;
    g_rec.push_skipped = 0u;
    g_rec.cur_resume_off = 0u;
    g_rec.push_phase = REC_PHASE_NONE;
    rec_start_next_push();
    return 1;
}

static int rec_begin_push_all(const char *override_url)
{
    void *dirp;
    struct o65m_dirent *de;
    uint32_t count = 0u;

    if (g_rec.push_state == REC_PUSH_RUNNING || g_rec.curl_pid > 0) {
        return -1; /* BUSY */
    }
    if (override_url != 0 && override_url[0] != '\0') {
        rec_normalize_url(g_rec.push_base_url, REC_URL_MAX, override_url);
        if (!rec_is_valid_url(g_rec.push_base_url)) {
            return -4; /* BAD_URL */
        }
    } else {
        rec_copy_str(g_rec.push_base_url, REC_URL_MAX, g_rec.server_url);
    }

    dirp = vfs_opendir(REC_DIR_PATH);
    if (dirp == 0) {
        return 0; /* EMPTY */
    }
    while ((de = vfs_readdir(dirp)) != 0 && count < REC_PUSH_QUEUE_MAX) {
        const char *name = de->d_name;
        if (!rec_is_safe_name(name, 0)) {
            continue;
        }
        rec_copy_str(g_rec.push_queue[count], REC_NAME_MAX, name);
        count++;
    }
    (void)vfs_closedir(dirp);

    if (count == 0u) {
        return 0; /* EMPTY */
    }

    g_rec.push_is_feedback = 0u;
    g_rec.push_is_music = 0u;
    g_rec.push_total = count;
    g_rec.push_index = 0u;
    g_rec.push_ok = 0u;
    g_rec.push_fail = 0u;
    g_rec.push_skipped = 0u;
    g_rec.cur_resume_off = 0u;
    g_rec.push_phase = REC_PHASE_NONE;
    rec_start_next_push();
    return (int)count;
}

struct rec_log_queue_acc {
    uint32_t count;
};

static void rec_log_queue_cb(const char *vname, uint32_t size, void *ud)
{
    struct rec_log_queue_acc *acc = (struct rec_log_queue_acc *)ud;
    (void)size;
    if (acc->count < REC_PUSH_QUEUE_MAX) {
        rec_copy_str(g_rec.push_queue[acc->count], REC_NAME_MAX, vname);
        acc->count++;
    }
}

static int rec_begin_push_logs(const char *override_url)
{
    struct rec_log_queue_acc acc;

    if (g_rec.push_state == REC_PUSH_RUNNING || g_rec.curl_pid > 0) {
        return -1; /* BUSY */
    }
    if (override_url != 0 && override_url[0] != '\0') {
        rec_normalize_url(g_rec.push_base_url, REC_URL_MAX, override_url);
        if (!rec_is_valid_url(g_rec.push_base_url)) {
            return -4; /* BAD_URL */
        }
    } else {
        rec_copy_str(g_rec.push_base_url, REC_URL_MAX, g_rec.server_url);
    }

    acc.count = 0u;
    rec_enum_all_logs(rec_log_queue_cb, &acc);
    if (acc.count == 0u) {
        return 0; /* EMPTY */
    }

    g_rec.push_is_feedback = 0u;
    g_rec.push_is_music = 0u;
    g_rec.push_total = acc.count;
    g_rec.push_index = 0u;
    g_rec.push_ok = 0u;
    g_rec.push_fail = 0u;
    g_rec.push_skipped = 0u;
    g_rec.cur_resume_off = 0u;
    g_rec.push_phase = REC_PHASE_NONE;
    rec_start_next_push();
    return (int)acc.count;
}

static void rec_make_feedback_batch_id(void)
{
    struct {
        int64_t tv_sec;
        int32_t tv_nsec;
    } ts;
    uint32_t stamp = 0u;
    uint32_t pos = 0u;

    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    if (canopus_fw_clock_gettime(0u, &ts) == 0 && ts.tv_sec > 0) {
        stamp = (uint32_t)ts.tv_sec;
    } else {
        static uint32_t s_seq = 1000u;
        s_seq++;
        stamp = s_seq;
    }
    g_rec.fb_batch_id[0] = '\0';
    pos = rec_append_str(g_rec.fb_batch_id, 0u, (uint32_t)sizeof(g_rec.fb_batch_id), "w_");
    (void)rec_append_u32(g_rec.fb_batch_id, pos, (uint32_t)sizeof(g_rec.fb_batch_id), stamp);
}

static int rec_is_alnum_ascii(char c)
{
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z');
}

static int rec_buf_contains(const char *hay, uint32_t hay_len, const char *needle)
{
    uint32_t nlen = rec_strlen(needle);
    uint32_t i, j;
    if (nlen == 0u || hay_len < nlen) {
        return 0;
    }
    for (i = 0u; i + nlen <= hay_len; i++) {
        for (j = 0u; j < nlen; j++) {
            if (hay[i + j] != needle[j]) {
                break;
            }
        }
        if (j == nlen) {
            return 1;
        }
    }
    return 0;
}

static void rec_sanitize_url_token(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    uint32_t out = 0u;
    if (dst == 0 || cap == 0u) {
        return;
    }
    if (src != 0) {
        while (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' || src[i] == '\n') {
            i++;
        }
        while (src[i] != '\0' && out + 1u < cap) {
            char c = src[i++];
            if (c == '\r' || c == '\n') {
                break;
            }
            if (c == ' ') {
                if (out > 0u && dst[out - 1u] != '-') {
                    dst[out++] = '-';
                }
            } else if (rec_is_alnum_ascii(c) || c == '.' || c == '_' || c == '-') {
                dst[out++] = c;
            }
        }
    }
    while (out > 0u && dst[out - 1u] == '-') {
        out--;
    }
    dst[out] = '\0';
}

static void rec_store_trimmed_slice(char *dst, uint32_t cap, const char *src, uint32_t len)
{
    uint32_t s = 0u;
    uint32_t e = len;
    uint32_t out = 0u;
    uint32_t i;
    if (dst == 0 || cap < 2u) {
        return;
    }
    while (s < e && (src[s] == ' ' || src[s] == '\t' || src[s] == '\r' || src[s] == '\n')) {
        s++;
    }
    while (e > s && (src[e - 1u] == ' ' || src[e - 1u] == '\t' || src[e - 1u] == '\r' || src[e - 1u] == '\n')) {
        e--;
    }
    for (i = s; i < e && out + 1u < cap; i++) {
        if ((unsigned char)src[i] < 0x20u || (unsigned char)src[i] > 0x7eu) {
            break;
        }
        dst[out++] = src[i];
    }
    dst[out] = '\0';
}

static void rec_detect_fw_release(char *out, uint32_t cap)
{
    static char s_fw_buf[256];
    static char s_rev_buf[36];
    static char s_rcs_buf[REC_RCS_CHUNK + REC_RCS_OVERLAP + 1u];
    static char s_tag[32];
    static char s_var[24];
    static char s_rev[12];
    static char s_raw[64];
    int fd;
    int32_t n;
    uint32_t pos = 0u;

    s_tag[0] = '\0';
    s_var[0] = '\0';
    s_rev[0] = '\0';
    s_raw[0] = '\0';

    /* 1) Primary source: /quickapp/.fw_version (same contract as o65m_core core_fw_version.inc.c) */
    fd = vfs_open_ro(REC_FW_VERSION_PATH);
    if (fd >= 0) {
        uint32_t total = 0u;
        while (total + 1u < (uint32_t)sizeof(s_fw_buf)) {
            n = vfs_read(fd, s_fw_buf + total, (uint32_t)sizeof(s_fw_buf) - 1u - total);
            if (n <= 0) {
                break;
            }
            total += (uint32_t)n;
        }
        s_fw_buf[total] = '\0';
        (void)vfs_close(fd);

        while (pos < total) {
            uint32_t ls = pos;
            uint32_t le;
            while (pos < total && s_fw_buf[pos] != '\n' && s_fw_buf[pos] != '\r') {
                pos++;
            }
            le = pos;
            while (pos < total && (s_fw_buf[pos] == '\n' || s_fw_buf[pos] == '\r')) {
                pos++;
            }
            while (ls < le && (s_fw_buf[ls] == ' ' || s_fw_buf[ls] == '\t')) {
                ls++;
            }
            if (le - ls > 4u && rec_starts_with(s_fw_buf + ls, "tag=")) {
                rec_store_trimmed_slice(s_tag, (uint32_t)sizeof(s_tag),
                                        s_fw_buf + ls + 4u, le - ls - 4u);
            } else if (le - ls > 8u && rec_starts_with(s_fw_buf + ls, "variant=")) {
                rec_store_trimmed_slice(s_var, (uint32_t)sizeof(s_var),
                                        s_fw_buf + ls + 8u, le - ls - 8u);
            }
        }
    }

    /* 2) Secondary metadata: /quickapp/.rom_rev */
    fd = vfs_open_ro(REC_FW_ROM_REV_PATH);
    if (fd >= 0) {
        n = vfs_read(fd, s_rev_buf, (uint32_t)sizeof(s_rev_buf) - 1u);
        (void)vfs_close(fd);
        if (n > 0) {
            uint32_t i = 0u, ro = 0u;
            while (i < (uint32_t)n && (s_rev_buf[i] == ' ' || s_rev_buf[i] == '\t' ||
                                       s_rev_buf[i] == '\r' || s_rev_buf[i] == '\n')) {
                i++;
            }
            while (i < (uint32_t)n && ro < 8u && rec_is_alnum_ascii(s_rev_buf[i])) {
                s_rev[ro++] = s_rev_buf[i++];
            }
            s_rev[ro] = '\0';
        }
    }

    /* 3) Fallback variant detection from /etc/init.d/rcS and /quickapp/u.sh */
    if (s_var[0] == '\0') {
        uint8_t found_priv = 0u;
        uint8_t found_u_sh = 0u;
        fd = vfs_open_ro(REC_FW_RCS_PATH);
        if (fd >= 0) {
            uint32_t carry = 0u;
            while ((n = vfs_read(fd, s_rcs_buf + carry, REC_RCS_CHUNK)) > 0) {
                uint32_t avail = carry + (uint32_t)n;
                s_rcs_buf[avail] = '\0';
                if (rec_buf_contains(s_rcs_buf, avail, "com.dbg.o65m/boot.sh")) {
                    found_priv = 1u;
                    break;
                }
                if (rec_buf_contains(s_rcs_buf, avail, REC_FW_U_SH_PATH)) {
                    found_u_sh = 1u;
                }
                if (avail > REC_RCS_OVERLAP) {
                    uint32_t src_off = avail - REC_RCS_OVERLAP;
                    uint32_t k;
                    for (k = 0u; k < REC_RCS_OVERLAP; k++) {
                        s_rcs_buf[k] = s_rcs_buf[src_off + k];
                    }
                    carry = REC_RCS_OVERLAP;
                } else {
                    carry = avail;
                }
            }
            (void)vfs_close(fd);
        }
        if (found_priv) {
            rec_copy_str(s_var, (uint32_t)sizeof(s_var), "os4_private");
        } else {
            int ufd = found_u_sh ? -1 : vfs_open_ro(REC_FW_U_SH_PATH);
            if (found_u_sh || ufd >= 0) {
                if (ufd >= 0) {
                    (void)vfs_close(ufd);
                }
                rec_copy_str(s_var, (uint32_t)sizeof(s_var), "os4");
            }
        }
    }

    pos = 0u;
    if (s_tag[0] != '\0' && s_var[0] != '\0') {
        pos = rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), s_tag);
        pos = rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), "-");
        (void)rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), s_var);
    } else if (s_tag[0] != '\0') {
        rec_copy_str(s_raw, (uint32_t)sizeof(s_raw), s_tag);
    } else if (s_var[0] != '\0' && s_rev[0] != '\0') {
        pos = rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), s_var);
        pos = rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), "-");
        (void)rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), s_rev);
    } else if (s_var[0] != '\0') {
        pos = rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), "untagged-");
        (void)rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), s_var);
    } else if (s_rev[0] != '\0') {
        pos = rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), "rev-");
        (void)rec_append_str(s_raw, pos, (uint32_t)sizeof(s_raw), s_rev);
    } else {
        rec_copy_str(s_raw, (uint32_t)sizeof(s_raw), "3.110.078");
    }

    rec_sanitize_url_token(out, cap, s_raw);
    if (out[0] == '\0') {
        rec_copy_str(out, cap, "3.110.078");
    }
}

static void rec_detect_core_version(char *out, uint32_t cap)
{
    static char s_ver_buf[32];
    static uint8_t s_reg_buf[REC_REG_SIZE];
    int fd;
    int32_t n;

    out[0] = '\0';

    /* 1) Primary: runtime marker written by o65m_core v1.5.10+ */
    fd = vfs_open_ro(REC_CORE_VER_TMP_PATH);
    if (fd >= 0) {
        n = vfs_read(fd, s_ver_buf, (uint32_t)sizeof(s_ver_buf) - 1u);
        (void)vfs_close(fd);
        if (n > 0) {
            s_ver_buf[n] = '\0';
            rec_sanitize_url_token(out, cap, s_ver_buf);
            if (out[0] != '\0') {
                return;
            }
        }
    }

    /* 2) Fallback: Canopus CRD1 registry version_code for older o65m_core <= 1.5.9 */
    fd = vfs_open_ro(REC_CANOPUS_REG_PATH);
    if (fd >= 0) {
        uint32_t total = 0u;
        while (total < REC_REG_SIZE) {
            n = vfs_read(fd, s_reg_buf + total, REC_REG_SIZE - total);
            if (n <= 0) {
                break;
            }
            total += (uint32_t)n;
        }
        (void)vfs_close(fd);
        if (total >= REC_REG_SIZE && rec_get_u32_le(s_reg_buf) == REC_REG_MAGIC_CRD1) {
            uint32_t i;
            for (i = 0u; i < REC_REG_SLOT_COUNT; i++) {
                const uint8_t *slot = s_reg_buf + REC_REG_HEADER_SIZE + i * REC_REG_SLOT_SIZE;
                char id_buf[33];
                uint32_t k;
                for (k = 0u; k < 32u; k++) {
                    id_buf[k] = (char)slot[k];
                    if (slot[k] == 0u) {
                        break;
                    }
                }
                id_buf[32] = '\0';
                if (rec_streq(id_buf, "o65m_core")) {
                    uint32_t vc = rec_get_u32_le(slot + 36u);
                    uint32_t pos = rec_append_str(out, 0u, cap, "vc");
                    (void)rec_append_u32(out, pos, cap, vc);
                    return;
                }
            }
        }
    }

    rec_copy_str(out, cap, "none");
}

static void rec_refresh_fb_versions(void)
{
    rec_detect_fw_release(g_rec.fb_fw_ver, (uint32_t)sizeof(g_rec.fb_fw_ver));
    rec_detect_core_version(g_rec.fb_core_ver, (uint32_t)sizeof(g_rec.fb_core_ver));
}

static int rec_begin_push_feedback(uint8_t mask)
{
    struct rec_log_queue_acc acc;

    if (g_rec.push_state == REC_PUSH_RUNNING || g_rec.curl_pid > 0) {
        return -1; /* BUSY */
    }
    if (mask == 0u) {
        return 0;
    }
    acc.count = 0u;
    rec_enum_logs_masked(mask, rec_log_queue_cb, &acc);
    if (acc.count == 0u) {
        return 0; /* EMPTY */
    }

    rec_refresh_fb_versions();
    rec_make_feedback_batch_id();
    g_rec.push_is_feedback = 1u;
    g_rec.push_is_music = 0u;
    g_rec.push_total = acc.count;
    g_rec.push_index = 0u;
    g_rec.push_ok = 0u;
    g_rec.push_fail = 0u;
    g_rec.push_skipped = 0u;
    g_rec.cur_resume_off = 0u;
    g_rec.push_phase = REC_PHASE_NONE;
    rec_start_next_push();
    return (int)acc.count;
}

static int rec_begin_push_failed(const char *override_url)
{
    uint32_t i;
    uint32_t count;

    if (g_rec.push_state == REC_PUSH_RUNNING || g_rec.curl_pid > 0) {
        return -1; /* BUSY */
    }
    if (override_url != 0 && override_url[0] != '\0') {
        rec_normalize_url(g_rec.push_base_url, REC_URL_MAX, override_url);
        if (!rec_is_valid_url(g_rec.push_base_url)) {
            return -4; /* BAD_URL */
        }
    } else {
        rec_copy_str(g_rec.push_base_url, REC_URL_MAX, g_rec.server_url);
    }

    rec_fail_prune_missing();
    count = g_rec.fail_count;
    if (count == 0u) {
        return 0; /* NO_FAILED */
    }
    if (count > REC_PUSH_QUEUE_MAX) {
        count = REC_PUSH_QUEUE_MAX;
    }

    for (i = 0u; i < count; i++) {
        rec_copy_str(g_rec.push_queue[i], REC_NAME_MAX, g_rec.fail_queue[i]);
    }

    g_rec.push_is_feedback = 0u;
    g_rec.push_is_music = 0u;
    g_rec.push_total = count;
    g_rec.push_index = 0u;
    g_rec.push_ok = 0u;
    g_rec.push_fail = 0u;
    g_rec.push_skipped = 0u;
    g_rec.cur_resume_off = 0u;
    g_rec.push_phase = REC_PHASE_NONE;
    rec_start_next_push();
    return (int)count;
}

static void rec_start_next_music_dl(void)
{
    static char *argv_dl[16];
    uint32_t pos;
    int pid;

    while (g_rec.push_index < g_rec.push_total) {
        const char *raw_name = g_rec.push_queue[g_rec.push_index];
        const char *enc_name = s_music_enc_queue[g_rec.push_index];
        uint32_t expected_sz = s_music_size_queue[g_rec.push_index];

        g_rec.curl_src_path[0] = '\0';
        pos = rec_append_str(g_rec.curl_src_path, 0u, (uint32_t)sizeof(g_rec.curl_src_path),
                             REC_MUSIC_DIR_PATH "/");
        (void)rec_append_str(g_rec.curl_src_path, pos, (uint32_t)sizeof(g_rec.curl_src_path),
                             raw_name);

        if (expected_sz > 0u && rec_file_size(g_rec.curl_src_path) == expected_sz) {
            g_rec.push_ok++;
            g_rec.push_skipped++;
            g_rec.push_index++;
            continue;
        }

        g_rec.curl_dst_url[0] = '\0';
        pos = rec_append_str(g_rec.curl_dst_url, 0u, (uint32_t)sizeof(g_rec.curl_dst_url),
                             g_rec.push_base_url);
        pos = rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             "/music/");
        (void)rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                             enc_name);

        argv_dl[0] = (char *)(uintptr_t)"-s";
        argv_dl[1] = (char *)(uintptr_t)"-f";
        argv_dl[2] = (char *)(uintptr_t)"-L";
        argv_dl[3] = (char *)(uintptr_t)"--create-dirs";
        argv_dl[4] = (char *)(uintptr_t)"--connect-timeout";
        argv_dl[5] = (char *)(uintptr_t)"15";
        argv_dl[6] = (char *)(uintptr_t)"--max-time";
        argv_dl[7] = (char *)(uintptr_t)"300";
        argv_dl[8] = (char *)(uintptr_t)"--limit-rate";
        argv_dl[9] = (char *)(uintptr_t)"120k";
        argv_dl[10] = (char *)(uintptr_t)"-o";
        argv_dl[11] = g_rec.curl_src_path;
        argv_dl[12] = g_rec.curl_dst_url;
        argv_dl[13] = 0;

        pid = CALL_FW(fn_task_create_t, FW_TASK_CREATE)(
            "rec_mus_dl", CURL_TASK_PRIO, CURL_TASK_STACK,
            (fn_main_t)(uintptr_t)FW_CURL_MAIN, argv_dl);
        if (pid > 0) {
            g_rec.curl_pid = pid;
            g_rec.push_phase = REC_PHASE_MUSIC_DL;
            g_rec.push_state = REC_PUSH_RUNNING;
            rec_ensure_curl_timer();
            return;
        }
        g_rec.push_fail++;
        g_rec.push_index++;
    }

    g_rec.push_phase = REC_PHASE_NONE;
    g_rec.push_state = (g_rec.push_fail == 0u) ? REC_PUSH_DONE : REC_PUSH_ERROR;
    rec_stop_curl_timer();
}

static int rec_begin_pull_music(void)
{
    static char *argv_list[12];
    uint32_t pos;
    int pid;

    if (g_rec.push_state == REC_PUSH_RUNNING || g_rec.curl_pid > 0) {
        return -1;
    }
    rec_copy_str(g_rec.push_base_url, REC_URL_MAX, g_rec.server_url);
    if (!rec_is_valid_url(g_rec.push_base_url)) {
        return -4;
    }

    (void)vfs_unlink(REC_MUSIC_LIST_TMP);
    g_rec.curl_dst_url[0] = '\0';
    pos = rec_append_str(g_rec.curl_dst_url, 0u, (uint32_t)sizeof(g_rec.curl_dst_url),
                         g_rec.push_base_url);
    (void)rec_append_str(g_rec.curl_dst_url, pos, (uint32_t)sizeof(g_rec.curl_dst_url),
                         "/music.txt");

    g_rec.push_is_feedback = 0u;
    g_rec.push_is_music = 1u;
    g_rec.push_total = 0u;
    g_rec.push_index = 0u;
    g_rec.push_ok = 0u;
    g_rec.push_fail = 0u;
    g_rec.push_skipped = 0u;
    g_rec.cur_resume_off = 0u;
    g_rec.push_cooldown = 0u;

    argv_list[0] = (char *)(uintptr_t)"-s";
    argv_list[1] = (char *)(uintptr_t)"-f";
    argv_list[2] = (char *)(uintptr_t)"--connect-timeout";
    argv_list[3] = (char *)(uintptr_t)"10";
    argv_list[4] = (char *)(uintptr_t)"--max-time";
    argv_list[5] = (char *)(uintptr_t)"15";
    argv_list[6] = (char *)(uintptr_t)"-o";
    argv_list[7] = (char *)(uintptr_t)REC_MUSIC_LIST_TMP;
    argv_list[8] = g_rec.curl_dst_url;
    argv_list[9] = 0;

    pid = CALL_FW(fn_task_create_t, FW_TASK_CREATE)(
        "rec_mus_ls", CURL_TASK_PRIO, CURL_TASK_STACK,
        (fn_main_t)(uintptr_t)FW_CURL_MAIN, argv_list);
    if (pid <= 0) {
        g_rec.push_fail = 1u;
        g_rec.push_state = REC_PUSH_ERROR;
        return -2;
    }
    g_rec.curl_pid = pid;
    g_rec.push_phase = REC_PHASE_MUSIC_LIST;
    g_rec.push_state = REC_PUSH_RUNNING;
    rec_ensure_curl_timer();
    return 1;
}

/* ---- Background-safe GETM burst pump (zero BUSY deadlock) ---- */

static void rec_pump_step(const struct canopus_context_v1 *ctx);

static void rec_pump_tick(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data)
{
    (void)timer_id;
    (void)user_data;
    if (!g_rec.pump_active || g_rec.pump_rem == 0u) {
        rec_pump_stop(ctx);
        return;
    }
    rec_pump_step(ctx);
}

static void rec_pump_schedule(const struct canopus_context_v1 *ctx)
{
    if (ctx == 0 || ctx->time == 0 || ctx->time->timer_create == 0 ||
        ctx->time->timer_start == 0) {
        rec_pump_stop(ctx);
        return;
    }
    if (g_rec.pump_timer_id < 0) {
        int32_t tid = ctx->time->timer_create(ctx, REC_PUMP_INTERVAL_MS, 1, rec_pump_tick, 0);
        if (tid < 0) {
            rec_pump_stop(ctx);
            return;
        }
        g_rec.pump_timer_id = tid;
        if (canopus_services_has(ctx, CANOPUS_SVC_TIME, 2u) &&
            ctx->time->timer_set_background != 0) {
            (void)ctx->time->timer_set_background(ctx, tid, 1);
        }
    }
    g_rec.pump_active = 1u;
    (void)ctx->time->timer_start(ctx, g_rec.pump_timer_id);
}

static void rec_pump_step(const struct canopus_context_v1 *ctx)
{
    uint32_t sent_this_call = 0u;

    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0 || g_rec.open_fd < 0) {
        rec_pump_stop(ctx);
        return;
    }
    if (g_rec.pump_rem == 0u) {
        rec_pump_stop(ctx);
        return;
    }

    if (g_rec.pump_offset < g_rec.open_size) {
        if (vfs_lseek(g_rec.open_fd, (int64_t)g_rec.pump_offset, NUTTX_SEEK_SET) < 0) {
            rec_pump_stop(ctx);
            rec_send_text(ctx, "ERR SEEK");
            return;
        }
    }

    while (g_rec.pump_rem > 0u && sent_this_call < REC_MAX_BURST_CHUNKS) {
        uint32_t cur = g_rec.pump_offset;
        uint32_t got = 0u;
        uint16_t flags = 0u;
        int32_t rc;

        if (cur >= g_rec.open_size) {
            flags |= REC_FLAG_EOF;
        } else {
            uint32_t avail = g_rec.open_size - cur;
            uint32_t want = avail > REC_MAX_CHUNK_DATA ? REC_MAX_CHUNK_DATA : avail;
            int32_t n = vfs_read(g_rec.open_fd, &g_rec.tx_buf[REC_HDR_SIZE], want);
            if (n < 0) {
                rec_pump_stop(ctx);
                rec_send_text(ctx, "ERR READ");
                return;
            }
            got = (uint32_t)n;
            if (got == 0u || cur + got >= g_rec.open_size) {
                flags |= REC_FLAG_EOF;
            }
        }

        rc = rec_send_chunk_frame(ctx, cur, got, flags);
        if (rc == CANOPUS_SVC_ERR_BUSY) {
            /* Event ring is momentarily full: retry on the next 10 ms tick without dropping. */
            rec_pump_schedule(ctx);
            return;
        }
        if (rc != 0) {
            /* Listener gone or disconnected. */
            rec_pump_stop(ctx);
            return;
        }

        g_rec.pump_offset = cur + got;
        g_rec.pump_rem--;
        sent_this_call++;

        if ((flags & REC_FLAG_EOF) != 0u) {
            rec_pump_stop(ctx);
            return;
        }
    }

    if (g_rec.pump_rem > 0u) {
        rec_pump_schedule(ctx);
    } else {
        rec_pump_stop(ctx);
    }
}

/* ---- CanopusConnect L2 0x43 Command handlers ---- */

static void rec_handle_list(const struct canopus_context_v1 *ctx, uint32_t start)
{
    void *dirp;
    struct o65m_dirent *de;
    uint32_t total = 0u;
    uint32_t returned = 0u;
    uint32_t lpos = 0u;
    uint32_t hpos = 0u;

    rec_pump_stop(ctx);
    g_rec.lines_buf[0] = '\0';
    dirp = vfs_opendir(REC_DIR_PATH);
    if (dirp == 0) {
        rec_send_text(ctx, "LIST 0 0 0");
        return;
    }

    while ((de = vfs_readdir(dirp)) != 0) {
        const char *name = de->d_name;
        if (!rec_is_safe_name(name, 0)) {
            continue;
        }
        if (total >= start && returned < 8u) {
            uint32_t sz = 0u;
            uint32_t dur = 0u;
            uint32_t est_len = rec_strlen(name) + 32u;
            if (lpos + est_len < REC_LINES_BUF_MAX) {
                if (rec_build_path(g_rec.path_buf, REC_PATH_MAX, name)) {
                    rec_file_info(g_rec.path_buf, &sz, &dur);
                }
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, "\n");
                lpos = rec_append_u32(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, total);
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, " ");
                lpos = rec_append_u32(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, sz);
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, " ");
                lpos = rec_append_u32(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, dur);
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, " ");
                lpos = rec_append_str(g_rec.lines_buf, lpos, REC_LINES_BUF_MAX, name);
                returned++;
            }
        }
        total++;
    }
    (void)vfs_closedir(dirp);

    g_rec.text_buf[0] = '\0';
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, "LIST ");
    hpos = rec_append_u32(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, total);
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, " ");
    hpos = rec_append_u32(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, start);
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, " ");
    hpos = rec_append_u32(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, returned);
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, g_rec.lines_buf);
    (void)hpos;
    rec_send_text(ctx, g_rec.text_buf);
}

struct rec_log_list_acc {
    uint32_t start;
    uint32_t total;
    uint32_t returned;
    uint32_t lpos;
};

static void rec_log_list_cb(const char *vname, uint32_t sz, void *ud)
{
    struct rec_log_list_acc *acc = (struct rec_log_list_acc *)ud;
    if (acc->total >= acc->start && acc->returned < 8u) {
        uint32_t est_len = rec_strlen(vname) + 32u;
        if (acc->lpos + est_len < REC_LINES_BUF_MAX) {
            acc->lpos = rec_append_str(g_rec.lines_buf, acc->lpos, REC_LINES_BUF_MAX, "\n");
            acc->lpos = rec_append_u32(g_rec.lines_buf, acc->lpos, REC_LINES_BUF_MAX, acc->total);
            acc->lpos = rec_append_str(g_rec.lines_buf, acc->lpos, REC_LINES_BUF_MAX, " ");
            acc->lpos = rec_append_u32(g_rec.lines_buf, acc->lpos, REC_LINES_BUF_MAX, sz);
            acc->lpos = rec_append_str(g_rec.lines_buf, acc->lpos, REC_LINES_BUF_MAX, " 0 ");
            acc->lpos = rec_append_str(g_rec.lines_buf, acc->lpos, REC_LINES_BUF_MAX, vname);
            acc->returned++;
        }
    }
    acc->total++;
}

static void rec_handle_list_logs(const struct canopus_context_v1 *ctx, uint32_t start)
{
    struct rec_log_list_acc acc;
    uint32_t hpos = 0u;

    rec_pump_stop(ctx);
    g_rec.lines_buf[0] = '\0';
    acc.start = start;
    acc.total = 0u;
    acc.returned = 0u;
    acc.lpos = 0u;
    rec_enum_all_logs(rec_log_list_cb, &acc);

    g_rec.text_buf[0] = '\0';
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, "LIST ");
    hpos = rec_append_u32(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, acc.total);
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, " ");
    hpos = rec_append_u32(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, start);
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, " ");
    hpos = rec_append_u32(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, acc.returned);
    hpos = rec_append_str(g_rec.text_buf, hpos, REC_TEXT_RESP_MAX, g_rec.lines_buf);
    (void)hpos;
    rec_send_text(ctx, g_rec.text_buf);
}

static void rec_handle_open(const struct canopus_context_v1 *ctx, const char *name)
{
    int fd;
    int64_t sz;
    uint32_t pos = 0u;

    if (!rec_is_safe_name(name, 1)) {
        rec_send_text(ctx, "ERR BAD_NAME");
        return;
    }
    if (!rec_build_path(g_rec.path_buf, REC_PATH_MAX, name)) {
        rec_send_text(ctx, "ERR PATH_TOO_LONG");
        return;
    }

    rec_close_active(ctx);
    fd = vfs_open_ro(g_rec.path_buf);
    if (fd < 0) {
        rec_send_text(ctx, "ERR NOT_FOUND");
        return;
    }

    sz = vfs_lseek(fd, 0, NUTTX_SEEK_END);
    if (sz < 0) {
        (void)vfs_close(fd);
        rec_send_text(ctx, "ERR SEEK_FAILED");
        return;
    }
    (void)vfs_lseek(fd, 0, NUTTX_SEEK_SET);

    g_rec.open_fd = fd;
    g_rec.open_size = (uint32_t)sz;
    rec_copy_str(g_rec.open_name, REC_NAME_MAX, name);

    g_rec.text_buf[0] = '\0';
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK ");
    pos = rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.open_size);
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, " ");
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.open_name);
    (void)pos;
    rec_send_text(ctx, g_rec.text_buf);
}

static void rec_handle_get(const struct canopus_context_v1 *ctx, uint32_t offset, uint32_t req_len)
{
    uint32_t want;
    uint32_t got = 0u;
    uint16_t flags = 0u;

    rec_pump_stop(ctx);
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0) {
        return;
    }
    if (g_rec.open_fd < 0) {
        rec_send_text(ctx, "ERR NOT_OPEN");
        return;
    }

    want = req_len;
    if (want == 0u || want > REC_MAX_CHUNK_DATA) {
        want = REC_MAX_CHUNK_DATA;
    }

    if (offset >= g_rec.open_size) {
        got = 0u;
        flags |= REC_FLAG_EOF;
    } else {
        uint32_t avail = g_rec.open_size - offset;
        int32_t n;
        if (want > avail) {
            want = avail;
        }
        if (vfs_lseek(g_rec.open_fd, (int64_t)offset, NUTTX_SEEK_SET) < 0) {
            rec_send_text(ctx, "ERR SEEK");
            return;
        }
        n = vfs_read(g_rec.open_fd, &g_rec.tx_buf[REC_HDR_SIZE], want);
        if (n < 0) {
            rec_send_text(ctx, "ERR READ");
            return;
        }
        got = (uint32_t)n;
        if (got == 0u || offset + got >= g_rec.open_size) {
            flags |= REC_FLAG_EOF;
        }
    }

    (void)rec_send_chunk_frame(ctx, offset, got, flags);
}

static void rec_handle_getm(const struct canopus_context_v1 *ctx, uint32_t offset, uint32_t count)
{
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->send == 0) {
        return;
    }
    if (g_rec.open_fd < 0) {
        rec_send_text(ctx, "ERR NOT_OPEN");
        return;
    }
    if (count == 0u) {
        count = 1u;
    }
    if (count > REC_MAX_BURST_CHUNKS) {
        count = REC_MAX_BURST_CHUNKS;
    }

    /* If a prior GETM still has pending chunks queued for the 10 ms pump and this
     * request is contiguous, extend pump_rem in-order instead of overwriting. */
    if (g_rec.pump_active && g_rec.pump_rem > 0u &&
        offset == g_rec.pump_offset + g_rec.pump_rem * REC_MAX_CHUNK_DATA) {
        uint32_t next_rem = g_rec.pump_rem + count;
        g_rec.pump_rem = next_rem > REC_MAX_PUMP_REM ? REC_MAX_PUMP_REM : next_rem;
    } else {
        g_rec.pump_offset = offset;
        g_rec.pump_rem = count;
    }
    rec_pump_step(ctx);
}

static void rec_handle_del(const struct canopus_context_v1 *ctx, const char *name)
{
    uint32_t pos = 0u;

    if (rec_is_log_name(name)) {
        rec_send_text(ctx, "ERR READ_ONLY");
        return;
    }
    if (!rec_is_safe_name(name, 0)) {
        rec_send_text(ctx, "ERR BAD_NAME");
        return;
    }
    if (!rec_build_path(g_rec.path_buf, REC_PATH_MAX, name)) {
        rec_send_text(ctx, "ERR PATH_TOO_LONG");
        return;
    }
    if (g_rec.open_fd >= 0 && rec_streq(g_rec.open_name, name)) {
        rec_close_active(ctx);
    }
    if (vfs_unlink(g_rec.path_buf) != 0) {
        rec_send_text(ctx, "ERR UNLINK");
        return;
    }
    rec_fail_remove(name);

    g_rec.text_buf[0] = '\0';
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK DEL ");
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, name);
    (void)pos;
    rec_send_text(ctx, g_rec.text_buf);
}

static void rec_handle_push_status(const struct canopus_context_v1 *ctx)
{
    const char *st = "idle";
    uint32_t pos = 0u;
    if (g_rec.push_state == REC_PUSH_RUNNING) {
        st = "running";
    } else if (g_rec.push_state == REC_PUSH_DONE) {
        st = "done";
    } else if (g_rec.push_state == REC_PUSH_ERROR) {
        st = "error";
    }

    g_rec.text_buf[0] = '\0';
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "STATUS ");
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, st);
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, " ");
    pos = rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.push_index);
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "/");
    pos = rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.push_total);
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, " ");
    pos = rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.push_ok);
    pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, " ");
    pos = rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.push_fail);
    if (g_rec.push_state == REC_PUSH_RUNNING && g_rec.push_index < g_rec.push_total) {
        pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, " ");
        pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX,
                             g_rec.push_queue[g_rec.push_index]);
    }
    (void)pos;
    rec_send_text(ctx, g_rec.text_buf);
}

static void rec_on_connect_msg(const struct canopus_context_v1 *ctx,
                               uint32_t kind,
                               const void *data,
                               uint32_t len,
                               void *user_data)
{
    uint32_t i = 0u;
    const char *src;

    (void)user_data;
    rec_ensure_init(ctx);

    if (kind != CANOPUS_CONNECT_TEXT || data == 0 || len == 0u) {
        rec_send_text(ctx, "ERR TEXT_ONLY");
        return;
    }

    src = (const char *)data;
    while (i < len && i + 1u < (uint32_t)sizeof(g_rec.cmd_buf)) {
        char c = src[i];
        if (c == '\r' || c == '\n') {
            break;
        }
        g_rec.cmd_buf[i++] = c;
    }
    while (i > 0u && (g_rec.cmd_buf[i - 1u] == ' ' || g_rec.cmd_buf[i - 1u] == '\t')) {
        i--;
    }
    g_rec.cmd_buf[i] = '\0';

    if (rec_streq(g_rec.cmd_buf, "PING")) {
        rec_send_text(ctx, "PONG " REC_MODULE_ID " " REC_MODULE_VERSION);
    } else if (rec_streq(g_rec.cmd_buf, "LIST_LOGS")) {
        rec_handle_list_logs(ctx, 0u);
    } else if (rec_starts_with(g_rec.cmd_buf, "LIST_LOGS ")) {
        rec_handle_list_logs(ctx, rec_parse_u32(g_rec.cmd_buf + 10u, 0));
    } else if (rec_streq(g_rec.cmd_buf, "LIST")) {
        rec_handle_list(ctx, 0u);
    } else if (rec_starts_with(g_rec.cmd_buf, "LIST ")) {
        rec_handle_list(ctx, rec_parse_u32(g_rec.cmd_buf + 5u, 0));
    } else if (rec_starts_with(g_rec.cmd_buf, "OPEN ")) {
        const char *arg = g_rec.cmd_buf + 5u;
        while (*arg == ' ') {
            arg++;
        }
        rec_handle_open(ctx, arg);
    } else if (rec_starts_with(g_rec.cmd_buf, "GETM ")) {
        const char *next = 0;
        uint32_t offset = rec_parse_u32(g_rec.cmd_buf + 5u, &next);
        uint32_t count = rec_parse_u32(next, 0);
        rec_handle_getm(ctx, offset, count);
    } else if (rec_starts_with(g_rec.cmd_buf, "GET ")) {
        const char *next = 0;
        uint32_t offset = rec_parse_u32(g_rec.cmd_buf + 4u, &next);
        uint32_t req_len = rec_parse_u32(next, 0);
        rec_handle_get(ctx, offset, req_len);
    } else if (rec_streq(g_rec.cmd_buf, "CLOSE")) {
        rec_close_active(ctx);
        rec_send_text(ctx, "OK CLOSED");
    } else if (rec_starts_with(g_rec.cmd_buf, "DEL ")) {
        const char *arg = g_rec.cmd_buf + 4u;
        while (*arg == ' ') {
            arg++;
        }
        rec_handle_del(ctx, arg);
    } else if (rec_streq(g_rec.cmd_buf, "GET_URL")) {
        uint32_t pos = 0u;
        g_rec.text_buf[0] = '\0';
        pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK URL ");
        (void)rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.server_url);
        rec_send_text(ctx, g_rec.text_buf);
    } else if (rec_starts_with(g_rec.cmd_buf, "SET_URL ")) {
        const char *arg = g_rec.cmd_buf + 8u;
        while (*arg == ' ') {
            arg++;
        }
        if (rec_save_server_url(ctx, arg) == 0) {
            uint32_t pos = 0u;
            g_rec.text_buf[0] = '\0';
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK URL ");
            (void)rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.server_url);
            rec_send_text(ctx, g_rec.text_buf);
            rec_refresh_ui_if_open();
        } else {
            rec_send_text(ctx, "ERR BAD_URL");
        }
    } else if (rec_streq(g_rec.cmd_buf, "PUSH_STATUS")) {
        rec_handle_push_status(ctx);
    } else if (rec_streq(g_rec.cmd_buf, "LIST_FAILED")) {
        uint32_t pos = 0u;
        uint32_t fi;
        rec_fail_prune_missing();
        g_rec.text_buf[0] = '\0';
        pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "FAILED ");
        pos = rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.fail_count);
        for (fi = 0u; fi < g_rec.fail_count; fi++) {
            uint32_t need = rec_strlen(g_rec.fail_queue[fi]) + 2u;
            if (pos + need >= REC_TEXT_RESP_MAX) {
                break;
            }
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "\n");
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.fail_queue[fi]);
        }
        (void)pos;
        rec_send_text(ctx, g_rec.text_buf);
    } else if (rec_streq(g_rec.cmd_buf, "PUSH_FAILED") ||
               rec_starts_with(g_rec.cmd_buf, "PUSH_FAILED ")) {
        const char *url = 0;
        int rc;
        if (rec_starts_with(g_rec.cmd_buf, "PUSH_FAILED ")) {
            url = g_rec.cmd_buf + 12u;
            while (*url == ' ') {
                url++;
            }
        }
        rc = rec_begin_push_failed(url);
        if (rc > 0) {
            uint32_t pos = 0u;
            g_rec.text_buf[0] = '\0';
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK PUSH_START ");
            (void)rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, (uint32_t)rc);
            rec_send_text(ctx, g_rec.text_buf);
            rec_refresh_ui_if_open();
        } else if (rc == 0) {
            rec_send_text(ctx, "ERR NO_FAILED");
        } else if (rc == -1) {
            rec_send_text(ctx, "ERR BUSY");
        } else if (rc == -4) {
            rec_send_text(ctx, "ERR BAD_URL");
        } else {
            rec_send_text(ctx, "ERR PUSH_FAIL");
        }
    } else if (rec_streq(g_rec.cmd_buf, "PUSH_LOGS") || rec_starts_with(g_rec.cmd_buf, "PUSH_LOGS ")) {
        const char *url = 0;
        int rc;
        if (rec_starts_with(g_rec.cmd_buf, "PUSH_LOGS ")) {
            url = g_rec.cmd_buf + 10u;
            while (*url == ' ') {
                url++;
            }
        }
        rc = rec_begin_push_logs(url);
        if (rc > 0) {
            uint32_t pos = 0u;
            g_rec.text_buf[0] = '\0';
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK PUSH_START ");
            (void)rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, (uint32_t)rc);
            rec_send_text(ctx, g_rec.text_buf);
            rec_refresh_ui_if_open();
        } else if (rc == 0) {
            rec_send_text(ctx, "ERR EMPTY");
        } else if (rc == -1) {
            rec_send_text(ctx, "ERR BUSY");
        } else if (rc == -4) {
            rec_send_text(ctx, "ERR BAD_URL");
        } else {
            rec_send_text(ctx, "ERR PUSH_FAIL");
        }
    } else if (rec_streq(g_rec.cmd_buf, "PUSH_ALL") || rec_starts_with(g_rec.cmd_buf, "PUSH_ALL ")) {
        const char *url = 0;
        int rc;
        if (rec_starts_with(g_rec.cmd_buf, "PUSH_ALL ")) {
            url = g_rec.cmd_buf + 9u;
            while (*url == ' ') {
                url++;
            }
        }
        rc = rec_begin_push_all(url);
        if (rc > 0) {
            uint32_t pos = 0u;
            g_rec.text_buf[0] = '\0';
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK PUSH_START ");
            (void)rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, (uint32_t)rc);
            rec_send_text(ctx, g_rec.text_buf);
            rec_refresh_ui_if_open();
        } else if (rc == 0) {
            rec_send_text(ctx, "ERR EMPTY");
        } else if (rc == -1) {
            rec_send_text(ctx, "ERR BUSY");
        } else if (rc == -4) {
            rec_send_text(ctx, "ERR BAD_URL");
        } else {
            rec_send_text(ctx, "ERR PUSH_FAIL");
        }
    } else if (rec_starts_with(g_rec.cmd_buf, "PUSH ")) {
        char *p = g_rec.cmd_buf + 5u;
        const char *fname;
        const char *url = 0;
        int rc;
        while (*p == ' ') {
            p++;
        }
        fname = p;
        while (*p != '\0' && *p != ' ') {
            p++;
        }
        if (*p == ' ') {
            *p++ = '\0';
            while (*p == ' ') {
                p++;
            }
            if (*p != '\0') {
                url = p;
            }
        }
        rc = rec_begin_push_single(fname, url);
        if (rc > 0) {
            uint32_t pos = 0u;
            g_rec.text_buf[0] = '\0';
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK PUSH_START 1 ");
            (void)rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, fname);
            rec_send_text(ctx, g_rec.text_buf);
            rec_refresh_ui_if_open();
        } else if (rc == -1) {
            rec_send_text(ctx, "ERR BUSY");
        } else if (rc == -2) {
            rec_send_text(ctx, "ERR BAD_NAME");
        } else if (rc == -3) {
            rec_send_text(ctx, "ERR NOT_FOUND");
        } else if (rc == -4) {
            rec_send_text(ctx, "ERR BAD_URL");
        } else {
            rec_send_text(ctx, "ERR PUSH_FAIL");
        }
    } else if (rec_streq(g_rec.cmd_buf, "BGREC START")) {
        int rc = rec_bg_start(ctx);
        if (rc == 0) {
            uint32_t pos = 0u;
            g_rec.text_buf[0] = '\0';
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK BGREC START ");
            (void)rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.bg_cur_name);
            rec_send_text(ctx, g_rec.text_buf);
            rec_refresh_ui_if_open();
        } else {
            rec_send_text(ctx, "ERR BGREC_START");
        }
    } else if (rec_streq(g_rec.cmd_buf, "BGREC PAUSE")) {
        if (rec_bg_pause(ctx) == 0) {
            rec_send_text(ctx, "OK BGREC PAUSED");
            rec_refresh_ui_if_open();
        } else {
            rec_send_text(ctx, "ERR BGREC_PAUSE");
        }
    } else if (rec_streq(g_rec.cmd_buf, "BGREC RESUME")) {
        if (rec_bg_resume(ctx) == 0) {
            rec_send_text(ctx, "OK BGREC RECORDING");
            rec_refresh_ui_if_open();
        } else {
            rec_send_text(ctx, "ERR BGREC_RESUME");
        }
    } else if (rec_streq(g_rec.cmd_buf, "BGREC STOP")) {
        (void)rec_bg_stop(ctx);
        {
            uint32_t pos = 0u;
            g_rec.text_buf[0] = '\0';
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "OK BGREC SAVED ");
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.bg_last_saved);
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, " ");
            (void)rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.bg_last_saved_sec);
            rec_send_text(ctx, g_rec.text_buf);
        }
        rec_refresh_ui_if_open();
    } else if (rec_streq(g_rec.cmd_buf, "BGREC STATUS")) {
        uint32_t pos = 0u;
        const char *st = (g_rec.bg_state == BG_REC_RECORDING) ? "RECORDING" :
                         (g_rec.bg_state == BG_REC_STARTING) ? "STARTING" :
                         (g_rec.bg_state == BG_REC_PAUSED) ? "PAUSED" : "IDLE";
        g_rec.text_buf[0] = '\0';
        pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, "BGREC ");
        pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, st);
        pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, " ");
        pos = rec_append_u32(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, rec_bg_total_ms(ctx) / 1000u);
        if (g_rec.bg_cur_name[0] != '\0') {
            pos = rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, " ");
            (void)rec_append_str(g_rec.text_buf, pos, REC_TEXT_RESP_MAX, g_rec.bg_cur_name);
        }
        rec_send_text(ctx, g_rec.text_buf);
    } else {
        rec_send_text(ctx, "ERR UNKNOWN_CMD");
    }
}

/* ---- On-watch IPv4 editor helpers (zero libc, zero stack bloat) ---- */

static void rec_parse_ip_for_editor(const char *url)
{
    uint32_t i = 0u;
    uint32_t oct[4] = {192u, 168u, 1u, 100u};
    uint32_t port = 8768u;
    uint32_t seg;
    int valid = 0;

    if (url != 0) {
        if (rec_starts_with(url, "http://")) {
            i = 7u;
        } else if (rec_starts_with(url, "https://")) {
            i = 8u;
        }
        if (i > 0u) {
            valid = 1;
            for (seg = 0u; seg < 4u; seg++) {
                uint32_t v = 0u;
                uint32_t digits = 0u;
                while (url[i] >= '0' && url[i] <= '9') {
                    v = v * 10u + (uint32_t)(url[i] - '0');
                    digits++;
                    i++;
                    if (v > 255u) {
                        valid = 0;
                        break;
                    }
                }
                if (!valid || digits == 0u) {
                    valid = 0;
                    break;
                }
                oct[seg] = v;
                if (seg < 3u) {
                    if (url[i] != '.') {
                        valid = 0;
                        break;
                    }
                    i++;
                }
            }
            if (valid && url[i] == ':') {
                uint32_t p = 0u;
                uint32_t pdig = 0u;
                i++;
                while (url[i] >= '0' && url[i] <= '9') {
                    p = p * 10u + (uint32_t)(url[i] - '0');
                    pdig++;
                    i++;
                    if (p > 65535u) {
                        break;
                    }
                }
                if (pdig > 0u && p >= 1u && p <= 65535u) {
                    port = p;
                }
            }
        }
    }

    /* If currently default Termux loopback 127.0.0.1, start on common LAN preset */
    if (!valid || (oct[0] == 127u && oct[1] == 0u && oct[2] == 0u && oct[3] == 1u)) {
        g_rec.ip_oct[0] = 192u;
        g_rec.ip_oct[1] = 168u;
        g_rec.ip_oct[2] = 1u;
        g_rec.ip_oct[3] = 100u;
        g_rec.ip_port = 8768u;
    } else {
        g_rec.ip_oct[0] = (uint8_t)oct[0];
        g_rec.ip_oct[1] = (uint8_t)oct[1];
        g_rec.ip_oct[2] = (uint8_t)oct[2];
        g_rec.ip_oct[3] = (uint8_t)oct[3];
        g_rec.ip_port = (uint16_t)port;
    }
    g_rec.ip_sel = 3u;
}

static void rec_cycle_ip_subnet(void)
{
    static const uint8_t k_presets[5][3] = {
        {192u, 168u,  1u},
        {192u, 168u,  0u},
        {192u, 168u, 31u},
        {192u, 168u, 50u},
        { 10u,   0u,  0u},
    };
    uint32_t idx = 0u;
    uint32_t i;

    for (i = 0u; i < 5u; i++) {
        if (g_rec.ip_oct[0] == k_presets[i][0] &&
            g_rec.ip_oct[1] == k_presets[i][1] &&
            g_rec.ip_oct[2] == k_presets[i][2]) {
            idx = (i + 1u) % 5u;
            break;
        }
    }
    g_rec.ip_oct[0] = k_presets[idx][0];
    g_rec.ip_oct[1] = k_presets[idx][1];
    g_rec.ip_oct[2] = k_presets[idx][2];
    g_rec.ip_sel = 3u;
}

static void rec_adjust_ip_oct(int32_t delta)
{
    uint32_t sel = (g_rec.ip_sel < 4u) ? (uint32_t)g_rec.ip_sel : 3u;
    int32_t v = (int32_t)g_rec.ip_oct[sel] + delta;
    if (v < 0) {
        v = 0;
    } else if (v > 255) {
        v = 255;
    }
    g_rec.ip_oct[sel] = (uint8_t)v;
}

static void rec_format_ip_url(char *dst, uint32_t cap, int highlight_sel)
{
    uint32_t pos = 0u;
    uint32_t i;
    uint32_t port = (g_rec.ip_port >= 1u) ? (uint32_t)g_rec.ip_port : 8768u;

    dst[0] = '\0';
    pos = rec_append_str(dst, pos, cap, "http://");
    for (i = 0u; i < 4u; i++) {
        if (i > 0u) {
            pos = rec_append_str(dst, pos, cap, ".");
        }
        if (highlight_sel && i == (uint32_t)g_rec.ip_sel) {
            pos = rec_append_str(dst, pos, cap, "[");
            pos = rec_append_u32(dst, pos, cap, (uint32_t)g_rec.ip_oct[i]);
            pos = rec_append_str(dst, pos, cap, "]");
        } else {
            pos = rec_append_u32(dst, pos, cap, (uint32_t)g_rec.ip_oct[i]);
        }
    }
    pos = rec_append_str(dst, pos, cap, ":");
    (void)rec_append_u32(dst, pos, cap, port);
}

static int32_t render_ip_editor_ui(const struct canopus_context_v1 *ctx,
                                   struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    uint32_t pos;
    uint32_t sel = (g_rec.ip_sel < 4u) ? (uint32_t)g_rec.ip_sel : 3u;
    int32_t rc;

    if (ctx == 0 || ctx->ui == 0 || ui == 0) {
        return -1;
    }
    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) {
        return rc;
    }

    rec_format_ip_url(g_rec.ui_ip_preview, (uint32_t)sizeof(g_rec.ui_ip_preview), 1);

    g_rec.ui_ip_subnet_sub[0] = '\0';
    pos = rec_append_str(g_rec.ui_ip_subnet_sub, 0u, (uint32_t)sizeof(g_rec.ui_ip_subnet_sub),
                         "当前 ");
    pos = rec_append_u32(g_rec.ui_ip_subnet_sub, pos, (uint32_t)sizeof(g_rec.ui_ip_subnet_sub),
                         (uint32_t)g_rec.ip_oct[0]);
    pos = rec_append_str(g_rec.ui_ip_subnet_sub, pos, (uint32_t)sizeof(g_rec.ui_ip_subnet_sub),
                         ".");
    pos = rec_append_u32(g_rec.ui_ip_subnet_sub, pos, (uint32_t)sizeof(g_rec.ui_ip_subnet_sub),
                         (uint32_t)g_rec.ip_oct[1]);
    pos = rec_append_str(g_rec.ui_ip_subnet_sub, pos, (uint32_t)sizeof(g_rec.ui_ip_subnet_sub),
                         ".");
    pos = rec_append_u32(g_rec.ui_ip_subnet_sub, pos, (uint32_t)sizeof(g_rec.ui_ip_subnet_sub),
                         (uint32_t)g_rec.ip_oct[2]);
    (void)rec_append_str(g_rec.ui_ip_subnet_sub, pos, (uint32_t)sizeof(g_rec.ui_ip_subnet_sub),
                         ".x (点此轮换常用网段)");

    g_rec.ui_ip_oct_sub[0] = '\0';
    pos = rec_append_str(g_rec.ui_ip_oct_sub, 0u, (uint32_t)sizeof(g_rec.ui_ip_oct_sub),
                         "当前编辑: 第 ");
    pos = rec_append_u32(g_rec.ui_ip_oct_sub, pos, (uint32_t)sizeof(g_rec.ui_ip_oct_sub),
                         sel + 1u);
    pos = rec_append_str(g_rec.ui_ip_oct_sub, pos, (uint32_t)sizeof(g_rec.ui_ip_oct_sub),
                         " 段 = ");
    (void)rec_append_u32(g_rec.ui_ip_oct_sub, pos, (uint32_t)sizeof(g_rec.ui_ip_oct_sub),
                         (uint32_t)g_rec.ip_oct[sel]);

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "修改电脑 IP", rec_strlen("修改电脑 IP")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "输入电脑局域网地址", rec_strlen("输入电脑局域网地址")
        };
        rc = ctx->ui->section(tree, 20u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st = {
            sizeof(st), "目标地址", rec_strlen("目标地址"),
            g_rec.ui_ip_preview, rec_strlen(g_rec.ui_ip_preview)
        };
        rc = ctx->ui->status_row(tree, 21u, &st);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "切换常用网段", rec_strlen("切换常用网段"),
            g_rec.ui_ip_subnet_sub, rec_strlen(g_rec.ui_ip_subnet_sub),
            EV_IP_CYCLE_SUBNET, 1u
        };
        rc = ctx->ui->action_row(tree, 22u, &a);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "切换修改第 1-4 段", rec_strlen("切换修改第 1-4 段"),
            g_rec.ui_ip_oct_sub, rec_strlen(g_rec.ui_ip_oct_sub),
            EV_IP_NEXT_OCT, 1u
        };
        rc = ctx->ui->action_row(tree, 23u, &a);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "+100", rec_strlen("+100"),
            "当前段加 100 (上限 255)", rec_strlen("当前段加 100 (上限 255)"),
            EV_IP_ADD_100, 1u
        };
        rc = ctx->ui->action_row(tree, 24u, &a);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "+10", rec_strlen("+10"),
            "当前段加 10", rec_strlen("当前段加 10"),
            EV_IP_ADD_10, 1u
        };
        rc = ctx->ui->action_row(tree, 25u, &a);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "+1", rec_strlen("+1"),
            "当前段加 1", rec_strlen("当前段加 1"),
            EV_IP_ADD_1, 1u
        };
        rc = ctx->ui->action_row(tree, 26u, &a);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "-1", rec_strlen("-1"),
            "当前段减 1", rec_strlen("当前段减 1"),
            EV_IP_SUB_1, 1u
        };
        rc = ctx->ui->action_row(tree, 27u, &a);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "-10", rec_strlen("-10"),
            "当前段减 10", rec_strlen("当前段减 10"),
            EV_IP_SUB_10, 1u
        };
        rc = ctx->ui->action_row(tree, 28u, &a);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "当前段归零 (设为 0)", rec_strlen("当前段归零 (设为 0)"),
            "清零后重新累加", rec_strlen("清零后重新累加"),
            EV_IP_ZERO_OCT, 1u
        };
        rc = ctx->ui->action_row(tree, 29u, &a);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "保存并使用此电脑 IP", rec_strlen("保存并使用此电脑 IP"),
            "持久化写入配置并返回", rec_strlen("持久化写入配置并返回"),
            EV_IP_SAVE, 1u
        };
        rc = ctx->ui->action_row(tree, 30u, &a);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 a = {
            sizeof(a), "取消返回", rec_strlen("取消返回"),
            "放弃本次修改", rec_strlen("放弃本次修改"),
            EV_IP_CANCEL, 1u
        };
        rc = ctx->ui->action_row(tree, 31u, &a);
    }

    if (rc == CANOPUS_UI_OK) {
        rc = ctx->ui->end(tree);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = ctx->ui->end(tree);
    }
    if (rc == CANOPUS_UI_OK) {
        return ctx->ui->tree_commit(tree);
    }
    ctx->ui->tree_abort(tree);
    return rc;
}

/* ---- Canopus Manager Native UI ("录音导出") ---- */

static void rec_fmt_cat_summary(char *buf, uint32_t cap, uint32_t count, uint32_t bytes, const char *empty_msg)
{
    uint32_t pos = 0u;
    buf[0] = '\0';
    if (count == 0u) {
        (void)rec_append_str(buf, 0u, cap, empty_msg);
        return;
    }
    pos = rec_append_u32(buf, 0u, cap, count);
    pos = rec_append_str(buf, pos, cap, " 个文件 (");
    {
        uint32_t kb = (bytes + 1023u) / 1024u;
        if (kb >= 1024u) {
            uint32_t mb10 = (kb * 10u) / 1024u;
            pos = rec_append_u32(buf, pos, cap, mb10 / 10u);
            pos = rec_append_str(buf, pos, cap, ".");
            pos = rec_append_u32(buf, pos, cap, mb10 % 10u);
            (void)rec_append_str(buf, pos, cap, " MB)");
        } else {
            pos = rec_append_u32(buf, pos, cap, kb);
            (void)rec_append_str(buf, pos, cap, " KB)");
        }
    }
}

static int32_t render_feedback_ui(const struct canopus_context_v1 *ctx,
                                  struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    uint32_t sel_cnt = 0u;
    uint32_t sel_bytes = 0u;
    uint32_t running;
    uint32_t pos = 0u;
    int32_t rc;

    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) {
        return rc;
    }

    if (g_rec.fb_sel_mask & REC_FB_MASK_CRASH) {
        sel_cnt += g_rec.scan_crash_count;
        sel_bytes += g_rec.scan_crash_bytes;
    }
    if (g_rec.fb_sel_mask & REC_FB_MASK_POWER) {
        sel_cnt += g_rec.scan_power_count;
        sel_bytes += g_rec.scan_power_bytes;
    }
    if (g_rec.fb_sel_mask & REC_FB_MASK_CANOPUS) {
        sel_cnt += g_rec.scan_canopus_count;
        sel_bytes += g_rec.scan_canopus_bytes;
    }

    rec_fmt_cat_summary(g_rec.ui_fb_sum_buf, (uint32_t)sizeof(g_rec.ui_fb_sum_buf),
                        sel_cnt, sel_bytes, "未选中或暂无日志");
    rec_fmt_cat_summary(g_rec.ui_fb_crash_sub, (uint32_t)sizeof(g_rec.ui_fb_crash_sub),
                        g_rec.scan_crash_count, g_rec.scan_crash_bytes, "/data/log 暂无崩溃日志");
    rec_fmt_cat_summary(g_rec.ui_fb_power_sub, (uint32_t)sizeof(g_rec.ui_fb_power_sub),
                        g_rec.scan_power_count, g_rec.scan_power_bytes, "/data/log/power 暂无耗电日志");
    rec_fmt_cat_summary(g_rec.ui_fb_canopus_sub, (uint32_t)sizeof(g_rec.ui_fb_canopus_sub),
                        g_rec.scan_canopus_count, g_rec.scan_canopus_bytes, "/data/canopus 暂无模块日志");

    running = (g_rec.push_state == REC_PUSH_RUNNING || g_rec.curl_pid > 0) ? 1u : 0u;
    g_rec.ui_stat_buf[0] = '\0';
    if (running && g_rec.push_is_feedback) {
        pos = rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf), "BleNet 上传中 ");
        pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), g_rec.push_index + 1u);
        pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), "/");
        (void)rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), g_rec.push_total);
    } else if (g_rec.push_is_feedback && g_rec.push_state == REC_PUSH_DONE) {
        pos = rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf), "已上传 ");
        pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), g_rec.push_ok);
        pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), " 个 · 批次 ");
        (void)rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), g_rec.fb_batch_id);
    } else if (g_rec.push_is_feedback && g_rec.push_state == REC_PUSH_ERROR) {
        pos = rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf), "部分失败 · 成功 ");
        pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), g_rec.push_ok);
        pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), " / 失败 ");
        (void)rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), g_rec.push_fail);
    } else {
        pos = rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf), "系统 ");
        pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             g_rec.fb_fw_ver[0] ? g_rec.fb_fw_ver : "3.110.078");
        pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), " · core ");
        (void)rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             g_rec.fb_core_ver[0] ? g_rec.fb_core_ver : "none");
    }

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "上传日志到反馈站", rec_strlen("上传日志到反馈站")
        };
        rc = ctx->ui->navigation_page(tree, 100u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "BleNet 一键反馈上传", rec_strlen("BleNet 一键反馈上传")
        };
        rc = ctx->ui->section(tree, 101u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st_sel = {
            sizeof(st_sel), "已选待传", rec_strlen("已选待传"),
            g_rec.ui_fb_sum_buf, rec_strlen(g_rec.ui_fb_sum_buf)
        };
        rc = ctx->ui->status_row(tree, 102u, &st_sel);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st_fb = {
            sizeof(st_fb), "上传状态", rec_strlen("上传状态"),
            g_rec.ui_stat_buf, rec_strlen(g_rec.ui_stat_buf)
        };
        rc = ctx->ui->status_row(tree, 103u, &st_fb);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_switch_row_props_v1 sw_c = {
            sizeof(sw_c), "崩溃日志 (Crash)", rec_strlen("崩溃日志 (Crash)"),
            g_rec.ui_fb_crash_sub, rec_strlen(g_rec.ui_fb_crash_sub),
            EV_FB_TOGGLE_CRASH, (uint8_t)((g_rec.fb_sel_mask & REC_FB_MASK_CRASH) ? 1u : 0u), 1u
        };
        rc = ctx->ui->switch_row(tree, 104u, &sw_c);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_switch_row_props_v1 sw_p = {
            sizeof(sw_p), "耗电日志 (Power)", rec_strlen("耗电日志 (Power)"),
            g_rec.ui_fb_power_sub, rec_strlen(g_rec.ui_fb_power_sub),
            EV_FB_TOGGLE_POWER, (uint8_t)((g_rec.fb_sel_mask & REC_FB_MASK_POWER) ? 1u : 0u), 1u
        };
        rc = ctx->ui->switch_row(tree, 105u, &sw_p);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_switch_row_props_v1 sw_m = {
            sizeof(sw_m), "模块日志 (Canopus)", rec_strlen("模块日志 (Canopus)"),
            g_rec.ui_fb_canopus_sub, rec_strlen(g_rec.ui_fb_canopus_sub),
            EV_FB_TOGGLE_CANOPUS, (uint8_t)((g_rec.fb_sel_mask & REC_FB_MASK_CANOPUS) ? 1u : 0u), 1u
        };
        rc = ctx->ui->switch_row(tree, 106u, &sw_m);
    }
    if (rc == CANOPUS_UI_OK) {
        if (running) {
            struct canopus_ui_action_row_props_v1 act_stop = {
                sizeof(act_stop), "停止当前上传", rec_strlen("停止当前上传"),
                "中止剩余反馈日志上传", rec_strlen("中止剩余反馈日志上传"),
                EV_CANCEL_PUSH, 1u
            };
            rc = ctx->ui->action_row(tree, 107u, &act_stop);
        } else {
            struct canopus_ui_action_row_props_v1 act_go = {
                sizeof(act_go), "一键经 BleNet 上传", rec_strlen("一键经 BleNet 上传"),
                "HTTPS 直传官网反馈站，自动生成批次号",
                rec_strlen("HTTPS 直传官网反馈站，自动生成批次号"),
                EV_FB_UPLOAD_NOW, (sel_cnt > 0u) ? 1u : 0u
            };
            rc = ctx->ui->action_row(tree, 107u, &act_go);
        }
    }
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) rc = ctx->ui->end(tree);
    if (rc == CANOPUS_UI_OK) return ctx->ui->tree_commit(tree);
    ctx->ui->tree_abort(tree);
    return rc;
}


static int32_t render_ui(const struct canopus_context_v1 *ctx,
                         struct canopus_ui_context_v1 *ui)
{
    struct canopus_ui_tree_v1 *tree = 0;
    uint32_t pos;
    uint32_t can_push;
    uint32_t can_push_logs;
    uint32_t can_retry;
    int32_t rc;

    if (ctx == 0 || ctx->ui == 0 || ui == 0) {
        return -1;
    }
    if (g_rec.ui_view == REC_VIEW_EDIT_IP) {
        return render_ip_editor_ui(ctx, ui);
    }
    if (g_rec.ui_view == REC_VIEW_FEEDBACK) {
        return render_feedback_ui(ctx, ui);
    }
    rc = ctx->ui->tree_begin(ui, &tree);
    if (rc != CANOPUS_UI_OK || tree == 0) {
        return rc;
    }

    /* Format recordings summary */
    g_rec.ui_files_buf[0] = '\0';
    if (g_rec.scan_count == 0u) {
        (void)rec_append_str(g_rec.ui_files_buf, 0u, (uint32_t)sizeof(g_rec.ui_files_buf),
                             "暂无录音文件");
    } else {
        uint32_t kb = (g_rec.scan_total_bytes + 1023u) / 1024u;
        pos = rec_append_u32(g_rec.ui_files_buf, 0u, (uint32_t)sizeof(g_rec.ui_files_buf),
                             g_rec.scan_count);
        pos = rec_append_str(g_rec.ui_files_buf, pos, (uint32_t)sizeof(g_rec.ui_files_buf),
                             " 个文件 (");
        if (kb >= 1024u) {
            uint32_t mb10 = (kb * 10u) / 1024u;
            pos = rec_append_u32(g_rec.ui_files_buf, pos, (uint32_t)sizeof(g_rec.ui_files_buf),
                                 mb10 / 10u);
            pos = rec_append_str(g_rec.ui_files_buf, pos, (uint32_t)sizeof(g_rec.ui_files_buf),
                                 ".");
            pos = rec_append_u32(g_rec.ui_files_buf, pos, (uint32_t)sizeof(g_rec.ui_files_buf),
                                 mb10 % 10u);
            (void)rec_append_str(g_rec.ui_files_buf, pos, (uint32_t)sizeof(g_rec.ui_files_buf),
                                 " MB)");
        } else {
            pos = rec_append_u32(g_rec.ui_files_buf, pos, (uint32_t)sizeof(g_rec.ui_files_buf),
                                 kb);
            (void)rec_append_str(g_rec.ui_files_buf, pos, (uint32_t)sizeof(g_rec.ui_files_buf),
                                 " KB)");
        }
    }

    /* Format push status */
    g_rec.ui_stat_buf[0] = '\0';
    if (g_rec.push_state == REC_PUSH_RUNNING && g_rec.push_is_music) {
        if (g_rec.push_phase == REC_PHASE_MUSIC_LIST) {
            (void)rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 "正在获取音乐列表...");
        } else {
            pos = rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 "拉取音乐 ");
            pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 g_rec.push_index + 1u);
            pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), "/");
            pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 g_rec.push_total);
            if (g_rec.push_index < g_rec.push_total) {
                pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                     ": ");
                (void)rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                     g_rec.push_queue[g_rec.push_index]);
            }
        }
    } else if (g_rec.push_state == REC_PUSH_RUNNING) {
        pos = rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             (g_rec.cur_resume_off > 0u) ? "断点续传中 " : "高速推送中 ");
        pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             g_rec.push_index + 1u);
        pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), "/");
        pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             g_rec.push_total);
        if (g_rec.push_index < g_rec.push_total) {
            pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 ": ");
            (void)rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 g_rec.push_queue[g_rec.push_index]);
        }
    } else if (g_rec.push_state == REC_PUSH_DONE && g_rec.push_is_music) {
        if (g_rec.push_total == 0u) {
            (void)rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 "网页端暂无待传音乐 (请先拖歌上传)");
        } else {
            pos = rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 "音乐同步完成 · ");
            pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 g_rec.push_ok);
            pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), "/");
            pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 g_rec.push_total);
            if (g_rec.push_skipped > 0u) {
                pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                     " (跳过 ");
                pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                     g_rec.push_skipped);
                pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                     ")");
            }
            (void)rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 " · 打开 vibmusic 即可播放");
        }
    } else if (g_rec.push_state == REC_PUSH_DONE) {
        pos = rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             "导出完成 · 成功 ");
        pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             g_rec.push_ok);
        pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf), "/");
        pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             g_rec.push_total);
        if (g_rec.push_skipped > 0u) {
            pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 " (跳过 ");
            pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 g_rec.push_skipped);
            pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                                 ")");
        }
        (void)rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             " · 见接收端 logs/ 目录");
    } else if (g_rec.push_state == REC_PUSH_ERROR) {
        pos = rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             "部分失败 · 成功 ");
        pos = rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             g_rec.push_ok);
        pos = rec_append_str(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             " / 失败 ");
        (void)rec_append_u32(g_rec.ui_stat_buf, pos, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             g_rec.push_fail);
    } else {
        (void)rec_append_str(g_rec.ui_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_stat_buf),
                             "就绪 · 支持 bt-net 高速导出");
    }

    /* Format system logs summary */
    g_rec.ui_logs_buf[0] = '\0';
    if (g_rec.scan_log_count == 0u) {
        (void)rec_append_str(g_rec.ui_logs_buf, 0u, (uint32_t)sizeof(g_rec.ui_logs_buf),
                             "暂无系统日志");
    } else {
        uint32_t lkb = (g_rec.scan_log_bytes + 1023u) / 1024u;
        pos = rec_append_u32(g_rec.ui_logs_buf, 0u, (uint32_t)sizeof(g_rec.ui_logs_buf),
                             g_rec.scan_log_count);
        pos = rec_append_str(g_rec.ui_logs_buf, pos, (uint32_t)sizeof(g_rec.ui_logs_buf),
                             " 个文件 (");
        if (lkb >= 1024u) {
            uint32_t lmb10 = (lkb * 10u) / 1024u;
            pos = rec_append_u32(g_rec.ui_logs_buf, pos, (uint32_t)sizeof(g_rec.ui_logs_buf),
                                 lmb10 / 10u);
            pos = rec_append_str(g_rec.ui_logs_buf, pos, (uint32_t)sizeof(g_rec.ui_logs_buf),
                                 ".");
            pos = rec_append_u32(g_rec.ui_logs_buf, pos, (uint32_t)sizeof(g_rec.ui_logs_buf),
                                 lmb10 % 10u);
            (void)rec_append_str(g_rec.ui_logs_buf, pos, (uint32_t)sizeof(g_rec.ui_logs_buf),
                                 " MB)");
        } else {
            pos = rec_append_u32(g_rec.ui_logs_buf, pos, (uint32_t)sizeof(g_rec.ui_logs_buf),
                                 lkb);
            (void)rec_append_str(g_rec.ui_logs_buf, pos, (uint32_t)sizeof(g_rec.ui_logs_buf),
                                 " KB)");
        }
    }

    can_push = (g_rec.push_state != REC_PUSH_RUNNING && g_rec.scan_count > 0u) ? 1u : 0u;
    can_push_logs = (g_rec.push_state != REC_PUSH_RUNNING && g_rec.scan_log_count > 0u) ? 1u : 0u;
    can_retry = (g_rec.push_state != REC_PUSH_RUNNING && g_rec.fail_count > 0u) ? 1u : 0u;

    g_rec.ui_retry_sub[0] = '\0';
    if (g_rec.fail_count > 0u) {
        pos = rec_append_str(g_rec.ui_retry_sub, 0u, (uint32_t)sizeof(g_rec.ui_retry_sub),
                             "重试上次失败的 ");
        pos = rec_append_u32(g_rec.ui_retry_sub, pos, (uint32_t)sizeof(g_rec.ui_retry_sub),
                             g_rec.fail_count);
        (void)rec_append_str(g_rec.ui_retry_sub, pos, (uint32_t)sizeof(g_rec.ui_retry_sub),
                             " 个文件");
    } else {
        (void)rec_append_str(g_rec.ui_retry_sub, 0u, (uint32_t)sizeof(g_rec.ui_retry_sub),
                             "当前无失败录音");
    }

    {
        struct canopus_ui_navigation_page_props_v1 page = {
            sizeof(page), "录音与日志导出", rec_strlen("录音与日志导出")
        };
        rc = ctx->ui->navigation_page(tree, 1u, &page);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 bg_sec = {
            sizeof(bg_sec), "后台息屏录音 v1.7", rec_strlen("后台息屏录音 v1.7")
        };
        rc = ctx->ui->section(tree, 50u, &bg_sec);
    }
    if (rc == CANOPUS_UI_OK) {
        uint32_t bg_sec_val = rec_bg_total_ms(ctx) / 1000u;
        uint32_t bpos = 0u;
        g_rec.ui_bg_stat_buf[0] = '\0';
        if (g_rec.bg_state == BG_REC_STARTING) {
            (void)rec_append_str(g_rec.ui_bg_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_bg_stat_buf),
                                 "正在启动后台录音...");
        } else if (g_rec.bg_state == BG_REC_RECORDING) {
            bpos = rec_append_str(g_rec.ui_bg_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_bg_stat_buf),
                                  "录音中 ");
            bpos = rec_bg_append_mmss(g_rec.ui_bg_stat_buf, bpos,
                                      (uint32_t)sizeof(g_rec.ui_bg_stat_buf), bg_sec_val);
            (void)rec_append_str(g_rec.ui_bg_stat_buf, bpos,
                                 (uint32_t)sizeof(g_rec.ui_bg_stat_buf), " · 息屏有效");
        } else if (g_rec.bg_state == BG_REC_PAUSED) {
            bpos = rec_append_str(g_rec.ui_bg_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_bg_stat_buf),
                                  "已暂停 ");
            (void)rec_bg_append_mmss(g_rec.ui_bg_stat_buf, bpos,
                                     (uint32_t)sizeof(g_rec.ui_bg_stat_buf), bg_sec_val);
        } else if (g_rec.bg_err_msg[0] != '\0') {
            (void)rec_append_str(g_rec.ui_bg_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_bg_stat_buf),
                                 g_rec.bg_err_msg);
        } else if (g_rec.bg_last_saved[0] != '\0') {
            bpos = rec_append_str(g_rec.ui_bg_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_bg_stat_buf),
                                  "已保存 ");
            bpos = rec_append_str(g_rec.ui_bg_stat_buf, bpos,
                                  (uint32_t)sizeof(g_rec.ui_bg_stat_buf), g_rec.bg_last_saved);
            bpos = rec_append_str(g_rec.ui_bg_stat_buf, bpos,
                                  (uint32_t)sizeof(g_rec.ui_bg_stat_buf), " (");
            bpos = rec_bg_append_mmss(g_rec.ui_bg_stat_buf, bpos,
                                      (uint32_t)sizeof(g_rec.ui_bg_stat_buf), g_rec.bg_last_saved_sec);
            (void)rec_append_str(g_rec.ui_bg_stat_buf, bpos,
                                 (uint32_t)sizeof(g_rec.ui_bg_stat_buf), ")");
        } else {
            (void)rec_append_str(g_rec.ui_bg_stat_buf, 0u, (uint32_t)sizeof(g_rec.ui_bg_stat_buf),
                                 "待机 · 支持息屏与切后台");
        }
        {
            struct canopus_ui_status_row_props_v1 st_bg = {
                sizeof(st_bg), "录音状态", rec_strlen("录音状态"),
                g_rec.ui_bg_stat_buf, rec_strlen(g_rec.ui_bg_stat_buf)
            };
            rc = ctx->ui->status_row(tree, 51u, &st_bg);
        }
    }
    if (rc == CANOPUS_UI_OK) {
        const char *title = (g_rec.bg_state == BG_REC_RECORDING || g_rec.bg_state == BG_REC_STARTING)
                                ? "暂停后台录音"
                                : (g_rec.bg_state == BG_REC_PAUSED ? "继续后台录音" : "开始后台/息屏录音");
        const char *sub = (g_rec.bg_state == BG_REC_RECORDING || g_rec.bg_state == BG_REC_STARTING)
                              ? "点击暂停，息屏或切换应用仍保持会话"
                              : (g_rec.bg_state == BG_REC_PAUSED
                                     ? "恢复当前后台录音"
                                     : "原生 Opus 录音，退出或息屏均不中断");
        struct canopus_ui_action_row_props_v1 act_bg = {
            sizeof(act_bg), title, rec_strlen(title), sub, rec_strlen(sub),
            EV_BGREC_START_OR_TOGGLE, 1u
        };
        rc = ctx->ui->action_row(tree, 52u, &act_bg);
    }
    if (rc == CANOPUS_UI_OK && g_rec.bg_state != BG_REC_IDLE) {
        struct canopus_ui_action_row_props_v1 act_bg_stop = {
            sizeof(act_bg_stop),
            "停止并保存录音", rec_strlen("停止并保存录音"),
            "保存至系统录音库 (/data/app/recorder)",
            rec_strlen("保存至系统录音库 (/data/app/recorder)"),
            EV_BGREC_STOP, 1u
        };
        rc = ctx->ui->action_row(tree, 53u, &act_bg_stop);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = ctx->ui->end(tree);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_section_props_v1 sec = {
            sizeof(sec), "bt-net 高速传输 v1.7", rec_strlen("bt-net 高速传输 v1.7")
        };
        rc = ctx->ui->section(tree, 10u, &sec);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st1 = {
            sizeof(st1), "本地录音", rec_strlen("本地录音"),
            g_rec.ui_files_buf, rec_strlen(g_rec.ui_files_buf)
        };
        rc = ctx->ui->status_row(tree, 11u, &st1);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st_log = {
            sizeof(st_log), "系统日志", rec_strlen("系统日志"),
            g_rec.ui_logs_buf, rec_strlen(g_rec.ui_logs_buf)
        };
        rc = ctx->ui->status_row(tree, 19u, &st_log);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st2 = {
            sizeof(st2), "导出状态", rec_strlen("导出状态"),
            g_rec.ui_stat_buf, rec_strlen(g_rec.ui_stat_buf)
        };
        rc = ctx->ui->status_row(tree, 12u, &st2);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_status_row_props_v1 st3 = {
            sizeof(st3), "接收地址", rec_strlen("接收地址"),
            g_rec.server_url, rec_strlen(g_rec.server_url)
        };
        rc = ctx->ui->status_row(tree, 13u, &st3);
    }
    if (rc == CANOPUS_UI_OK) {
        const char *save_hint =
            (rec_starts_with(g_rec.server_url, "http://127.0.0.1") ||
             rec_starts_with(g_rec.server_url, "http://localhost"))
                ? "Termux: ~/watch_recordings/logs/"
                : "接收端 rec_server 目录/logs/ (crash/power/canopus)";
        struct canopus_ui_status_row_props_v1 st_path = {
            sizeof(st_path), "保存路径", rec_strlen("保存路径"),
            save_hint, rec_strlen(save_hint)
        };
        rc = ctx->ui->status_row(tree, 21u, &st_path);
    }
    if (rc == CANOPUS_UI_OK && (g_rec.push_state == REC_PUSH_RUNNING || g_rec.curl_pid > 0)) {
        struct canopus_ui_action_row_props_v1 act_cancel = {
            sizeof(act_cancel),
            "停止当前导出", rec_strlen("停止当前导出"),
            "中止剩余推送队列并恢复按钮操作",
            rec_strlen("中止剩余推送队列并恢复按钮操作"),
            EV_CANCEL_PUSH, 1u
        };
        rc = ctx->ui->action_row(tree, 22u, &act_cancel);
    }
    if (rc == CANOPUS_UI_OK) {
        uint8_t can_pull_music = (g_rec.push_state != REC_PUSH_RUNNING) ? 1u : 0u;
        struct canopus_ui_action_row_props_v1 act_music = {
            sizeof(act_music),
            "一键拉取手机/电脑音乐", rec_strlen("一键拉取手机/电脑音乐"),
            "从网页端 WatchMusic 同步至 /data/music/",
            rec_strlen("从网页端 WatchMusic 同步至 /data/music/"),
            EV_PULL_MUSIC, can_pull_music
        };
        rc = ctx->ui->action_row(tree, 24u, &act_music);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act1 = {
            sizeof(act1),
            "一键高速导出全部录音", rec_strlen("一键高速导出全部录音"),
            "经蓝牙网络推送至手机 Termux / 电脑 (~100KB/s)",
            rec_strlen("经蓝牙网络推送至手机 Termux / 电脑 (~100KB/s)"),
            EV_PUSH_ALL, can_push
        };
        rc = ctx->ui->action_row(tree, 14u, &act1);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act_logs = {
            sizeof(act_logs),
            "一键高速导出系统日志", rec_strlen("一键高速导出系统日志"),
            "Crash / 电池 / Canopus 模块日志 (~100KB/s)",
            rec_strlen("Crash / 电池 / Canopus 模块日志 (~100KB/s)"),
            EV_PUSH_LOGS, can_push_logs
        };
        rc = ctx->ui->action_row(tree, 20u, &act_logs);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act_fb = {
            sizeof(act_fb),
            "上传日志到反馈站 (BleNet)", rec_strlen("上传日志到反馈站 (BleNet)"),
            "自选崩溃/耗电/模块日志，一键直传官网",
            rec_strlen("自选崩溃/耗电/模块日志，一键直传官网"),
            EV_OPEN_FEEDBACK, 1u
        };
        rc = ctx->ui->action_row(tree, 23u, &act_fb);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act_retry = {
            sizeof(act_retry),
            "仅导出失败的录音", rec_strlen("仅导出失败的录音"),
            g_rec.ui_retry_sub, rec_strlen(g_rec.ui_retry_sub),
            EV_PUSH_FAILED, can_retry
        };
        rc = ctx->ui->action_row(tree, 18u, &act_retry);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act2 = {
            sizeof(act2),
            "刷新录音与日志列表", rec_strlen("刷新录音与日志列表"),
            "重新扫描录音与 Crash/电池/Canopus 日志",
            rec_strlen("重新扫描录音与 Crash/电池/Canopus 日志"),
            EV_REFRESH_LIST, 1u
        };
        rc = ctx->ui->action_row(tree, 15u, &act2);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act_ip = {
            sizeof(act_ip),
            "修改电脑接收 IP", rec_strlen("修改电脑接收 IP"),
            "无需调试桥，表端直接设置局域网地址",
            rec_strlen("无需调试桥，表端直接设置局域网地址"),
            EV_OPEN_IP_EDITOR, 1u
        };
        rc = ctx->ui->action_row(tree, 16u, &act_ip);
    }
    if (rc == CANOPUS_UI_OK) {
        struct canopus_ui_action_row_props_v1 act3 = {
            sizeof(act3),
            "恢复默认 Termux 地址", rec_strlen("恢复默认 Termux 地址"),
            "重置为 http://127.0.0.1:8768",
            rec_strlen("重置为 http://127.0.0.1:8768"),
            EV_RESET_URL, 1u
        };
        rc = ctx->ui->action_row(tree, 17u, &act3);
    }

    if (rc == CANOPUS_UI_OK) {
        rc = ctx->ui->end(tree);
    }
    if (rc == CANOPUS_UI_OK) {
        rc = ctx->ui->end(tree);
    }
    if (rc == CANOPUS_UI_OK) {
        return ctx->ui->tree_commit(tree);
    }
    ctx->ui->tree_abort(tree);
    return rc;
}

static int32_t ui_on_open(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    rec_ensure_init(ctx);
    g_rec.ui_ctx = ui;
    g_rec.ui_open = 1u;
    g_rec.ui_view = REC_VIEW_MAIN;
    rec_scan_summary();
    rec_fail_prune_missing();
    return render_ui(ctx, ui);
}

static int32_t ui_on_event(const struct canopus_context_v1 *ctx,
                           struct canopus_ui_context_v1 *ui,
                           const struct canopus_ui_event_v1 *event, void *user_data)
{
    (void)user_data;
    if (event == 0) {
        return CANOPUS_UI_OK;
    }
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) {
        return CANOPUS_UI_OK;
    }

    g_rec.ui_ctx = ui;
    if (event->event_id == EV_BGREC_START_OR_TOGGLE) {
        if (g_rec.bg_state == BG_REC_IDLE) {
            (void)rec_bg_start(ctx);
        } else if (g_rec.bg_state == BG_REC_PAUSED) {
            (void)rec_bg_resume(ctx);
        } else {
            (void)rec_bg_pause(ctx);
        }
    } else if (event->event_id == EV_BGREC_STOP) {
        (void)rec_bg_stop(ctx);
    } else if (event->event_id == EV_PULL_MUSIC) {
        (void)rec_begin_pull_music();
    } else if (event->event_id == EV_PUSH_ALL) {
        (void)rec_begin_push_all(0);
    } else if (event->event_id == EV_PUSH_LOGS) {
        (void)rec_begin_push_logs(0);
    } else if (event->event_id == EV_CANCEL_PUSH) {
        g_rec.push_index = g_rec.push_total;
        g_rec.push_phase = REC_PHASE_NONE;
        if (g_rec.curl_pid <= 0) {
            g_rec.push_state = REC_PUSH_IDLE;
            rec_stop_curl_timer();
        }
    } else if (event->event_id == EV_OPEN_FEEDBACK) {
        rec_scan_summary();
        rec_refresh_fb_versions();
        g_rec.ui_view = REC_VIEW_FEEDBACK;
    } else if (event->event_id == EV_FB_TOGGLE_CRASH) {
        g_rec.fb_sel_mask ^= REC_FB_MASK_CRASH;
    } else if (event->event_id == EV_FB_TOGGLE_POWER) {
        g_rec.fb_sel_mask ^= REC_FB_MASK_POWER;
    } else if (event->event_id == EV_FB_TOGGLE_CANOPUS) {
        g_rec.fb_sel_mask ^= REC_FB_MASK_CANOPUS;
    } else if (event->event_id == EV_FB_UPLOAD_NOW) {
        (void)rec_begin_push_feedback(g_rec.fb_sel_mask);
    } else if (event->event_id == EV_PUSH_FAILED) {
        (void)rec_begin_push_failed(0);
    } else if (event->event_id == EV_REFRESH_LIST) {
        rec_scan_summary();
        rec_fail_prune_missing();
    } else if (event->event_id == EV_RESET_URL) {
        (void)rec_save_server_url(ctx, REC_DEFAULT_URL);
    } else if (event->event_id == EV_OPEN_IP_EDITOR) {
        rec_parse_ip_for_editor(g_rec.server_url);
        g_rec.ui_view = REC_VIEW_EDIT_IP;
    } else if (event->event_id == EV_IP_CYCLE_SUBNET) {
        rec_cycle_ip_subnet();
    } else if (event->event_id == EV_IP_NEXT_OCT) {
        g_rec.ip_sel = (uint8_t)((g_rec.ip_sel + 1u) & 3u);
    } else if (event->event_id == EV_IP_ADD_100) {
        rec_adjust_ip_oct(100);
    } else if (event->event_id == EV_IP_ADD_10) {
        rec_adjust_ip_oct(10);
    } else if (event->event_id == EV_IP_ADD_1) {
        rec_adjust_ip_oct(1);
    } else if (event->event_id == EV_IP_SUB_1) {
        rec_adjust_ip_oct(-1);
    } else if (event->event_id == EV_IP_SUB_10) {
        rec_adjust_ip_oct(-10);
    } else if (event->event_id == EV_IP_ZERO_OCT) {
        g_rec.ip_oct[g_rec.ip_sel & 3u] = 0u;
    } else if (event->event_id == EV_IP_SAVE) {
        rec_format_ip_url(g_rec.ui_ip_url_buf, (uint32_t)sizeof(g_rec.ui_ip_url_buf), 0);
        (void)rec_save_server_url(ctx, g_rec.ui_ip_url_buf);
        g_rec.ui_view = REC_VIEW_MAIN;
    } else if (event->event_id == EV_IP_CANCEL) {
        g_rec.ui_view = REC_VIEW_MAIN;
    }
    return render_ui(ctx, ui);
}

static int32_t ui_on_back(const struct canopus_context_v1 *ctx,
                          struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    if (g_rec.ui_view == REC_VIEW_EDIT_IP || g_rec.ui_view == REC_VIEW_FEEDBACK) {
        g_rec.ui_view = REC_VIEW_MAIN;
        (void)render_ui(ctx, ui);
        return 0;
    }
    return 1;
}

static void ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx;
    (void)user_data;
    g_rec.ui_open = 0u;
    g_rec.ui_view = REC_VIEW_MAIN;
    g_rec.ui_ctx = 0;
}

static const struct canopus_ui_entry_v1 s_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "录音与日志导出",
    ui_on_open,
    ui_on_event,
    ui_on_back,
    ui_on_close,
    0,
    0u,
    0,
    0,
};

/* ---- Canopus module lifecycle ---- */

static int32_t rec_prepare(const struct canopus_context_v1 *ctx)
{
    rec_ensure_init(ctx);
    return 0;
}

static int32_t rec_activate(const struct canopus_context_v1 *ctx)
{
    rec_ensure_init(ctx);
    rec_load_server_url(ctx);
    rec_load_failed_list(ctx);
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, &s_ui_entry);
    }
    if (ctx == 0 || ctx->connect == 0 || ctx->connect->listen == 0) {
        return -1;
    }
    return ctx->connect->listen(ctx, rec_on_connect_msg, 0);
}

static int32_t rec_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)rec_bg_stop(ctx);
    rec_bg_destroy_timer(ctx);
    rec_stop_curl_timer();
    if (g_rec.curl_pid > 0) {
        int status = 0;
        /* Blocking reap so curl task finishes before module .text/.bss unloads */
        (void)CALL_FW(fn_waitpid_t, FW_WAITPID)(g_rec.curl_pid, &status, 0);
        g_rec.curl_pid = -1;
    }
    g_rec.push_state = REC_PUSH_IDLE;
    if (ctx != 0 && ctx->connect != 0 && ctx->connect->listen != 0) {
        (void)ctx->connect->listen(ctx, 0, 0);
    }
    if (ctx != 0 && ctx->ui != 0 && ctx->ui->set_entry != 0) {
        (void)ctx->ui->set_entry(ctx, 0);
    }
    rec_close_active(ctx);
    rec_pump_destroy(ctx);
    return 0;
}

static int32_t rec_stop(const struct canopus_context_v1 *ctx)
{
    return rec_deactivate(ctx);
}

static int32_t rec_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

/*
 * Populate target_id dynamically from SHF_STRINGS literal CANOPUS_TARGET_ID
 * to keep "i-wa" (0x61772d69) out of .data (flash-pointer validator safety).
 */
static struct canopus_module_descriptor_v1 s_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    REC_MODULE_ID,
    REC_MODULE_VERSION,
    "rec-export-o65m",
    "",
    rec_prepare,
    rec_activate,
    rec_deactivate,
    rec_stop,
    rec_query,
    0,
    0,
};

static int rec_register_self(const struct canopus_context_v1 *ctx)
{
    const char *tid = CANOPUS_TARGET_ID;
    uint32_t i = 0u;
    while (tid[i] != '\0' && i + 1u < (uint32_t)sizeof(s_descriptor.target_id)) {
        s_descriptor.target_id[i] = (uint8_t)tid[i];
        i++;
    }
    s_descriptor.target_id[i] = 0u;
    return canopus_module_register(ctx, &s_descriptor);
}

__attribute__((constructor)) static void canopus_module_entry(
    const struct canopus_context_v1 *ctx)
{
    (void)rec_register_self(ctx);
}

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return rec_register_self(0);
}
#endif
