/* A manual stop ends the sleep session. Internal decoder resets during track
 * changes do not. Signed tick differences handle a 32-bit clock rollover. */
static void mp_cancel_sleep(void)
{
    s_pl.sleep_end_ms = 0u;
    s_pl.sleep_preset_idx = 0u;
}

static int mp_sleep_due(uint32_t now)
{
    if (!s_pl.sleep_end_ms || (int32_t)(now - s_pl.sleep_end_ms) < 0) return 0;
    mp_cancel_sleep();
    return s_pl.playing || s_pl.paused || s_pl.need_auto_next;
}

static int mp_need_bg_timer(void)
{
    return s_pl.playing || s_pl.need_auto_next || s_pl.sleep_end_ms || s_pl.sync_active;
}
