/*
 * core_gps_sync.inc.c — On-Demand GPS/GNSS + Aliyun NTP Fallback Time Sync
 *                       Subsystem (o65m_core v1.5.6)
 *
 * Included by o65m_core.c after core_motion_vg.inc.c and core_notify_bridge.inc.c.
 *
 * Design & Power Hygiene:
 *   - ZERO background GPS or network activity: /dev/uorb/sensor_gps0 is opened
 *     ONLY when explicitly triggered by the user (Manager UI action row) and
 *     closed immediately upon sync, cancel, 30 s hard timeout, or deactivation.
 *   - Automatic Aliyun NTP fallback (`ntp.aliyun.com`, UDP/123):
 *       * Automatically triggered whenever GPS 30 s search times out (e.g.
 *         indoors / poor sky view) OR /dev/uorb/sensor_gps0 fails to open.
 *       * Also directly triggerable from the Manager UI ("阿里云 NTP 网络对时")
 *         for instant indoor sync without waiting 30 s.
 *       * Runs entirely inside a low-priority NuttX background task
 *         (`task_create`, prio = 60, stack = 8192) so LVGL / UI thread NEVER
 *         blocks on socket I/O. UI thread reaps the task via `waitpid(WNOHANG)`
 *         and applies `clock_settime` + Super Island feedback on the 500 ms tick.
 *       * Pure-C UDP DNS A-record resolver (Aliyun Public DNS 223.5.5.5 /
 *         223.6.6.6) resolves `ntp.aliyun.com` using already-verified BSD socket
 *         veneers (`canopus_fw_socket`/`setsockopt`/`connect`/`send`/`recv`/
 *         `close`), with built-in Aliyun NTP Anycast IP (`203.107.6.88` and
 *         `120.25.115.20`) fallback if DNS is unavailable.
 *   - Verified o65m 3.110.078 symbols:
 *       * /dev/uorb/sensor_gps0 (struct sensor_gps, orb_metadata @ 0x61212AEC,
 *         o_size = 64 bytes: u64 timestamp, u64 time_utc, 10x float, u32 sats, u32 pad)
 *       * NuttX clock_settime @ 0x605C03D1 (Thumb), clock_gettime @ 0x605C0475 (Thumb)
 *       * NuttX task_create   @ 0x605C8811 (Thumb), waitpid       @ 0x605C569D (Thumb)
 *       * NuttX BSD sockets via canopus_veneer.h (socket/connect/send/recv/setsockopt/close)
 *       * nb_timespec_t: { int64_t tv_sec; int32_t tv_nsec; } (12 bytes)
 *   - Zero __aeabi_uldivmod (pure nb_u64_div10 & 64-bit mul+shift for NTP frac).
 */

#define GPS_SYNC_DEV_PATH          "/dev/uorb/sensor_gps0"
#define GPS_SYNC_ALT_DEV_PATH      "/dev/uorb/gnss_info0"
#define GPS_SYNC_FW_CLOCK_SETTIME  0x605c03d1u
#define GPS_SYNC_FW_TASK_CREATE    0x605c8811u
#define GPS_SYNC_FW_WAITPID        0x605c569du
#define GPS_SYNC_NUTTX_WNOHANG     1

#define GPS_SYNC_TIMEOUT_TICKS     60u  /* 60 * 500 ms = 30 s GPS hard cap */
#define GPS_NTP_TIMEOUT_TICKS      36u  /* 36 * 500 ms = 18 s NTP UI hard cap */
#define GPS_SYNC_MAX_DRAIN         8u

#define GPS_SYNC_MIN_EPOCH_SEC     1767225600ULL /* 2026-01-01 00:00:00 UTC */
#define GPS_SYNC_MAX_EPOCH_SEC     2208988800ULL /* 2040-01-01 00:00:00 UTC */
#define GPS_SYNC_MIN_EPOCH_MS      1767225600000ULL
#define GPS_SYNC_MAX_EPOCH_MS      2208988800000ULL
#define GPS_SYNC_MIN_EPOCH_US      1767225600000000ULL
#define GPS_SYNC_MAX_EPOCH_US      2208988800000000ULL

/* NTP epoch offset: 1900-01-01 -> 1970-01-01 = 2208988800 s */
#define GPS_NTP_EPOCH_OFFSET       2208988800ULL

/* Verified NuttX o65m BSD socket constants (vela_ap.bin psock_setsockopt @ 0x60B559FA) */
#define GPS_NUTTX_AF_INET          2
#define GPS_NUTTX_SOCK_DGRAM       2
#define GPS_NUTTX_SOL_SOCKET       1
#define GPS_NUTTX_SO_RCVTIMEO      10
#define GPS_NUTTX_SO_SNDTIMEO      14

#define GPS_NTP_PORT               123u
#define GPS_DNS_PORT               53u
#define GPS_NTP_SOCK_TIMEOUT_SEC   2
#define GPS_NTP_TASK_PRIO          60
#define GPS_NTP_TASK_STACK         8192

typedef int (*fn_gps_clock_settime_t)(uint32_t clk_id, const void *ts);
typedef int (*fn_gps_task_entry_t)(int argc, char *argv[]);
typedef int (*fn_gps_task_create_t)(const char *name, int priority, int stack_size,
                                    fn_gps_task_entry_t entry, char *const argv[]);
typedef int (*fn_gps_waitpid_t)(int pid, int *stat_loc, int options);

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

typedef struct {
    uint16_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint8_t  sin_zero[8];
} gps_sockaddr_in_t;

typedef struct {
    int64_t tv_sec;
    int64_t tv_usec;
} gps_nuttx_timeval_t;

