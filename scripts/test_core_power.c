/* Exercise the actual shared timer and subsystems, replacing watch boundaries. */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "canopus_module_entry.h"

typedef const struct canopus_context_v1 *context;
typedef struct node {
    uint8_t prefix[0x1c];
    int32_t area[4];
    unsigned count, opacity, radius, hidden;
    struct node *children[4];
} node;
static node home, app, cc, tile, launcher;
static void *active = &home, *cc_cont = &cc, *notify, *widget, *grid, *launcher_root;
static uint8_t paused, detail;
static unsigned scans, opens, shot_reads, glass_reads, hc_reads, clocks, gc_runs;
static unsigned creates, starts, stops, destroys, fail_start, fail_clock, opt_in, opt_out;
static uint32_t ms;
static void *screen_active(void *d) { (void)d; return active; }
static void *mock_screen(const void *obj) { (void)obj; return &home; }
static void *mock_parent(const void *obj) { return obj == &cc ? &cc : &home; }
static uint32_t child_count(const void *obj) { return ((const node *)obj)->count; }
static void *mock_child(const void *obj, int32_t i) { return ((const node *)obj)->children[i]; }
static void mock_style(void *, uint32_t, uint32_t, uint32_t);
static int sample_clock(uint32_t id, void *out);
static int realtime_clock(uint32_t id, void *out);
static void *open_dir(const char *path) { (void)path; ++scans; return NULL; }

static int media_rc;
static int media_command(const char *target, const char *cmd, const char *arg, char *res, int len)
{
    (void)target; (void)arg; (void)res; (void)len;
    assert(!strcmp(cmd, "volume"));
    return media_rc;
}
#define FW_MEDIA_GRAPH_SEND_CMD media_command
#define FW_LV_SCREEN_ACTIVE screen_active
#define FW_LV_OBJ_GET_SCREEN mock_screen
#define FW_LV_OBJ_GET_PARENT mock_parent
#define FW_LV_OBJ_GET_CHILD_COUNT child_count
#define FW_LV_OBJ_GET_CHILD mock_child
#define FW_LV_OBJ_SET_LOCAL_STYLE_PROP mock_style
#define FW_HOME_PAUSED_FLAG (&paused)
#define FW_CC_CONT_PTR (&cc_cont)
#define FW_CV_NOTIFY_PAGE_PTR (&notify)
#define FW_CV_WIDGET_PAGE_PTR (&widget)
#define FW_LAUNCHER_ROOT_PTR (&launcher_root)
#define FW_LAUNCHER_SUB_PTR (&grid)
#define FW_NOTIFY_DETAIL_ACTIVE_PTR (&detail)
#define FW_NUTTX_OPENDIR open_dir
#define FW_NUTTX_CLOCK_GETTIME realtime_clock
#define canopus_fw_clock_gettime sample_clock
#define canopus_fw_lv_obj_has_flag(obj, flag) (((node *)(obj))->hidden & (flag))
#include "o65m_core.c"

static void mock_style(void *obj, uint32_t prop, uint32_t value, uint32_t state)
{
    (void)state;
    if (prop == FG_STYLE_BG_OPA) ((node *)obj)->opacity = value;
    if (prop == FG_STYLE_RADIUS) ((node *)obj)->radius = value;
}

static int realtime_clock(uint32_t id, void *out)
{
    assert(!id);
    ((nb_timespec_t *)out)->tv_sec = 100;
    return 0;
}

static int sample_clock(uint32_t id, void *out)
{
    assert(id == 1u);
    ++clocks;
    if (fail_clock) return -1;
    nb_timespec_t *ts = out;
    ts->tv_sec = ms / 1000u;
    ts->tv_nsec = (int32_t)(ms % 1000u) * 1000000;
    return 0;
}

