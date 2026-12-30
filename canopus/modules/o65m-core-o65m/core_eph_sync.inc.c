/*
 * core_eph_sync.inc.c — Safe eSIM / BtNet A-GNSS Ephemeris (AG3335M ELPO)
 *                       Direct Updater & Local Validator (o65m_core v1.5.32)
 *
 * Downloads self-synthesized 72h ELPO binaries (GFZ + WHU SP3 -> Cloudflare R2)
 * via CN reverse proxy (primary) or Cloudflare Pages (fallback) into
 * `/data/user/gps/.elpo_dl.tmp`, runs full per-record XOR + PRN + 6h continuity
 * + freshness validation via `eph_check_fd(..., full=1)`, enforces strict
 * anti-downgrade rules (`eph_decide_replace`), and atomically replaces
 * `/data/user/gps/elpo_{G&R,BD,GAL}.arh` with NuttX EEXIST backup + rollback.
 */

#define EPH_FW_CURL_MAIN            0x60769255u
#define EPH_FW_NUTTX_OPEN           0x60b75ffdu
typedef int (*fn_eph_open_t)(const char *path, int oflags, int mode);
#define EPH_DIR_PATH                "/data/user/gps"
#define EPH_TMP_PATH                "/data/user/gps/.elpo_dl.tmp"
#define EPH_AUTO_CFG_PATH           "/data/canopus/o65m_core_eph_auto_v2"
#define EPH_OPEN(path, flags)       ((fn_eph_open_t)(uintptr_t)EPH_FW_NUTTX_OPEN)(path, flags, 0644)

#define EPH_PRIMARY_BASE_URL        "https://store-cf.luomu-theend.xyz/api/ephemeris/"
#define EPH_FALLBACK_BASE_URL       "https://canopus-store-o65m.pages.dev/api/ephemeris/"

#define EPH_CURL_TASK_PRIO          60
#define EPH_CURL_TASK_STACK         16384
#define EPH_FILE_TIMEOUT_TICKS      48u     /* 48 * 500 ms = discard late results, reap writer before reuse */
#define EPH_BOOT_SETTLE_S           90u     /* 90 s after activate before auto-check */
#define EPH_AUTO_CHECK_INTERVAL_S   21600u  /* 6 h */
#define EPH_AUTO_FAIL_COOLDOWN_S    3600u   /* 1 h cooldown after failed auto-sync */
#define EPH_RENEW_THRESHOLD_HOURS   24u     /* auto-renew when < 24 h remain */
#define EPH_MANUAL_SKIP_HOURS       66u     /* manual tap skips only if already latest cycle */
#define EPH_LAUNCH_ALL_SKIPPED      1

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

enum {
    EPH_ST_IDLE    = 0u,
    EPH_ST_RUNNING = 1u,
    EPH_ST_DONE    = 2u,
    EPH_ST_ERROR   = 3u,
    EPH_ST_CANCEL  = 4u,
};

#include "core_eph_local.h"

static struct {
    uint8_t  state;
    uint8_t  auto_enabled;
    uint8_t  is_auto_run;
    uint8_t  cur_idx;
    uint8_t  using_fallback;
    uint8_t  ok_count;
    uint8_t  fail_count;
    uint8_t  skipped_count;
    uint8_t  cooldown_ticks;
    uint8_t  local_valid_mask;
    uint8_t  local_valid_count;
    uint8_t  local_min_rem_h;
    uint8_t  full;
    uint8_t  clock_ok;
    int      curl_pid;
    uint32_t file_ticks;
    uint32_t check_in_s;
    uint32_t fail_cooldown_s;
    char     cur_url[128];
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
    diff = ts.tv_sec - EPH_GPS_EPOCH_UNIX + 18LL; /* Same GPS-UTC offset as Worker. */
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
        if (eph_inspect(i, cur_gh, &rem, (eph_val_diag_t *)0, full)) {
            mask |= (uint8_t)(1u << i);
            cnt++;
            if (rem < min_rem) min_rem = rem;
        }
    }
    g_eph.full = full;
    g_eph.clock_ok = (cur_gh >= EPH_MIN_GPS_HOUR && cur_gh <= EPH_MAX_GPS_HOUR) ? 1u : 0u;
    g_eph.local_valid_mask = mask;
    g_eph.local_valid_count = cnt;
    g_eph.local_min_rem_h = (cnt > 0u) ? min_rem : 0u;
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
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " full=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), g_eph.full);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gps_st=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_gps.state);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gps_fr=");
    dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), g_gps.rx_frames);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gps_sats=");
    (void)fg_append_u32(d, dp, (uint32_t)sizeof(d), g_gps.last_sats);
    gps_diag_log_line("SNAPSHOT", d);

    gps_diag_dump_dir("GPS_DIR", EPH_DIR_PATH, (const char *)0, 32u);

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

    gps_diag_dump_dir("UORB_GPS", "/dev/uorb", "gps", 16u);
    gps_diag_dump_dir("UORB_GNSS", "/dev/uorb", "gnss", 16u);
    gps_diag_dump_dir("GPS_SIB", "/data/gps", (const char *)0, 16u);
    gps_diag_dump_dir("GPS_SIB", "/data/log/gps", (const char *)0, 16u);
}

