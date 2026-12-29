#include "test_standalone_safety.h"
#include "../canopus/modules/cpu-freq-o65m/cpu_freq.c"

int main(void)
{
    init_page();
    start_error = -1;
    start_fg_wake_timer(&context);
    assert(s_state.fg_timer_id < 0 && destroys == 1);
    apply_active_policy(&context, 1);
    assert(!s_state.qos_req);
    start_error = 0;
    clock_ms = 1;
    start_fg_wake_timer(&context);
    s_state.screen_sub_id = 0;
    uint8_t state = 0;
    on_screen_state(&context, 0, &state, 1, 0);
    clock_ms += FG_WAKE_GAP_MS;
    on_fg_tick(&context, s_state.fg_timer_id, 0);
    assert(!s_state.screen_on);
    /* Existing vote at same frequency needs no hardware call. */
    s_state.qos_req = &context;
    s_state.qos_mhz = TIER_250;
    native_qos_set(TIER_250, 0u - NATIVE_HOLD_MS, NATIVE_HOLD_MS);
    assert(s_state.qos_deadline_ms == 1u);
    s_state.qos_req = 0;
    stop_fg_wake_timer(&context);
    stop_fg_wake_timer(&context);
    assert(creates == destroys);
    assert(!render(&context, &page_ui));
}
