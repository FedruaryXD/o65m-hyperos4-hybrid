/* Host replay of the ELPO validation, anti-downgrade, atomic publish, and export paths. */
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#define EPH_DIR_PATH "/data/user/gps"
#define EPH_TMP_PATH "/data/user/gps/.elpo_dl.tmp"
#define EPH_AUTO_CFG_PATH "/data/canopus/o65m_core_eph_auto_v2"
#define EPH_O_RDONLY 1
#define EPH_O_WRONLY 2
#define EPH_O_CREAT 4
#define EPH_O_TRUNC 32
#define EPH_SEEK_SET SEEK_SET
#define EPH_SEEK_END SEEK_END
#define EPH_MAX_FILE_BYTES 131072
#define EPH_MIN_GPS_HOUR 350000u
#define EPH_MAX_GPS_HOUR 600000u
#define EPH_VALID_HOURS 72u
#define gps_memzero(b,n) memset(b,0,n)
#define gps_read_errno16() errno
#define canopus_fw_close close
#define canopus_fw_read read
#define canopus_fw_lseek lseek

static int bad_write, bad_rename, bad_pref, sim_eexist, fail_second_rename;
static int rename_calls;

static const char *leaf(const char *s) { return strrchr(s, '/') + 1; }
static int EPH_OPEN(const char *p, int f)
{
    if (bad_pref && !strcmp(p, EPH_AUTO_CFG_PATH)) { errno = EIO; return -1; }
    return open(leaf(p), f == EPH_O_RDONLY ? O_RDONLY : O_WRONLY|O_CREAT|((f & EPH_O_TRUNC) ? O_TRUNC : 0), 0600);
}
static int canopus_fw_write(int fd, const void *src, int len)
{
    return (int)write(fd, src, bad_write ? len-1 : len);
}
static int canopus_fw_rename(const char *a, const char *b)
{
    rename_calls++;
    if (bad_rename) { errno = EIO; return -1; }
    if (sim_eexist && !strcmp(a, EPH_TMP_PATH) && access(leaf(b), F_OK) == 0) {
        errno = 17; /* EEXIST */
        return -1;
    }
    if (fail_second_rename && !strcmp(a, EPH_TMP_PATH) && access(leaf(b), F_OK) != 0) {
        errno = EIO;
        return -1;
    }
    return rename(leaf(a), leaf(b));
}
static int canopus_fw_unlink(const char *a)
{
    return unlink(leaf(a));
}
#include "core_eph_local.h"

