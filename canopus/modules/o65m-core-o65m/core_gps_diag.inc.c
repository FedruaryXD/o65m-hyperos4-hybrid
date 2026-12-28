/*
 * core_gps_diag.inc.c — Persistent GPS / A-GNSS Ephemeris Diagnostic Logger
 *                       (o65m_core v1.5.16)
 *
 * Included by o65m_core.c right before core_gps_sync.inc.c and core_eph_sync.inc.c.
 *
 * Writes compact, human-readable diagnostic lines to:
 *   /data/canopus/gps_diag.log
 *
 * Why /data/canopus/gps_diag.log?
 *   - rec_export's built-in "上传日志到反馈站" (REC_FB_MASK_CANOPUS) automatically
 *     enumerates /data/canopus/ (all .log files) and uploads it as `log_canopus_gps_diag.log`
 *     to https://canopus-store-o65m.pages.dev/api/feedback/upload with zero
 *     changes required in rec_export.
 *
 * Design & Power Hygiene:
 *   - Zero extra timers, zero background polling, zero dynamic heap allocation.
 *   - Uses only verified NuttX O_WRONLY|O_CREAT + lseek(SEEK_END) (no O_APPEND).
 *   - Auto-truncates with a rotation marker once size >= 48 KiB.
 */

#define GPS_DIAG_LOG_PATH      "/data/canopus/gps_diag.log"
#define GPS_DIAG_MAX_BYTES     49152u
#define GPS_DIAG_FW_NUTTX_OPEN 0x60b75ffdu
#define GPS_DIAG_O_RDONLY      0x0001
#define GPS_DIAG_O_WRONLY      0x0002
#define GPS_DIAG_O_CREAT       0x0004
#define GPS_DIAG_O_TRUNC       0x0020
#define GPS_DIAG_SEEK_END      2

typedef int (*fn_gps_diag_open_t)(const char *path, int oflags, int mode);

static uint32_t g_gps_diag_last_size = 0u;

static uint32_t gps_diag_append_hex32(char *dst, uint32_t pos, uint32_t cap, uint32_t v)
{
    static const char hex[] = "0123456789abcdef";
    int shift;
    pos = fg_append_str(dst, pos, cap, "0x");
    for (shift = 28; shift >= 0; shift -= 4) {
        if (pos + 1u < cap) {
            dst[pos++] = hex[(v >> (uint32_t)shift) & 0xFu];
        }
    }
    if (cap > 0u) {
        dst[(pos < cap) ? pos : (cap - 1u)] = '\0';
    }
    return pos;
}

static uint32_t gps_diag_append_i32(char *dst, uint32_t pos, uint32_t cap, int32_t v)
{
    return nb_append_i64(dst, pos, cap, (int64_t)v);
}

static uint32_t gps_diag_probe_size(const char *path)
{
    int fd = ((fn_gps_diag_open_t)(uintptr_t)GPS_DIAG_FW_NUTTX_OPEN)(path, GPS_DIAG_O_RDONLY, 0);
    int64_t sz;
    if (fd < 0) return 0u;
    sz = canopus_fw_lseek(fd, 0, GPS_DIAG_SEEK_END);
    (void)canopus_fw_close(fd);
    if (sz <= 0) return 0u;
    return (sz > 0x7FFFFFFFLL) ? 0x7FFFFFFFu : (uint32_t)sz;
}

static void gps_diag_write_raw(const char *buf, uint32_t len)
{
    int fd;
    int64_t cur_sz;
    if (!buf || len == 0u) return;

    (void)canopus_fw_mkdir("/data/canopus", 0755u);
    fd = ((fn_gps_diag_open_t)(uintptr_t)GPS_DIAG_FW_NUTTX_OPEN)(
        GPS_DIAG_LOG_PATH, GPS_DIAG_O_WRONLY | GPS_DIAG_O_CREAT, 0644);
    if (fd < 0) return;

    cur_sz = canopus_fw_lseek(fd, 0, GPS_DIAG_SEEK_END);
    if (cur_sz >= (int64_t)GPS_DIAG_MAX_BYTES) {
        static const char k_rot[] = "=== gps_diag rotated (>48KB) ===\n";
        (void)canopus_fw_close(fd);
        fd = ((fn_gps_diag_open_t)(uintptr_t)GPS_DIAG_FW_NUTTX_OPEN)(
            GPS_DIAG_LOG_PATH, GPS_DIAG_O_WRONLY | GPS_DIAG_O_CREAT | GPS_DIAG_O_TRUNC, 0644);
        if (fd < 0) return;
        (void)canopus_fw_write(fd, k_rot, (uint32_t)(sizeof(k_rot) - 1u));
        cur_sz = (int64_t)(sizeof(k_rot) - 1u);
    }

    (void)canopus_fw_write(fd, buf, len);
    (void)canopus_fw_close(fd);
    if (cur_sz >= 0) {
        g_gps_diag_last_size = (uint32_t)cur_sz + len;
    }
}

