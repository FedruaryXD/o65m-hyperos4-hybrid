/*
 * core_honeycomb.inc.c — Apple Watch Honeycomb App List Engine for o65m (432x514)
 *
 * Pure C99 + Cortex-M55 FPU (zero malloc, zero libc, zero libm, zero __aeabi_*).
 *
 * Design:
 *   - Compact pointy-top hexagonal axial coordinate cluster (q, r) supporting 1..60
 *     apps (30 apps form an exact 1 + 6 + 12 + 11 compact cluster).
 *   - Asymmetric elliptical radial falloff tailored for the 432x514 vertical
 *     rectangular display (ry > rx) so vertical neighbors remain readable while
 *     outer corners smoothly shrink and fade.
 *   - Reuses o65m_motion_vg.h damped spring physics (o65m_spring_t):
 *       * Drag tracking:  O65M_SPRING_SNAPPY
 *       * Inertia/rebound: O65M_SPRING_LIQUID
 *       * Zoom detents:   O65M_SPRING_SMOOTH + CANOPUS_HAPTIC_TICK
 *   - Runtime toggle: /data/enable_honeycomb (default OFF -> zero overhead, zero
 *     intervention). Also supports file-based control commands at
 *     /tmp/honeycomb_cmd.txt ("on", "off", "diag", "zoom <val>") and diagnostic
 *     dump at /data/honeycomb_diag.
 *
 * Strictly verified firmware symbols only:
 *   - Currently NO verified symbols in this repository for:
 *       * Factory settings "app view" 4th menu item (icon-only / icon+text / list)
 *       * lv_obj_set_pos, lv_image_set_scale, lv_obj_set_style_transform_scale
 *       * Crown / rotary encoder lv_indev input device
 *   - Unverified symbol macros below default to 0u (compile-time disabled stubs).
 *     Once extracted from vela_ap.bin, define them to enable native scaling and
 *     crown zoom in one line without changing engine logic.
 *   - Route A MVP uses only already-verified LVGL APIs:
 *       FW_LAUNCHER_ROOT_PTR (0x61b898c8), FW_LAUNCHER_SUB_PTR (0x61b898cc),
 *       FW_LV_OBJ_GET_CHILD_COUNT, FW_LV_OBJ_GET_CHILD, FW_LV_OBJ_ALIGN,
 *       FW_LV_OBJ_SET_LOCAL_STYLE_PROP, FW_LV_OBJ_ADD_EVENT_CB,
 *       FW_LV_OBJ_REMOVE_EVENT_CB, FW_LV_OBJ_INVALIDATE, FW_LV_INDEV_GET_POINT,
 *       FW_LV_TIMER_CREATE, FW_LV_TIMER_DEL.
 *   - Original child CLICKED callbacks are never removed or replaced.
 */

#ifndef O65M_CORE_HONEYCOMB_INC_C
#define O65M_CORE_HONEYCOMB_INC_C

#include <stdint.h>

#ifdef O65M_HC_HOST_TEST
#include "o65m_motion_vg.h"
#endif

/* --------------------------------------------------------------------------
 * Geometry & Tuning Constants (432x514 vertical rectangular display)
 * -------------------------------------------------------------------------- */
#define HC_SCREEN_W               432.0f
#define HC_SCREEN_H               514.0f
#define HC_CENTER_X               (HC_SCREEN_W * 0.5f) /* 216.0f */
#define HC_CENTER_Y               (HC_SCREEN_H * 0.5f) /* 257.0f */

#define HC_MAX_ITEMS              60u
#define HC_SQRT3                  1.7320508f
#define HC_SQRT3_HALF             0.8660254f

#define HC_ICON_BASE_PX           96.0f
#define HC_HEX_SPACING            104.0f /* > 96.0f ensures zero overlap at zoom=1.0 */
#define HC_FALLOFF_RX             232.0f
#define HC_FALLOFF_RY             310.0f /* ry > rx for 432x514 portrait screen */
#define HC_FALLOFF_NORM_MAX       1.15f
#define HC_CORNER_PULL_MAX        0.14f

#define HC_SCALE_CENTER           1.00f
#define HC_SCALE_MIN              0.42f
#define HC_OPA_CENTER             255u
#define HC_OPA_MIN                96u

#define HC_ZOOM_DEFAULT           1.00f
#define HC_ZOOM_MIN               0.55f
#define HC_ZOOM_MAX               1.35f
#define HC_ZOOM_STEP              0.15f
#define HC_ZOOM_DETENT_COUNT      5

#define HC_DRAG_INERTIA_GAIN      0.16f
#define HC_ANIM_TIMER_MS          16u    /* 60 FPS target when active */
#define HC_FRAME_DT_DEFAULT       0.016f
#define HC_FRAME_DT_MAX           0.050f

#define HC_FLAG_PATH              "/data/enable_honeycomb"
#define HC_DIAG_PATH              "/data/honeycomb_diag"
#define HC_CMD_PATH               "/tmp/honeycomb_cmd.txt"

/* --------------------------------------------------------------------------
 * Optional Unverified Firmware Symbol Placeholders (0u = disabled until found)
 * -------------------------------------------------------------------------- */