enum {
    GPS_ST_IDLE        = 0u,
    GPS_ST_SEARCHING   = 1u,
    GPS_ST_OK          = 2u,
    GPS_ST_TIMEOUT     = 3u,
    GPS_ST_CANCELLED   = 4u,
    GPS_ST_ERR_OPEN    = 5u,
    GPS_ST_ERR_SET     = 6u,
    GPS_ST_NTP_SYNCING = 7u,
    GPS_ST_ERR_NTP     = 8u,
};

enum {
    GPS_SRC_NONE = 0u,
    GPS_SRC_GPS  = 1u,
    GPS_SRC_NTP  = 2u,
};

enum {
    NTP_STEP_SKIP    = 0u,
    NTP_STEP_OK      = 1u,
    NTP_STEP_SOCKET  = 2u,
    NTP_STEP_CONNECT = 3u,
    NTP_STEP_SEND    = 4u,
    NTP_STEP_RECV    = 5u,
    NTP_STEP_PARSE   = 6u,
};

typedef struct {
    volatile uint8_t  done;
    volatile uint8_t  ok;
    volatile uint8_t  cancel_req;
    volatile uint8_t  err_stage; /* 1=socket, 2=all servers failed */
    uint64_t          utc_sec;
    uint32_t          utc_nsec;
    uint32_t          used_ip_be;
    uint8_t           dns_step[2];
    int16_t           dns_err[2];
    uint32_t          dns_resolved_ip_be;
    uint8_t           ntp_count;
    uint32_t          ntp_cand_ip_be[3];
    uint8_t           ntp_step[3];
    int16_t           ntp_err[3];
    int32_t           ntp_rx_bytes[3];
} gps_ntp_worker_res_t;

typedef struct {
    int32_t  fd;
    int32_t  ntp_pid;
    uint8_t  state;
    uint8_t  valid_streak;
    uint8_t  last_source;
    uint8_t  ntp_from_fallback;
    uint8_t  alt_gnss_present;
    uint16_t elapsed_ticks;
    uint64_t prev_utc_sec;
    uint64_t last_sync_utc;
    int32_t  last_delta_sec;
    uint32_t cur_sats;
    uint32_t last_sats;
    int32_t  last_rc;
    uint32_t rx_frames;
    uint32_t last_logged_sats;
} core_gps_sync_state_t;

static core_gps_sync_state_t g_gps;
static gps_ntp_worker_res_t  g_ntp_res;

static void gps_memzero(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static uint16_t gps_htons(uint16_t v)
{
    return (uint16_t)(((v & 0x00FFu) << 8) | ((v & 0xFF00u) >> 8));
}

static uint32_t gps_ipv4_be(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    /* Little-endian ARM Cortex-M33: network byte order places a at byte 0 */
    return ((uint32_t)a) | ((uint32_t)b << 8) | ((uint32_t)c << 16) | ((uint32_t)d << 24);
}

static uint32_t gps_read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           ((uint32_t)p[3]);
}

static uint16_t gps_read_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

/* --------------------------------------------------------------------------
 * Pure-C UDP DNS A-record query for `ntp.aliyun.com` + SNTPv4 client
 * Runs exclusively in the background NuttX worker task (never on UI thread).
 * -------------------------------------------------------------------------- */
static int16_t gps_read_errno16(void)
{
    int *ep = canopus_fw_errno_location();
    int v = ep ? *ep : 0;
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

static uint32_t gps_diag_append_ipv4(char *dst, uint32_t pos, uint32_t cap, uint32_t ip_be)
{
    pos = fg_append_u32(dst, pos, cap, (ip_be >> 0) & 0xFFu);
    pos = fg_append_str(dst, pos, cap, ".");
    pos = fg_append_u32(dst, pos, cap, (ip_be >> 8) & 0xFFu);
    pos = fg_append_str(dst, pos, cap, ".");
    pos = fg_append_u32(dst, pos, cap, (ip_be >> 16) & 0xFFu);
    pos = fg_append_str(dst, pos, cap, ".");
    return fg_append_u32(dst, pos, cap, (ip_be >> 24) & 0xFFu);
}

static const char *gps_ntp_step_name(uint8_t step)
{
    switch (step) {
    case NTP_STEP_OK:      return "ok";
    case NTP_STEP_SOCKET:  return "socket";
    case NTP_STEP_CONNECT: return "connect";
    case NTP_STEP_SEND:    return "send";
    case NTP_STEP_RECV:    return "recv";
    case NTP_STEP_PARSE:   return "parse";
    default:               return "skip";
    }
}

static void gps_diag_log_ntp_details(void)
{
    char d[192];
    uint32_t dp, i;
    uint8_t n = g_ntp_res.ntp_count;
    if (n > 3u) n = 3u;

    dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "s0=");
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), gps_ntp_step_name(g_ntp_res.dns_step[0]));
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " e0=");
    dp = gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)g_ntp_res.dns_err[0]);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " s1=");
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), gps_ntp_step_name(g_ntp_res.dns_step[1]));
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " e1=");
    dp = gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)g_ntp_res.dns_err[1]);
    dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " res=");
    (void)gps_diag_append_ipv4(d, dp, (uint32_t)sizeof(d), g_ntp_res.dns_resolved_ip_be);
    gps_diag_log_line("NTP_DNS", d);

    for (i = 0u; i < n; i++) {
        dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "i=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), i);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " ip=");
        dp = gps_diag_append_ipv4(d, dp, (uint32_t)sizeof(d), g_ntp_res.ntp_cand_ip_be[i]);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " step=");
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), gps_ntp_step_name(g_ntp_res.ntp_step[i]));
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " errno=");
        dp = gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)g_ntp_res.ntp_err[i]);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rx=");
        (void)gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), g_ntp_res.ntp_rx_bytes[i]);
        gps_diag_log_line("NTP_TRY", d);
    }
}

