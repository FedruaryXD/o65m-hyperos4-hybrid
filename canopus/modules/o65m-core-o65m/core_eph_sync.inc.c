/*
 * core_eph_sync.inc.c — On-Demand & Auto-Renew eSIM / BtNet A-GNSS Ephemeris
 *                       (Airoha AG3335M ELPO) Direct Updater (o65m_core v1.5.15)
 *
 * Included by o65m_core.c after core_gps_sync.inc.c.
 *
 * How o65m 3.110.078 AG3335M ephemeris works (verified from vela_sensor.bin
 * `gnss_epo_6h_aiding` @ 0x01d1c0..0x01d510 and vela_ap.bin `get_agps_file_info`):
 *   - 3 Airoha ELPO files live in /data/user/gps/:
 *       * /data/user/gps/elpo_G&R.arh  (GPS + GLONASS: 12x56x72 = 48,384 B)
 *       * /data/user/gps/elpo_BD.arh   (BeiDou: 72B header + 12*nsat*72 B)
 *       * /data/user/gps/elpo_GAL.arh  (Galileo: 72B header + 12*nsat*72 B)
 *   - Each file covers 12 x 6-hour segments = 72 hours (3 days).
 *   - Sensor driver opens these files on demand when GNSS starts; atomically
 *     replacing them via rename takes effect immediately without reboot.
 *
 * Design & Power Hygiene:
 *   - ZERO extra timers: piggybacks on o65m_core's shared 500 ms foreground timer.
 *   - ZERO polling when idle: auto-renew checks local ELPO header GPS-hour at most
 *     once every 6 hours (after a 90 s post-boot settle delay) and triggers a
 *     ~95 KB HTTPS refresh ONLY when < 24 h remain (or a constellation is missing).
 *   - Primary endpoint: direct upstream CDN (avoids cold-cache relay stalls)
 *       https://download.sxsznb.cn/api/Ephemeris/{gps,bds,gal}
 *     Automatic fallback: edge-cached relay proxy
 *       https://canopus-store-o65m.pages.dev/api/ephemeris/{gps,bds,gal}
 *   - Strict binary validation (size, 72B alignment, 12-segment structure, BD/GAL
 *     header bitmask & XOR, first + tail record 18-word XOR & GPS-hour span, and
 *     freshness) before atomic rename so a bad, truncated, or HTML response can
 *     never overwrite working ephemeris data.
 */

#define EPH_FW_CURL_MAIN            0x60769255u
#define EPH_FW_NUTTX_OPEN           0x60b75ffdu
typedef int (*fn_eph_open_t)(const char *path, int oflags, int mode);
#define EPH_DIR_PATH                "/data/user/gps"
#define EPH_TMP_PATH                "/data/user/gps/.elpo_dl.tmp"
#define EPH_AUTO_CFG_PATH           "/data/canopus/o65m_core_eph_auto"

#define EPH_PRIMARY_BASE_URL        "https://download.sxsznb.cn/api/Ephemeris/"
#define EPH_FALLBACK_BASE_URL       "https://canopus-store-o65m.pages.dev/api/ephemeris/"

#define EPH_CURL_TASK_PRIO          60
#define EPH_CURL_TASK_STACK         16384
#define EPH_FILE_TIMEOUT_TICKS      48u     /* 48 * 500 ms = 24 s per file hard cap */
#define EPH_BOOT_SETTLE_TICKS       180u    /* 90 s after activate before auto-check */
#define EPH_AUTO_CHECK_INTERVAL     43200u  /* 6 h of foreground ticks */
#define EPH_AUTO_FAIL_COOLDOWN      7200u   /* 1 h cooldown after failed auto-sync */
#define EPH_RENEW_THRESHOLD_HOURS   24u     /* auto-renew & overwrite-guard when > 24 h remaining */
#define EPH_LAUNCH_ALL_SKIPPED      1

#define EPH_GPS_EPOCH_UNIX          315964800LL /* 1980-01-06 00:00:00 UTC */
#define EPH_VALID_HOURS             72u         /* AG3335M 12 x 6h segments */
#define EPH_MIN_FILE_BYTES          4032u
#define EPH_MAX_FILE_BYTES          131072u
#define EPH_MIN_GPS_HOUR            350000u     /* ~2019-12 */
#define EPH_MAX_GPS_HOUR            600000u     /* ~2048-06 */

/* Verified NuttX o65m O_* flags (fcntl.h: O_RDONLY=1, O_WRONLY=2, O_CREAT=4, O_TRUNC=0x20) */
#define EPH_O_RDONLY                0x0001
#define EPH_O_WRONLY                0x0002
#define EPH_O_CREAT                 0x0004
#define EPH_O_TRUNC                 0x0020
#define EPH_SEEK_SET                0
#define EPH_SEEK_END                2

enum {
    EPH_ST_IDLE    = 0u,
    EPH_ST_RUNNING = 1u,
    EPH_ST_DONE    = 2u,
    EPH_ST_ERROR   = 3u,
    EPH_ST_CANCEL  = 4u,
};

typedef struct {
    const char *api_slug;
    const char *dst_path;
    const char *backup_path;
    const char *label;
    uint8_t     is_gr;
} eph_target_t;

static const eph_target_t s_eph_targets[3] = {
    { "gps", "/data/user/gps/elpo_G&R.arh", "/data/user/gps/elpo_G&R.arh.bak", "GPS+GLO", 1u },
    { "bds", "/data/user/gps/elpo_BD.arh", "/data/user/gps/elpo_BD.arh.bak",  "北斗",    0u },
    { "gal", "/data/user/gps/elpo_GAL.arh", "/data/user/gps/elpo_GAL.arh.bak", "伽利略",  0u },
};