static uint8_t eph_should_skip_local(uint8_t idx)
{
    uint32_t cur_gh;
    uint8_t rem = 0u;
    eph_val_diag_t vd;
    uint8_t skip_thresh;

    if (idx >= 3u) return 0u;
    cur_gh = eph_now_gps_hour();
    if (!eph_inspect(idx, cur_gh, &rem, &vd, g_eph.is_auto_run ? 0u : 1u)) {
        return 0u;
    }
    skip_thresh = g_eph.is_auto_run ? EPH_RENEW_THRESHOLD_HOURS : EPH_MANUAL_SKIP_HOURS;
    if (rem > skip_thresh) {
        char d[192];
        uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "idx=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)idx);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " slug=");
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), s_eph_targets[idx].api_slug);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rem_h=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)rem);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " nsat=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), vd.nsat);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gh0=");
        (void)fg_append_u32(d, dp, (uint32_t)sizeof(d), vd.gh0);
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
    const char *base;

    while (g_eph.cur_idx < 3u) {
        if (eph_should_skip_local(g_eph.cur_idx)) {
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

    base = g_eph.using_fallback ? EPH_FALLBACK_BASE_URL : EPH_PRIMARY_BASE_URL;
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
    uint8_t outcome;
    g_eph.state = final_state;
    g_eph.curl_pid = -1;
    g_eph.file_ticks = 0u;
    g_eph.cooldown_ticks = 0u;
    (void)canopus_fw_unlink(EPH_TMP_PATH);
    eph_scan_local_status(1u);
    outcome = eph_classify_finish(g_eph.ok_count, g_eph.skipped_count, g_eph.fail_count);

    {
        char d[160];
        uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "st=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)final_state);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " out=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)outcome);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " ok=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.ok_count);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " skip=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.skipped_count);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " fail=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.fail_count);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " valid=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.local_valid_count);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rem_h=");
        (void)fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.local_min_rem_h);
        gps_diag_log_line("EPH_FINISH", d);
    }

    if (final_state == EPH_ST_DONE && outcome == EPH_RES_ALL_OK) {
        g_eph.fail_cooldown_s = 0u;
        if (!g_eph.is_auto_run) {
            char sub[64];
            uint32_t p = fg_append_str(sub, 0u, (uint32_t)sizeof(sub), "已校验落盘 · 有效 ");
            p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.local_min_rem_h);
            (void)fg_append_str(sub, p, (uint32_t)sizeof(sub), "h");
            (void)mvg_show_island("星历已更新 (3/3)", sub, 3000u, 0x34D399u, -1, 0u,
                                  (o65m_mvg_pill_cb_t)0, (void *)0);
        }
    } else if (final_state == EPH_ST_DONE && outcome == EPH_RES_ALL_SKIP) {
        g_eph.fail_cooldown_s = 0u;
        if (!g_eph.is_auto_run) {
            char sub[64];
            uint32_t p = fg_append_str(sub, 0u, (uint32_t)sizeof(sub), "已是最新 · 剩余 ");
            p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.local_min_rem_h);
            (void)fg_append_str(sub, p, (uint32_t)sizeof(sub), "h");
            (void)mvg_show_island("星历无需更新", sub, 2600u, 0x38BDF8u, -1, 0u,
                                  (o65m_mvg_pill_cb_t)0, (void *)0);
        }
    } else if (final_state == EPH_ST_DONE && outcome == EPH_RES_PARTIAL) {
        if (g_eph.fail_count > 0u) g_eph.fail_cooldown_s = EPH_AUTO_FAIL_COOLDOWN_S;
        if (!g_eph.is_auto_run) {
            char sub[64];
            uint32_t p = fg_append_str(sub, 0u, (uint32_t)sizeof(sub), "更新 ");
            p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.ok_count);
            p = fg_append_str(sub, p, (uint32_t)sizeof(sub), " / 保留 ");
            p = fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.skipped_count);
            p = fg_append_str(sub, p, (uint32_t)sizeof(sub), " / 失败 ");
            (void)fg_append_u32(sub, p, (uint32_t)sizeof(sub), (uint32_t)g_eph.fail_count);
            (void)mvg_show_island("星历部分完成", sub, 3000u, 0xFBBF24u, -1, 0u,
                                  (o65m_mvg_pill_cb_t)0, (void *)0);
        }
    } else if (final_state == EPH_ST_ERROR || (final_state == EPH_ST_DONE && outcome == EPH_RES_FAIL)) {
        g_eph.state = EPH_ST_ERROR;
        g_eph.fail_cooldown_s = EPH_AUTO_FAIL_COOLDOWN_S;
        if (!g_eph.is_auto_run) {
            (void)mvg_show_island("星历更新失败", "请检查 eSIM 或蓝牙网络",
                                  3000u, 0xFBBF24u, -1, 0u,
                                  (o65m_mvg_pill_cb_t)0, (void *)0);
        }
    }

    if (g_eph.ok_count > 0u) {
        eph_diag_dump_snapshot("post_update");
    }
    g_eph.skipped_count = 0u;
    g_eph.is_auto_run = 0u;
}

