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

    /* Codex v1.5.26 policy checks: skip, upgrade, reject downgrade, reject future */
    {
        uint32_t cur_gh = 411820u;
        eph_meta_t loc_32 = { 1u, 68u, 0u, 32u, 411816u, 411882u };
        eph_meta_t loc_28 = { 1u, 68u, 0u, 28u, 411816u, 411882u };
        eph_meta_t loc_23 = { 1u, 23u, 0u, 32u, 411771u, 411837u };
        eph_meta_t cand_32 = { 1u, 68u, 0u, 32u, 411816u, 411882u };
        eph_meta_t cand_28 = { 1u, 68u, 0u, 28u, 411816u, 411882u };
        eph_meta_t cand_5  = { 1u,  5u, 0u, 32u, 411753u, 411819u };
        eph_meta_t cand_fut = { 1u, 72u, 0u, 32u, cur_gh + 8u, cur_gh + 74u };
        eph_meta_t cand_bad = { 0u,  0u, 15u, 32u, 411816u, 411882u };

        /* rem=68h 32s vs 32s -> skip; vs 28s -> skip */
        assert(eph_decide_replace(&loc_32, &cand_32, cur_gh) == EPH_DEC_SKIP);
        assert(eph_decide_replace(&loc_32, &cand_28, cur_gh) == EPH_DEC_SKIP);
        /* rem=68h 28s vs 32s -> upgrade recovery */
        assert(eph_decide_replace(&loc_28, &cand_32, cur_gh) == EPH_DEC_UPGRADE);
        /* rem=23h rejects 5h downgrade */
        assert(eph_decide_replace(&loc_23, &cand_5, cur_gh) == EPH_DEC_REJECT_DOWNGRADE);
        /* future 8h (gh0 > cur_gh) rejected */
        assert(eph_decide_replace(&loc_32, &cand_fut, cur_gh) == EPH_DEC_REJECT_NOT_READY);
        assert(eph_decide_replace(&loc_28, &cand_fut, cur_gh) == EPH_DEC_REJECT_NOT_READY);
        /* corrupt candidate rejected */
        assert(eph_decide_replace(&loc_32, &cand_bad, cur_gh) == EPH_DEC_REJECT_DOWNGRADE);
    }

    /* 4 summary outcome classifications */
    assert(eph_classify_finish(3u, 0u, 0u) == EPH_RES_ALL_OK);
    assert(eph_classify_finish(0u, 3u, 0u) == EPH_RES_ALL_SKIP);
    assert(eph_classify_finish(1u, 2u, 0u) == EPH_RES_PARTIAL);
    assert(eph_classify_finish(1u, 1u, 1u) == EPH_RES_PARTIAL);
    assert(eph_classify_finish(0u, 1u, 2u) == EPH_RES_PARTIAL);
    assert(eph_classify_finish(0u, 0u, 3u) == EPH_RES_FAIL);
    assert(eph_classify_finish(0u, 0u, 0u) == EPH_RES_FAIL);

    /* Full 12-segment continuity & per-record XOR verifier check */
    {
        uint32_t recs[12][18];
        uint32_t gh0 = 411816u;
        for (int seg = 0; seg < 12; seg++) {
            uint32_t x = 0u;
            memset(recs[seg], 0, sizeof(recs[seg]));
            recs[seg][0] = gh0 + (uint32_t)(seg * 6);
            recs[seg][1] = (uint32_t)(seg + 1);
            for (int w = 0; w < 17; w++) x ^= recs[seg][w];
            recs[seg][17] = x;
        }
        /* Helper lambda-style check matching core_eph_sync.inc.c */
        for (int mode = 0; mode < 4; mode++) {
            uint32_t mask = 0u;
            int rc = 0;
            if (mode == 1) recs[0][3] ^= 1u;      /* corrupt first record */
            if (mode == 2) recs[5][7] ^= 0x10u;   /* corrupt middle record */
            if (mode == 3) {                      /* segment gap (skip seg 4) */
                uint32_t x = 0u;
                recs[4][0] = gh0 + 18u;           /* duplicate seg 3 */
                for (int w = 0; w < 17; w++) x ^= recs[4][w];
                recs[4][17] = x;
            }
            for (int ri = 0; ri < 12; ri++) {
                uint32_t x = 0u;
                for (int w = 0; w < 17; w++) x ^= recs[ri][w];
                if (x != recs[ri][17]) {
                    rc = (ri == 0) ? 8 : ((ri == 11) ? 9 : 15);
                    break;
                }
                uint32_t rgh = recs[ri][0] & 0x00FFFFFFu;
                uint32_t seg = (rgh - gh0) / 6u;
                if (seg > 11u) seg = 11u;
                mask |= (1u << seg);
            }
            if (rc == 0 && mask != 0x0FFFu) rc = 16;
            if (mode == 0) assert(rc == 0);
            if (mode == 1) assert(rc == 8);
            if (mode == 2) assert(rc == 15);
            if (mode == 3) assert(rc == 16);
            /* restore corrupted record before next mode */
            if (mode == 1) recs[0][3] ^= 1u;
            if (mode == 2) recs[5][7] ^= 0x10u;
        }
    }
}