typedef struct {
    uint8_t  state;
    uint8_t  auto_enabled;
    uint8_t  is_auto_run;
    uint8_t  cur_idx;          /* 0..2 */
    uint8_t  using_fallback;   /* 0 = primary, 1 = fallback */
    uint8_t  ok_count;
    uint8_t  fail_count;
    uint8_t  skipped_count;
    uint8_t  cooldown_ticks;   /* inter-file drain delay */
    int      curl_pid;
    uint32_t file_ticks;
    uint32_t boot_ticks;
    uint32_t auto_check_ticks;
    uint32_t fail_cooldown_ticks;
    uint8_t  local_valid_mask; /* bit0=GR, bit1=BD, bit2=GAL */
    uint8_t  local_valid_count;
    uint8_t  local_min_rem_h;  /* 0..72 */
    char     cur_url[128];
} eph_sync_state_t;

static eph_sync_state_t g_eph;

static uint32_t eph_now_gps_hour(void)
{
    nb_timespec_t ts;
    int64_t diff;
    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    if (canopus_fw_clock_gettime(0u /* CLOCK_REALTIME */, &ts) != 0) {
        return 0u;
    }
    if (ts.tv_sec < (EPH_GPS_EPOCH_UNIX + 1260000000LL)) {
        return 0u; /* clock not yet synced (< ~2019-12) */
    }
    diff = ts.tv_sec - EPH_GPS_EPOCH_UNIX;
    if (diff <= 0 || diff > 4200000000LL) {
        return 0u;
    }
    return ((uint32_t)diff) / 3600u;
}

static uint8_t eph_load_auto_pref(void)
{
    int fd = ((fn_eph_open_t)(uintptr_t)EPH_FW_NUTTX_OPEN)(EPH_AUTO_CFG_PATH, EPH_O_RDONLY, 0);
    char ch = '1';
    if (fd < 0) {
        return 1u; /* default ON */
    }
    if (canopus_fw_read(fd, &ch, 1u) != 1) {
        ch = '1';
    }
    (void)canopus_fw_close(fd);
    return (ch == '0') ? 0u : 1u;
}

static void eph_save_auto_pref(uint8_t enabled)
{
    int fd;
    char ch = enabled ? '1' : '0';
    (void)canopus_fw_mkdir("/data/canopus", 0755u);
    fd = ((fn_eph_open_t)(uintptr_t)EPH_FW_NUTTX_OPEN)(EPH_AUTO_CFG_PATH, EPH_O_WRONLY | EPH_O_CREAT | EPH_O_TRUNC, 0644);
    if (fd >= 0) {
        (void)canopus_fw_write(fd, &ch, 1u);
        (void)canopus_fw_close(fd);
    }
}

static uint32_t eph_popcount32(uint32_t v)
{
    uint32_t c = 0u;
    while (v != 0u) {
        v &= (v - 1u);
        c++;
    }
    return c;
}

static uint8_t eph_check_record_xor(const uint32_t *rec)
{
    uint32_t xor_sum = 0u;
    uint32_t i;
    for (i = 0u; i < 17u; i++) {
        xor_sum ^= rec[i];
    }
    return (xor_sum == rec[17]) ? 1u : 0u;
}

typedef struct {
    uint8_t  rc;        /* 0=ok, 1=open, 2=size, 3=align, 4=read, 5=mask0, 6=hdr_xor,
                           7=nsat_mismatch, 8=rec0_xor, 9=tail_xor, 10=gh0_rng,
                           11=gh_span, 12=not_yet_valid, 13=expired, 14=gr_layout,
                           15=mid_xor, 16=seg_gap */
    uint8_t  rem_h;
    uint32_t fsz;
    uint32_t nsat;
    uint32_t gh0;
    uint32_t gh_tail;
    uint32_t w0;
    uint32_t w1;
    uint32_t w4;
    uint32_t r0w0;
    uint32_t r0w17;
} eph_val_diag_t;

/* Validate an Airoha AG3335M ELPO binary file (header, size/segment alignment,
 * record XOR checksums, optional full 12-segment continuity + every 72B record XOR,
 * and strict [gh0, gh0+72) freshness window). */
