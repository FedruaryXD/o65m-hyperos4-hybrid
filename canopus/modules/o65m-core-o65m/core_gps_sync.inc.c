/*
 * core_gps_sync.inc.c — On-Demand GPS/GNSS Time Sync Subsystem (o65m_core v1.5.5)
 *
 * Included by o65m_core.c after core_motion_vg.inc.c and core_notify_bridge.inc.c.
 *
 * Design & Power Hygiene:
 *   - ZERO background GPS power draw: /dev/uorb/sensor_gps0 is opened ONLY when
 *     explicitly triggered by the user (Manager UI action row) or IPC
 *     (/tmp/motion_req.txt: `gps_sync=1`), and closed immediately upon sync,
 *     cancel, 90 s hard timeout, or module deactivation.
 *   - Verified o65m 3.110.078 symbols:
 *       * /dev/uorb/sensor_gps0 (struct sensor_gps, orb_metadata @ 0x61212AEC,
 *         o_size = 64 bytes: u64 timestamp, u64 time_utc, 10x float, u32 sats, u32 pad)
 *       * NuttX clock_settime @ 0x605C03D1 (Thumb), clock_gettime @ 0x605C0475 (Thumb)
 *       * nb_timespec_t: { int64_t tv_sec; int32_t tv_nsec; } (12 bytes)
 *   - Auto-detects `time_utc` unit (seconds / ms / us) using pure 32-bit-safe
 *     nb_u64_div10() (zero __aeabi_uldivmod).
 *   - Requires 2 consecutive valid frames in [2026-01-01, 2040-01-01] UTC advancing
 *     within [0, 5] seconds (with sats > 0 or strictly advancing second) before
 *     writing CLOCK_REALTIME, preventing cold-start garbage from corrupting RTC.
 */

#define GPS_SYNC_DEV_PATH          "/dev/uorb/sensor_gps0"
#define GPS_SYNC_FW_CLOCK_SETTIME  0x605c03d1u
#define GPS_SYNC_TIMEOUT_TICKS     180u /* 180 * 500 ms = 90 s hard cap */
#define GPS_SYNC_MAX_DRAIN         8u

#define GPS_SYNC_MIN_EPOCH_SEC     1767225600ULL /* 2026-01-01 00:00:00 UTC */
#define GPS_SYNC_MAX_EPOCH_SEC     2208988800ULL /* 2040-01-01 00:00:00 UTC */
#define GPS_SYNC_MIN_EPOCH_MS      1767225600000ULL
#define GPS_SYNC_MAX_EPOCH_MS      2208988800000ULL
#define GPS_SYNC_MIN_EPOCH_US      1767225600000000ULL
#define GPS_SYNC_MAX_EPOCH_US      2208988800000000ULL

typedef int (*fn_gps_clock_settime_t)(uint32_t clk_id, const void *ts);

/* NuttX 12.x struct sensor_gps (exact 64 bytes = 0x40, matching orb_metadata) */
typedef struct {
    uint64_t timestamp;
    uint64_t time_utc;
    uint32_t latitude_bits;
    uint32_t longitude_bits;
    uint32_t altitude_bits;
    uint32_t altitude_ellipsoid_bits;
    uint32_t eph_bits;
    uint32_t epv_bits;
    uint32_t hdop_bits;
    uint32_t vdop_bits;
    uint32_t ground_speed_bits;
    uint32_t course_bits;
    uint32_t satellites_used;
    uint32_t _pad;
} gps_uorb_sample_t;

enum {
    GPS_ST_IDLE      = 0u,
    GPS_ST_SEARCHING = 1u,
    GPS_ST_OK        = 2u,
    GPS_ST_TIMEOUT   = 3u,
    GPS_ST_CANCELLED = 4u,
    GPS_ST_ERR_OPEN  = 5u,
    GPS_ST_ERR_SET   = 6u,
};

typedef struct {
    int32_t  fd;
    uint8_t  state;
    uint8_t  valid_streak;
    uint16_t elapsed_ticks;
    uint64_t prev_utc_sec;
    uint64_t last_sync_utc;
    int32_t  last_delta_sec;
    uint32_t cur_sats;
    uint32_t last_sats;
    int32_t  last_rc;
    uint32_t rx_frames;
} core_gps_sync_state_t;

static core_gps_sync_state_t g_gps;

