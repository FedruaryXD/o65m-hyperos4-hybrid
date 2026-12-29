/* Manual and automatic starts share one worker and staging file. */
static void eph_sync_start(uint8_t is_auto)
{
    /* A cancelled task still owns the staging path until waitpid reaps it. */
    if (g_eph.state == EPH_ST_RUNNING || g_eph.state == EPH_ST_CANCEL ||
        g_eph.curl_pid > 0) return;
    gps_diag_log_line("EPH_START", is_auto ? "auto=1" : "auto=0");
    g_eph.is_auto_run = is_auto;
    g_eph.cur_idx = 0u;
    g_eph.using_fallback = 0u;
    g_eph.ok_count = 0u;
    g_eph.fail_count = 0u;
    g_eph.cooldown_ticks = 0u;
    g_eph.file_ticks = 0u;
    g_eph.curl_pid = -1;

    {
        int lrc = eph_launch_current_file();
        if (lrc == 0) {
            g_eph.state = EPH_ST_RUNNING;
            if (!is_auto) {
                (void)mvg_show_island("正在更新星历", "eSIM/BtNet 直连下载 (1/3)",
                                      2400u, 0x38BDF8u, -1, 0u,
                                      (o65m_mvg_pill_cb_t)0, (void *)0);
            }
        } else if (lrc > 0) {
            eph_sync_finish(EPH_ST_DONE);
        } else {
            eph_sync_finish(EPH_ST_ERROR);
        }
    }
}

static void eph_sync_toggle(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    if (g_eph.state == EPH_ST_RUNNING) {
        g_eph.state = EPH_ST_CANCEL;
        return;
    }
    eph_sync_start(0u);
}