static int gps_udp_open_connected(uint32_t ip_be, uint16_t port, int timeout_sec,
                                  uint8_t *out_step, int16_t *out_err)
{
    int sock;
    gps_nuttx_timeval_t tv;
    gps_sockaddr_in_t sa;

    sock = canopus_fw_socket(GPS_NUTTX_AF_INET, GPS_NUTTX_SOCK_DGRAM, 0);
    if (sock < 0) {
        if (out_step) *out_step = NTP_STEP_SOCKET;
        if (out_err)  *out_err  = gps_read_errno16();
        return -1;
    }

    tv.tv_sec = (int64_t)timeout_sec;
    tv.tv_usec = 0;
    (void)canopus_fw_setsockopt(sock, GPS_NUTTX_SOL_SOCKET, GPS_NUTTX_SO_RCVTIMEO,
                                &tv, (uint32_t)sizeof(tv));
    (void)canopus_fw_setsockopt(sock, GPS_NUTTX_SOL_SOCKET, GPS_NUTTX_SO_SNDTIMEO,
                                &tv, (uint32_t)sizeof(tv));

    gps_memzero(&sa, (uint32_t)sizeof(sa));
    sa.sin_family = (uint16_t)GPS_NUTTX_AF_INET;
    sa.sin_port   = gps_htons(port);
    sa.sin_addr   = ip_be;

    if (canopus_fw_connect(sock, &sa, (uint32_t)sizeof(sa)) < 0) {
        if (out_step) *out_step = NTP_STEP_CONNECT;
        if (out_err)  *out_err  = gps_read_errno16();
        (void)canopus_fw_close(sock);
        return -1;
    }
    return sock;
}

static uint32_t gps_dns_skip_name(const uint8_t *buf, uint32_t len, uint32_t off)
{
    uint32_t guard = 0u;
    while (off < len && guard < 64u) {
        uint8_t lab = buf[off];
        if (lab == 0u) {
            return off + 1u;
        }
        if ((lab & 0xC0u) == 0xC0u) {
            return (off + 2u <= len) ? (off + 2u) : len;
        }
        off += 1u + (uint32_t)lab;
        guard++;
    }
    return len;
}

static uint32_t gps_dns_parse_a_reply(const uint8_t *rsp, uint32_t len, uint16_t tx_id)
{
    uint16_t id, flags, qdcount, ancount, i;
    uint32_t off;

    if (!rsp || len < 12u) return 0u;
    id      = gps_read_be16(rsp + 0);
    flags   = gps_read_be16(rsp + 2);
    qdcount = gps_read_be16(rsp + 4);
    ancount = gps_read_be16(rsp + 6);

    if (id != tx_id) return 0u;
    if ((flags & 0x8000u) == 0u) return 0u; /* QR must be response */
    if ((flags & 0x000Fu) != 0u) return 0u; /* RCODE must be NOERROR */
    if (ancount == 0u) return 0u;

    off = 12u;
    for (i = 0u; i < qdcount; i++) {
        off = gps_dns_skip_name(rsp, len, off);
        if (off + 4u > len) return 0u;
        off += 4u; /* QTYPE + QCLASS */
    }

    for (i = 0u; i < ancount; i++) {
        uint16_t rtype, rclass, rdlen;
        off = gps_dns_skip_name(rsp, len, off);
        if (off + 10u > len) return 0u;
        rtype  = gps_read_be16(rsp + off + 0);
        rclass = gps_read_be16(rsp + off + 2);
        rdlen  = gps_read_be16(rsp + off + 8);
        off += 10u;
        if (off + (uint32_t)rdlen > len) return 0u;
        if (rtype == 1u && rclass == 1u && rdlen == 4u) {
            return gps_ipv4_be(rsp[off + 0], rsp[off + 1], rsp[off + 2], rsp[off + 3]);
        }
        off += (uint32_t)rdlen;
    }
    return 0u;
}

static uint32_t gps_dns_resolve_aliyun_ntp(uint32_t dns_ip_be, uint8_t *out_step, int16_t *out_err)
{
    /* Standard DNS A-record query for "ntp.aliyun.com" (32 bytes) */
    static const uint8_t k_dns_req[32] = {
        0x4Fu, 0x36u, /* ID = 0x4F36 */
        0x01u, 0x00u, /* Flags: standard query, RD=1 */
        0x00u, 0x01u, /* QDCOUNT = 1 */
        0x00u, 0x00u, /* ANCOUNT = 0 */
        0x00u, 0x00u, /* NSCOUNT = 0 */
        0x00u, 0x00u, /* ARCOUNT = 0 */
        3u, 'n', 't', 'p',
        6u, 'a', 'l', 'i', 'y', 'u', 'n',
        3u, 'c', 'o', 'm',
        0u,
        0x00u, 0x01u, /* QTYPE = A */
        0x00u, 0x01u  /* QCLASS = IN */
    };
    uint8_t rsp[256];
    uint32_t ip;
    int sock, nr;

    if (out_step) *out_step = NTP_STEP_SKIP;
    if (out_err)  *out_err  = 0;
    if (g_ntp_res.cancel_req) return 0u;
    sock = gps_udp_open_connected(dns_ip_be, GPS_DNS_PORT, GPS_NTP_SOCK_TIMEOUT_SEC, out_step, out_err);
    if (sock < 0) return 0u;

    if (canopus_fw_send(sock, k_dns_req, (uint32_t)sizeof(k_dns_req), 0) != (int)sizeof(k_dns_req)) {
        if (out_step) *out_step = NTP_STEP_SEND;
        if (out_err)  *out_err  = gps_read_errno16();
        (void)canopus_fw_close(sock);
        return 0u;
    }
    nr = canopus_fw_recv(sock, rsp, (uint32_t)sizeof(rsp), 0);
    if (nr < 12) {
        if (out_step) *out_step = NTP_STEP_RECV;
        if (out_err)  *out_err  = (nr < 0) ? gps_read_errno16() : (int16_t)0;
        (void)canopus_fw_close(sock);
        return 0u;
    }
    (void)canopus_fw_close(sock);

    ip = gps_dns_parse_a_reply(rsp, (uint32_t)nr, 0x4F36u);
    if (ip == 0u) {
        if (out_step) *out_step = NTP_STEP_PARSE;
        return 0u;
    }
    if (out_step) *out_step = NTP_STEP_OK;
    return ip;
}