static uint8_t eph_validate_file_ex_mode(const char *path, uint8_t is_gr, uint32_t cur_gh,
                                         uint8_t *out_rem_h, eph_val_diag_t *diag,
                                         uint8_t full_check)
{
    int fd;
    int64_t fsz;
    uint32_t fsz_u;
    uint32_t total_recs;
    uint32_t data_recs;
    uint32_t words[36]; /* 144 bytes = 2 x 72B records */
    uint32_t tail_rec[18];
    uint32_t need_bytes = is_gr ? 72u : 144u;
    uint32_t tail_off;
    const uint32_t *rec;
    uint32_t gh0;
    uint32_t gh_tail;

    if (out_rem_h) *out_rem_h = 0u;
    if (diag) gps_memzero(diag, (uint32_t)sizeof(*diag));

    fd = ((fn_eph_open_t)(uintptr_t)EPH_FW_NUTTX_OPEN)(path, EPH_O_RDONLY, 0);
    if (fd < 0) {
        if (diag) diag->rc = 1u;
        return 0u;
    }

    fsz = canopus_fw_lseek(fd, 0, EPH_SEEK_END);
    if (diag && fsz > 0) diag->fsz = (fsz > 0x7FFFFFFFLL) ? 0x7FFFFFFFu : (uint32_t)fsz;
    if (fsz < (int64_t)EPH_MIN_FILE_BYTES || fsz > (int64_t)EPH_MAX_FILE_BYTES) {
        (void)canopus_fw_close(fd);
        if (diag) diag->rc = 2u;
        return 0u;
    }
    fsz_u = (uint32_t)fsz;
    if ((fsz_u % 72u) != 0u) {
        (void)canopus_fw_close(fd);
        if (diag) diag->rc = 3u;
        return 0u;
    }
    total_recs = fsz_u / 72u;
    tail_off = fsz_u - 72u;

    if (canopus_fw_lseek(fd, 0, EPH_SEEK_SET) != 0 ||
        canopus_fw_read(fd, words, need_bytes) != (int)need_bytes ||
        canopus_fw_lseek(fd, (int32_t)tail_off, EPH_SEEK_SET) != (int64_t)tail_off ||
        canopus_fw_read(fd, tail_rec, 72u) != 72) {
        (void)canopus_fw_close(fd);
        if (diag) diag->rc = 4u;
        return 0u;
    }
    if (diag) {
        diag->w0 = words[0];
        diag->w1 = words[1];
        diag->w4 = words[4];
    }

    if (!is_gr) {
        /* 72-byte BD/GAL header: satellite bitmasks at +0x04 (words[1]) and +0x10 (words[4]) */
        uint32_t nsat;
        if ((words[1] | words[4]) == 0u) {
            (void)canopus_fw_close(fd);
            if (diag) diag->rc = 5u;
            return 0u;
        }
        if (!eph_check_record_xor(&words[0])) {
            (void)canopus_fw_close(fd);
            if (diag) diag->rc = 6u;
            return 0u;
        }
        nsat = eph_popcount32(words[1]) + eph_popcount32(words[4]);
        if (diag) diag->nsat = nsat;
        if (total_recs <= 1u || nsat == 0u) {
            (void)canopus_fw_close(fd);
            if (diag) diag->rc = 7u;
            return 0u;
        }
        data_recs = total_recs - 1u;
        if (data_recs != (nsat * 12u)) {
            (void)canopus_fw_close(fd);
            if (diag) diag->rc = 7u;
            return 0u;
        }
        rec = &words[18];
    } else {
        /* Verified AG3335M GPS+GLONASS layout: 12 x 56 x 72 = 48,384 B (672 records) */
        if (total_recs != (12u * 56u)) {
            (void)canopus_fw_close(fd);
            if (diag) diag->rc = 14u;
            return 0u;
        }
        data_recs = total_recs;
        if (diag) diag->nsat = 56u;
        rec = &words[0];
    }

    if (diag) {
        diag->r0w0 = rec[0];
        diag->r0w17 = rec[17];
    }
    if (!eph_check_record_xor(rec)) {
        (void)canopus_fw_close(fd);
        if (diag) diag->rc = 8u;
        return 0u;
    }
    if (!eph_check_record_xor(tail_rec)) {
        (void)canopus_fw_close(fd);
        if (diag) diag->rc = 9u;
        return 0u;
    }

    gh0 = rec[0] & 0x00FFFFFFu;
    gh_tail = tail_rec[0] & 0x00FFFFFFu;
    if (diag) {
        diag->gh0 = gh0;
        diag->gh_tail = gh_tail;
    }
    if (gh0 < EPH_MIN_GPS_HOUR || gh0 > EPH_MAX_GPS_HOUR) {
        (void)canopus_fw_close(fd);
        if (diag) diag->rc = 10u;
        return 0u;
    }
    if (gh_tail < gh0 || gh_tail > gh0 + EPH_VALID_HOURS || (gh_tail - gh0) < 60u) {
        (void)canopus_fw_close(fd);
        if (diag) diag->rc = 11u;
        return 0u;
    }

    if (full_check) {
        uint32_t ri;
        uint32_t seg_mask = 0u;
        uint32_t start_off = is_gr ? 0u : 72u;
        uint32_t cur_rec[18];
        if (canopus_fw_lseek(fd, (int32_t)start_off, EPH_SEEK_SET) != (int64_t)start_off) {
            (void)canopus_fw_close(fd);
            if (diag) diag->rc = 4u;
            return 0u;
        }
        for (ri = 0u; ri < data_recs; ri++) {
            uint32_t rgh, seg;
            if (canopus_fw_read(fd, cur_rec, 72u) != 72) {
                (void)canopus_fw_close(fd);
                if (diag) diag->rc = 4u;
                return 0u;
            }
            if (!eph_check_record_xor(cur_rec)) {
                (void)canopus_fw_close(fd);
                if (diag) diag->rc = (ri == 0u) ? 8u : ((ri + 1u == data_recs) ? 9u : 15u);
                return 0u;
            }
            rgh = cur_rec[0] & 0x00FFFFFFu;
            if (rgh < gh0 || rgh > gh0 + EPH_VALID_HOURS) {
                (void)canopus_fw_close(fd);
                if (diag) diag->rc = 11u;
                return 0u;
            }
            seg = (rgh - gh0) / 6u;
            if (seg > 11u) seg = 11u;
            seg_mask |= (1u << seg);
        }
        if (seg_mask != 0x0FFFu) {
            (void)canopus_fw_close(fd);
            if (diag) diag->rc = 16u;
            return 0u;
        }
    }
    (void)canopus_fw_close(fd);

    if (cur_gh >= EPH_MIN_GPS_HOUR) {
        if (cur_gh < gh0) {
            if (diag) diag->rc = 12u;
            return 0u; /* not yet valid (future start epoch) */
        }
        if (cur_gh >= gh0 + EPH_VALID_HOURS) {
            if (diag) diag->rc = 13u;
            return 0u; /* expired */
        }
        {
            uint32_t rem = gh0 + EPH_VALID_HOURS - cur_gh;
            if (rem > EPH_VALID_HOURS) rem = EPH_VALID_HOURS;
            if (out_rem_h) *out_rem_h = (uint8_t)rem;
            if (diag) diag->rem_h = (uint8_t)rem;
        }
    } else {
        /* System clock not synced yet: structure + XOR are valid */
        if (out_rem_h) *out_rem_h = (uint8_t)EPH_VALID_HOURS;
        if (diag) diag->rem_h = (uint8_t)EPH_VALID_HOURS;
    }
    if (diag) diag->rc = 0u;
    return 1u;
}