static uint64_t gps_normalize_utc(uint64_t raw, uint32_t *out_nsec)
{
    uint32_t rem = 0u;
    if (out_nsec) *out_nsec = 0u;
    if (raw >= GPS_SYNC_MIN_EPOCH_SEC && raw <= GPS_SYNC_MAX_EPOCH_SEC) {
        return raw;
    }
    if (raw >= GPS_SYNC_MIN_EPOCH_MS && raw <= GPS_SYNC_MAX_EPOCH_MS) {
        uint32_t d0 = 0u, d1 = 0u, d2 = 0u;
        uint64_t q = nb_u64_div10(raw, &d0);
        q = nb_u64_div10(q, &d1);
        q = nb_u64_div10(q, &d2);
        if (out_nsec) *out_nsec = (d2 * 100u + d1 * 10u + d0) * 1000000u;
        return q;
    }
    if (raw >= GPS_SYNC_MIN_EPOCH_US && raw <= GPS_SYNC_MAX_EPOCH_US) {
        uint32_t us = 0u, mult = 1u;
        uint64_t q = raw;
        uint32_t i;
        for (i = 0u; i < 6u; i++) {
            q = nb_u64_div10(q, &rem);
            us += rem * mult;
            mult *= 10u;
        }
        if (out_nsec) *out_nsec = us * 1000u;
        return q;
    }
    return 0ULL;
}

static void gps_close_fd(void)
{
    if (g_gps.fd >= 0) {
        (void)canopus_fw_close(g_gps.fd);
        g_gps.fd = -1;
    }
}

static void gps_sync_stop(uint8_t new_state)
{
    gps_close_fd();
    g_gps.state = new_state;
    g_gps.elapsed_ticks = 0u;
    g_gps.valid_streak = 0u;
    g_gps.prev_utc_sec = 0ULL;
}

static uint32_t gps_append_signed_delta(char *dst, uint32_t pos, uint32_t cap, int32_t delta)
{
    if (delta > 0) {
        pos = fg_append_str(dst, pos, cap, "+");
        pos = fg_append_u32(dst, pos, cap, (uint32_t)delta);
    } else if (delta < 0) {
        uint32_t mag = (delta == (-2147483647 - 1)) ? 2147483647u : (uint32_t)(-delta);
        pos = fg_append_str(dst, pos, cap, "-");
        pos = fg_append_u32(dst, pos, cap, mag);
    } else {
        pos = fg_append_str(dst, pos, cap, "0");
    }
    return fg_append_str(dst, pos, cap, "s");
}

static void gps_sync_format_detail(char *buf, uint32_t cap)
{
    uint32_t pos = 0u;
    if (!buf || cap == 0u) return;
    buf[0] = '\0';

    if (g_gps.state == GPS_ST_SEARCHING) {
        uint32_t sec = (uint32_t)g_gps.elapsed_ticks / 2u;
        pos = fg_append_str(buf, pos, cap, "搜星中 ");
        pos = fg_append_u32(buf, pos, cap, sec);
        pos = fg_append_str(buf, pos, cap, "/90s (");
        pos = fg_append_u32(buf, pos, cap, g_gps.cur_sats);
        (void)fg_append_str(buf, pos, cap, "星)");
    } else if (g_gps.state == GPS_ST_OK) {
        pos = fg_append_str(buf, pos, cap, "已校准 偏差");
        pos = gps_append_signed_delta(buf, pos, cap, g_gps.last_delta_sec);
        if (g_gps.last_sats > 0u) {
            pos = fg_append_str(buf, pos, cap, " (");
            pos = fg_append_u32(buf, pos, cap, g_gps.last_sats);
            (void)fg_append_str(buf, pos, cap, "星)");
        }
    } else if (g_gps.state == GPS_ST_TIMEOUT) {
        (void)fg_append_str(buf, pos, cap, "上次超时 请到室外重试");
    } else if (g_gps.state == GPS_ST_CANCELLED) {
        (void)fg_append_str(buf, pos, cap, "已手动停止 点击重新对时");
    } else if (g_gps.state == GPS_ST_ERR_OPEN) {
        (void)fg_append_str(buf, pos, cap, "打开 sensor_gps0 失败");
    } else if (g_gps.state == GPS_ST_ERR_SET) {
        (void)fg_append_str(buf, pos, cap, "写入系统时钟失败");
    } else {
        (void)fg_append_str(buf, pos, cap, "点击搜星校时 (90s超时自动关星)");
    }
}