static void gps_diag_log_line(const char *tag, const char *detail)
{
    static char s_diag_line[320];
    nb_timespec_t rt_ts;
    nb_timespec_t mono_ts;
    uint32_t p = 0u;

    rt_ts.tv_sec = 0; rt_ts.tv_nsec = 0;
    mono_ts.tv_sec = 0; mono_ts.tv_nsec = 0;
    (void)canopus_fw_clock_gettime(0u /* CLOCK_REALTIME */, &rt_ts);
    (void)canopus_fw_clock_gettime(1u /* CLOCK_MONOTONIC */, &mono_ts);

    p = fg_append_str(s_diag_line, p, (uint32_t)sizeof(s_diag_line), "[rt=");
    p = nb_append_i64(s_diag_line, p, (uint32_t)sizeof(s_diag_line), rt_ts.tv_sec);
    p = fg_append_str(s_diag_line, p, (uint32_t)sizeof(s_diag_line), " m=");
    p = nb_append_i64(s_diag_line, p, (uint32_t)sizeof(s_diag_line), mono_ts.tv_sec);
    p = fg_append_str(s_diag_line, p, (uint32_t)sizeof(s_diag_line), "] ");
    p = fg_append_str(s_diag_line, p, (uint32_t)sizeof(s_diag_line), tag ? tag : "GPS");
    if (detail && detail[0] != '\0') {
        p = fg_append_str(s_diag_line, p, (uint32_t)sizeof(s_diag_line), " ");
        p = fg_append_str(s_diag_line, p, (uint32_t)sizeof(s_diag_line), detail);
    }
    if (p + 2u <= (uint32_t)sizeof(s_diag_line)) {
        s_diag_line[p++] = '\n';
        s_diag_line[p] = '\0';
    }
    gps_diag_write_raw(s_diag_line, p);
}

static int gps_diag_str_contains_ci(const char *hay, const char *needle)
{
    uint32_t i, j;
    if (!hay || !needle || !needle[0]) return 0;
    for (i = 0u; hay[i] != '\0'; i++) {
        for (j = 0u; needle[j] != '\0'; j++) {
            char a = hay[i + j];
            char b = needle[j];
            if (a == '\0') return 0;
            if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
            if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
            if (a != b) break;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

static void gps_diag_dump_dir(const char *tag, const char *dir_path, const char *filter_sub, uint32_t max_entries)
{
    void *dir = canopus_fw_opendir(dir_path);
    char line[224];
    char full[160];
    uint32_t count = 0u;

    if (!dir) {
        uint32_t p = fg_append_str(line, 0u, (uint32_t)sizeof(line), "dir=");
        p = fg_append_str(line, p, (uint32_t)sizeof(line), dir_path);
        (void)fg_append_str(line, p, (uint32_t)sizeof(line), " status=missing_or_open_err");
        gps_diag_log_line(tag, line);
        return;
    }

    for (;;) {
        const uint8_t *ent = (const uint8_t *)canopus_fw_readdir(dir);
        const char *name;
        uint8_t dtype;
        uint32_t p = 0u;
        uint32_t fp = 0u;
        if (!ent) break;
        dtype = ent[0];
        name = (const char *)(ent + 1);
        if (!name[0] || (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))) {
            continue;
        }
        if (filter_sub && !gps_diag_str_contains_ci(name, filter_sub)) {
            continue;
        }
        if (count >= max_entries) {
            gps_diag_log_line(tag, "truncated=1");
            break;
        }
        count++;
        p = fg_append_str(line, 0u, (uint32_t)sizeof(line), "dir=");
        p = fg_append_str(line, p, (uint32_t)sizeof(line), dir_path);
        p = fg_append_str(line, p, (uint32_t)sizeof(line), " name=");
        p = fg_append_str(line, p, (uint32_t)sizeof(line), name);
        p = fg_append_str(line, p, (uint32_t)sizeof(line), " type=");
        p = fg_append_u32(line, p, (uint32_t)sizeof(line), (uint32_t)dtype);
        if (dtype != 4u && !filter_sub) {
            fp = fg_append_str(full, 0u, (uint32_t)sizeof(full), dir_path);
            fp = fg_append_str(full, fp, (uint32_t)sizeof(full), "/");
            (void)fg_append_str(full, fp, (uint32_t)sizeof(full), name);
            p = fg_append_str(line, p, (uint32_t)sizeof(line), " size=");
            (void)fg_append_u32(line, p, (uint32_t)sizeof(line), gps_diag_probe_size(full));
        }
        gps_diag_log_line(tag, line);
    }

    (void)canopus_fw_closedir(dir);

    if (count == 0u) {
        uint32_t p = fg_append_str(line, 0u, (uint32_t)sizeof(line), "dir=");
        p = fg_append_str(line, p, (uint32_t)sizeof(line), dir_path);
        (void)fg_append_str(line, p, (uint32_t)sizeof(line), " entries=0");
        gps_diag_log_line(tag, line);
    }
}