static uint8_t eph_validate_file_ex(const char *path, uint8_t is_gr, uint32_t cur_gh,
                                    uint8_t *out_rem_h, eph_val_diag_t *diag)
{
    return eph_validate_file_ex_mode(path, is_gr, cur_gh, out_rem_h, diag, 0u);
}

static uint8_t eph_validate_file(const char *path, uint8_t is_gr, uint32_t cur_gh, uint8_t *out_rem_h)
{
    return eph_validate_file_ex(path, is_gr, cur_gh, out_rem_h, (eph_val_diag_t *)0);
}

/* Distinguish a missing path (NuttX ENOENT) from storage failures. */
static int eph_path_state(const char *path)
{
    int fd = ((fn_eph_open_t)(uintptr_t)EPH_FW_NUTTX_OPEN)(path, EPH_O_RDONLY, 0);
    if (fd < 0) return gps_read_errno16() == 2 ? 0 : -1;
    return canopus_fw_close(fd) == 0 ? 1 : -1;
}

#include "core_eph_commit.h"

static void eph_scan_local_status(void)
{
    uint32_t cur_gh = eph_now_gps_hour();
    uint8_t mask = 0u;
    uint8_t cnt = 0u;
    uint8_t min_rem = (uint8_t)EPH_VALID_HOURS;
    uint8_t i;

    for (i = 0u; i < 3u; i++) {
        uint8_t rem = 0u;
        if (eph_validate_file(s_eph_targets[i].dst_path, s_eph_targets[i].is_gr, cur_gh, &rem)) {
            mask |= (uint8_t)(1u << i);
            cnt++;
            if (rem < min_rem) min_rem = rem;
        }
    }
    g_eph.local_valid_mask = mask;
    g_eph.local_valid_count = cnt;
    g_eph.local_min_rem_h = (cnt > 0u) ? min_rem : 0u;
}

static void eph_diag_dump_snapshot(const char *reason);

static uint8_t eph_should_skip_local(uint8_t idx, eph_val_diag_t *out_diag, uint8_t *out_rem_h)
{
    uint32_t cur_gh;
    uint8_t rem = 0u;
    const eph_target_t *t;

    if (idx >= 3u) return 0u;
    t = &s_eph_targets[idx];
    cur_gh = eph_now_gps_hour();
    gps_memzero(out_diag, (uint32_t)sizeof(*out_diag));
    if (!eph_validate_file_ex(t->dst_path, t->is_gr, cur_gh, &rem, out_diag)) {
        return 0u;
    }
    if (out_rem_h) *out_rem_h = rem;
    /* Keep valid, non-expiring stock ELPO files intact so upstream data with
     * fewer satellites or differing masks cannot overwrite a fuller local set.
     * For BDS with fewer than 32 satellites, still check upstream for recovery. */
    if (rem > EPH_RENEW_THRESHOLD_HOURS && !(idx == 1u && out_diag->nsat < 32u)) {
        char d[192];
        uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "idx=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)idx);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " slug=");
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), t->api_slug);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rem_h=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)rem);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " sz=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), out_diag->fsz);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gh0=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), out_diag->gh0);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " ght=");
        (void)fg_append_u32(d, dp, (uint32_t)sizeof(d), out_diag->gh_tail);
        gps_diag_log_line("EPH_SKIP_VALID", d);
        return 1u;
    }
    return 0u;
}

