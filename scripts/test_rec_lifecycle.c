#include "test_standalone_safety.h"
#include "../canopus/modules/rec-export-o65m/rec_export.c"

static canopus_ui_task_fn queued;
static int32_t queue_ui(const struct canopus_context_v1 *ctx, canopus_ui_task_fn cb, void *data)
{
    (void)ctx; (void)data;
    queued = cb;
    return 0;
}

int main(void)
{
    init_page();
    rec_ensure_init(&context);
    ui_ops.post = queue_ui;
    g_rec.ui_open = 1;
    g_rec.ui_ctx = &page_ui;
    g_rec.push_state = REC_PUSH_RUNNING;
    g_rec.push_cooldown = 1;
    rec_on_curl_poll(&context, 0, 0);
    assert(queued && g_rec.push_state == REC_PUSH_DONE);
    s_ui_entry.on_pause(&context, 0, 0);
    queued(&context, 0);
    assert(!g_rec.ui_open && !g_rec.ui_ctx);
    start_error = -1;
    rec_start_next_push();
    assert(g_rec.curl_pid < 0 && g_rec.curl_timer_id < 0 && g_rec.push_state == REC_PUSH_ERROR);
    rec_pump_schedule(&context);
    assert(!g_rec.pump_active && g_rec.pump_timer_id < 0 && destroys == 2);
    start_error = 0;
    assert(rec_ensure_curl_timer() && rec_ensure_curl_timer());
    rec_deactivate(&context);
    rec_stop(&context);
    assert(creates == 3 && destroys == 3 && g_rec.open_fd < 0);
}
