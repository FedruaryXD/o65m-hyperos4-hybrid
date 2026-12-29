#include "test_standalone_safety.h"
static uintptr_t firmware(uintptr_t address);
#define CALL_FW(type, address) ((type)firmware(address))
static int vp_mpu_r15_is_mapped(uint32_t b) { (void)b; return 0; }
static int vp_map_exact_slice_noncacheable(uint32_t a, uint32_t b)
{
    (void)a; (void)b;
    return -1;
}
static void vp_do_restore_mpu_now(void);
#include "../canopus/modules/video-player-o65m/video_player.c"

static int flushed, stopped, drained, released, probes;
static void vp_do_restore_mpu_now(void)
{
    if (g_mpu_nc_active) assert(drained);
    g_mpu_nc_active = 0;
}
static void drain(const struct canopus_context_v1 *ctx, uint32_t ms)
{
    (void)ctx;
    assert(ms == 1500 && !g_mpu_restore_timer);
    drained++;
}
static void drop(void *timer) { assert(timer); stops++; }
static void *timer_new(void (*cb)(void *), uint32_t ms, void *arg)
{
    (void)arg;
    assert(cb && ms);
    return (void *)(uintptr_t)++creates;
}
static int flush(const char *target, const char *cmd, const char *arg, char *out, int len)
{
    assert(!strcmp(target, "devsink@display") && !strcmp(cmd, "flush") && !strcmp(arg, "eos"));
    assert(!out && !len);
    flushed++;
    return 0;
}
static int stop_video(void *obj) { assert(obj && flushed > stopped); stopped++; return 0; }
static int32_t release(const struct canopus_context_v1 *ctx, int32_t id)
{
    (void)ctx;
    assert(id == 42);
    released++;
    return 0;
}
static int no_file(const char *path, int flags, ...)
{
    (void)path; (void)flags;
    probes++;
    return -1;
}
static uintptr_t firmware(uintptr_t addr)
{
    switch (addr) {
    case FW_LV_TIMER_CREATE: return (uintptr_t)timer_new;
    case FW_LV_TIMER_DEL: return (uintptr_t)drop;
    case FW_MEDIA_GRAPH_SEND_CMD: return (uintptr_t)flush;
    case FW_LVX_VIDEO_STOP: return (uintptr_t)stop_video;
    case FW_NUTTX_OPEN: return (uintptr_t)no_file;
    default: assert(0); return 0;
    }
}

int main(void)
{
    init_page();
    struct canopus_display_obj display = {.release_wake_lock = release};
    context.display = &display;
    time_ops.sleep_ms = drain;
    vp_prepare(&context);
    int32_t v, x = INT32_MAX, y = INT32_MAX, w = 250, h = 250;
    assert(vp_json_get_i32("{\"v\":-2147483648}", "v", &v) && v == INT32_MIN);
    assert(!vp_json_get_i32("{\"v\":2147483648}", "v", &v));
    assert(!vp_json_get_i32("{\"v\":-99999999999}", "v", &v));
    vp_clamp_rect(&x, &y, &w, &h);
    assert(x == VP_SCREEN_W - w && y == VP_SCREEN_H - h);
    g_vp.lib_count = VP_LIB_MAX;
    g_vp.overlay = &context;
    g_vp.ipc_has_caller = 1;
    memset(g_vp.ipc_pkg, 'p', sizeof(g_vp.ipc_pkg)-1);
    for (unsigned i = 0; i < VP_LIB_MAX; ++i) {
        memset(s_vp_lib[i].name, 'a', VP_LIB_NAME_MAX-1);
        vp_format_item_sub(s_vp_lib[i].sub, VP_LIB_SUB_MAX, INT32_MAX, "MP4");
    }
    struct canopus_ui_event_v1 event = {.type = CANOPUS_UI_EVENT_ACTIVATE, .event_id = EV_LIB_NEXT};
    assert(!render_ui(&context, &page_ui));
    for (unsigned i = 0; i < VP_LIB_MAX; i += VP_LIB_PAGE) {
        assert(page_has(100+i) && page_has(100+i+VP_LIB_PAGE-1) && page_has(32));
        assert(!ui_on_event(&context, &page_ui, &event, 0));
    }
    assert(!g_vp.lib_start);
    g_vp.ui_ctx = &page_ui;
    g_vp.ui_open = 1;
    s_ui_entry.on_pause(&context, 0, 0);
    assert(!g_vp.ui_ctx && g_vp.overlay);
    g_vp.overlay = 0;
    strcpy(g_vp.ipc_dir, "/data/test");
    vp_ipc_tick_cb(0);
    assert(!probes);
    g_vp.ipc_fast_ticks = 1;
    vp_ipc_tick_cb(0);
    vp_ipc_tick_cb(0);
    assert(probes == 1);
    g_vp.ipc_has_caller = 0;
    assert(vp_start_diag());
    g_vp.pump_timer = timer_new(vp_pump_tick_cb, 33, 0);
    g_vp.is_paused = 1;
    g_vp.ipc_ttl_sec = 30;
    vp_stop_idle_timers();
    assert(!g_vp.pump_timer && g_vp.diag_timer);
    g_vp.ipc_ttl_sec = 0;
    vp_stop_idle_timers();
    assert(!g_vp.diag_timer);
    struct vp_heap_notifier last = {0}, mine = {.next=&last}, head = {.next=&mine};
    struct vp_heap_notifier *list = &head;
    vp_unlink_heap_notifier(&list, &mine);
    assert(head.next == &last);
    vp_unlink_heap_notifier(&list, &head);
    assert(list == &last);
    g_vp.overlay = g_vp.video_obj = &context;
    g_vp.wakelock_id = 42;
    g_mpu_nc_active = 1;
    on_overlay_delete(0);
    assert(!g_vp.overlay && !g_vp.video_obj && stopped == 1 && g_mpu_restore_timer);
    vp_deactivate(&context);
    vp_stop(&context);
    assert(drained == 1 && released == 1 && stops == creates && !g_mpu_restore_timer);
}
