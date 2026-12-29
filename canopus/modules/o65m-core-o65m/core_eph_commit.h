/* Single writer. The staged file has already passed ELPO validation.
 * Keep backups beside each destination, so recovery never crosses volumes. */
#ifndef O65M_EPH_COMMIT_H
#define O65M_EPH_COMMIT_H

static int eph_recover(const char *dst, const char *backup)
{
    int saved = eph_path_state(backup);
    if (saved <= 0) return saved;
    int live = eph_path_state(dst);
    if (live < 0) return -1;
    /* Both files exist only after the validated replacement was published. */
    if (live) return canopus_fw_unlink(backup);
    return canopus_fw_rename(backup, dst);
}

enum {
    EPH_DEC_SKIP             = 0u,
    EPH_DEC_UPGRADE          = 1u,
    EPH_DEC_REJECT_DOWNGRADE = 2u,
    EPH_DEC_REJECT_NOT_READY = 3u,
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

/* Decide whether a validated candidate ELPO should replace the current local file.
 * Strictly forbids not-yet-valid future files and remaining-hour downgrades while
 * allowing safer recovery when a fuller (more satellites) or newer valid set arrives. */
static uint8_t eph_decide_replace(const eph_meta_t *local, const eph_meta_t *cand, uint32_t cur_gh)
{
    if (!cand || !cand->valid) {
        if (cand && cand->rc == 12u) return EPH_DEC_REJECT_NOT_READY;
        return EPH_DEC_REJECT_DOWNGRADE;
    }
    if (cur_gh >= 350000u && cand->gh0 > cur_gh) {
        return EPH_DEC_REJECT_NOT_READY;
    }
    if (!local || !local->valid) {
        return EPH_DEC_UPGRADE;
    }
    if (cand->rem_h < local->rem_h) {
        return EPH_DEC_REJECT_DOWNGRADE;
    }
    if (cand->nsat > local->nsat) {
        return EPH_DEC_UPGRADE;
    }
    if (cand->gh0 > local->gh0 && cand->rem_h >= local->rem_h) {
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

static int eph_publish(const char *dst, const char *backup)
{
    if (eph_recover(dst, backup) != 0) return -1;
    if (canopus_fw_rename(EPH_TMP_PATH, dst) == 0) return 0;
    /* NuttX EEXIST. Never move live data on an unrelated I/O failure. */
    if (gps_read_errno16() != 17 || canopus_fw_rename(dst, backup) != 0) return -1;
    if (canopus_fw_rename(EPH_TMP_PATH, dst) != 0) {
        /* If rollback itself fails, leave the backup for activation/retry. */
        return canopus_fw_rename(backup, dst) == 0 ? -1 : -2;
    }
    (void)canopus_fw_unlink(backup);
    return 0;
}

#endif
