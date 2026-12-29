#include "test_standalone_safety.h"
static void delete_timer(void *t) { assert(t); stops++; }
#undef FW_LV_TIMER_DEL
#define FW_LV_TIMER_DEL delete_timer
#include "../canopus/modules/sleep-h4-o65m/src/sleep_h4.c"

int main(void)
{
    init_page();
    s_sleep.has_data = s_sleep.has_stages = s_sleep.nap_count = 1;
    s_sleep.avg_hr = 66;
    s_sleep.avg_spo2 = 96;
    s_sleep.sleep_score = 91;
    s_sleep.nap_total_min = 20;
    s_sleep.total_min = 465;
    s_hrv.valid = 1;
    assert(!render(&context, &page_ui));
    assert(page_has(38));
    s_os4_timer = s_os4_root = s_os4_card = s_os4_seg_objs[0] = &context;
    os4_on_delete(0);
    assert(!s_os4_timer && !s_os4_root && !s_os4_card && !s_os4_seg_objs[0]);
    s_ui_ctx = &page_ui;
    s_was_running = s_ui_open = 1;
    s_poll_timer = &context;
    s_ui_entry.on_pause(&context, 0, 0);
    on_close(&context, 0);
    assert(!s_poll_timer && !s_ui_open && !s_ui_ctx && !s_was_running && stops == 2);
}