static int open_file(context ctx, const char *path, uint32_t flags)
{
    (void)ctx;
    assert(flags == CANOPUS_FS_READ);
    ++opens;
    if (!strcmp(path, FG_ENABLE_LIVE_BLUR_PATH) && opt_in) return 1;
    if (!strcmp(path, FG_NO_LIVE_BLUR_PATH) && opt_out) return 1;
    if (!strcmp(path, SHOT_CMD_PATH)) ++shot_reads;
    if (!strcmp(path, O65M_FG_REQ_PATH)) ++glass_reads;
    if (!strcmp(path, HC_CMD_PATH)) ++hc_reads;
    return -1;
}
static int close_file(context ctx, int fd) { (void)ctx; (void)fd; return 0; }
static int read_file(context ctx, int fd, void *buf, uint32_t n)
{
    (void)ctx; (void)fd; (void)buf; (void)n;
    assert(0);
    return -1;
}
static int exists(context ctx, const char *path)
{
    (void)ctx;
    assert(!strcmp(path, MASS_GC_KILL_SWITCH));
    ++gc_runs;
    return 1; /* stop before the realtime/mtime and deletion boundary */
}
static int timer_create_mock(context ctx, uint32_t period, int repeat, canopus_timer_callback_t cb, void *arg)
{
    (void)ctx;
    assert(period == 500u && repeat && cb == core_on_shared_tick && !arg);
    ++creates;
    return 3;
}
static int start(context ctx, int id) { (void)ctx; assert(id == 3); ++starts; return fail_start ? -1 : 0; }
static int stop(context ctx, int id) { (void)ctx; assert(id == 3); ++stops; return 0; }
static int destroy(context ctx, int id) { (void)ctx; assert(id == 3); ++destroys; return 0; }
static const struct canopus_time_obj timers = {
    .timer_create = timer_create_mock, .timer_start = start, .timer_stop = stop, .timer_destroy = destroy
};
static const struct canopus_fs_obj fs = {
    .open = open_file, .close = close_file, .read = read_file, .exists = exists
};
static const struct canopus_context_v1 ctx = {.fs = &fs, .time = &timers};

static void test_glass(void)
{
    fg_subsys_ensure_init(&ctx);
    assert(!g_fg.live_blur_enabled);
    opt_in = 1;
    g_fg.initialized = 0;
    fg_subsys_ensure_init(&ctx);
    assert(g_fg.live_blur_enabled);
    opt_out = 1;
    g_fg.initialized = 0;
    fg_subsys_ensure_init(&ctx);
    assert(!g_fg.live_blur_enabled);

    cc.area[0] = -432;
    fg_scene_t s = fg_read_scene();
    assert(!fg_capture_due(&s, &home, &cc, 999));
    assert(fg_capture_due(&s, &home, &cc, 1000));
    g_fg.cc_bg_valid = 1;
    g_fg.cc_last_act_scr = g_fg.cc_last_wf_root = &home;
    g_fg.cc_last_wf_desc = &cc;
    assert(!fg_capture_due(&s, &home, &cc, 60000));
    assert(fg_capture_due(&s, &app, &cc, 2000));
    assert(fg_capture_due(&s, &home, &app, 2000));
    g_fg.cc_refresh_pending = 1;
    assert(fg_capture_due(&s, &home, &cc, 2000));
    g_fg.cc_refresh_pending = 0;
    g_fg.live_blur_enabled = 1;
    assert(!fg_capture_due(&s, &home, &cc, 7999));
    assert(fg_capture_due(&s, &home, &cc, 8000));
    tile.area[0] = 431; tile.area[2] = 862;
    for (unsigned i = 0; i < 7; ++i) {
        cc.area[0] = i == 0 ? -431 : -432;
        notify = i == 1 ? &tile : NULL;
        widget = i == 2 ? &tile : NULL;
        launcher_root = i == 3 ? &tile : NULL;
        detail = i == 4;
        paused = i == 5;
        active = i == 6 ? &app : &home;
        s = fg_read_scene();
        assert(!fg_capture_due(&s, &home, &cc, 60000));
        assert(!fg_capture_due(&s, &app, &tile, 60000));
        g_fg.cc_bg_valid = 0;
        assert(!fg_capture_due(&s, &home, &cc, 60000));
        g_fg.cc_bg_valid = 1;
    }
    active = &home;
    g_fg.cc_blur_enabled = 0;
}

static void test_notifications(void)
{
    node label = {0}, icon = {0};
    node button = {.area={0,0,159,61}, .count=1, .children={&label}};
    node header = {.area={0,0,431,79}, .count=1, .opacity=255, .children={&button}};
    node badge = {.area={0,0,47,31}, .count=1, .children={&label}};
    node card = {.area={0,0,415,199}, .count=3, .children={&label,&icon,&badge}};
    node stack = {.area={0,0,431,219}, .count=1, .opacity=255, .children={&card}};
    node root = {.area={0,0,431,513}, .count=2, .children={&header,&stack}};
    fg_style_notify_cards(&root, NULL);
    assert(!header.opacity && !stack.opacity && !icon.opacity && !label.opacity);
    assert(button.opacity == 36 && button.radius == 31);
    assert(badge.opacity == 36 && badge.radius == 16 && card.opacity == 36);
    uint8_t pixels[36 * 4];
    fg_lv_draw_buf_t fb = {.header={.w=6, .h=6, .stride=24, .cf=O65M_FG_LV_CF_XRGB8888}, .data=pixels};
    memset(pixels, 255, sizeof(pixels));
    assert(fg_white_screen(&fb));
    fb.header.cf = O65M_FG_LV_CF_RGB565;
    fb.header.stride = 12;
    assert(fg_white_screen(&fb));
    memset(pixels, 0, sizeof(pixels));
    assert(!fg_white_screen(&fb));
    home.count = 2;
    home.children[0] = &launcher;
    home.children[1] = &root;
    assert(!fg_page_exposed(&launcher, &home));
    root.hidden = 1;
    assert(fg_page_exposed(&launcher, &home));
    home.count = 0;
}