static int32_t gps_sync_start(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
#ifdef CANOPUS_SUP_NUTTX_OPEN
    mvg_nuttx_open_fn open_fn = (mvg_nuttx_open_fn)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
    if (g_gps.state == GPS_ST_SEARCHING && g_gps.fd >= 0) {
        return 0;
    }
    gps_close_fd();
    g_gps.fd = open_fn(GPS_SYNC_DEV_PATH, MVG_NUTTX_O_RDONLY_NONBLOCK, 0);
    if (g_gps.fd < 0) {
        g_gps.state = GPS_ST_ERR_OPEN;
        g_gps.last_rc = g_gps.fd;
        (void)mvg_show_island("GPS 对时失败", "无法打开 sensor_gps0",
                              2600u, 0xF87171u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
        return -1;
    }
    g_gps.state         = GPS_ST_SEARCHING;
    g_gps.elapsed_ticks = 0u;
    g_gps.valid_streak  = 0u;
    g_gps.prev_utc_sec  = 0ULL;
    g_gps.cur_sats      = 0u;
    g_gps.rx_frames     = 0u;
    (void)mvg_show_island("GPS 搜星对时中", "请在室外等待定位 (90s超时)",
                          2500u, 0x38BDF8u, -1, 0u,
                          (o65m_mvg_pill_cb_t)0, (void *)0);
    return 0;
#else
    g_gps.state = GPS_ST_ERR_OPEN;
    return -1;
#endif
}

static void gps_sync_toggle(const struct canopus_context_v1 *ctx)
{
    if (g_gps.state == GPS_ST_SEARCHING) {
        gps_sync_stop(GPS_ST_CANCELLED);
        (void)mvg_show_island("GPS 对时已停止", "已关闭卫星定位",
                              1800u, 0x94A3B8u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else {
        (void)gps_sync_start(ctx);
    }
}

static void gps_sync_apply_time(uint64_t utc_sec, uint32_t utc_nsec, uint32_t sats)
{
    nb_timespec_t before_ts;
    nb_timespec_t new_ts;
    int rc;
    int64_t diff64;
    int32_t delta32;
    char msg[64];
    uint32_t pos = 0u;

    before_ts.tv_sec = 0;
    before_ts.tv_nsec = 0;
    (void)CALL_FW(fn_clock_gettime_t, FW_NUTTX_CLOCK_GETTIME)(0u, &before_ts);

    new_ts.tv_sec = (int64_t)utc_sec;
    new_ts.tv_nsec = (int32_t)utc_nsec;
    rc = CALL_FW(fn_gps_clock_settime_t, GPS_SYNC_FW_CLOCK_SETTIME)(0u, &new_ts);

    diff64 = (int64_t)utc_sec - before_ts.tv_sec;
    if (diff64 > 2147483647LL) delta32 = 2147483647;
    else if (diff64 < -2147483647LL) delta32 = -2147483647;
    else delta32 = (int32_t)diff64;

    g_gps.last_rc = rc;
    g_gps.last_sats = sats;
    if (rc == 0) {
        g_gps.last_sync_utc = utc_sec;
        g_gps.last_delta_sec = delta32;
        gps_sync_stop(GPS_ST_OK);

        pos = fg_append_str(msg, pos, sizeof(msg), "时钟偏差 ");
        pos = gps_append_signed_delta(msg, pos, sizeof(msg), delta32);
        if (sats > 0u) {
            pos = fg_append_str(msg, pos, sizeof(msg), " · ");
            pos = fg_append_u32(msg, pos, sizeof(msg), sats);
            (void)fg_append_str(msg, pos, sizeof(msg), "颗卫星");
        }
        (void)mvg_show_island("GPS 对时成功", msg,
                              3500u, 0x34D399u, 100, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else {
        gps_sync_stop(GPS_ST_ERR_SET);
        (void)mvg_show_island("GPS 对时失败", "clock_settime 返回错误",
                              2600u, 0xF87171u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    }
}

static void gps_sync_subsys_activate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    g_gps.fd            = -1;
    g_gps.state         = GPS_ST_IDLE;
    g_gps.valid_streak  = 0u;
    g_gps.elapsed_ticks = 0u;
    g_gps.prev_utc_sec  = 0ULL;
    g_gps.cur_sats      = 0u;
    g_gps.rx_frames     = 0u;
}

static void gps_sync_subsys_tick(const struct canopus_context_v1 *ctx)
{
    gps_uorb_sample_t sample;
    uint32_t drained = 0u;

    (void)ctx;
    if (g_gps.state != GPS_ST_SEARCHING || g_gps.fd < 0) return;

    g_gps.elapsed_ticks++;

    while (drained < GPS_SYNC_MAX_DRAIN) {
        int nr = canopus_fw_read(g_gps.fd, &sample, (int)sizeof(sample));
        uint32_t utc_nsec = 0u;
        uint64_t utc_sec;
        if (nr < (int)sizeof(sample)) break;
        drained++;
        g_gps.rx_frames++;
        g_gps.cur_sats = sample.satellites_used;

        utc_sec = gps_normalize_utc(sample.time_utc, &utc_nsec);
        if (utc_sec == 0ULL) continue;

        if (g_gps.valid_streak == 0u) {
            g_gps.prev_utc_sec = utc_sec;
            g_gps.valid_streak = 1u;
        } else if (utc_sec >= g_gps.prev_utc_sec &&
                   utc_sec <= g_gps.prev_utc_sec + 5ULL &&
                   (sample.satellites_used > 0u || utc_sec > g_gps.prev_utc_sec)) {
            gps_sync_apply_time(utc_sec, utc_nsec, sample.satellites_used);
            return;
        } else {
            g_gps.prev_utc_sec = utc_sec;
            g_gps.valid_streak = 1u;
        }
    }

    if (g_gps.elapsed_ticks >= GPS_SYNC_TIMEOUT_TICKS) {
        gps_sync_stop(GPS_ST_TIMEOUT);
        (void)mvg_show_island("GPS 对时超时", "90s 未获取到有效星历，已关星",
                              3000u, 0xFBBF24u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    }
}

static void gps_sync_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    gps_sync_stop(GPS_ST_IDLE);
}
