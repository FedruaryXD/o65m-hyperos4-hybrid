/* Host LVGL fixture for real event and layout callbacks, including stale events. */
#include <assert.h>
#include <string.h>
#define O65M_HC_HOST_TEST
#include "core_honeycomb.inc.c"
static hc_state_t g_hc;
struct obj {
    uintptr_t class_id;
    int32_t coords[4], x, y, opa;
};
static struct obj parent = {0, {10, 20, 441, 533}, 0, 0, 0};
static struct obj a = {1, {30, 80, 125, 175}, 0, 0, 0}, b = {2, {120, 120, 215, 215}, 0, 0, 0};
static struct obj wrapper, extra[4];
static struct obj *children[] = {&a, &b, extra, extra+1, extra+2, extra+3};
static void *root;
static unsigned count = 2, removes;
#define FW_LAUNCHER_ROOT_PTR (&root)
static void *current = &parent, *device;
static int x, y;
static uintptr_t generation;
static int timer;
#define FW_LAUNCHER_SUB_PTR (&current)
#define CALL_FW(t, f) mock_##f
#undef FW_LV_IMAGE_SET_SCALE
#define FW_LV_IMAGE_SET_SCALE 1
static uintptr_t fg_image_class;
static unsigned scales;
static void mock_FW_LV_IMAGE_SET_SCALE(struct obj *child, uint32_t scale)
{
    assert(child == &a && scale > 0);
    ++scales;
}
#define FG_EVENT_ALL 0
#define FG_EVENT_DELETE 35
#define FG_EVENT_SCROLL_BEGIN 9
#define FG_EVENT_SCROLL 12
#define FG_EVENT_SCROLL_END 11
#define FG_ALIGN_CENTER 9
#define FG_STYLE_IMAGE_OPA 1
#define fg_ptr_valid(p) ((p) != 0)
#define fg_now_ms() 1
#define hc_emit_haptic_tick(c) ((void)0)
#define mock_FW_LV_OBJ_GET_CHILD_COUNT(p) ((p) == &parent ? count : ((p) == root || (p) == &wrapper ? 1u : 0u))
#define mock_FW_LV_OBJ_GET_CHILD(p, i) ((p) == root ? &wrapper : ((p) == &wrapper ? &parent : children[i]))
#define mock_FW_LV_OBJ_INVALIDATE(p) ((void)0)
#define mock_FW_LV_OBJ_REMOVE_EVENT_CB(p, cb) (++removes)
#define mock_FW_LV_OBJ_ADD_EVENT_CB(p, cb, t, d) (generation = (uintptr_t)(d))
#define mock_FW_LV_TIMER_CREATE(cb, ms, d) (&timer)
#define mock_FW_LV_TIMER_DEL(t) ((void)0)
#define mock_FW_LV_EVENT_GET_CODE(e) (*(int *)(e))
#define canopus_fw_lv_event_get_user_data(e) ((void *)generation)
#define canopus_fw_lv_obj_get_scroll_x(p) 3
#define canopus_fw_lv_obj_get_scroll_y(p) 5
#define mvg_lv_indev_active() device
static void mock_FW_LV_INDEV_GET_POINT(void *dev, int32_t *pt)
{
    assert(dev == &a);
    pt[0] = x;
    pt[1] = y;
}
static void canopus_fw_lv_obj_get_coords(struct obj *o, void *p)
{
    memcpy(p, o->coords, sizeof(o->coords));
}
static void mock_FW_LV_OBJ_ALIGN(struct obj *o, int align, int dx, int dy)
{
    assert(align == FG_ALIGN_CENTER);
    o->x = dx;
    o->y = dy;
}
#define mock_FW_LV_OBJ_SET_LOCAL_STYLE_PROP(ch, prop, val, selector) (((struct obj *)(ch))->opa = (val))
#include "core_honeycomb_lvgl.inc.c"
int main(void)
{
    g_hc.enabled = 1;
    hc_attach_lsub(current);
    assert(!scales);
    fg_image_class = 1;
    hc_apply_layout_to_lsub(current);
    assert(scales == 1);
    int code = FG_EVENT_SCROLL_BEGIN;
    hc_on_lsub_event(&code);
    assert(!g_hc.dragging);
    device = &a;
    x = 100;
    y = 100;
    hc_on_lsub_event(&code);
    code = FG_EVENT_SCROLL;
    x = 155;
    y = 170;
    hc_on_lsub_event(&code);
    assert(g_hc.spring_pan_x.target > 0 && g_hc.spring_pan_y.target > 0);
    code = FG_EVENT_SCROLL_END;
    device = 0;
    hc_on_lsub_event(&code);
    assert(!g_hc.dragging);
    hc_anim_timer_cb(&timer);
    children[0] = &b;
    children[1] = &a;
    hc_detach_lsub();
    assert(a.x == 20 - 168 + 3 && a.y == 60 - 209 + 5 && a.opa == 255);
    assert(b.x == 110 - 168 + 3 && b.y == 100 - 209 + 5 && b.opa == 255);
    uintptr_t old = generation;
    hc_attach_lsub(current);
    generation = old;
    code = FG_EVENT_DELETE;
    hc_on_lsub_event(&code);
    assert(g_hc.attached);
    generation = g_hc.generation;
    hc_on_lsub_event(&code);
    assert(!g_hc.attached);

    root = &timer;
    current = &wrapper;
    count = 6;
    assert(hc_find_icon_container(root, current, 0) == &parent);
    hc_attach_lsub(&parent);
    device = &a;
    code = FG_EVENT_SCROLL_BEGIN;
    hc_on_lsub_event(&code);
    assert(g_hc.dragging && g_hc.anim_timer == &timer);
    hc_anim_timer_cb(&wrapper);
    assert(g_hc.anim_timer == &timer);
    count = 2;
    assert(!hc_find_icon_container(root, current, 0));
    hc_detach_lsub();
    assert(!g_hc.dragging && !g_hc.anim_timer && removes == 2);
    assert(a.x == 20 - 168 + 3 && a.y == 60 - 209 + 5 && a.opa == 255);
    count = HC_MAX_ITEMS + 1;
    assert(!hc_find_icon_container(root, current, 0));
}