static int gps_sntp_parse_reply(const uint8_t *rsp, uint32_t len,
                                uint64_t *out_sec, uint32_t *out_nsec)
{
    uint8_t mode, stratum;
    uint32_t ntp_sec, ntp_frac;
    uint64_t ntp_sec64, utc_sec;

    if (!rsp || len < 48u) return -1;
    mode    = rsp[0] & 0x07u;
    stratum = rsp[1];
    if (mode != 4u) return -1;               /* Must be NTP Server reply */
    if (stratum == 0u || stratum > 15u) return -1; /* Reject KoD / unsynced */

    ntp_sec  = gps_read_be32(rsp + 40);
    ntp_frac = gps_read_be32(rsp + 44);
    if (ntp_sec == 0u) return -1;

    /* Handle NTP Era 0 (up to 2036) and Era 1 (2036..2104) */
    ntp_sec64 = (ntp_sec < 0x80000000u)
                    ? ((uint64_t)ntp_sec + 4294967296ULL)
                    : (uint64_t)ntp_sec;
    if (ntp_sec64 < GPS_NTP_EPOCH_OFFSET) return -1;
    utc_sec = ntp_sec64 - GPS_NTP_EPOCH_OFFSET;

    if (utc_sec < GPS_SYNC_MIN_EPOCH_SEC || utc_sec > GPS_SYNC_MAX_EPOCH_SEC) {
        return -1;
    }
    if (out_sec)  *out_sec  = utc_sec;
    /* Pure 64-bit mul + right-shift: zero __aeabi_uldivmod */
    if (out_nsec) *out_nsec = (uint32_t)(((uint64_t)ntp_frac * 1000000000ULL) >> 32);
    return 0;
}

static int gps_sntp_query_ip(uint32_t ip_be, uint64_t *out_sec, uint32_t *out_nsec,
                             uint8_t *out_step, int16_t *out_err, int32_t *out_rx)
{
    uint8_t req[48];
    uint8_t rsp[64];
    int sock, nr, prc;

    if (out_step) *out_step = NTP_STEP_SKIP;
    if (out_err)  *out_err  = 0;
    if (out_rx)   *out_rx   = -1;
    if (ip_be == 0u || g_ntp_res.cancel_req) return -1;
    gps_memzero(req, (uint32_t)sizeof(req));
    req[0] = 0x23u; /* LI=0, VN=4, Mode=3 (Client) */

    sock = gps_udp_open_connected(ip_be, GPS_NTP_PORT, GPS_NTP_SOCK_TIMEOUT_SEC, out_step, out_err);
    if (sock < 0) return -1;

    if (canopus_fw_send(sock, req, (uint32_t)sizeof(req), 0) != (int)sizeof(req)) {
        if (out_step) *out_step = NTP_STEP_SEND;
        if (out_err)  *out_err  = gps_read_errno16();
        (void)canopus_fw_close(sock);
        return -1;
    }
    nr = canopus_fw_recv(sock, rsp, (uint32_t)sizeof(rsp), 0);
    if (out_rx) *out_rx = (int32_t)nr;
    if (nr < 48) {
        if (out_step) *out_step = NTP_STEP_RECV;
        if (out_err)  *out_err  = (nr < 0) ? gps_read_errno16() : (int16_t)0;
        (void)canopus_fw_close(sock);
        return -1;
    }
    (void)canopus_fw_close(sock);

    prc = gps_sntp_parse_reply(rsp, (uint32_t)nr, out_sec, out_nsec);
    if (prc != 0) {
        if (out_step) *out_step = NTP_STEP_PARSE;
        return -1;
    }
    if (out_step) *out_step = NTP_STEP_OK;
    return 0;
}