static void test_schedule(void)
{
    mass_gc_subsys_activate(&ctx);
    g_eph.auto_enabled = 1;
    g_eph.check_in_s = EPH_BOOT_SETTLE_S;
    assert(!core_elapsed_seconds(0));
    for (unsigned sec = 2; sec <= 90; sec += 2) {
        ms += 2000;
        fail_clock = sec >= 20 && sec <= 40;
        uint32_t dt = core_elapsed_seconds(4);
        assert(dt == 2);
        mass_gc_subsys_tick(&ctx, dt);
        assert(gc_runs == (sec >= 60));
        assert(eph_auto_due(dt) == (sec == 90));
    }
    ms += 21568000u;
    uint32_t dt = core_elapsed_seconds(4);
    mass_gc_subsys_tick(&ctx, dt);
    assert(gc_runs == 1 && !eph_auto_due(dt));
    ms += 2000;
    dt = core_elapsed_seconds(4);
    mass_gc_subsys_tick(&ctx, dt);
    assert(gc_runs == 2 && !eph_auto_due(dt));
    ms += 30000;
    assert(eph_auto_due(core_elapsed_seconds(4)));
    g_eph.check_in_s = 0;
    g_eph.fail_cooldown_s = EPH_AUTO_FAIL_COOLDOWN_S;
    assert(!eph_auto_due(3598) && eph_auto_due(2));
    fail_clock = 1;
    assert(!core_elapsed_seconds(1));
    assert(core_elapsed_seconds(1) == 1);
    ms += 1000;
    fail_clock = 0;
    g_eph.auto_enabled = 0;
    mass_gc_subsys_deactivate(&ctx);
}

static void tick(void)
{
    ms += 500;
    core_on_shared_tick(&ctx, 3, NULL);
}

static void test_power(void)
{
    fail_start = 1;
    assert(core_start_timer(&ctx) < 0 && destroys == 1 && g_core.shared_timer_id < 0);
    fail_start = 0;
    assert(!core_start_timer(&ctx) && !core_start_timer(&ctx));
    assert(creates == 2 && starts == 2);
    g_core.conflict_mvg = 1;
    g_mvg.screen_on = 1;
    g_shot.fd_accel = -1;
    nb_subsys_ensure_init(&ctx);
    opens = clocks = 0;
    for (unsigned i = 0; i < 64; ++i) hc_subsys_tick(&ctx);
    assert(!opens);
    paused = 1;
    for (unsigned i = 0; i < 16; ++i) tick();
    assert(!clocks && !opens && !scans);
    paused = 0;
    g_mvg.screen_on = 0;
    for (unsigned i = 0; i < 4; ++i) tick();
    assert(!clocks && !opens && !scans);
    g_mvg.screen_on = 1;
    for (unsigned i = 0; i < 32; ++i) tick();
    assert(clocks == 8 && shot_reads == 8 && glass_reads == 8 && scans == 1);
    g_hc.enabled = 1;
    for (unsigned i = 0; i < 8; ++i) tick();
    assert(hc_reads == 1 && clocks == 16 && glass_reads == 10 && shot_reads == 10);
    g_hc.enabled = 0;
    active = &app;
    paused = 1; /* app in foreground, home suspended */
    for (unsigned i = 0; i < 4; ++i) tick();
    assert(clocks == 20 && glass_reads == 14 && shot_reads == 14 && hc_reads == 1);
    active = &home;
    paused = 0;
    g_nb.tasks[0].in_use = 1;
    g_nb.tasks[0].kind = NB_KIND_SCHEDULE;
    g_nb.tasks[0].fire_at = 200;
    unsigned polls = g_nb.tick_count;
    for (unsigned i = 1; i <= 4; ++i) {
        tick();
        assert(g_nb.tick_count == polls + i);
    }
    assert(clocks == 24 && shot_reads == 15 && glass_reads == 15);
    g_core.ticking = 1;
    tick();
    g_core.ticking = 0;
    core_stop_timer(&ctx);
    core_stop_timer(&ctx);
    tick();
    assert(clocks == 24 && stops == 1 && destroys == 2);
}

int main(void)
{
    test_glass();
    test_notifications();
    test_schedule();
    test_power();
    g_mvg.ctx = NULL;
    g_mvg.sys_vol_pct = 65;
    media_rc = -1;
    assert(mvg_api_set_media_volume(80, 0) < 0 && mvg_api_get_media_volume() == 65);
    media_rc = 0;
    assert(!mvg_api_set_media_volume(80, 0) && mvg_api_get_media_volume() == 80);
}
