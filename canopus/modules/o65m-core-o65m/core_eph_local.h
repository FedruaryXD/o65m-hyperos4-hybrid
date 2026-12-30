#ifndef O65M_EPH_LOCAL_H
#define O65M_EPH_LOCAL_H

/* Private copies are never named *.log or *.txt (the feedback exporter scans those).
 * Backups stay beside each destination so atomic recovery never crosses volumes. */
typedef struct {
    const char *api_slug, *live, *backup, *copy, *saved, *label, *swap;
} eph_target_t;

#define EPH_TARGET(key, file, lbl) {key, EPH_DIR_PATH "/" file, EPH_DIR_PATH "/" file ".bak", \
    "/data/canopus/ep_" key ".arh", "/data/canopus/ep_" key "_bak.arh", lbl, EPH_DIR_PATH "/" file ".o65m-swap"}
static const eph_target_t s_eph_targets[] = {
    EPH_TARGET("gps", "elpo_G&R.arh", "GPS+GLO"),
    EPH_TARGET("bds", "elpo_BD.arh",  "北斗"),
    EPH_TARGET("gal", "elpo_GAL.arh", "伽利略"),
};
#undef EPH_TARGET

static uint8_t eph_load_auto_pref(void)
{
    char c = '1';
    int fd = EPH_OPEN(EPH_AUTO_CFG_PATH, EPH_O_RDONLY);
    if (fd < 0) return gps_read_errno16() == 2; /* default ON only if absent */
    int ok = canopus_fw_read(fd, &c, 1u) == 1 && c == '1';
    return canopus_fw_close(fd) == 0 && ok;
}

static int eph_save_auto_pref(uint8_t enabled)
{
    char c = enabled ? '1' : '0';
    /* A failed one-byte write must not truncate a saved opt-out. */
    int fd = EPH_OPEN(EPH_AUTO_CFG_PATH, EPH_O_WRONLY | EPH_O_CREAT);
    if (fd < 0) return 0;
    int ok = canopus_fw_write(fd, &c, 1u) == 1;
    return canopus_fw_close(fd) == 0 && ok;
}

typedef struct {
    uint8_t rc;
    uint32_t fsz, nsat, gh0, gh_tail, w0, w1, w4;
} eph_val_diag_t;

/* Used synchronously only on the manager thread. Limit reads and stack use. */
static uint32_t eph_block[16][18];

static int eph_checksum(const uint32_t *rec)
{
    uint32_t x = 0;
    for (unsigned i = 0; i < 18; ++i) x ^= rec[i];
    return x == 0;
}

/* Strict AG3335M ELPO layout + full per-record XOR, PRN, and 6h continuity check. */
static uint8_t eph_check_fd(int fd, unsigned idx, uint32_t now, eph_val_diag_t *v, int full)
{
    uint8_t sats[64];
    uint32_t *rec = eph_block[0];
    int64_t size = canopus_fw_lseek(fd, 0, EPH_SEEK_END);
    if (size < 0) return 4;
    if (size < 72 || size > EPH_MAX_FILE_BYTES) return 2;
    v->fsz = (uint32_t)size;
    if (v->fsz % 72u) return 3;
    if (canopus_fw_lseek(fd, 0, EPH_SEEK_SET) != 0 || canopus_fw_read(fd, rec, 72u) != 72) return 4;
    v->w0 = rec[0]; v->w1 = rec[1]; v->w4 = rec[4];
    if (idx == 0) {
        v->nsat = 56;
        if (size != 12 * 56 * 72) return 14;
        for (unsigned i = 0; i < 56; i++) sats[i] = (uint8_t)(i < 32 ? i + 1 : i + 33);
    } else {
        if (!eph_checksum(rec)) return 6;
        if (v->w0 != (idx == 1 ? 0xff000003u : 0xfe000000u)) return 17;
        for (unsigned i = 0; i < 64; ++i) {
            if (((i < 32 ? v->w1 : v->w4) >> (i % 32)) & 1u) {
                unsigned sv = (idx == 1 ? 201u : 101u) + i;
                if (sv > (idx == 1 ? 254u : 136u)) return 17;
                sats[v->nsat++] = (uint8_t)sv;
            }
        }
        if (!v->nsat || v->fsz != (1u + 12u * v->nsat) * 72u) return 7;
        if (canopus_fw_read(fd, rec, 72u) != 72) return 4;
    }
    if (!eph_checksum(rec)) return 8;
    v->gh0 = rec[0] & 0xffffffu;
    if (v->gh0 < EPH_MIN_GPS_HOUR || v->gh0 > EPH_MAX_GPS_HOUR) return 10;
    if ((rec[0] >> 24) != sats[0]) return 17;
    if (canopus_fw_lseek(fd, (int32_t)size - 72, EPH_SEEK_SET) != size - 72 ||
        canopus_fw_read(fd, rec, 72u) != 72) return 4;
    if (!eph_checksum(rec)) return 9;
    v->gh_tail = rec[0] & 0xffffffu;
    if (v->gh_tail != v->gh0 + 66u) return 11;
    if ((rec[0] >> 24) != sats[v->nsat - 1]) return 17;
    if (full) {
        int off = idx ? 72 : 0;
        if (canopus_fw_lseek(fd, off, EPH_SEEK_SET) != off) return 4;
        for (unsigned start = 0; start < 12u * v->nsat; start += 16u) {
            unsigned n = 12u * v->nsat - start;
            if (n > 16u) n = 16u;
            if (canopus_fw_read(fd, eph_block, n * 72u) != (int)(n * 72u)) return 4;
            for (unsigned j = 0; j < n; ++j) {
                uint32_t w = eph_block[j][0];
                if (!eph_checksum(eph_block[j])) return 15;
                if ((w & 0xffffffu) != v->gh0 + 6u * ((start + j) / v->nsat)) return 16;
                if ((w >> 24) != sats[(start + j) % v->nsat]) return 17;
            }
        }
    }
    if (now < EPH_MIN_GPS_HOUR || now > EPH_MAX_GPS_HOUR) return 18;
    if (now < v->gh0) return 12;
    return now >= v->gh0 + EPH_VALID_HOURS ? 13 : 0;
}