static int gps_ntp_worker_main(int argc, char *argv[])
{
    uint32_t candidates[3];
    uint32_t ncand = 0u;
    uint32_t resolved_ip = 0u;
    uint32_t anycast_ip  = gps_ipv4_be(203u, 107u, 6u, 88u);  /* Aliyun NTP Anycast */
    uint32_t backup_ip   = gps_ipv4_be(120u, 25u, 115u, 20u); /* Aliyun NTP Backup */
    uint32_t i;

    (void)argc;
    (void)argv;

    /* Step 1: Resolve ntp.aliyun.com via Aliyun Public DNS (223.5.5.5 -> 223.6.6.6) */
    {
        uint8_t dstep = NTP_STEP_SKIP;
        int16_t derr  = 0;
        resolved_ip = gps_dns_resolve_aliyun_ntp(gps_ipv4_be(223u, 5u, 5u, 5u), &dstep, &derr);
        g_ntp_res.dns_step[0] = dstep;
        g_ntp_res.dns_err[0]  = derr;
        if (resolved_ip == 0u && !g_ntp_res.cancel_req) {
            dstep = NTP_STEP_SKIP;
            derr  = 0;
            resolved_ip = gps_dns_resolve_aliyun_ntp(gps_ipv4_be(223u, 6u, 6u, 6u), &dstep, &derr);
            g_ntp_res.dns_step[1] = dstep;
            g_ntp_res.dns_err[1]  = derr;
        }
        g_ntp_res.dns_resolved_ip_be = resolved_ip;
    }

    if (resolved_ip != 0u) {
        candidates[ncand++] = resolved_ip;
    }
    if (anycast_ip != resolved_ip) {
        candidates[ncand++] = anycast_ip;
    }
    if (backup_ip != resolved_ip && backup_ip != anycast_ip) {
        candidates[ncand++] = backup_ip;
    }

    for (i = 0u; i < ncand; i++) {
        uint64_t sec = 0ULL;
        uint32_t nsec = 0u;
        uint8_t step = NTP_STEP_SKIP;
        int16_t errv = 0;
        int32_t rx   = -1;
        int rc;
        if (g_ntp_res.cancel_req) break;
        g_ntp_res.ntp_cand_ip_be[i] = candidates[i];
        g_ntp_res.ntp_count = (uint8_t)(i + 1u);
        rc = gps_sntp_query_ip(candidates[i], &sec, &nsec, &step, &errv, &rx);
        g_ntp_res.ntp_step[i]     = step;
        g_ntp_res.ntp_err[i]      = errv;
        g_ntp_res.ntp_rx_bytes[i] = rx;
        if (rc == 0) {
            g_ntp_res.utc_sec    = sec;
            g_ntp_res.utc_nsec   = nsec;
            g_ntp_res.used_ip_be = candidates[i];
            g_ntp_res.ok         = 1u;
            g_ntp_res.err_stage  = 0u;
            __asm__ volatile("" ::: "memory");
            g_ntp_res.done       = 1u;
            return 0;
        }
    }

    g_ntp_res.ok        = 0u;
    g_ntp_res.err_stage = 2u;
    __asm__ volatile("" ::: "memory");
    g_ntp_res.done      = 1u;
    return 1;
}

/* --------------------------------------------------------------------------
 * GPS + NTP Core State Machine (UI thread only)
 * -------------------------------------------------------------------------- */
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

static void gps_ntp_try_reap(int blocking)
{
    if (g_gps.ntp_pid > 0) {
        int st = 0;
        int rc = CALL_FW(fn_gps_waitpid_t, GPS_SYNC_FW_WAITPID)(
            g_gps.ntp_pid, &st, blocking ? 0 : GPS_SYNC_NUTTX_WNOHANG);
        if (blocking || rc == g_gps.ntp_pid || rc < 0) {
            g_gps.ntp_pid = -1;
        }
    }
}

static void gps_sync_stop(uint8_t new_state)
{
    gps_close_fd();
    g_ntp_res.cancel_req = 1u;
    gps_ntp_try_reap(0);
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
        pos = fg_append_str(buf, pos, cap, "/30s (");
        pos = fg_append_u32(buf, pos, cap, g_gps.cur_sats);
        (void)fg_append_str(buf, pos, cap, "星)");
    } else if (g_gps.state == GPS_ST_NTP_SYNCING) {
        uint32_t sec = (uint32_t)g_gps.elapsed_ticks / 2u;
        pos = fg_append_str(buf, pos, cap, "阿里云 NTP 对时中 ");
        pos = fg_append_u32(buf, pos, cap, sec);
        (void)fg_append_str(buf, pos, cap, "s");
    } else if (g_gps.state == GPS_ST_OK) {
        if (g_gps.last_source == GPS_SRC_NTP) {
            pos = fg_append_str(buf, pos, cap, "已校准(NTP) 偏差");
            (void)gps_append_signed_delta(buf, pos, cap, g_gps.last_delta_sec);
        } else {
            pos = fg_append_str(buf, pos, cap, "已校准(GPS) 偏差");
            pos = gps_append_signed_delta(buf, pos, cap, g_gps.last_delta_sec);
            if (g_gps.last_sats > 0u) {
                pos = fg_append_str(buf, pos, cap, " (");
                pos = fg_append_u32(buf, pos, cap, g_gps.last_sats);
                (void)fg_append_str(buf, pos, cap, "星)");
            }
        }
    } else if (g_gps.state == GPS_ST_TIMEOUT) {
        (void)fg_append_str(buf, pos, cap, "GPS 超时且 NTP 失败 请检查网络");
    } else if (g_gps.state == GPS_ST_ERR_NTP) {
        (void)fg_append_str(buf, pos, cap, "阿里云 NTP 对时失败 请检查网络");
    } else if (g_gps.state == GPS_ST_CANCELLED) {
        (void)fg_append_str(buf, pos, cap, "已手动停止 点击重新对时");
    } else if (g_gps.state == GPS_ST_ERR_OPEN) {
        (void)fg_append_str(buf, pos, cap, "GPS 不可用且 NTP 失败");
    } else if (g_gps.state == GPS_ST_ERR_SET) {
        (void)fg_append_str(buf, pos, cap, "写入系统时钟失败");
    } else {
        (void)fg_append_str(buf, pos, cap, "优先搜星，30s超时自动回落阿里云NTP");
    }
}

enum {
    GPS_FB_NONE     = 0u,
    GPS_FB_NO_DEV   = 1u,
    GPS_FB_TIMEOUT  = 2u,
    GPS_FB_DATA_ERR = 3u,
};

