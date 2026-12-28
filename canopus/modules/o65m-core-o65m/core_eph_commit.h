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
