#include "test_standalone_safety.h"
#include "../canopus/modules/scrollbar-o65m/scrollbar_all.c"

int main(void)
{
    init_page();
    assert(SB_O_TRUNC == 0x20 && !is_valid_class_ptr(0x61ab6000u));
    g_sb.scan_timer_id = -1;
    assert(!ui_on_open(&context, &page_ui, 0));
    assert(ui_on_back(&context, &page_ui, 0) == 1);
    sb_start_timer();
    sb_start_timer();
    assert(creates == 1 && g_sb.scan_timer_id == 0);
    sb_deactivate(&context);
    sb_stop(&context);
    assert(stops == 1 && destroys == 1);
}