static void eph_sync_start(uint8_t is_auto)
{
    uint32_t cur_gh;
    int lrc;

    if (g_eph.state == EPH_ST_RUNNING || g_eph.state == EPH_ST_CANCEL || g_eph.curl_pid > 0) {
        return;
    }
    cur_gh = eph_now_gps_hour();
    if (cur_gh < EPH_MIN_GPS_HOUR || cur_gh > EPH_MAX_GPS_HOUR) {
        if (!is_auto) {
            (void)mvg_show_island("请先校准手表时间", "时间无效时禁止写入星历",
                                  2800u, 0xFBBF24u, -1, 0u,
                                  (o65m_mvg_pill_cb_t)0, (void *)0);
        }
        return;
    }

    gps_diag_log_line("EPH_START", is_auto ? "auto=1" : "auto=0");
    g_eph.is_auto_run = is_auto;
    g_eph.cur_idx = 0u;
    g_eph.using_fallback = 0u;
    g_eph.ok_count = 0u;
    g_eph.fail_count = 0u;
    g_eph.skipped_count = 0u;
    g_eph.cooldown_ticks = 0u;
    g_eph.file_ticks = 0u;
    g_eph.curl_pid = -1;

    lrc = eph_launch_current_file();
    if (lrc == 0) {
        g_eph.state = EPH_ST_RUNNING;
        if (!is_auto) {
            (void)mvg_show_island("正在更新星历", "eSIM/BtNet 直连下载 (1/3)",
                                  2400u, 0x38BDF8u, -1, 0u,
                                  (o65m_mvg_pill_cb_t)0, (void *)0);
        }
    } else if (lrc > 0) {
        eph_sync_finish(EPH_ST_DONE);
    } else {
        eph_sync_finish(EPH_ST_ERROR);
    }
}

static void eph_sync_toggle(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    if (g_eph.state == EPH_ST_RUNNING) {
        g_eph.state = EPH_ST_CANCEL;
        return;
    }
    if (g_eph.state == EPH_ST_CANCEL) {
        return;
    }
    eph_sync_start(0u);
}

static void eph_sync_toggle_auto(void)
{
    g_eph.auto_enabled = g_eph.auto_enabled ? 0u : 1u;
    (void)canopus_fw_mkdir("/data/canopus", 0755u);
    if (!g_eph.auto_enabled && g_eph.is_auto_run && g_eph.state == EPH_ST_RUNNING)
        g_eph.state = EPH_ST_CANCEL;
    if (!eph_save_auto_pref(g_eph.auto_enabled)) {
        (void)mvg_show_island("星历设置保存失败", "仅本次运行生效，重启后请复查",
                              3000u, 0xFBBF24u, -1, 0u, (o65m_mvg_pill_cb_t)0, (void *)0);
    }
}