static int32_t gps_ntp_start(const struct canopus_context_v1 *ctx, uint8_t from_fallback)
{
    int pid;
    (void)ctx;

    gps_close_fd();
    gps_ntp_try_reap(0);
    if (g_gps.ntp_pid > 0) {
        /* Previous NTP worker still winding down */
        if (g_gps.state == GPS_ST_NTP_SYNCING) return 0;
        (void)mvg_show_island("NTP 任务运行中", "请稍候重试",
                              1800u, 0xFBBF24u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
        return -1;
    }

    gps_memzero((void *)&g_ntp_res, (uint32_t)sizeof(g_ntp_res));
    __asm__ volatile("" ::: "memory");

    pid = CALL_FW(fn_gps_task_create_t, GPS_SYNC_FW_TASK_CREATE)(
        "o65m_ntp", GPS_NTP_TASK_PRIO, GPS_NTP_TASK_STACK,
        gps_ntp_worker_main, (char *const *)0);
    {
        char d[96];
        uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "fallback=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)from_fallback);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " pid=");
        (void)gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)pid);
        gps_diag_log_line("NTP_START", d);
    }
    if (pid <= 0) {
        g_gps.state = from_fallback ? GPS_ST_TIMEOUT : GPS_ST_ERR_NTP;
        (void)mvg_show_island("阿里云 NTP 启动失败", "无法创建后台对时任务",
                              2600u, 0xF87171u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
        return -1;
    }

    g_gps.ntp_pid           = pid;
    g_gps.state             = GPS_ST_NTP_SYNCING;
    g_gps.elapsed_ticks     = 0u;
    g_gps.ntp_from_fallback = from_fallback;

    if (from_fallback) {
        const char *title = (from_fallback == GPS_FB_TIMEOUT)
            ? "GPS 搜星超时，已切换网络对时"
            : (from_fallback == GPS_FB_DATA_ERR)
                ? "GPS 数据异常，已切换网络对时"
                : "GPS 设备节点不可用，已切换网络对时";
        const char *sub = (from_fallback == GPS_FB_NO_DEV && g_gps.alt_gnss_present)
            ? "检测到 gnss_info0(暂未解析)"
            : "正在请求 ntp.aliyun.com";
        (void)mvg_show_island(title, sub, 2800u, 0x38BDF8u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else {
        (void)mvg_show_island("阿里云 NTP 对时中", "正在请求 ntp.aliyun.com",
                              2500u, 0x38BDF8u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    }
    return 0;
}

static int32_t gps_sync_start(const struct canopus_context_v1 *ctx)
{
#ifdef CANOPUS_SUP_NUTTX_OPEN
    mvg_nuttx_open_fn open_fn = (mvg_nuttx_open_fn)(uintptr_t)CANOPUS_SUP_NUTTX_OPEN;
    if (g_gps.state == GPS_ST_SEARCHING && g_gps.fd >= 0) {
        return 0;
    }
    gps_close_fd();
    g_gps.alt_gnss_present = 0u;
    g_gps.ntp_from_fallback = GPS_FB_NONE;
    {
        int *pre_ep = canopus_fw_errno_location();
        if (pre_ep) *pre_ep = 0;
    }
    g_gps.fd = open_fn(GPS_SYNC_DEV_PATH, MVG_NUTTX_O_RDONLY_NONBLOCK, 0);
    {
        int errv = 0;
        int *ep = canopus_fw_errno_location();
        char d[128];
        uint32_t dp;
        if (ep) errv = *ep;
        dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "path=" GPS_SYNC_DEV_PATH " fd=");
        dp = gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), g_gps.fd);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " errno=");
        (void)gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)errv);
        gps_diag_log_line("GPS_OPEN", d);
    }
    if (g_gps.fd < 0) {
        int32_t alt_fd;
        int alt_err = 0;
        int *aep;
        char ad[128];
        uint32_t adp;
        aep = canopus_fw_errno_location();
        if (aep) *aep = 0;
        alt_fd = open_fn(GPS_SYNC_ALT_DEV_PATH, MVG_NUTTX_O_RDONLY_NONBLOCK, 0);
        aep = canopus_fw_errno_location();
        if (aep) alt_err = *aep;
        g_gps.alt_gnss_present = (alt_fd >= 0) ? 1u : 0u;
        adp = fg_append_str(ad, 0u, (uint32_t)sizeof(ad), "path=" GPS_SYNC_ALT_DEV_PATH " fd=");
        adp = gps_diag_append_i32(ad, adp, (uint32_t)sizeof(ad), alt_fd);
        adp = fg_append_str(ad, adp, (uint32_t)sizeof(ad), " errno=");
        (void)gps_diag_append_i32(ad, adp, (uint32_t)sizeof(ad), (int32_t)alt_err);
        gps_diag_log_line("GPS_ALT_OPEN", ad);
        if (alt_fd >= 0) {
            (void)canopus_fw_close(alt_fd);
        }
        g_gps.last_rc = g_gps.fd;
        gps_diag_log_line("GPS_FALLBACK_NTP",
                          g_gps.alt_gnss_present
                              ? "reason=no_sensor_gps0_gnss_info0_unparsed"
                              : "reason=no_sensor_gps0");
        /* sensor_gps0 unavailable (and gnss_info0 struct layout is not yet verified):
         * record node presence and automatically fall back to Aliyun NTP. */
        return gps_ntp_start(ctx, 1u);
    }
    g_gps.state             = GPS_ST_SEARCHING;
    g_gps.elapsed_ticks     = 0u;
    g_gps.valid_streak      = 0u;
    g_gps.prev_utc_sec      = 0ULL;
    g_gps.cur_sats          = 0u;
    g_gps.rx_frames         = 0u;
    g_gps.last_logged_sats  = 0xFFFFFFFFu;
    g_gps.ntp_from_fallback = 0u;
    (void)mvg_show_island("GPS 搜星对时中", "30s超时自动回落阿里云NTP",
                          2500u, 0x38BDF8u, -1, 0u,
                          (o65m_mvg_pill_cb_t)0, (void *)0);
    return 0;