#ifndef FW_LV_OBJ_SET_POS
#define FW_LV_OBJ_SET_POS                  0u
#endif
#ifndef FW_LV_IMAGE_SET_SCALE
#define FW_LV_IMAGE_SET_SCALE              0u
#endif
#ifndef FW_LV_OBJ_SET_STYLE_TRANSFORM_SCALE
#define FW_LV_OBJ_SET_STYLE_TRANSFORM_SCALE 0u
#endif
#ifndef FW_LV_INDEV_ENCODER_GET_DIFF
#define FW_LV_INDEV_ENCODER_GET_DIFF       0u
#endif
#ifndef FW_SETTINGS_LAUNCHER_VIEW_MENU
#define FW_SETTINGS_LAUNCHER_VIEW_MENU     0u
#endif

/* --------------------------------------------------------------------------
 * Pure C99 + M55 FPU Math Helpers (zero libm / zero __aeabi_*)
 * -------------------------------------------------------------------------- */
static inline float hc_absf(float x)
{
    return (x < 0.0f) ? -x : x;
}

static inline float hc_clampf(float x, float lo, float hi)
{
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

static inline float hc_sqrtf(float x)
{
    if (x <= 0.0f) return 0.0f;
#if defined(__ARM_ARCH) && defined(__ARM_FP) && (__ARM_FP & 4)
    float out;
    __asm__("vsqrt.f32 %0, %1" : "=t"(out) : "t"(x));
    return out;
#else
    float g = (x >= 1.0f) ? x * 0.5f : 1.0f;
    for (int i = 0; i < 8; i++) {
        g = 0.5f * (g + x / g);
    }
    return g;
#endif
}

static inline int32_t hc_round_i32(float x)
{
    return (x >= 0.0f) ? (int32_t)(x + 0.5f) : (int32_t)(x - 0.5f);
}

/* --------------------------------------------------------------------------
 * Data Structures
 * -------------------------------------------------------------------------- */
typedef struct {
    int8_t  q;
    int8_t  r;
    float   base_x; /* unscaled hex center offset relative to cluster origin */
    float   base_y;
    float   cx;     /* final screen-space center X (0..432) */
    float   cy;     /* final screen-space center Y (0..514) */
    float   scale;  /* [HC_SCALE_MIN .. HC_SCALE_CENTER] */
    float   dist_n; /* normalized elliptical distance from screen center */
    uint8_t opa;    /* [HC_OPA_MIN .. HC_OPA_CENTER] */
    uint8_t visible;
} hc_item_t;

typedef struct {
    int32_t x1;
    int32_t y1;
    int32_t w;
    int32_t h;
    uint8_t valid;
} hc_orig_rect_t;

typedef struct {
    /* Core engine state */
    uint8_t        enabled;
    uint8_t        dragging;
    uint8_t        animating;
    uint8_t        attached;
    uint8_t        layout_dirty;
    uint8_t        item_count;
    int8_t         last_zoom_detent;
    uint8_t        pending_haptic_tick;

    /* Interaction & pan/zoom springs (reuses o65m_motion_vg.h) */
    o65m_spring_t  spring_pan_x;
    o65m_spring_t  spring_pan_y;
    o65m_spring_t  spring_zoom;

    float          bound_max_x;
    float          bound_max_y;
    float          drag_start_x;
    float          drag_start_y;
    float          drag_last_x;
    float          drag_last_y;
    float          drag_pan_x0;
    float          drag_pan_y0;
    float          drag_vel_x;
    float          drag_vel_y;

    /* Cluster items */
    hc_item_t      items[HC_MAX_ITEMS];

    /* Runtime LVGL attachment state (target build only) */
    void          *attached_lsub;
    void          *anim_timer;
    uint32_t       last_step_ms;
    uint32_t       last_diag_ms;
    uint32_t       rearrange_count;
    uint32_t       cmd_poll_ticks;
    uint8_t        haptic_cb_enabled;
    hc_orig_rect_t orig_rects[HC_MAX_ITEMS];
} hc_state_t;

#ifndef O65M_HC_HOST_TEST
static hc_state_t g_hc;
#endif

/* --------------------------------------------------------------------------
 * Compact Hexagonal Axial Coordinate Cluster Generator
 * Ring 0: 1 item  (total 1)
 * Ring 1: 6 items (total 7)
 * Ring 2: 12 items (total 19)
 * Ring 3: 18 items (total 37; first 30 = 1 + 6 + 12 + 11)
 * Ring 4: 24 items (total 61; clamped to HC_MAX_ITEMS = 60)
 * -------------------------------------------------------------------------- */
static void hc_gen_hex_cluster(hc_state_t *st, uint32_t count)
{
    static const int8_t dirs[6][2] = {
        { 1,  0}, { 0,  1}, {-1,  1},
        {-1,  0}, { 0, -1}, { 1, -1}
    };
    uint32_t idx = 0u;
    int32_t ring = 1;
    float min_x = 0.0f, max_x = 0.0f;
    float min_y = 0.0f, max_y = 0.0f;

    if (!st) return;
    if (count > HC_MAX_ITEMS) count = HC_MAX_ITEMS;
    st->item_count = (uint8_t)count;

    if (count == 0u) {
        st->bound_max_x = 0.0f;
        st->bound_max_y = 0.0f;
        return;
    }

    /* Ring 0 center */
    st->items[0].q = 0;
    st->items[0].r = 0;
    st->items[0].base_x = 0.0f;
    st->items[0].base_y = 0.0f;
    idx = 1u;

    while (idx < count && ring <= 4) {
        /* Start at corner (-ring, +ring) -> walk 6 sides clockwise */
        int32_t q = dirs[4][0] * ring;
        int32_t r = dirs[4][1] * ring;
        for (int side = 0; side < 6 && idx < count; side++) {
            for (int step = 0; step < ring && idx < count; step++) {
                float bx = HC_HEX_SPACING * (HC_SQRT3 * (float)q + HC_SQRT3_HALF * (float)r);
                float by = HC_HEX_SPACING * (1.5f * (float)r);
                st->items[idx].q = (int8_t)q;
                st->items[idx].r = (int8_t)r;
                st->items[idx].base_x = bx;
                st->items[idx].base_y = by;
                if (bx < min_x) min_x = bx;
                if (bx > max_x) max_x = bx;
                if (by < min_y) min_y = by;
                if (by > max_y) max_y = by;
                idx++;
                q += dirs[side][0];
                r += dirs[side][1];
            }
        }
        ring++;
    }

    st->bound_max_x = (hc_absf(min_x) > hc_absf(max_x)) ? hc_absf(min_x) : hc_absf(max_x);
    st->bound_max_y = (hc_absf(min_y) > hc_absf(max_y)) ? hc_absf(min_y) : hc_absf(max_y);
    st->layout_dirty = 1u;
}

static void hc_update_pan_bounds(const hc_state_t *st, float zoom,
                                 float *out_max_x, float *out_max_y)
{
    /* Allow dragging any outer icon cleanly to center, with small margin */
    float mx = st->bound_max_x * zoom;
    float my = st->bound_max_y * zoom;
    if (out_max_x) *out_max_x = mx;
    if (out_max_y) *out_max_y = my;
}

static void hc_engine_init(hc_state_t *st, uint32_t item_count)
{
    if (!st) return;
    st->dragging = 0u;
    st->animating = 0u;
    st->attached = 0u;
    st->layout_dirty = 1u;
    st->pending_haptic_tick = 0u;
    st->drag_vel_x = 0.0f;
    st->drag_vel_y = 0.0f;
    o65m_spring_init(&st->spring_pan_x, 0.0f, O65M_SPRING_LIQUID);
    o65m_spring_init(&st->spring_pan_y, 0.0f, O65M_SPRING_LIQUID);
    o65m_spring_init(&st->spring_zoom, HC_ZOOM_DEFAULT, O65M_SPRING_SMOOTH);
    st->last_zoom_detent = (int8_t)hc_round_i32((HC_ZOOM_DEFAULT - HC_ZOOM_MIN) / HC_ZOOM_STEP);
    hc_gen_hex_cluster(st, item_count);
}

/* --------------------------------------------------------------------------
 * Asymmetric Elliptical Radial Falloff Projection (432x514 Portrait)
 * -------------------------------------------------------------------------- */
static void hc_compute_layout(hc_state_t *st)
{
    uint32_t i;
    float zoom, pan_x, pan_y;
    if (!st) return;

    zoom = hc_clampf(st->spring_zoom.value, HC_ZOOM_MIN, HC_ZOOM_MAX);
    pan_x = st->spring_pan_x.value;
    pan_y = st->spring_pan_y.value;

    for (i = 0u; i < (uint32_t)st->item_count; i++) {
        hc_item_t *it = &st->items[i];
        float dx = it->base_x * zoom + pan_x;
        float dy = it->base_y * zoom + pan_y;
        float nx = dx / HC_FALLOFF_RX;
        float ny = dy / HC_FALLOFF_RY;
        float dist_n = hc_sqrtf(nx * nx + ny * ny);
        float t = hc_clampf(dist_n / HC_FALLOFF_NORM_MAX, 0.0f, 1.0f);
        /* Smoothstep cubic falloff: flat readable peak at center, smooth edge */
        float s = t * t * (3.0f - 2.0f * t);
        float scale = HC_SCALE_MIN + (HC_SCALE_CENTER - HC_SCALE_MIN) * (1.0f - s);
        float pull = 1.0f - HC_CORNER_PULL_MAX * s;
        float opa_f = (float)HC_OPA_MIN + (float)(HC_OPA_CENTER - HC_OPA_MIN) * (1.0f - s);
        float cx = HC_CENTER_X + dx * pull;
        float cy = HC_CENTER_Y + dy * pull;

        it->dist_n = dist_n;
        it->scale = hc_clampf(scale, HC_SCALE_MIN, HC_SCALE_CENTER);
        it->cx = cx;
        it->cy = cy;
        it->opa = (uint8_t)hc_clampf(opa_f + 0.5f, (float)HC_OPA_MIN, (float)HC_OPA_CENTER);
        /* Off-screen cull margin (half max icon size) */
        it->visible = (cx >= -60.0f && cx <= (HC_SCREEN_W + 60.0f) &&
                       cy >= -60.0f && cy <= (HC_SCREEN_H + 60.0f)) ? 1u : 0u;
    }
    st->layout_dirty = 0u;
}

/* --------------------------------------------------------------------------
 * Interaction & Spring Control API (Touch Drag + Crown Zoom Interface)
 * -------------------------------------------------------------------------- */
static void hc_set_spring_preset(o65m_spring_t *s, o65m_spring_preset_t preset)
{
    if (!s) return;
    if (preset == O65M_SPRING_SNAPPY) {
        s->stiffness = 380.0f;
        s->damping   = 28.0f;
    } else if (preset == O65M_SPRING_LIQUID) {
        s->stiffness = 220.0f;
        s->damping   = 19.0f;
    } else if (preset == O65M_SPRING_BOUNCY) {
        s->stiffness = 300.0f;
        s->damping   = 14.0f;
    } else {
        s->stiffness = 180.0f;
        s->damping   = 27.0f;
    }
}

static void hc_on_drag_start(hc_state_t *st, float x, float y)
{
    if (!st || !st->enabled) return;
    st->dragging = 1u;
    st->animating = 1u;
    st->drag_start_x = x;
    st->drag_start_y = y;
    st->drag_last_x = x;
    st->drag_last_y = y;
    st->drag_pan_x0 = st->spring_pan_x.value;
    st->drag_pan_y0 = st->spring_pan_y.value;
    st->drag_vel_x = 0.0f;
    st->drag_vel_y = 0.0f;
    hc_set_spring_preset(&st->spring_pan_x, O65M_SPRING_SNAPPY);
    hc_set_spring_preset(&st->spring_pan_y, O65M_SPRING_SNAPPY);
}

static void hc_on_drag_move(hc_state_t *st, float x, float y)
{
    float max_x, max_y, tx, ty;
    if (!st || !st->enabled || !st->dragging) return;

    /* Simple instantaneous drag velocity estimate (px/s assuming ~16ms tick) */
    st->drag_vel_x = (x - st->drag_last_x) * (1.0f / HC_FRAME_DT_DEFAULT);
    st->drag_vel_y = (y - st->drag_last_y) * (1.0f / HC_FRAME_DT_DEFAULT);
    st->drag_last_x = x;
    st->drag_last_y = y;

    tx = st->drag_pan_x0 + (x - st->drag_start_x);
    ty = st->drag_pan_y0 + (y - st->drag_start_y);

    /* Rubber-band resistance past cluster bounds */
    hc_update_pan_bounds(st, st->spring_zoom.target, &max_x, &max_y);
    if (tx > max_x) tx = max_x + (tx - max_x) * 0.25f;
    else if (tx < -max_x) tx = -max_x + (tx + max_x) * 0.25f;
    if (ty > max_y) ty = max_y + (ty - max_y) * 0.25f;
    else if (ty < -max_y) ty = -max_y + (ty + max_y) * 0.25f;

    o65m_spring_retarget(&st->spring_pan_x, tx);
    o65m_spring_retarget(&st->spring_pan_y, ty);
    st->animating = 1u;
    st->layout_dirty = 1u;
}

static void hc_on_drag_end(hc_state_t *st, float vx, float vy)
{
    float max_x, max_y, tx, ty;
    if (!st || !st->enabled) return;
    st->dragging = 0u;
    hc_set_spring_preset(&st->spring_pan_x, O65M_SPRING_LIQUID);
    hc_set_spring_preset(&st->spring_pan_y, O65M_SPRING_LIQUID);

    tx = st->spring_pan_x.value + vx * HC_DRAG_INERTIA_GAIN;
    ty = st->spring_pan_y.value + vy * HC_DRAG_INERTIA_GAIN;

    hc_update_pan_bounds(st, st->spring_zoom.target, &max_x, &max_y);
    tx = hc_clampf(tx, -max_x, max_x);
    ty = hc_clampf(ty, -max_y, max_y);

    o65m_spring_retarget(&st->spring_pan_x, tx);
    o65m_spring_retarget(&st->spring_pan_y, ty);
    o65m_spring_impulse(&st->spring_pan_x, vx * 0.20f);
    o65m_spring_impulse(&st->spring_pan_y, vy * 0.20f);
    st->animating = 1u;
    st->layout_dirty = 1u;
}

static void hc_set_zoom(hc_state_t *st, float new_zoom)
{
    float clamped, max_x, max_y;
    int8_t detent;
    if (!st || !st->enabled) return;
    clamped = hc_clampf(new_zoom, HC_ZOOM_MIN, HC_ZOOM_MAX);
    o65m_spring_retarget(&st->spring_zoom, clamped);

    detent = (int8_t)hc_round_i32((clamped - HC_ZOOM_MIN) / HC_ZOOM_STEP);
    if (detent != st->last_zoom_detent) {
        st->last_zoom_detent = detent;
        st->pending_haptic_tick = 1u;
    }

    /* Re-clamp pan target so zooming out pulls view cleanly back onto cluster */
    hc_update_pan_bounds(st, clamped, &max_x, &max_y);
    o65m_spring_retarget(&st->spring_pan_x, hc_clampf(st->spring_pan_x.target, -max_x, max_x));
    o65m_spring_retarget(&st->spring_pan_y, hc_clampf(st->spring_pan_y.target, -max_y, max_y));
    st->animating = 1u;
    st->layout_dirty = 1u;
}

/* Crown / rotary encoder hook (ready once FW_LV_INDEV_ENCODER_GET_DIFF is found) */
static void __attribute__((unused)) hc_on_crown_delta(hc_state_t *st, int32_t steps)
{
    if (!st || !st->enabled || steps == 0) return;
    hc_set_zoom(st, st->spring_zoom.target + (float)steps * 0.08f);
}

/* Returns 1 if animation is still active, 0 if all springs settled */
static int hc_step(hc_state_t *st, float dt_sec)
{
    int active = 0;
    if (!st || !st->enabled) return 0;
    if (dt_sec <= 0.0f) dt_sec = HC_FRAME_DT_DEFAULT;
    if (dt_sec > HC_FRAME_DT_MAX) dt_sec = HC_FRAME_DT_MAX;

    active |= o65m_spring_step(&st->spring_pan_x, dt_sec);
    active |= o65m_spring_step(&st->spring_pan_y, dt_sec);
    active |= o65m_spring_step(&st->spring_zoom, dt_sec);

    if (active || st->layout_dirty) {
        hc_compute_layout(st);
    }
    st->animating = (active || st->dragging) ? 1u : 0u;
    return st->animating ? 1 : 0;
}

/* ==========================================================================
 * Target Runtime Integration (excluded during host unit tests)
 * ========================================================================== */
#ifndef O65M_HC_HOST_TEST

static void hc_emit_haptic_tick(const struct canopus_context_v1 *ctx)
{
    if (!g_hc.pending_haptic_tick) return;
    g_hc.pending_haptic_tick = 0u;
    if (ctx && ctx->haptics && ctx->haptics->vibrate_preset) {
        (void)ctx->haptics->vibrate_preset(ctx, CANOPUS_HAPTIC_TICK);
    }
}

static uint32_t hc_read_small_file(const struct canopus_context_v1 *ctx,
                                   const char *path, char *buf, uint32_t cap)
{
    int32_t fd;
    int32_t n;
    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->read || !ctx->fs->close) return 0u;
    if (!buf || cap < 2u) return 0u;
    fd = ctx->fs->open(ctx, path, CANOPUS_FS_READ);
    if (fd < 0) return 0u;
    n = ctx->fs->read(ctx, fd, buf, cap - 1u);
    (void)ctx->fs->close(ctx, fd);
    if (n <= 0) return 0u;
    buf[n] = '\0';
    return (uint32_t)n;
}

