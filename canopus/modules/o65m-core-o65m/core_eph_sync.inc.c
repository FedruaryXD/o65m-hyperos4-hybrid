/* AG3335M ELPO: stock firmware owns /data/user/gps. No network writer,
 * automatic restore, temporary-file cleanup or timer in this module. */
#define EPH_FW_NUTTX_OPEN           0x60b75ffdu
typedef int (*fn_eph_open_t)(const char *path, int oflags, int mode);
#define EPH_DIR_PATH                "/data/user/gps"

#define EPH_AUTO_CFG_PATH "/data/canopus/o65m_core_eph_auto"
#define EPH_OPEN(path, flags) ((fn_eph_open_t)(uintptr_t)EPH_FW_NUTTX_OPEN)(path, flags, 0644)
#define EPH_GPS_EPOCH_UNIX          315964800LL /* 1980-01-06 00:00:00 UTC */
#define EPH_VALID_HOURS             72u         /* AG3335M 12 x 6h segments */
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

#include "core_eph_local.h"

static struct {
    uint8_t local_valid_mask, local_valid_count, local_min_rem_h;
    uint8_t full, clock_ok;
} g_eph;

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

static void eph_scan_local_status(uint8_t full)
{
    uint32_t cur_gh = eph_now_gps_hour();
    uint8_t mask = 0u;
    uint8_t cnt = 0u;
    uint8_t min_rem = (uint8_t)EPH_VALID_HOURS;
    uint8_t i;

    for (i = 0u; i < 3u; i++) {
        uint8_t rem = 0u;
        if (eph_inspect(i, cur_gh, &rem, 0, full)) {
            mask |= (uint8_t)(1u << i);
            cnt++;
            if (rem < min_rem) min_rem = rem;
        }
    }
    g_eph.full = full;
    g_eph.clock_ok = cur_gh >= EPH_MIN_GPS_HOUR && cur_gh <= EPH_MAX_GPS_HOUR;
    g_eph.local_valid_mask = mask;
    g_eph.local_valid_count = cnt;
    g_eph.local_min_rem_h = (cnt > 0u) ? min_rem : 0u;
}

static void eph_sync_format_detail(char *buf, uint32_t cap)
{
    uint32_t p = 0;
    if (!g_eph.clock_ok || !g_eph.local_valid_count) {
        (void)fg_append_str(buf, 0u, cap, !g_eph.clock_ok ? "请先校准时间" : "请同步小米运动健康");
        return;
    }
    p = fg_append_str(buf, p, cap, g_eph.full ? "校验 " : "初检 ");
    p = fg_append_u32(buf, p, cap, g_eph.local_valid_count);
    p = fg_append_str(buf, p, cap, "/3 · 最短 ");
    p = fg_append_u32(buf, p, cap, g_eph.local_min_rem_h);
    (void)fg_append_str(buf, p, cap, "h");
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
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " auto=0 readonly=1 full=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), g_eph.full);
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
        uint8_t ok = eph_inspect(i, cur_gh, &rem, &vd, g_eph.full);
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

static void eph_sync_subsys_activate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    (void)canopus_fw_mkdir("/data/canopus", 0755u);
    if (!eph_disable_legacy_auto()) gps_diag_log_line("EPH_PREF_ERROR", "readonly=1");
    eph_scan_local_status(0u);
    eph_diag_dump_snapshot("activate");
}
