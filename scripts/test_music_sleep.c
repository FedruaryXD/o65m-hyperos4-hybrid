#include <assert.h>
#include <stdint.h>
static struct {
    uint32_t sleep_end_ms;
    unsigned sleep_preset_idx, playing, paused, need_auto_next, sync_active;
} s_pl;
#include "music_sleep.inc.c"
int main(void)
{
    s_pl.sleep_end_ms = 900000;
    s_pl.sleep_preset_idx = 1;
    assert(mp_need_bg_timer() && !mp_sleep_due(899999));
    assert(!mp_sleep_due(910000));
    assert(!mp_need_bg_timer() && !s_pl.sleep_preset_idx);
    s_pl.playing = 1;
    assert(!mp_sleep_due(910500));
    s_pl.sleep_end_ms = 300;
    assert(!mp_sleep_due(UINT32_MAX - 100));
    assert(mp_sleep_due(300) && !mp_sleep_due(301));
    s_pl.playing = 0;
    s_pl.paused = 1;
    s_pl.sleep_end_ms = 500;
    assert(mp_sleep_due(500) && !mp_need_bg_timer());
    s_pl.paused = 0;
    s_pl.need_auto_next = 1;
    s_pl.sleep_end_ms = 600;
    assert(mp_sleep_due(601));
    s_pl.need_auto_next = 0;
    s_pl.sleep_end_ms = 5000;
    s_pl.sync_active = 1;
    mp_cancel_sleep();
    assert(!s_pl.sleep_end_ms && mp_need_bg_timer());
    s_pl.sync_active = 0;
    assert(!mp_need_bg_timer());
}