static int hc_str_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static int hc_starts_with(const char *s, const char *pfx)
{
    while (*pfx) {
        if (*s != *pfx) return 0;
        s++;
        pfx++;
    }
    return 1;
}

static float hc_parse_simple_float(const char *s)
{
    float val = 0.0f;
    float frac = 0.1f;
    int neg = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') {
        neg = 1;
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        val = val * 10.0f + (float)(*s - '0');
        s++;
    }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            val += (float)(*s - '0') * frac;
            frac *= 0.1f;
            s++;
        }
    }
    return neg ? -val : val;
}

static void hc_set_flag_file(const struct canopus_context_v1 *ctx, uint8_t on)
{
    if (!ctx || !ctx->fs) return;
    if (on) {
        if (ctx->fs->open && ctx->fs->write && ctx->fs->close) {
            int32_t fd = ctx->fs->open(ctx, HC_FLAG_PATH,
                                       CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
            if (fd >= 0) {
                (void)ctx->fs->write(ctx, fd, "1\n", 2u);
                (void)ctx->fs->close(ctx, fd);
            }
        }
    } else {
        if (ctx->fs->remove) {
            (void)ctx->fs->remove(ctx, HC_FLAG_PATH);
        }
    }
}

static uint32_t hc_append_hex_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t v)
{
    static const char hex[] = "0123456789abcdef";
    int shift;
    if (pos + 10u >= cap) return pos;
    dst[pos++] = '0';
    dst[pos++] = 'x';
    for (shift = 28; shift >= 0; shift -= 4) {
        dst[pos++] = hex[(v >> shift) & 0xFu];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t hc_append_i32(char *dst, uint32_t pos, uint32_t cap, int32_t v)
{
    if (v < 0) {
        if (pos + 1u < cap) {
            dst[pos++] = '-';
            dst[pos] = '\0';
        }
        return fg_append_u32(dst, pos, cap, (uint32_t)(-v));
    }
    return fg_append_u32(dst, pos, cap, (uint32_t)v);
}

static void hc_dump_diag(const struct canopus_context_v1 *ctx, const char *reason)
{
    static char out[2048];
    uint32_t pos = 0u;
    void *lroot = *(void * volatile *)(uintptr_t)FW_LAUNCHER_ROOT_PTR;
    void *lsub  = *(void * volatile *)(uintptr_t)FW_LAUNCHER_SUB_PTR;
    int32_t fd;

    pos = fg_append_str(out, pos, sizeof(out), "honeycomb_diag reason=");
    pos = fg_append_str(out, pos, sizeof(out), reason ? reason : "manual");
    pos = fg_append_str(out, pos, sizeof(out), "\nenabled=");
    pos = fg_append_u32(out, pos, sizeof(out), (uint32_t)g_hc.enabled);
    pos = fg_append_str(out, pos, sizeof(out), " attached=");
    pos = fg_append_u32(out, pos, sizeof(out), (uint32_t)g_hc.attached);
    pos = fg_append_str(out, pos, sizeof(out), " items=");
    pos = fg_append_u32(out, pos, sizeof(out), (uint32_t)g_hc.item_count);
    pos = fg_append_str(out, pos, sizeof(out), " rearranges=");
    pos = fg_append_u32(out, pos, sizeof(out), g_hc.rearrange_count);
    pos = fg_append_str(out, pos, sizeof(out), "\nblur_bg_valid=");
    pos = fg_append_u32(out, pos, sizeof(out), (uint32_t)g_fg.cc_bg_valid);
    pos = fg_append_str(out, pos, sizeof(out), "\nlroot=");
    pos = hc_append_hex_u32(out, pos, sizeof(out), (uint32_t)(uintptr_t)lroot);
    pos = fg_append_str(out, pos, sizeof(out), " lsub=");
    pos = hc_append_hex_u32(out, pos, sizeof(out), (uint32_t)(uintptr_t)lsub);
    pos = fg_append_str(out, pos, sizeof(out), "\nsymbols: set_pos=");
    pos = fg_append_u32(out, pos, sizeof(out), (FW_LV_OBJ_SET_POS != 0u) ? 1u : 0u);
    pos = fg_append_str(out, pos, sizeof(out), " img_scale=");
    pos = fg_append_u32(out, pos, sizeof(out), (FW_LV_IMAGE_SET_SCALE != 0u) ? 1u : 0u);
    pos = fg_append_str(out, pos, sizeof(out), " xform_scale=");
    pos = fg_append_u32(out, pos, sizeof(out), (FW_LV_OBJ_SET_STYLE_TRANSFORM_SCALE != 0u) ? 1u : 0u);
    pos = fg_append_str(out, pos, sizeof(out), " encoder=");
    pos = fg_append_u32(out, pos, sizeof(out), (FW_LV_INDEV_ENCODER_GET_DIFF != 0u) ? 1u : 0u);
    pos = fg_append_str(out, pos, sizeof(out), " settings_menu=");
    pos = fg_append_u32(out, pos, sizeof(out), (FW_SETTINGS_LAUNCHER_VIEW_MENU != 0u) ? 1u : 0u);
    pos = fg_append_str(out, pos, sizeof(out), "\n");

    if (fg_ptr_valid(lsub)) {
        uint32_t n = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(lsub);
        uint32_t i;
        pos = fg_append_str(out, pos, sizeof(out), "lsub_child_count=");
        pos = fg_append_u32(out, pos, sizeof(out), n);
        pos = fg_append_str(out, pos, sizeof(out), "\n");
        if (n > 20u) n = 20u; /* keep diagnostic concise */
        for (i = 0u; i < n && (pos + 96u) < sizeof(out); i++) {
            void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(lsub, (int32_t)i);
            if (!fg_ptr_valid(ch)) continue;
            int32_t x1 = *(int32_t *)((uint8_t *)ch + 0x1cu);
            int32_t y1 = *(int32_t *)((uint8_t *)ch + 0x20u);
            int32_t x2 = *(int32_t *)((uint8_t *)ch + 0x24u);
            int32_t y2 = *(int32_t *)((uint8_t *)ch + 0x28u);
            pos = fg_append_str(out, pos, sizeof(out), "  [");
            pos = fg_append_u32(out, pos, sizeof(out), i);
            pos = fg_append_str(out, pos, sizeof(out), "] ");
            pos = hc_append_hex_u32(out, pos, sizeof(out), (uint32_t)(uintptr_t)ch);
            pos = fg_append_str(out, pos, sizeof(out), " (");
            pos = hc_append_i32(out, pos, sizeof(out), x1);
            pos = fg_append_str(out, pos, sizeof(out), ",");
            pos = hc_append_i32(out, pos, sizeof(out), y1);
            pos = fg_append_str(out, pos, sizeof(out), ") ");
            pos = hc_append_i32(out, pos, sizeof(out), x2 - x1 + 1);
            pos = fg_append_str(out, pos, sizeof(out), "x");
            pos = hc_append_i32(out, pos, sizeof(out), y2 - y1 + 1);
            pos = fg_append_str(out, pos, sizeof(out), "\n");
        }
    } else {
        pos = fg_append_str(out, pos, sizeof(out), "lsub=invalid (open app list first)\n");
    }

    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->write || !ctx->fs->close) return;
    fd = ctx->fs->open(ctx, HC_DIAG_PATH,
                       CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd >= 0) {
        (void)ctx->fs->write(ctx, fd, out, pos);
        (void)ctx->fs->close(ctx, fd);
    }
}

static void hc_stop_anim_timer(void)
{
    if (g_hc.anim_timer != (void *)0) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_hc.anim_timer);
        g_hc.anim_timer = (void *)0;
    }
}

