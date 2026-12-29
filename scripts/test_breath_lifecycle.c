#include "test_standalone_safety.h"
#include "../canopus/modules/breath-h4-o65m/src/breath_h4.c"

int main(void)
{
    init_page();
    breath_engine_init(&s_eng);
    assert(!on_open(&context, &page_ui, 0));
    start_error = -1;
    start_session(&context);
    assert(s_timer_id < 0 && destroys == 1 && s_eng.phase == BREATH_PHASE_IDLE);
    start_error = 0;
    start_session(&context);
    assert(s_timer_id >= 0 && s_eng.phase != BREATH_PHASE_IDLE);
    assert(!render(&context, &page_ui));
    s_ui_entry.on_pause(&context, 0, 0);
    assert(!s_page_open && !s_ui_ctx && s_timer_id < 0);
    on_ui_refresh(&context, 0);
    on_close(&context, 0);
    assert(destroys == 2 && stops == 2);
}
