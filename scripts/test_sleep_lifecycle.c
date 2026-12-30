#include "test_standalone_safety.h"
static void delete_timer(void *t) { assert(t); stops++; }
#undef FW_LV_TIMER_DEL
#define FW_LV_TIMER_DEL delete_timer
#include "../canopus/modules/sleep-h4-o65m/src/sleep_h4.c"

static uint32_t offset, limit, step, closed;
static int32_t open_view(const struct canopus_context_v1 *ctx, const char *path, uint32_t flags)
{
    (void)ctx; (void)path; (void)flags;
    offset = 0;
    return 4;
}
static int64_t seek_view(const struct canopus_context_v1 *ctx, int32_t fd, int64_t at, int32_t whence)
{
    (void)ctx; (void)fd;
    offset = whence == CANOPUS_FS_SEEK_END ? 11 * 28 + 13 : (uint32_t)at;
    return offset;
}
static int32_t read_view(const struct canopus_context_v1 *ctx, int32_t fd, void *out, uint32_t n)
{
    (void)ctx; (void)fd;
    if (offset > limit) return -1;
    if (n > step) n = step;
    if (n > limit-offset) n = limit-offset;
    for (uint32_t i = 0; i < n; ++i) ((uint8_t *)out)[i] = (uint8_t)(offset++ / 28);
    return (int32_t)n;
}
static int32_t close_view(const struct canopus_context_v1 *ctx, int32_t fd)
{
    (void)ctx; (void)fd;
    ++closed;
    return 0;
}
static void test_tail(void)
{
    struct canopus_fs_obj fs = {.open=open_view, .read=read_view, .close=close_view};
    struct canopus_context_v1 ctx = {.fs=&fs};
    uint8_t buf[57];
    limit = 11 * 28 + 13;
    for (int seekable = 0; seekable < 2; ++seekable) {
        if (seekable) fs.seek = seek_view;
        for (step = 1; step <= 225; ++step) {
            assert(read_file_tail_aligned(&ctx, "view", buf, sizeof(buf), 28) == 56);
            for (unsigned i = 0; i < 56; ++i) assert(buf[i] == 9 + i/28);
        }
    }
    limit = 10 * 28;
    assert(read_file_tail_aligned(&ctx, "view", buf, sizeof(buf), 28) < 0);
    limit = 1;
    assert(read_file_tail_aligned(&ctx, "view", buf, sizeof(buf), 28) < 0);
    assert(closed == 452);
}

int main(void)
{
    test_tail();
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