static void hc_apply_layout_to_lsub(void *lsub)
{
    uint32_t n, i;
    if (!fg_ptr_valid(lsub)) return;
    n = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(lsub);
    if (n > HC_MAX_ITEMS) n = HC_MAX_ITEMS;
    if (n != g_hc.item_count) {
        hc_gen_hex_cluster(&g_hc, n);
        hc_compute_layout(&g_hc);
    }

    for (i = 0u; i < n; i++) {
        void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(lsub, (int32_t)i);
        const hc_item_t *it = &g_hc.items[i];
        int32_t dx, dy;
        if (!fg_ptr_valid(ch)) continue;

        if (!g_hc.orig_rects[i].valid) {
            int32_t x1 = *(int32_t *)((uint8_t *)ch + 0x1cu);
            int32_t y1 = *(int32_t *)((uint8_t *)ch + 0x20u);
            int32_t x2 = *(int32_t *)((uint8_t *)ch + 0x24u);
            int32_t y2 = *(int32_t *)((uint8_t *)ch + 0x28u);
            g_hc.orig_rects[i].x1 = x1;
            g_hc.orig_rects[i].y1 = y1;
            g_hc.orig_rects[i].w  = x2 - x1 + 1;
            g_hc.orig_rects[i].h  = y2 - y1 + 1;
            g_hc.orig_rects[i].valid = 1u;
        }

        /* Verified LVGL API: lv_obj_align(ch, FG_ALIGN_CENTER, dx, dy) */
        dx = hc_round_i32(it->cx - HC_CENTER_X);
        dy = hc_round_i32(it->cy - HC_CENTER_Y);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(ch, FG_ALIGN_CENTER, dx, dy);

        /* Verified LVGL API: opacity fade near outer corners */
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            ch, FG_STYLE_IMAGE_OPA, (uint32_t)it->opa, 0u);

#if FW_LV_IMAGE_SET_SCALE != 0u
        {
            typedef void (*fn_img_scale_t)(void *obj, uint32_t scale);
            uint32_t lv_scale = (uint32_t)hc_round_i32(it->scale * 256.0f);
            CALL_FW(fn_img_scale_t, FW_LV_IMAGE_SET_SCALE)(ch, lv_scale);
        }
#elif FW_LV_OBJ_SET_STYLE_TRANSFORM_SCALE != 0u
        {
            typedef void (*fn_xform_scale_t)(void *obj, int32_t scale, uint32_t sel);
            int32_t lv_scale = hc_round_i32(it->scale * 256.0f);
            CALL_FW(fn_xform_scale_t, FW_LV_OBJ_SET_STYLE_TRANSFORM_SCALE)(ch, lv_scale, 0u);
        }
#endif
    }
    CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(lsub);
    g_hc.rearrange_count++;
}