static int eph_launch_current_file(void)
{
    char *argv_curl[16];
    uint32_t pos = 0u;
    int pid;
    const char *base = g_eph.using_fallback ? EPH_FALLBACK_BASE_URL : EPH_PRIMARY_BASE_URL;

    while (g_eph.cur_idx < 3u) {
        eph_val_diag_t vd;
        uint8_t rem = 0u;
        if (eph_should_skip_local(g_eph.cur_idx, &vd, &rem)) {
            g_eph.skipped_count++;
            g_eph.cur_idx++;
            g_eph.using_fallback = 0u;
            continue;
        }
        break;
    }
    if (g_eph.cur_idx >= 3u) {
        g_eph.curl_pid = -1;
        return EPH_LAUNCH_ALL_SKIPPED;
    }

    (void)canopus_fw_mkdir("/data/user", 0755u);
    (void)canopus_fw_mkdir(EPH_DIR_PATH, 0755u);
    (void)canopus_fw_unlink(EPH_TMP_PATH);

    g_eph.cur_url[0] = '\0';
    pos = fg_append_str(g_eph.cur_url, 0u, (uint32_t)sizeof(g_eph.cur_url), base);
    (void)fg_append_str(g_eph.cur_url, pos, (uint32_t)sizeof(g_eph.cur_url),
                        s_eph_targets[g_eph.cur_idx].api_slug);

    argv_curl[0]  = (char *)(uintptr_t)"-s";
    argv_curl[1]  = (char *)(uintptr_t)"-f";
    argv_curl[2]  = (char *)(uintptr_t)"-L";
    argv_curl[3]  = (char *)(uintptr_t)"--create-dirs";
    argv_curl[4]  = (char *)(uintptr_t)"--connect-timeout";
    argv_curl[5]  = (char *)(uintptr_t)"8";
    argv_curl[6]  = (char *)(uintptr_t)"--max-time";
    argv_curl[7]  = (char *)(uintptr_t)"20";
    argv_curl[8]  = (char *)(uintptr_t)"-o";
    argv_curl[9]  = (char *)(uintptr_t)EPH_TMP_PATH;
    argv_curl[10] = g_eph.cur_url;
    argv_curl[11] = (char *)0;

    pid = ((fn_gps_task_create_t)(uintptr_t)GPS_SYNC_FW_TASK_CREATE)(
        "eph_sync",
        EPH_CURL_TASK_PRIO,
        EPH_CURL_TASK_STACK,
        (fn_gps_task_entry_t)(uintptr_t)EPH_FW_CURL_MAIN,
        argv_curl);
    {
        char d[224];
        uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "idx=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.cur_idx);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " slug=");
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), s_eph_targets[g_eph.cur_idx].api_slug);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " fb=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.using_fallback);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " pid=");
        dp = gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)pid);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " url=");
        (void)fg_append_str(d, dp, (uint32_t)sizeof(d), g_eph.cur_url);
        gps_diag_log_line("EPH_DL_START", d);
    }
    if (pid <= 0) return -1;

    g_eph.curl_pid = pid;
    g_eph.file_ticks = 0u;
    return 0;
}

static void eph_sync_finish(uint8_t final_state)
{
    g_eph.state = final_state;
    g_eph.curl_pid = -1;
    g_eph.file_ticks = 0u;
    g_eph.cooldown_ticks = 0u;
    (void)canopus_fw_unlink(EPH_TMP_PATH);
    eph_scan_local_status();
    {
        uint8_t outcome = eph_classify_finish(g_eph.ok_count, g_eph.skipped_count, g_eph.fail_count);
        const char *res_str = (outcome == EPH_RES_ALL_OK) ? "all_ok"
                            : (outcome == EPH_RES_ALL_SKIP) ? "all_skip"
                            : (outcome == EPH_RES_PARTIAL) ? "partial" : "fail";
        char d[160];
        uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "state=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)final_state);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " res=");
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), res_str);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " ok=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.ok_count);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " fail=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.fail_count);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " skip=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.skipped_count);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " mask=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.local_valid_mask);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rem_h=");
        (void)fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.local_min_rem_h);
        gps_diag_log_line("EPH_FINISH", d);
        eph_diag_dump_snapshot("eph_finish");

        if (final_state == EPH_ST_DONE && outcome == EPH_RES_ALL_OK) {
            g_eph.fail_cooldown_ticks = 0u;
            if (!g_eph.is_auto_run) {
                char sub[48];
                uint32_t p = fg_append_str(sub, 0u, (uint32_t)sizeof(sub), "全部更新 ");
                p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.ok_count);
                p = fg_append_str(sub, p, (uint32_t)sizeof(sub), "/3 · 剩余 ");
                p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.local_min_rem_h);
                (void)fg_append_str(sub, p, (uint32_t)sizeof(sub), "h");
                (void)mvg_show_island("星历已更新", sub, 3000u, 0x34D399u, -1, 0u,
                                      (o65m_mvg_pill_cb_t)0, (void *)0);
            } else {
                (void)mvg_show_island("星历已自动更新", "eSIM/BtNet 直连续期完成",
                                      2400u, 0x34D399u, -1, 0u,
                                      (o65m_mvg_pill_cb_t)0, (void *)0);
            }
        } else if (final_state == EPH_ST_DONE && outcome == EPH_RES_ALL_SKIP) {
            g_eph.fail_cooldown_ticks = 0u;
            if (!g_eph.is_auto_run) {
                char sub[48];
                uint32_t p = fg_append_str(sub, 0u, (uint32_t)sizeof(sub), "已跳过 ");
                p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.skipped_count);
                p = fg_append_str(sub, p, (uint32_t)sizeof(sub), "/3 · 本地余 ");
                p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.local_min_rem_h);
                (void)fg_append_str(sub, p, (uint32_t)sizeof(sub), "h");
                (void)mvg_show_island("本地星历仍有效", sub, 2600u, 0x34D399u, -1, 0u,
                                      (o65m_mvg_pill_cb_t)0, (void *)0);
            }
        } else if (final_state == EPH_ST_DONE && outcome == EPH_RES_PARTIAL) {
            g_eph.fail_cooldown_ticks = 0u;
            if (!g_eph.is_auto_run) {
                char sub[64];
                uint32_t p = fg_append_str(sub, 0u, (uint32_t)sizeof(sub), "成功 ");
                p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.ok_count);
                p = fg_append_str(sub, p, (uint32_t)sizeof(sub), " / 跳过 ");
                p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.skipped_count);
                p = fg_append_str(sub, p, (uint32_t)sizeof(sub), " / 失败 ");
                (void)fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.fail_count);
                (void)mvg_show_island("星历部分完成", sub, 3000u, 0xFBBF24u, -1, 0u,
                                      (o65m_mvg_pill_cb_t)0, (void *)0);
            }
        } else if (final_state == EPH_ST_ERROR || outcome == EPH_RES_FAIL) {
            g_eph.fail_cooldown_ticks = EPH_AUTO_FAIL_COOLDOWN;
            if (!g_eph.is_auto_run) {
                (void)mvg_show_island("星历更新失败", "请检查 eSIM 或蓝牙网络",
                                      3000u, 0xFBBF24u, -1, 0u,
                                      (o65m_mvg_pill_cb_t)0, (void *)0);
            }
        }
    }
    g_eph.skipped_count = 0u;
    g_eph.is_auto_run = 0u;
}

