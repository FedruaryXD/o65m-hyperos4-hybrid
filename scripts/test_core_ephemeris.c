#include <assert.h>
#include <stdint.h>
#include <string.h>
#define EPH_TMP_PATH "stage"
static int live, backup, stage, err, fail_step, calls;
static int *slot(const char *name)
{
    if (!strcmp(name, "gps"))
        return &live;
    if (!strcmp(name, "backup"))
        return &backup;
    assert(!strcmp(name, EPH_TMP_PATH));
    return &stage;
}
static int gps_read_errno16(void) { return err; }
static int eph_path_state(const char *p) { return *slot(p) != 0; }
static int canopus_fw_unlink(const char *p)
{
    *slot(p) = 0;
    return 0;
}
static int canopus_fw_rename(const char *a, const char *b)
{
    int *src = slot(a), *dst = slot(b);
    calls++;
    if (fail_step & (1 << calls)) {
        err = 5;
        return -1;
    }
    if (*dst) {
        err = 17;
        return -1;
    }
    assert(*src);
    *dst = *src;
    *src = 0;
    return 0;
}
#include "core_eph_commit.h"
enum { EPH_ST_IDLE, EPH_ST_RUNNING, EPH_ST_DONE, EPH_ST_ERROR, EPH_ST_CANCEL };
static struct {
    int state, is_auto_run, cur_idx, using_fallback, ok_count, fail_count, cooldown_ticks,
        file_ticks, curl_pid;
} g_eph;
static int workers;
struct canopus_context_v1;
#define gps_diag_log_line(...) ((void)0)
#define mvg_show_island(...) 0
static int eph_launch_current_file(void)
{
    g_eph.curl_pid = ++workers;
    return 0;
}
static void eph_sync_finish(int state) { g_eph.state = state; }
#include "core_eph_control.inc.c"

static int publish(int failures)
{
    live = 1;
    backup = 0;
    stage = 2;
    calls = 0;
    fail_step = failures;
    return eph_publish("gps", "backup");
}
int main(void)
{
    assert(publish(0) == 0 && live == 2 && !backup);
    for (int i = 1; i <= 3; i++)
        assert(publish(1 << i) < 0 && live == 1 && !backup);
    assert(publish((1 << 3) | (1 << 4)) < 0 && !live && backup == 1);
    fail_step = 0;
    assert(eph_recover("gps", "backup") == 0 && live == 1 && !backup);
    live = 2;
    backup = 1;
    assert(eph_recover("gps", "backup") == 0 && live == 2 && !backup);
    eph_sync_toggle(0);
    eph_sync_toggle(0);
    eph_sync_toggle(0);
    eph_sync_start(1);
    assert(g_eph.state == EPH_ST_CANCEL && g_eph.curl_pid == 1 && workers == 1);
    g_eph.state = EPH_ST_IDLE;
    g_eph.curl_pid = -1;
    eph_sync_toggle(0);
    assert(g_eph.state == EPH_ST_RUNNING && workers == 2);
}