static uint8_t eph_inspect_path(const char *path, unsigned idx, uint32_t now, uint8_t *rem,
                                eph_val_diag_t *diag, uint8_t full)
{
    eph_val_diag_t v;
    gps_memzero(&v, sizeof(v));
    int fd = EPH_OPEN(path, EPH_O_RDONLY);
    v.rc = fd < 0 ? (gps_read_errno16() == 2 ? 1 : 4) : eph_check_fd(fd, idx, now, &v, full);
    if (fd >= 0 && canopus_fw_close(fd) != 0) v.rc = 4;
    if (diag) *diag = v;
    if (rem) *rem = v.rc == 0 ? (uint8_t)(v.gh0 + EPH_VALID_HOURS - now) : 0;
    return v.rc == 0;
}

static uint8_t eph_inspect(unsigned idx, uint32_t now, uint8_t *rem,
                           eph_val_diag_t *diag, uint8_t full)
{
    return eph_inspect_path(s_eph_targets[idx].live, idx, now, rem, diag, full);
}

enum {
    EPH_DEC_SKIP             = 0u,
    EPH_DEC_UPGRADE          = 1u,
    EPH_DEC_REJECT_DOWNGRADE = 2u,
    EPH_DEC_REJECT_NOT_READY = 3u,
    EPH_DEC_INVALID          = 4u,
};

enum {
    EPH_RES_ALL_OK   = 0u,
    EPH_RES_PARTIAL  = 1u,
    EPH_RES_ALL_SKIP = 2u,
    EPH_RES_FAIL     = 3u,
};

typedef struct {
    uint8_t  valid;
    uint8_t  rem_h;
    uint8_t  rc;
    uint32_t nsat;
    uint32_t gh0;
    uint32_t gh_tail;
} eph_meta_t;

/* Decide whether a fully validated candidate ELPO should replace the live file.
 * Strictly forbids not-yet-valid future files and remaining-hour downgrades. */
static uint8_t eph_decide_replace(const eph_meta_t *local, const eph_meta_t *cand, uint32_t cur_gh)
{
    if (!cand || !cand->valid) {
        if (cand && cand->rc == 12u) return EPH_DEC_REJECT_NOT_READY;
        return EPH_DEC_INVALID;
    }
    if (cur_gh < EPH_MIN_GPS_HOUR || cur_gh > EPH_MAX_GPS_HOUR ||
        cand->gh0 > cur_gh || (local && (local->rc == 4u || local->rc == 12u || local->rc == 18u))) {
        return EPH_DEC_REJECT_NOT_READY;
    }
    if (!local || !local->valid) {
        return EPH_DEC_UPGRADE;
    }
    if (cand->rem_h < local->rem_h) {
        return EPH_DEC_REJECT_DOWNGRADE;
    }
    if (cand->gh0 > local->gh0 && cand->rem_h >= local->rem_h) {
        return EPH_DEC_UPGRADE;
    }
    if (cand->nsat > local->nsat && cand->rem_h >= local->rem_h) {
        return EPH_DEC_UPGRADE;
    }
    return EPH_DEC_SKIP;
}