#include "core_eph_control.inc.c"

static void eph_sync_toggle_auto(void)
{
    g_eph.auto_enabled = g_eph.auto_enabled ? 0u : 1u;
    eph_save_auto_pref(g_eph.auto_enabled);
}

static void eph_sync_format_detail(char *buf, uint32_t cap)
{
    uint32_t p = 0u;
    buf[0] = '\0';
    if (g_eph.state == EPH_ST_RUNNING) {
        const char *lbl = (g_eph.cur_idx < 3u) ? s_eph_targets[g_eph.cur_idx].label : "星历";
        p = fg_append_str(buf, p, cap, g_eph.using_fallback ? "备用源下载 " : "直连下载 ");
        p = fg_append_str(buf, p, cap, lbl);
        p = fg_append_str(buf, p, cap, " (");
        p = fg_append_u32(buf, p, cap, (uint32_t)g_eph.cur_idx + 1u);
        (void)fg_append_str(buf, p, cap, "/3)...");
        return;
    }
    if (g_eph.state == EPH_ST_CANCEL) {
        (void)fg_append_str(buf, 0u, cap, "正在停止当前下载...");
        return;
    }
    if (g_eph.state == EPH_ST_ERROR) {
        p = fg_append_str(buf, p, cap, "上次更新失败");
        if (g_eph.local_valid_count > 0u) {
            p = fg_append_str(buf, p, cap, " · 本地余 ");
            p = fg_append_u32(buf, p, cap, (uint32_t)g_eph.local_min_rem_h);
            (void)fg_append_str(buf, p, cap, "h");
        } else {
            (void)fg_append_str(buf, p, cap, " (检查 eSIM/BtNet)");
        }
        return;
    }
    if (g_eph.local_valid_count == 3u) {
        p = fg_append_str(buf, p, cap, "有效 3/3 星座 · 剩余 ");
        p = fg_append_u32(buf, p, cap, (uint32_t)g_eph.local_min_rem_h);
        (void)fg_append_str(buf, p, cap, "h");
    } else if (g_eph.local_valid_count > 0u) {
        p = fg_append_str(buf, p, cap, "部分有效 ");
        p = fg_append_u32(buf, p, cap, (uint32_t)g_eph.local_valid_count);
        p = fg_append_str(buf, p, cap, "/3 · 剩余 ");
        p = fg_append_u32(buf, p, cap, (uint32_t)g_eph.local_min_rem_h);
        (void)fg_append_str(buf, p, cap, "h");
    } else {
        (void)fg_append_str(buf, 0u, cap, "星历已过期 · 点此经 eSIM/BtNet 更新");
    }
}

static void eph_sync_subsys_activate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    g_eph.state = EPH_ST_IDLE;
    g_eph.auto_enabled = eph_load_auto_pref();
    g_eph.is_auto_run = 0u;
    g_eph.cur_idx = 0u;
    g_eph.using_fallback = 0u;
    g_eph.ok_count = 0u;
    g_eph.fail_count = 0u;
    g_eph.skipped_count = 0u;
    g_eph.cooldown_ticks = 0u;
    g_eph.curl_pid = -1;
    g_eph.file_ticks = 0u;
    g_eph.boot_ticks = 0u;
    g_eph.auto_check_ticks = 0u;
    g_eph.fail_cooldown_ticks = 0u;
    for (unsigned i = 0; i < 3u; ++i) {
        const eph_target_t *t = &s_eph_targets[i];
        if (eph_recover(t->dst_path, t->backup_path) != 0)
            gps_diag_log_line("EPH_RECOVER_FAILED", t->api_slug);
    }
    eph_scan_local_status();
    eph_diag_dump_snapshot("activate");
}