/* The boot/renew interval and the failure guard elapse concurrently.
 * Active download timeouts still run on the 500 ms foreground tick. */
static int eph_auto_due(uint32_t elapsed_s)
{
    g_eph.fail_cooldown_s = elapsed_s < g_eph.fail_cooldown_s
        ? g_eph.fail_cooldown_s - elapsed_s : 0u;
    g_eph.check_in_s = elapsed_s < g_eph.check_in_s ? g_eph.check_in_s - elapsed_s : 0u;
    if (!g_eph.auto_enabled || g_eph.state == EPH_ST_RUNNING || g_eph.state == EPH_ST_CANCEL ||
        g_eph.fail_cooldown_s || g_eph.check_in_s) return 0;
    g_eph.check_in_s = EPH_AUTO_CHECK_INTERVAL_S;
    return 1;
}

static void eph_sync_subsys_tick(const struct canopus_context_v1 *ctx, uint32_t elapsed_s)
{
    int auto_due = eph_auto_due(elapsed_s);
    (void)ctx;
    if (g_eph.state == EPH_ST_RUNNING || g_eph.state == EPH_ST_CANCEL) {
        if (g_eph.curl_pid > 0) {
            int status = 0;
            int reaped = ((fn_gps_waitpid_t)(uintptr_t)GPS_SYNC_FW_WAITPID)(
                g_eph.curl_pid, &status, GPS_SYNC_NUTTX_WNOHANG);
            if (reaped == g_eph.curl_pid) {
                uint8_t advance = 0u;
                g_eph.curl_pid = -1;
                if (g_eph.state == EPH_ST_CANCEL) {
                    eph_sync_finish(EPH_ST_IDLE);
                    return;
                }
                if (g_eph.cur_idx < 3u) {
                    const eph_target_t *target = &s_eph_targets[g_eph.cur_idx];
                    uint32_t cur_gh = eph_now_gps_hour();
                    eph_val_diag_t cvd, lvd;
                    uint8_t crem = 0u, lrem = 0u;
                    uint8_t cvalid = 0u, lvalid = 0u;
                    uint8_t dec = EPH_DEC_INVALID;
                    int rrc = -99;

                    gps_memzero(&cvd, sizeof(cvd));
                    gps_memzero(&lvd, sizeof(lvd));
                    if (status == 0 && g_eph.file_ticks < EPH_FILE_TIMEOUT_TICKS) {
                        cvalid = eph_inspect_path(EPH_TMP_PATH, g_eph.cur_idx, cur_gh, &crem, &cvd, 1u);
                        if (cvalid && cvd.gh0 % 6u) {
                            cvalid = 0u;
                            cvd.rc = 16u;
                        }
                        lvalid = eph_inspect(g_eph.cur_idx, cur_gh, &lrem, &lvd, 1u);
                        {
                            eph_meta_t lm = { lvalid, lrem, lvd.rc, lvd.nsat, lvd.gh0, lvd.gh_tail };
                            eph_meta_t cm = { cvalid, crem, cvd.rc, cvd.nsat, cvd.gh0, cvd.gh_tail };
                            dec = eph_decide_replace(&lm, &cm, cur_gh);
                        }
                        if (dec == EPH_DEC_UPGRADE) {
                            rrc = eph_publish(EPH_TMP_PATH, target->live, target->swap);
                            if (rrc == 0) {
                                g_eph.ok_count++;
                                advance = 1u;
                            } else {
                                (void)canopus_fw_unlink(EPH_TMP_PATH);
                            }
                        } else if (dec == EPH_DEC_SKIP || (dec == EPH_DEC_REJECT_DOWNGRADE && cvalid && lvalid)) {
                            (void)canopus_fw_unlink(EPH_TMP_PATH);
                            g_eph.skipped_count++;
                            rrc = 2;
                            advance = 1u;
                            gps_diag_log_line(dec == EPH_DEC_SKIP ? "EPH_KEEP_SAME" : "EPH_REJECT_DOWNGRADE",
                                              target->api_slug);
                        } else {
                            (void)canopus_fw_unlink(EPH_TMP_PATH);
                            if (dec == EPH_DEC_REJECT_NOT_READY) {
                                gps_diag_log_line("EPH_REJECT_NOT_YET_VALID", target->api_slug);
                            }
                        }
                    } else {
                        cvd.fsz = gps_diag_probe_size(EPH_TMP_PATH);
                    }
                    {
                        char d[240];
                        uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "idx=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.cur_idx);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " fb=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_eph.using_fallback);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " wst=");
                        dp = gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)status);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " sz=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), cvd.fsz);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " vrc=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)cvd.rc);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " nsat=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), cvd.nsat);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " gh0=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), cvd.gh0);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " dec=");
                        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)dec);
                        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rrc=");
                        (void)gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)rrc);
                        gps_diag_log_line("EPH_DL_DONE", d);
                    }
                }
                if (advance) {
                    g_eph.cur_idx++;
                    g_eph.using_fallback = 0u;
                    g_eph.cooldown_ticks = 1u;
                } else {
                    (void)canopus_fw_unlink(EPH_TMP_PATH);
                    if (!g_eph.using_fallback) {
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
            } else if (g_eph.file_ticks < EPH_FILE_TIMEOUT_TICKS) {
                g_eph.file_ticks++;
            }
            return;
        }

        if (g_eph.state == EPH_ST_CANCEL) {
            eph_sync_finish(EPH_ST_IDLE);
            return;
        }
        if (g_eph.cooldown_ticks > 0u) {
            g_eph.cooldown_ticks--;
            return;
        }
        if (g_eph.cur_idx >= 3u) {
            eph_sync_finish(EPH_ST_DONE);
            return;
        }
        {
            int lrc = eph_launch_current_file();
            if (lrc > 0) {
                eph_sync_finish(EPH_ST_DONE);
            } else if (lrc < 0) {
                if (!g_eph.using_fallback) {
                    g_eph.using_fallback = 1u;
                    g_eph.cooldown_ticks = 1u;
                } else {
                    g_eph.fail_count++;
                    g_eph.cur_idx++;
                    g_eph.using_fallback = 0u;
                    g_eph.cooldown_ticks = 1u;
                }
            }
        }
        return;
    }

    if (!auto_due) return;
    eph_scan_local_status(0u);
    if (g_eph.clock_ok &&
        (g_eph.local_valid_count < 3u || g_eph.local_min_rem_h < EPH_RENEW_THRESHOLD_HOURS)) {
        eph_sync_start(1u);
    }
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
    if (!g_eph.clock_ok) {
        (void)fg_append_str(buf, 0u, cap, "请先校准时间");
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
        p = fg_append_str(buf, p, cap, "有效 3/3 · 最短 ");
        p = fg_append_u32(buf, p, cap, (uint32_t)g_eph.local_min_rem_h);
        (void)fg_append_str(buf, p, cap, "h");
    } else if (g_eph.local_valid_count > 0u) {
        p = fg_append_str(buf, p, cap, "部分有效 ");
        p = fg_append_u32(buf, p, cap, (uint32_t)g_eph.local_valid_count);
        p = fg_append_str(buf, p, cap, "/3 · 最短 ");
        p = fg_append_u32(buf, p, cap, (uint32_t)g_eph.local_min_rem_h);
        (void)fg_append_str(buf, p, cap, "h");
    } else {
        (void)fg_append_str(buf, 0u, cap, "星历已过期 · 点此经 eSIM/BtNet 更新");
    }
}

static void eph_sync_subsys_activate(const struct canopus_context_v1 *ctx)
{
    uint8_t i;
    (void)ctx;
    (void)canopus_fw_mkdir("/data/canopus", 0755u);
    g_eph.state = EPH_ST_IDLE;
    g_eph.curl_pid = -1;
    g_eph.check_in_s = EPH_BOOT_SETTLE_S;
    g_eph.fail_cooldown_s = 0u;
    uint32_t now = eph_now_gps_hour();
    for (i = 0u; i < 3u; i++) eph_recover_target(i, now);
    g_eph.auto_enabled = eph_load_auto_pref();
    eph_scan_local_status(0u);
    eph_diag_dump_snapshot("activate");
}

static void eph_sync_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    int status = 0;
    (void)ctx;
    if (g_eph.curl_pid > 0) {
        (void)((fn_gps_waitpid_t)(uintptr_t)GPS_SYNC_FW_WAITPID)(g_eph.curl_pid, &status, 0);
        g_eph.curl_pid = -1;
    }
    (void)canopus_fw_unlink(EPH_TMP_PATH);
    g_eph.state = EPH_ST_IDLE;
}