static uint8_t eph_classify_finish(uint8_t ok, uint8_t skip, uint8_t fail)
{
    if (fail == 0u && ok > 0u && skip == 0u) return EPH_RES_ALL_OK;
    if (fail == 0u && ok == 0u && skip > 0u) return EPH_RES_ALL_SKIP;
    if (ok > 0u || skip > 0u) return EPH_RES_PARTIAL;
    return EPH_RES_FAIL;
}

static int eph_path_state(const char *path)
{
    int fd = EPH_OPEN(path, EPH_O_RDONLY);
    if (fd >= 0) {
        return canopus_fw_close(fd) == 0 ? 1 : -1;
    }
    return gps_read_errno16() == 2 ? 0 : -1;
}

static int eph_recover(const char *dst, const char *backup)
{
    int saved = eph_path_state(backup);
    if (saved <= 0) return saved;
    int live = eph_path_state(dst);
    if (live < 0) return -1;
    /* An existing .bak may be an independent stock snapshot. */
    if (live) return 0;
    return canopus_fw_rename(backup, dst);
}

static void eph_recover_target(unsigned idx, uint32_t now)
{
    const eph_target_t *t = &s_eph_targets[idx];
    if (eph_recover(t->live, t->swap) != 0) return;
    if (eph_recover(t->live, t->backup) != 0) return;
    /* Power loss after rename but before cleanup. Only remove our own
     * scratch copy once all live records have been read back successfully. */
    if (eph_path_state(t->swap) == 1 && eph_inspect(idx, now, 0, 0, 1))
        (void)canopus_fw_unlink(t->swap);
}

/* Single writer. The staged file must have passed eph_check_fd(..., full=1). */
static int eph_publish(const char *tmp_path, const char *dst, const char *backup)
{
    /* Never replace an orphan restored after the anti-downgrade decision. */
    if (eph_path_state(backup) != 0) return -1;
    if (canopus_fw_rename(tmp_path, dst) == 0) return 0;
    /* NuttX EEXIST (17): preserve live file as backup before moving tmp into place. */
    if (gps_read_errno16() != 17 || canopus_fw_rename(dst, backup) != 0) return -1;
    if (canopus_fw_rename(tmp_path, dst) != 0) {
        return canopus_fw_rename(backup, dst) == 0 ? -1 : -2;
    }
    (void)canopus_fw_unlink(backup);
    return 0;
}

/* Export raw bytes, including suspect files. Keep the first complete snapshot.
 * Stage outside the stock directory; no cleanup path ever touches GPS files. */
#define EPH_STAGE "/data/canopus/.ep_export.tmp"
static int eph_copy_out(const eph_target_t *t, int backup)
{
    const char *dst = backup ? t->saved : t->copy;
    int src = EPH_OPEN(backup ? t->backup : t->live, EPH_O_RDONLY);
    if (src < 0) return 0;
    int existing = EPH_OPEN(dst, EPH_O_RDONLY);
    if (existing >= 0 || gps_read_errno16() != 2) {
        if (existing >= 0) (void)canopus_fw_close(existing);
        (void)canopus_fw_close(src);
        return 0;
    }
    int64_t size = canopus_fw_lseek(src, 0, EPH_SEEK_END);
    int ok = size > 0 && size <= EPH_MAX_FILE_BYTES &&
             canopus_fw_lseek(src, 0, EPH_SEEK_SET) == 0;
    int out = ok ? EPH_OPEN(EPH_STAGE, EPH_O_WRONLY | EPH_O_CREAT | EPH_O_TRUNC) : -1;
    ok = out >= 0;
    for (int left = (int)size; ok && left > 0;) {
        int n = left > (int)sizeof(eph_block) ? (int)sizeof(eph_block) : left;
        ok = canopus_fw_read(src, eph_block, n) == n && canopus_fw_write(out, eph_block, n) == n;
        left -= n;
    }
    if (ok && canopus_fw_read(src, eph_block, 1) != 0) ok = 0;
    if (canopus_fw_close(src) != 0) ok = 0;
    if (out < 0) return 0;
    if (canopus_fw_close(out) == 0 && ok && canopus_fw_rename(EPH_STAGE, dst) == 0) return 1;
    (void)canopus_fw_unlink(EPH_STAGE);
    return 0;
}

static uint8_t eph_export_local(void)
{
    uint8_t count = 0;
    for (unsigned i = 0; i < 3; ++i) {
        count += eph_copy_out(&s_eph_targets[i], 0);
        (void)eph_copy_out(&s_eph_targets[i], 1);
    }
    return count;
}
#endif