#else
    return gps_ntp_start(ctx, 1u);
#endif
}

static void gps_sync_toggle(const struct canopus_context_v1 *ctx)
{
    if (g_gps.state == GPS_ST_SEARCHING || g_gps.state == GPS_ST_NTP_SYNCING) {
        gps_sync_stop(GPS_ST_CANCELLED);
        (void)mvg_show_island("对时已停止", "已取消 GPS / NTP 校时",
                              1800u, 0x94A3B8u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else {
        (void)gps_sync_start(ctx);
    }
}

static void gps_ntp_toggle(const struct canopus_context_v1 *ctx)
{
    if (g_gps.state == GPS_ST_NTP_SYNCING) {
        gps_sync_stop(GPS_ST_CANCELLED);
        (void)mvg_show_island("NTP 对时已停止", "已取消网络校时",
                              1800u, 0x94A3B8u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else {
        g_gps.alt_gnss_present = 0u;
        (void)gps_ntp_start(ctx, GPS_FB_NONE);
    }
}

static void gps_sync_apply_time(uint64_t utc_sec, uint32_t utc_nsec,
                                uint32_t sats, uint8_t source)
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
    {
        char d[160];
        uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "src=");
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), (source == GPS_SRC_NTP) ? "ntp" : "gps");
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " utc=");
        dp = nb_append_i64(d, dp, (uint32_t)sizeof(d), (int64_t)utc_sec);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " before=");
        dp = nb_append_i64(d, dp, (uint32_t)sizeof(d), before_ts.tv_sec);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " delta=");
        dp = gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), delta32);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " sats=");
        dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), sats);
        dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " rc=");
        (void)gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), (int32_t)rc);
        gps_diag_log_line("GPS_APPLY", d);
    }
    if (rc == 0) {
        g_gps.last_sync_utc  = utc_sec;
        g_gps.last_delta_sec = delta32;
        g_gps.last_source    = source;
        gps_sync_stop(GPS_ST_OK);

        pos = fg_append_str(msg, pos, sizeof(msg), "时钟偏差 ");
        pos = gps_append_signed_delta(msg, pos, sizeof(msg), delta32);
        if (source == GPS_SRC_GPS && sats > 0u) {
            pos = fg_append_str(msg, pos, sizeof(msg), " · ");
            pos = fg_append_u32(msg, pos, sizeof(msg), sats);
            (void)fg_append_str(msg, pos, sizeof(msg), "颗卫星");
        } else if (source == GPS_SRC_NTP) {
            (void)fg_append_str(msg, pos, sizeof(msg), " · 阿里云NTP");
        }
        (void)mvg_show_island((source == GPS_SRC_NTP) ? "阿里云 NTP 对时成功" : "GPS 对时成功",
                              msg,
                              3500u, 0x34D399u, 100, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else {
        gps_sync_stop(GPS_ST_ERR_SET);
        (void)mvg_show_island("对时失败", "clock_settime 返回错误",
                              2600u, 0xF87171u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    }
}

static void gps_sync_subsys_activate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    g_gps.fd                = -1;
    g_gps.ntp_pid           = -1;
    g_gps.state             = GPS_ST_IDLE;
    g_gps.valid_streak      = 0u;
    g_gps.last_source       = GPS_SRC_NONE;
    g_gps.ntp_from_fallback = 0u;
    g_gps.elapsed_ticks     = 0u;
    g_gps.prev_utc_sec      = 0ULL;
    g_gps.cur_sats          = 0u;
    g_gps.rx_frames         = 0u;
    g_ntp_res.done          = 0u;
    g_ntp_res.ok            = 0u;
    g_ntp_res.cancel_req    = 0u;
}

static void gps_sync_subsys_tick(const struct canopus_context_v1 *ctx)
{
    gps_uorb_sample_t sample;
    uint32_t drained = 0u;

    /* Lazily reap any previously cancelled NTP worker once it exits */
    if (g_gps.state != GPS_ST_NTP_SYNCING && g_gps.ntp_pid > 0) {
        gps_ntp_try_reap(0);
    }

    if (g_gps.state == GPS_ST_NTP_SYNCING) {
        g_gps.elapsed_ticks++;
        if (g_ntp_res.done) {
            uint8_t ok = g_ntp_res.ok;
            uint64_t sec = g_ntp_res.utc_sec;
            uint32_t nsec = g_ntp_res.utc_nsec;
            gps_diag_log_ntp_details();
            {
                nb_timespec_t cur_ts;
                int64_t diff64;
                int32_t delta32;
                char d[192];
                uint32_t dp;
                cur_ts.tv_sec = 0;
                cur_ts.tv_nsec = 0;
                (void)CALL_FW(fn_clock_gettime_t, FW_NUTTX_CLOCK_GETTIME)(0u, &cur_ts);
                diff64 = (ok && sec > 0ULL) ? ((int64_t)sec - cur_ts.tv_sec) : 0LL;
                if (diff64 > 2147483647LL) delta32 = 2147483647;
                else if (diff64 < -2147483647LL) delta32 = -2147483647;
                else delta32 = (int32_t)diff64;
                dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "ok=");
                dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)ok);
                dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " err_stage=");
                dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_ntp_res.err_stage);
                dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " elapsed_ms=");
                dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_gps.elapsed_ticks * 500u);
                dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " ip=");
                dp = gps_diag_append_ipv4(d, dp, (uint32_t)sizeof(d), g_ntp_res.used_ip_be);
                dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " before=");
                dp = nb_append_i64(d, dp, (uint32_t)sizeof(d), cur_ts.tv_sec);
                dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " utc=");
                dp = nb_append_i64(d, dp, (uint32_t)sizeof(d), (int64_t)sec);
                dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " delta=");
                (void)gps_diag_append_i32(d, dp, (uint32_t)sizeof(d), delta32);
                gps_diag_log_line("NTP_DONE", d);
            }
            gps_ntp_try_reap(0);
            if (ok) {
                gps_sync_apply_time(sec, nsec, 0u, GPS_SRC_NTP);
            } else {
                uint8_t fail_st = g_gps.ntp_from_fallback ? GPS_ST_TIMEOUT : GPS_ST_ERR_NTP;
                gps_sync_stop(fail_st);
                (void)mvg_show_island("阿里云 NTP 对时失败", "请检查手表 Wi-Fi / 蜂窝网络",
                                      3000u, 0xF87171u, -1, 0u,
                                      (o65m_mvg_pill_cb_t)0, (void *)0);
            }
            return;
        }
        if (g_gps.elapsed_ticks >= GPS_NTP_TIMEOUT_TICKS) {
            uint8_t fail_st = g_gps.ntp_from_fallback ? GPS_ST_TIMEOUT : GPS_ST_ERR_NTP;
            gps_diag_log_ntp_details();
            gps_diag_log_line("NTP_TIMEOUT", g_gps.ntp_from_fallback ? "from_fallback=1" : "from_fallback=0");
            gps_sync_stop(fail_st);
            (void)mvg_show_island("阿里云 NTP 对时超时", "请检查网络连接后重试",
                                  3000u, 0xFBBF24u, -1, 0u,
                                  (o65m_mvg_pill_cb_t)0, (void *)0);
        }
        return;
    }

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
        if (g_gps.rx_frames == 1u ||
            sample.satellites_used != g_gps.last_logged_sats ||
            (g_gps.elapsed_ticks % 10u) == 0u) {
            char d[224];
            uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "t=");
            dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_gps.elapsed_ticks / 2u);
            dp = fg_append_str(d, dp, (uint32_t)sizeof(d), "s fr=");
            dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), g_gps.rx_frames);
            dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " sats=");
            dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), sample.satellites_used);
            dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " raw_utc=");
            dp = nb_append_i64(d, dp, (uint32_t)sizeof(d), (int64_t)sample.time_utc);
            dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " norm=");
            dp = nb_append_i64(d, dp, (uint32_t)sizeof(d), (int64_t)utc_sec);
            dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " lat=");
            dp = gps_diag_append_hex32(d, dp, (uint32_t)sizeof(d), sample.latitude_bits);
            dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " lon=");
            dp = gps_diag_append_hex32(d, dp, (uint32_t)sizeof(d), sample.longitude_bits);
            dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " hdop=");
            (void)gps_diag_append_hex32(d, dp, (uint32_t)sizeof(d), sample.hdop_bits);
            gps_diag_log_line("GPS_SAMPLE", d);
            g_gps.last_logged_sats = sample.satellites_used;
        }
        if (utc_sec == 0ULL) continue;

        if (g_gps.valid_streak == 0u) {
            g_gps.prev_utc_sec = utc_sec;
            g_gps.valid_streak = 1u;
        } else if (utc_sec >= g_gps.prev_utc_sec &&
                   utc_sec <= g_gps.prev_utc_sec + 5ULL &&
                   (sample.satellites_used > 0u || utc_sec > g_gps.prev_utc_sec)) {
            gps_sync_apply_time(utc_sec, utc_nsec, sample.satellites_used, GPS_SRC_GPS);
            return;
        } else {
            g_gps.prev_utc_sec = utc_sec;
            g_gps.valid_streak = 1u;
        }
    }

    if (g_gps.elapsed_ticks >= GPS_SYNC_TIMEOUT_TICKS) {
        {
            char d[128];
            uint32_t dp = fg_append_str(d, 0u, (uint32_t)sizeof(d), "frames=");
            dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), g_gps.rx_frames);
            dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " cur_sats=");
            dp = fg_append_u32(d, dp, (uint32_t)sizeof(d), g_gps.cur_sats);
            dp = fg_append_str(d, dp, (uint32_t)sizeof(d), " streak=");
            (void)fg_append_u32(d, dp, (uint32_t)sizeof(d), (uint32_t)g_gps.valid_streak);
            gps_diag_log_line("GPS_TIMEOUT", d);
        }
        /* Close GPS immediately to stop GNSS power draw, then fall back to Aliyun NTP */
        gps_close_fd();
        g_gps.valid_streak = 0u;
        g_gps.prev_utc_sec = 0ULL;
        (void)gps_ntp_start(ctx, (g_gps.rx_frames > 0u) ? GPS_FB_DATA_ERR : GPS_FB_TIMEOUT);
    }
}

static void gps_sync_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    gps_close_fd();
    g_ntp_res.cancel_req = 1u;
    /* Wait for background NTP worker to exit before module .text unloads */
    gps_ntp_try_reap(1);
    g_gps.state = GPS_ST_IDLE;
    g_gps.elapsed_ticks = 0u;
    g_gps.valid_streak = 0u;
    g_gps.prev_utc_sec = 0ULL;
}