static void eph_sync_subsys_tick(const struct canopus_context_v1 *ctx)
{
    int status = 0;
    int reaped;
    (void)ctx;

    if (g_eph.fail_cooldown_ticks > 0u) {
        g_eph.fail_cooldown_ticks--;
    }

    if (g_eph.state == EPH_ST_RUNNING || g_eph.state == EPH_ST_CANCEL) {
        if (g_eph.cooldown_ticks > 0u) {
            g_eph.cooldown_ticks--;
            if (g_eph.cooldown_ticks == 0u) {
                if (g_eph.state == EPH_ST_CANCEL) {
                    eph_sync_finish(EPH_ST_IDLE);
                } else if (g_eph.cur_idx >= 3u) {
                    eph_sync_finish((g_eph.ok_count > 0u ||
                                     (g_eph.skipped_count > 0u && g_eph.fail_count == 0u))
                                        ? EPH_ST_DONE : EPH_ST_ERROR);
                } else {
                    int lrc = eph_launch_current_file();
                    if (lrc > 0) {
                        eph_sync_finish((g_eph.ok_count > 0u ||
                                         (g_eph.skipped_count > 0u && g_eph.fail_count == 0u))
                                            ? EPH_ST_DONE : EPH_ST_ERROR);
                    } else if (lrc < 0) {
                        g_eph.fail_count++;
                        g_eph.cur_idx++;
                        g_eph.using_fallback = 0u;
                        g_eph.cooldown_ticks = 1u;
                    }
                }
            }
            return;
        }

        if (g_eph.curl_pid > 0) {
            reaped = ((fn_gps_waitpid_t)(uintptr_t)GPS_SYNC_FW_WAITPID)(
                g_eph.curl_pid, &status, GPS_SYNC_NUTTX_WNOHANG);
            if (reaped == g_eph.curl_pid) {
                uint8_t valid = 0u;
                g_eph.curl_pid = -1;
                if (g_eph.state == EPH_ST_CANCEL) {
                    eph_sync_finish(EPH_ST_IDLE);
                    return;
                }
                {
                    eph_val_diag_t vd;
                    int rrc = -999;
                    gps_memzero(&vd, (uint32_t)sizeof(vd));
                    vd.rc = 99u;
                    uint8_t kept_local = 0u;
                    if (status == 0 && g_eph.cur_idx < 3u) {
                        uint32_t cur_gh = eph_now_gps_hour();
                        const eph_target_t *target = &s_eph_targets[g_eph.cur_idx];
                        eph_val_diag_t lvd;
                        eph_meta_t local_m, cand_m;
                        uint8_t cand_rem = 0u, local_rem = 0u, lvalid, dec;
                        valid = eph_validate_file_ex_mode(EPH_TMP_PATH, target->is_gr,
                                                          cur_gh, &cand_rem, &vd, 1u);
                        gps_memzero(&lvd, (uint32_t)sizeof(lvd));
                        lvalid = eph_validate_file_ex_mode(target->dst_path, target->is_gr,
                                                           cur_gh, &local_rem, &lvd, 1u);
                        cand_m.valid = valid; cand_m.rem_h = cand_rem; cand_m.rc = vd.rc;
                        cand_m.nsat = vd.nsat; cand_m.gh0 = vd.gh0; cand_m.gh_tail = vd.gh_tail;
                        local_m.valid = lvalid; local_m.rem_h = local_rem; local_m.rc = lvd.rc;
                        local_m.nsat = lvd.nsat; local_m.gh0 = lvd.gh0; local_m.gh_tail = lvd.gh_tail;
                        dec = eph_decide_replace(&local_m, &cand_m, cur_gh);
                        if (dec == EPH_DEC_UPGRADE) {
                            if (lvalid) {
                                char u[160];
                                uint32_t up = fg_append_str(u, 0u, (uint32_t)sizeof(u), "slug=");
                                up = fg_append_str(u, up, (uint32_t)sizeof(u), target->api_slug);
                                up = fg_append_str(u, up, (uint32_t)sizeof(u), " lns=");
                                up = fg_append_u32(u, up, (uint32_t)sizeof(u), lvd.nsat);
                                up = fg_append_str(u, up, (uint32_t)sizeof(u), " cns=");
                                up = fg_append_u32(u, up, (uint32_t)sizeof(u), vd.nsat);
                                up = fg_append_str(u, up, (uint32_t)sizeof(u), " lrem=");
                                up = fg_append_u32(u, up, (uint32_t)sizeof(u), (uint32_t)local_rem);
                                up = fg_append_str(u, up, (uint32_t)sizeof(u), " crem=");
                                (void)fg_append_u32(u, up, (uint32_t)sizeof(u), (uint32_t)cand_rem);
                                gps_diag_log_line("EPH_UPGRADE_BETTER", u);
                            }
                            rrc = eph_publish(target->dst_path, target->backup_path);
                            if (rrc == 0) {
                                g_eph.ok_count++;
                            } else {
                                (void)canopus_fw_unlink(EPH_TMP_PATH);
                                g_eph.fail_count++;
                            }
                        } else if (dec == EPH_DEC_SKIP) {
                            (void)canopus_fw_unlink(EPH_TMP_PATH);
                            g_eph.skipped_count++;
                            kept_local = 1u;
                            valid = 1u;
                            rrc = 1;
                            gps_diag_log_line("EPH_SKIP_VALID", target->api_slug);
                        } else if (dec == EPH_DEC_REJECT_NOT_READY) {
                            (void)canopus_fw_unlink(EPH_TMP_PATH);
                            valid = 0u;
                            gps_diag_log_line("EPH_REJECT_NOT_YET_VALID", target->api_slug);
                        } else {
                            (void)canopus_fw_unlink(EPH_TMP_PATH);
                            if (lvalid) {
                                g_eph.skipped_count++;
                                kept_local = 1u;
                                valid = 1u;
                                rrc = 2;
                                gps_diag_log_line("EPH_REJECT_DOWNGRADE", target->api_slug);
                            } else {
                                valid = 0u;
                            }
                        }
                    } else {
                        vd.fsz = gps_diag_probe_size(EPH_TMP_PATH);
                    }
                    (void)kept_local;
                    {
                        char d[224];
                        uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "idx=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.cur_idx);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " fb=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.using_fallback);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " wst=");
                        dp = gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)status);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " sz=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), vd.fsz);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " vrc=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)vd.rc);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gh0=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), vd.gh0);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " ght=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), vd.gh_tail);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rrc=");
                        (void)gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)rrc);
                        gps_diag_log_line("EPH_DL_DONE", d);
                    }
                }
                if (valid) {
                    g_eph.cur_idx++;
                    g_eph.using_fallback = 0u;
                    g_eph.cooldown_ticks = 1u; /* 500 ms drain before next file */
                } else {
                    (void)canopus_fw_unlink(EPH_TMP_PATH);
                    if (!g_eph.using_fallback) {
                        /* Retry same constellation with direct fallback URL */
                        g_eph.using_fallback = 1u;
                        g_eph.cooldown_ticks = 1u;
                    } else {
                        g_eph.fail_count++;
                        g_eph.cur_idx++;
                        g_eph.using_fallback = 0u;
                        g_eph.cooldown_ticks = 1u;
                    }
                }
            } else if (reaped < 0 && gps_read_errno16() == 10) { /* ECHILD */
                eph_sync_finish(g_eph.state == EPH_ST_CANCEL ? EPH_ST_IDLE : EPH_ST_ERROR);
            } else {
                g_eph.file_ticks++;
                if (g_eph.file_ticks >= EPH_FILE_TIMEOUT_TICKS) {
                    /* curl has --max-time 20; keep waiting politely until reaped,
                     * just cap counter to avoid wrap. */
                    g_eph.file_ticks = EPH_FILE_TIMEOUT_TICKS;
                }
            }
        }
        return;
    }

    /* Idle: background auto-renew check (zero I/O until settle + interval) */
    if (!g_eph.auto_enabled || g_eph.fail_cooldown_ticks > 0u) return;

    if (g_eph.boot_ticks < EPH_BOOT_SETTLE_TICKS) {
        g_eph.boot_ticks++;
        if (g_eph.boot_ticks < EPH_BOOT_SETTLE_TICKS) return;
        /* First check right after 90 s boot settle */
        g_eph.auto_check_ticks = 0u;
    } else {
        g_eph.auto_check_ticks++;
        if (g_eph.auto_check_ticks < EPH_AUTO_CHECK_INTERVAL) return;
        g_eph.auto_check_ticks = 0u;
    }

    eph_scan_local_status();
    if (g_eph.local_valid_count < 3u || g_eph.local_min_rem_h < EPH_RENEW_THRESHOLD_HOURS) {
        eph_sync_start(1u);
    }
}