static void hc_restore_lsub_layout(void *lsub)
{
    uint32_t n, i;
    if (!fg_ptr_valid(lsub)) return;
    n = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(lsub);
    if (n > HC_MAX_ITEMS) n = HC_MAX_ITEMS;
    for (i = 0u; i < n; i++) {
        void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(lsub, (int32_t)i);
        if (!fg_ptr_valid(ch)) continue;
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            ch, FG_STYLE_IMAGE_OPA, 255u, 0u);
#if FW_LV_IMAGE_SET_SCALE != 0u
        {
            typedef void (*fn_img_scale_t)(void *obj, uint32_t scale);
            CALL_FW(fn_img_scale_t, FW_LV_IMAGE_SET_SCALE)(ch, 256u);
        }
#endif
        g_hc.orig_rects[i].valid = 0u;
    }
    CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(lsub);
}

static void hc_anim_timer_cb(void *timer)
{
    uint32_t now = fg_now_ms();
    float dt = HC_FRAME_DT_DEFAULT;
    int active;
    (void)timer;

    if (!g_hc.enabled || !g_hc.attached || !fg_ptr_valid(g_hc.attached_lsub)) {
        hc_stop_anim_timer();
        return;
    }

    if (g_hc.last_step_ms != 0u && now > g_hc.last_step_ms) {
        dt = (float)(now - g_hc.last_step_ms) * 0.001f;
    }
    g_hc.last_step_ms = now;

#if FW_LV_INDEV_ENCODER_GET_DIFF != 0u
    {
        typedef int32_t (*fn_enc_diff_t)(void);
        int32_t d = CALL_FW(fn_enc_diff_t, FW_LV_INDEV_ENCODER_GET_DIFF)();
        if (d != 0) hc_on_crown_delta(&g_hc, d);
    }
#endif

    active = hc_step(&g_hc, dt);
    hc_emit_haptic_tick(g_core.ctx);
    hc_apply_layout_to_lsub(g_hc.attached_lsub);

    if (!active) {
        hc_stop_anim_timer();
    }
}

