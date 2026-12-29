/* Host replay of the same read-only file API, with accidental stock writes fatal. */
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
#define EPH_AUTO_CFG_PATH "/data/canopus/o65m_core_eph_auto"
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
static int bad_write, bad_rename, bad_pref;
static const char *leaf(const char *s) { return strrchr(s, '/') + 1; }
static int EPH_OPEN(const char *p, int f)
{
    if (f != EPH_O_RDONLY) assert(strncmp(p, "/data/canopus/", 14) == 0);
    if (bad_pref && !strcmp(p, EPH_AUTO_CFG_PATH)) return -1;
    return open(leaf(p), f == EPH_O_RDONLY ? O_RDONLY : O_WRONLY|O_CREAT|O_TRUNC, 0600);
}
static int canopus_fw_write(int fd, const void *src, int len)
{
    return (int)write(fd, src, bad_write ? len-1 : len);
}
static int canopus_fw_rename(const char *a, const char *b)
{
    assert(strncmp(a, "/data/canopus/", 14) == 0 && strncmp(b, "/data/canopus/", 14) == 0);
    return bad_rename ? -1 : rename(leaf(a), leaf(b));
}
static int canopus_fw_unlink(const char *a)
{
    assert(!strcmp(a, "/data/canopus/.ep_export.tmp"));
    return unlink(leaf(a));
}
#include "core_eph_local.h"

static void record(FILE *f, uint32_t word, uint32_t mask, int corrupt)
{
    uint32_t buf[18] = {word, mask};
    buf[17] = word ^ mask ^ corrupt;
    assert(fwrite(buf, 72, 1, f) == 1);
}
static void fixture(unsigned idx, int issue)
{
    FILE *f = fopen(leaf(s_eph_targets[idx].live), "wb");
    assert(f);
    unsigned count = idx ? 28 : 56;
    if (idx) record(f, idx == 1 ? 0xff000003u : 0xfe000000u, 0xfffffff, 0);
    for (unsigned j = 0; j < 12; j++) {
        for (unsigned k = 0; k < count; k++) {
            unsigned id = idx ? (idx == 1 ? 201 : 101) + k : k + (k < 32 ? 1 : 33);
            unsigned gh = 411822 + j*6;
            int mid = j == 3 && k == 10;
            if (mid && issue == 1) gh++;
            if (mid && issue == 2) id--;
            record(f, (id<<24) | gh, 0, mid && issue == 3);
        }
    }
    assert(!fclose(f));
}
static int inspect(int idx, unsigned now, int expected)
{
    uint8_t rem;
    eph_val_diag_t v;
    assert(eph_inspect(idx,now,&rem,&v,1) == (expected == 0));
    assert(v.rc == expected);
    return rem;
}
int main(void)
{
    char dir[] = "/tmp/o65m-eph-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    assert(eph_disable_legacy_auto());
    FILE *f = fopen(leaf(EPH_AUTO_CFG_PATH), "wb");
    assert(f && fputc('1',f) == '1' && !fclose(f));
    assert(eph_disable_legacy_auto());
    f = fopen(leaf(EPH_AUTO_CFG_PATH), "rb");
    assert(f && fgetc(f) == '0' && !fclose(f));
    bad_pref = 1;
    assert(!eph_disable_legacy_auto());
    for (int i = 0; i < 3; ++i) {
        fixture(i,1); inspect(i,411822,16);
        fixture(i,2); inspect(i,411822,17);
        fixture(i,3); inspect(i,411822,15);
        fixture(i,0);
        assert(inspect(i,411822,0) == 72);
        assert(inspect(i,411893,0) == 1);
        inspect(i,411821,12);
        inspect(i,411894,13);
        inspect(i,0,18);
    }
    const eph_target_t *b = &s_eph_targets[1];
    assert(!rename(leaf(b->live),leaf(s_eph_targets[2].live)));
    inspect(2,411822,17);
    fixture(2,0); fixture(1,0);
    assert(!link(leaf(b->live), leaf(b->backup)));
    bad_write = 1;
    assert(eph_export_local() == 0 && access(leaf(EPH_STAGE),F_OK));
    bad_write = 0; bad_rename = 1;
    assert(eph_export_local() == 0 && access(leaf(EPH_STAGE),F_OK));
    bad_rename = 0;
    assert(eph_export_local() == 3);
    assert(eph_export_local() == 0);
    assert(!access(leaf(b->saved),F_OK) && !access(leaf(b->backup),F_OK));
    for (unsigned i = 0; i < 3; i++) {
        inspect(i,411822,0);
        const eph_target_t *t = &s_eph_targets[i];
        FILE *orig = fopen(leaf(t->live),"rb"), *copy = fopen(leaf(t->copy),"rb");
        assert(orig && copy);
        int c;
        do { c = fgetc(orig); assert(c == fgetc(copy)); } while(c != EOF);
        fclose(orig); fclose(copy);
        unlink(leaf(t->live)); unlink(leaf(t->copy));
    }
    unlink(leaf(b->saved)); unlink(leaf(b->backup)); unlink(leaf(EPH_AUTO_CFG_PATH));
    assert(!chdir("/") && !rmdir(dir));
}