static void eph_sync_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    int status = 0;
    (void)ctx;
    if (g_eph.curl_pid > 0) {
        /* Wait for curl task to finish before module .text unloads */
        (void)((fn_gps_waitpid_t)(uintptr_t)GPS_SYNC_FW_WAITPID)(g_eph.curl_pid, &status, 0);
        g_eph.curl_pid = -1;
    }
    (void)canopus_fw_unlink(EPH_TMP_PATH);
    g_eph.state = EPH_ST_IDLE;
}


static void eph_diag_dump_snapshot(const char *reason)
{
    uint32_t cur_gh = eph_now_gps_hour();
    uint8_t i;
    char d[256];
    uint32_t dp;

    dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "reason=");
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), reason ? reason : "snap");
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " ver=" O65M_CORE_MODULE_VERSION " cur_gh=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), cur_gh);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " valid_mask=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.local_valid_mask);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rem_h=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.local_min_rem_h);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " auto=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.auto_enabled);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gps_st=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_gps.state);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gps_fr=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), g_gps.rx_frames);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gps_sats=");
    (void)fg_append_u32(d, dp, (uint32_t)sizeof(d), g_gps.last_sats);
    gps_diag_log_line("SNAPSHOT", d);

    /* 1. List all files in /data/user/gps (reveals any stock metadata/config files) */
    gps_diag_dump_dir("GPS_DIR", EPH_DIR_PATH, (const char *)0, 32u);

    /* 2. Deep ELPO binary audit for all 3 constellations */
    for (i = 0u; i < 3u; i++) {
        eph_val_diag_t vd;
        uint8_t rem = 0u;
        uint8_t ok = eph_validate_file_ex(s_eph_targets[i].dst_path, s_eph_targets[i].is_gr,
                                          cur_gh, &rem, &vd);
        dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "slug=");
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), s_eph_targets[i].api_slug);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " ok=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)ok);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rc=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)vd.rc);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " sz=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), vd.fsz);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " nsat=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), vd.nsat);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gh0=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), vd.gh0);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " ght=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), vd.gh_tail);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rem=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)rem);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " w0=");
        dp = gps_diag_append_hex32(d, dp, (uint32_t)sizeof(d), vd.w0);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " w1=");
        dp = gps_diag_append_hex32(d, dp, (uint32_t)sizeof(d), vd.w1);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " w4=");
        (void)gps_diag_append_hex32(d, dp, (uint32_t)sizeof(d), vd.w4);
        gps_diag_log_line("ELPO_AUDIT", d);
    }

    /* 3. Enumerate GPS/GNSS uORB topics in /dev/uorb */
    gps_diag_dump_dir("UORB_GPS", "/dev/uorb", "gps", 16u);
    gps_diag_dump_dir("UORB_GNSS", "/dev/uorb", "gnss", 16u);

    /* 4. Check sibling GPS/AGPS directories if present */
    gps_diag_dump_dir("GPS_SIB", "/data/gps", (const char *)0, 16u);
    gps_diag_dump_dir("GPS_SIB", "/data/log/gps", (const char *)0, 16u);
}