static void hc_ensure_anim_timer(void)
{
    if (g_hc.anim_timer != (void *)0) return;
    g_hc.last_step_ms = fg_now_ms();
    g_hc.anim_timer = CALL_FW(fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
        (void *)hc_anim_timer_cb, HC_ANIM_TIMER_MS, (void *)0);
}

static void hc_on_lsub_event(void *event)
{
    uint32_t code;
    int32_t pt[2];
    if (!event || !g_hc.enabled || !g_hc.attached) return;
    code = CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event);
    if (code == FG_EVENT_DELETE) {
        hc_stop_anim_timer();
        g_hc.attached = 0u;
        g_hc.attached_lsub = (void *)0;
        return;
    }
    if (code == FG_EVENT_SCROLL_BEGIN) {
        pt[0] = (int32_t)HC_CENTER_X;
        pt[1] = (int32_t)HC_CENTER_Y;
        CALL_FW(fn_lv_indev_get_point_t, FW_LV_INDEV_GET_POINT)((void *)0, pt);
        hc_on_drag_start(&g_hc, (float)pt[0], (float)pt[1]);
        hc_ensure_anim_timer();
    } else if (code == FG_EVENT_SCROLL) {
        pt[0] = (int32_t)g_hc.drag_last_x;
        pt[1] = (int32_t)g_hc.drag_last_y;
        CALL_FW(fn_lv_indev_get_point_t, FW_LV_INDEV_GET_POINT)((void *)0, pt);
        hc_on_drag_move(&g_hc, (float)pt[0], (float)pt[1]);
        hc_ensure_anim_timer();
    } else if (code == FG_EVENT_SCROLL_END) {
        hc_on_drag_end(&g_hc, g_hc.drag_vel_x, g_hc.drag_vel_y);
        hc_ensure_anim_timer();
    }
}

