/* Run the island's real poll, LVGL callbacks, timer and teardown on the host. */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "canopus_module_entry.h"

typedef struct {
    uint32_t flags;
    int32_t width, x;
    char text[64];
    void (*events[36])(void *);
} node;
static node objects[32], top;
static unsigned count, timers, deletes, writes, switches, auto_reads;
static int32_t saved = 100, current = 160, point[2];
static uint8_t automatic;
static uint32_t now;
static void *globals[32];
static uint32_t clock_ms(const struct canopus_context_v1 *ctx) { (void)ctx; return now; }
static int32_t get_level(void) { return saved; }
static int32_t get_current(void) { return current; }
static uint8_t get_auto(void) { ++auto_reads; return automatic; }
static void set_level(int32_t level)
{
    assert(!automatic && level >= 31 && level <= 255);
    ++writes;
    saved = level;
}
static void set_auto(uint8_t mode) { ++switches; automatic = mode; }
static void (*write_level)(int32_t) = set_level;
static void (*write_auto)(uint8_t) = set_auto;
static uint32_t volume(void) { return 5; }
static void mute(uint8_t *out, uint32_t key) { assert(key == 4); *out = 0; }
static void *layer(void *display) { (void)display; return &top; }
static void *create(void *parent, const void *copy)
{
    assert(parent && !copy && count < 32);
    node *n = &objects[count++];
    *n = (node){ .flags = 18 };
    return n;
}
static void destroy(void *root)
{
    node *n = root;
    assert(n == objects && count);
    if (n->events[35]) n->events[35](NULL);
    count = 0;
    ++deletes;
}
static void *add_event(void *obj, void *cb, uint32_t code, void *arg)
{
    assert(!arg && code < 36);
    ((node *)obj)->events[code] = cb;
    return obj;
}
static uint32_t get_code(void *event) { return *(uint32_t *)event; }
static void get_point(const void *dev, int32_t *out) { assert(dev == point); memcpy(out, point, sizeof(point)); }
static void add(void *obj, uint32_t flags) { ((node *)obj)->flags |= flags; }
static void clear(void *obj, uint32_t flags) { ((node *)obj)->flags &= ~flags; }
static void size(void *obj, int32_t w, int32_t h) { (void)h; ((node *)obj)->width = w; }
static void align_obj(void *obj, uint32_t a, int32_t x, int32_t y)
{ (void)a; (void)y; ((node *)obj)->x = x; }
static void label(void *obj, const char *text)
{
    assert(strlen(text) < sizeof(((node *)obj)->text));
    strcpy(((node *)obj)->text, text);
}
static void reset(void *obj) { (void)obj; }
static void mode(void *obj, uint32_t m) { (void)obj; (void)m; }
static void style(void *obj, uint32_t p, uint32_t v, uint32_t s)
{ (void)obj; (void)p; (void)v; (void)s; }
static void font(void *obj, const void *f, uint32_t a, uint32_t b)
{ (void)obj; (void)f; (void)a; (void)b; }
static void *start(void (*tick)(void *), uint32_t period, void *arg)
{ assert(tick && period && !arg && !timers); ++timers; return &timers; }
static void stop(void *timer) { assert(timer == &timers && timers == 1); --timers; }

#undef FW_LV_LABEL_CREATE
#undef FW_LV_LABEL_SET_TEXT
#undef FW_LVX_STYLE_APPLY
#undef FW_LV_TIMER_CREATE
#undef FW_LV_TIMER_DEL
#define FW_LV_TIMER_CREATE start
#define FW_LV_TIMER_DEL stop
#define FW_LV_GLOBAL_PTR globals
#define FW_LV_LAYER_TOP layer
#define FW_LV_OBJ_CREATE create
#define FW_LV_OBJ_DELETE destroy
#define FW_LV_OBJ_ADD_EVENT_CB add_event
#define FW_LV_EVENT_GET_CODE get_code
#define FW_LV_INDEV_GET_POINT get_point
#define FW_LV_OBJ_ADD_FLAG add
#define FW_LV_OBJ_CLEAR_FLAG clear
#define FW_LV_OBJ_SET_SIZE size
#define FW_LV_OBJ_ALIGN align_obj
#define FW_LV_OBJ_REMOVE_STYLE_ALL reset
#define FW_LV_OBJ_SET_LOCAL_STYLE_PROP style
#define FW_LV_LABEL_CREATE create
#define FW_LV_LABEL_SET_TEXT label
#define FW_LV_LABEL_SET_LONG_MODE mode
#define FW_LVX_STYLE_APPLY font
#define FW_SCREEN_GET_BRIGHTNESS get_level
#define FW_SCREEN_CURRENT_BRIGHTNESS get_current
#define FW_SCREEN_SET_BRIGHTNESS write_level
#define FW_SCREEN_GET_AUTO_BRIGHTNESS get_auto
#define FW_SCREEN_SET_AUTO_BRIGHTNESS write_auto
#define FW_MEDIA_GET_VOLUME volume
#define FW_SYS_STATE_GET mute
#include "o65m_core.c"