static void record(FILE *f, uint32_t word, uint32_t mask, int corrupt)
{
    uint32_t buf[18] = {word, mask};
    buf[17] = word ^ mask ^ corrupt;
    assert(fwrite(buf, 72, 1, f) == 1);
}
static void fixture_at(const char *path, unsigned idx, unsigned gh0, int issue)
{
    FILE *f = fopen(leaf(path), "wb");
    assert(f);
    unsigned count = idx ? 28 : 56;
    if (idx) record(f, idx == 1 ? 0xff000003u : 0xfe000000u, 0xfffffff, 0);
    for (unsigned j = 0; j < 12; j++) {
        for (unsigned k = 0; k < count; k++) {
            unsigned id = idx ? (idx == 1 ? 201 : 101) + k : k + (k < 32 ? 1 : 33);
            unsigned gh = gh0 + j*6;
            int mid = j == 3 && k == 10;
            if (mid && issue == 1) gh++;
            if (mid && issue == 2) id--;
            record(f, (id<<24) | gh, 0, mid && issue == 3);
        }
    }
    assert(!fclose(f));
}
static void fixture(unsigned idx, int issue)
{
    fixture_at(s_eph_targets[idx].live, idx, 411822u, issue);
}
static int inspect(int idx, unsigned now, int expected)
{
    uint8_t rem;
    eph_val_diag_t v;
    assert(eph_inspect(idx, now, &rem, &v, 1) == (expected == 0));
    assert(v.rc == expected);
    return rem;
}
int main(void)
{
    char dir[] = "/tmp/o65m-eph-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));

    /* Auto-renew preference defaults ON and persists toggles cleanly. */
    assert(eph_load_auto_pref() == 1u);
    assert(eph_save_auto_pref(0u) == 1);
    assert(eph_load_auto_pref() == 0u);
    bad_write = 1;
    assert(!eph_save_auto_pref(1u) && !eph_load_auto_pref());
    bad_write = 0;
    assert(eph_save_auto_pref(1u) == 1);
    assert(eph_load_auto_pref() == 1u);
    bad_pref = 1;
    assert(!eph_load_auto_pref() && eph_save_auto_pref(0u) == 0);
    bad_pref = 0;

    /* Strict full per-record validation (XOR, PRN, continuity, freshness). */
    for (int i = 0; i < 3; ++i) {
        fixture(i, 1); inspect(i, 411822, 16);
        fixture(i, 2); inspect(i, 411822, 17);
        fixture(i, 3); inspect(i, 411822, 15);
        fixture(i, 0);
        assert(inspect(i, 411822, 0) == 72);
        assert(inspect(i, 411893, 0) == 1);
        inspect(i, 411821, 12);
        inspect(i, 411894, 13);
        inspect(i, 0, 18);
    }

    /* Cross-constellation mismatch rejected. */
    const eph_target_t *b = &s_eph_targets[1];
    assert(!rename(leaf(b->live), leaf(s_eph_targets[2].live)));
    inspect(2, 411822, 17);
    fixture(2, 0); fixture(1, 0);

    /* Upgrade / anti-downgrade / not-ready decision matrix. */
    eph_meta_t local = { 1, 48, 0, 28, 411822, 411888 };
    eph_meta_t newer = { 1, 66, 0, 28, 411840, 411906 };
    eph_meta_t same  = { 1, 48, 0, 28, 411822, 411888 };
    eph_meta_t older = { 1, 30, 0, 35, 411804, 411870 };
    eph_meta_t more  = { 1, 48, 0, 35, 411822, 411888 };
    eph_meta_t fut   = { 0, 0, 12, 35, 411852, 411918 };
    eph_meta_t miss  = { 0, 0, 1,  0,  0,      0      };
    assert(eph_decide_replace(&local, &newer, 411846) == EPH_DEC_UPGRADE);
    assert(eph_decide_replace(&local, &same,  411846) == EPH_DEC_SKIP);
    assert(eph_decide_replace(&local, &older, 411846) == EPH_DEC_REJECT_DOWNGRADE);
    assert(eph_decide_replace(&local, &more,  411846) == EPH_DEC_UPGRADE);
    assert(eph_decide_replace(&local, &fut,   411846) == EPH_DEC_REJECT_NOT_READY);
    assert(eph_decide_replace(&miss,  &newer, 411846) == EPH_DEC_UPGRADE);
    assert(eph_decide_replace(&local, &miss, 411846) == EPH_DEC_INVALID);
    assert(eph_decide_replace(&fut, &newer, 411846) == EPH_DEC_REJECT_NOT_READY);
    assert(eph_decide_replace(&miss, &newer, 0) == EPH_DEC_REJECT_NOT_READY);
    miss.rc = 4;
    assert(eph_decide_replace(&miss, &newer, 411846) == EPH_DEC_REJECT_NOT_READY);
    assert(eph_classify_finish(3, 0, 0) == EPH_RES_ALL_OK);
    assert(eph_classify_finish(0, 3, 0) == EPH_RES_ALL_SKIP);
    assert(eph_classify_finish(1, 1, 1) == EPH_RES_PARTIAL);
    assert(eph_classify_finish(0, 0, 3) == EPH_RES_FAIL);

    /* Atomic publish under NuttX EEXIST + rollback on swap error + boot recovery. */
    fixture_at(EPH_TMP_PATH, 1, 411828u, 0);
    sim_eexist = 1;
    fail_second_rename = 1;
    assert(eph_publish(EPH_TMP_PATH, b->live, b->swap) == -1);
    assert(inspect(1, 411828, 0) == 66); /* rolled back intact to gh0=411822 */
    fail_second_rename = 0;
    assert(eph_publish(EPH_TMP_PATH, b->live, b->swap) == 0);
    assert(inspect(1, 411828, 0) == 72); /* atomically upgraded to gh0=411828 */
    assert(access(leaf(b->backup), F_OK) != 0);
    sim_eexist = 0;

    /* Crash recovery restores orphaned backup if live disappeared. */
    assert(!rename(leaf(b->live), leaf(b->backup)));
    assert(eph_recover(b->live, b->backup) == 0);
    assert(inspect(1, 411828, 0) == 72);
    assert(access(leaf(b->backup), F_OK) != 0);

    /* Never drop an unrelated backup or clean up a swap beside corrupt data. */
    fixture_at(b->swap, 1, 411828u, 0);
    fixture_at(b->backup, 1, 411822u, 0);
    fixture(1, 3);
    eph_recover_target(1, 411828u);
    assert(!access(leaf(b->backup), F_OK) && !access(leaf(b->swap), F_OK));
    assert(eph_publish(EPH_TMP_PATH, b->live, b->swap) == -1);
    assert(!unlink(leaf(b->live)));
    eph_recover_target(1, 411828u);
    assert(inspect(1, 411828, 0) == 72 && !access(leaf(b->backup), F_OK));
    fixture_at(b->swap, 1, 411822u, 0);
    eph_recover_target(1, 411828u);
    assert(access(leaf(b->swap), F_OK) && !unlink(leaf(b->backup)));

    /* Export snapshot still works and preserves originals. */
    fixture(1, 0);
    assert(!link(leaf(b->live), leaf(b->backup)));
    bad_write = 1;
    assert(eph_export_local() == 0 && access(leaf(EPH_STAGE), F_OK));
    bad_write = 0; bad_rename = 1;
    assert(eph_export_local() == 0 && access(leaf(EPH_STAGE), F_OK));
    bad_rename = 0;
    assert(eph_export_local() == 3);
    assert(eph_export_local() == 0);
    assert(!access(leaf(b->saved), F_OK) && !access(leaf(b->backup), F_OK));
    for (unsigned i = 0; i < 3; i++) {
        inspect(i, 411822, 0);
        const eph_target_t *t = &s_eph_targets[i];
        FILE *orig = fopen(leaf(t->live), "rb"), *copy = fopen(leaf(t->copy), "rb");
        assert(orig && copy);
        int c;
        do { c = fgetc(orig); assert(c == fgetc(copy)); } while (c != EOF);
        fclose(orig); fclose(copy);
        unlink(leaf(t->live)); unlink(leaf(t->copy));
    }
    unlink(leaf(b->saved)); unlink(leaf(b->backup)); unlink(leaf(EPH_AUTO_CFG_PATH));
    assert(!chdir("/") && !rmdir(dir));
    return 0;
}