static void hc_detach_lsub(void)
{
    hc_stop_anim_timer();
    if (g_hc.attached && fg_ptr_valid(g_hc.attached_lsub)) {
        CALL_FW(fn_lv_obj_remove_event_cb_t, FW_LV_OBJ_REMOVE_EVENT_CB)(
            g_hc.attached_lsub, (void *)hc_on_lsub_event);
        hc_restore_lsub_layout(g_hc.attached_lsub);
    }
    g_hc.attached = 0u;
    g_hc.attached_lsub = (void *)0;
}

static void hc_attach_lsub(void *lsub)
{
    uint32_t n;
    if (!fg_ptr_valid(lsub)) return;
    if (g_hc.attached && g_hc.attached_lsub == lsub) return;
    if (g_hc.attached) hc_detach_lsub();

    n = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(lsub);
    if (n == 0u) return;
    hc_engine_init(&g_hc, n);
    hc_compute_layout(&g_hc);

    g_hc.attached_lsub = lsub;
    g_hc.attached = 1u;
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        lsub, (void *)hc_on_lsub_event, FG_EVENT_ALL, (void *)0);
    hc_apply_layout_to_lsub(lsub);
}

static void hc_toggle_enabled(const struct canopus_context_v1 *ctx)
{
    if (g_hc.enabled) {
        g_hc.enabled = 0u;
        hc_set_flag_file(ctx, 0u);
        hc_detach_lsub();
    } else {
        g_hc.enabled = 1u;
        hc_set_flag_file(ctx, 1u);
    }
}