static void touch(uint32_t code, int x, int y)
{
    node *inner = g_mvg.pill_inner;
    point[0] = MVG_SCREEN_W / 2 + x;
    point[1] = g_mvg.pill_last_y + 1 + y;
    assert(inner->events[code]);
    inner->events[code](&code);
}
static void tap_auto(void)
{
    touch(1, 70, 30);
    touch(2, 70, 30);
    touch(8, 70, 30);
    touch(7, 70, 30);
    assert(g_mvg.pill_state == MVG_ISLAND_BANNER && !g_mvg.brightness.touch);
}
static void frames(unsigned n)
{
    while (n-- && timers) {
        now += 16;
        mvg_pill_tick(&timers);
    }
}
static void check_closed(void)
{
    assert(!timers && !count && !g_mvg.pill_root && !g_mvg.pill_inner);
    assert(!g_mvg.brightness.active && !g_mvg.brightness.touch && !g_mvg.brightness.thumb);
    assert(!g_mvg.pill_timer && !g_mvg.pill_btn_pri && !g_mvg.pill_prog_fill);
}

int main(void)
{
    static const struct canopus_time_obj time = { .monotonic_ms = clock_ms };
    static const struct canopus_context_v1 ctx = { .time = &time };
    globals[0x50 / sizeof(void *)] = point;
    g_mvg.ctx = &ctx;
    g_mvg.screen_on = g_mvg.status_island_enabled = 1;
    assert(mvg_brightness_hit(-148, 58) == BR_SLIDER && mvg_brightness_hit(148, 109) == BR_SLIDER);
    assert(mvg_brightness_hit(149, 84) == BR_BODY && mvg_brightness_hit(0, 57) == BR_BODY);
    assert(mvg_brightness_hit(-12, 10) == BR_AUTO && mvg_brightness_hit(148, 30) == BR_BODY);
    assert(mvg_brightness_level(-300) == 31 && mvg_brightness_level(300) == 255);
    assert(mvg_brightness_percent(-1) == 0 && mvg_brightness_percent(300) == 100);
    assert(mvg_brightness_level(0) == 143 && mvg_brightness_percent(143) == 50);
    for (int x = -132; x < 132; ++x)
        assert(mvg_brightness_level(x) <= mvg_brightness_level(x + 1));

    mvg_poll_system_status_island();
    saved += 5;
    mvg_poll_system_status_island();
    assert(!auto_reads && !timers);
    saved++;
    mvg_poll_system_status_island();
    frames(40);
    assert(g_mvg.brightness.active && timers == 1);
    assert(!(((node *)g_mvg.pill_btn_pri)->flags & (MVG_FLAG_CLICKABLE | MVG_FLAG_HIDDEN)));
    assert(!(((node *)g_mvg.pill_prog_bg)->flags & (MVG_FLAG_CLICKABLE | MVG_FLAG_HIDDEN)));
    uint32_t id = g_mvg.pill_active_id;
    g_mvg.pill_remaining_ms = 1;
    touch(1, -148, 84);
    assert(saved == 31 && g_mvg.pill_remaining_ms == BR_TIMEOUT_MS);
    touch(2, 0, 84);
    assert(saved == 31 && !strcmp(((node *)g_mvg.pill_label)->text, "亮度 50%"));
    assert(((node *)g_mvg.pill_prog_fill)->width == 148);
    mvg_poll_system_status_island();
    assert(g_mvg.pill_active_id == id && g_mvg.pill_progress == 50);
    frames(6);
    touch(2, 200, 84);
    assert(saved == 255 && g_mvg.pill_progress == 100);
    touch(8, 0, 30); /* release above track must not toggle */
    touch(7, 0, 30);
    assert(saved == 143 && writes == 3 && !switches && g_mvg.status_last_bright == saved);
    g_mvg.pill_remaining_ms = 1;
    tap_auto();
    assert(automatic && switches == 1 && g_mvg.brightness.level == current);
    assert(g_mvg.pill_remaining_ms == BR_TIMEOUT_MS);
    assert(!strcmp(((node *)g_mvg.pill_btn_pri_lbl)->text, "自动亮度 开"));
    current = 180;
    frames(2);
    mvg_poll_system_status_island();
    assert(g_mvg.brightness.level == 180 && g_mvg.pill_remaining_ms < BR_TIMEOUT_MS);
    tap_auto();
    assert(!automatic && switches == 2 && saved == 180);
    touch(1, 50, 30);
    touch(2, 50, 84);
    touch(8, 50, 30);
    assert(!automatic && switches == 2);
    tap_auto();
    write_auto = NULL;
    touch(1, 0, 84);
    touch(8, 0, 84);
    assert(automatic && saved == 180);
    write_auto = set_auto;
    touch(1, 0, 84);
    touch(2, 132, 84);
    touch(3, 132, 84);
    touch(8, 132, 84);
    assert(!automatic && saved == 143 && g_mvg.pill_progress == 50);
    write_level = NULL;
    touch(1, -132, 84);
    touch(8, -132, 84);
    assert(saved == 143 && g_mvg.pill_progress == 50);
    write_level = set_level;
    g_mvg.pill_remaining_ms = 1;
    frames(1);
    assert(g_mvg.pill_closing && !(((node *)g_mvg.pill_inner)->flags & MVG_FLAG_CLICKABLE));
    touch(1, -132, 84);
    assert(saved == 143);
    frames(100);
    check_closed();
    unsigned reads = auto_reads;
    mvg_poll_system_status_island();
    assert(auto_reads == reads && !timers && deletes == 1);
    mvg_show_brightness(saved);
    frames(40);
    touch(1, 0, 84);
    destroy(g_mvg.pill_root);
    mvg_close_pill();
    check_closed();
    assert(deletes == 2);
    mvg_show_brightness(saved);
    g_core.sleeping = 1;
    frames(1);
    check_closed();
}