static void hc_poll_cmd_file(const struct canopus_context_v1 *ctx)
{
    char buf[64];
    uint32_t n = hc_read_small_file(ctx, HC_CMD_PATH, buf, (uint32_t)sizeof(buf));
    if (n == 0u) return;
    /* Strip trailing newline/spaces */
    while (n > 0u && (buf[n - 1u] == '\n' || buf[n - 1u] == '\r' || buf[n - 1u] == ' ')) {
        buf[--n] = '\0';
    }
    if (ctx && ctx->fs && ctx->fs->remove) {
        (void)ctx->fs->remove(ctx, HC_CMD_PATH);
    }
    if (hc_str_eq(buf, "on") || hc_str_eq(buf, "honeycomb on")) {
        g_hc.enabled = 1u;
        hc_set_flag_file(ctx, 1u);
    } else if (hc_str_eq(buf, "off") || hc_str_eq(buf, "honeycomb off")) {
        g_hc.enabled = 0u;
        hc_set_flag_file(ctx, 0u);
        hc_detach_lsub();
    } else if (hc_str_eq(buf, "diag") || hc_str_eq(buf, "honeycomb diag")) {
        hc_dump_diag(ctx, "cmd");
    } else if (hc_starts_with(buf, "zoom ")) {
        hc_set_zoom(&g_hc, hc_parse_simple_float(buf + 5));
        hc_ensure_anim_timer();
    } else if (hc_starts_with(buf, "honeycomb zoom ")) {
        hc_set_zoom(&g_hc, hc_parse_simple_float(buf + 15));
        hc_ensure_anim_timer();
    }
}

static void hc_subsys_ensure_init(const struct canopus_context_v1 *ctx)
{
    hc_engine_init(&g_hc, 30u);
    g_hc.enabled = core_path_exists(ctx, HC_FLAG_PATH);
    g_hc.attached = 0u;
    g_hc.attached_lsub = (void *)0;
    g_hc.anim_timer = (void *)0;
    g_hc.rearrange_count = 0u;
    g_hc.cmd_poll_ticks = 0u;
}

static void hc_subsys_activate(const struct canopus_context_v1 *ctx)
{
    hc_subsys_ensure_init(ctx);
}

static void hc_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    hc_detach_lsub();
    g_hc.enabled = 0u;
}

static void hc_subsys_tick(const struct canopus_context_v1 *ctx)
{
    void *lsub;
    g_hc.cmd_poll_ticks++;
    if ((g_hc.cmd_poll_ticks & 1u) == 1u) {
        hc_poll_cmd_file(ctx);
    }

    /* Fast path when disabled: zero overhead, zero intervention */
    if (!g_hc.enabled) {
        if (g_hc.attached) hc_detach_lsub();
        return;
    }

    lsub = *(void * volatile *)(uintptr_t)FW_LAUNCHER_SUB_PTR;
    if (!fg_ptr_valid(lsub)) {
        if (g_hc.attached) {
            hc_stop_anim_timer();
            g_hc.attached = 0u;
            g_hc.attached_lsub = (void *)0;
        }
        return;
    }

    if (!g_hc.attached || g_hc.attached_lsub != lsub) {
        hc_attach_lsub(lsub);
    }
}

#endif /* !O65M_HC_HOST_TEST */
#endif /* O65M_CORE_HONEYCOMB_INC_C */
