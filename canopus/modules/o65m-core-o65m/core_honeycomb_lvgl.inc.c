/* LVGL binding. Include after the honeycomb engine and diagnostics. */
static void hc_stop_anim_timer(void)
{
    if (g_hc.anim_timer != (void *)0) {
        CALL_FW(fn_lv_timer_del_t, FW_LV_TIMER_DEL)(g_hc.anim_timer);
        g_hc.anim_timer = (void *)0;
    }
}

/* Only inspect current children. Old pointers are identity keys, never dereferenced. */
static hc_orig_rect_t *hc_saved_rect(void *child, void *parent)
{
    hc_orig_rect_t *empty = 0;
    for (unsigned i = 0; i < HC_MAX_ITEMS; ++i) {
        hc_orig_rect_t *r = &g_hc.orig_rects[i];
        if (r->child == child) return r;
        if (!empty && !r->child) empty = r;
    }
    if (!empty || !parent) return 0;
    int32_t c[4], p[4];
    canopus_fw_lv_obj_get_coords(child, c);
    canopus_fw_lv_obj_get_coords(parent, p);
    if (c[2] < c[0] || c[3] < c[1] || p[2] < p[0] || p[3] < p[1]) return 0;
    /* Save parent-relative offsets in the same CENTER alignment used below.
     * LVGL coordinates already include the parent's current scroll. */
    empty->dx = c[0] - p[0] - ((p[2]-p[0]) - (c[2]-c[0])) / 2
                + canopus_fw_lv_obj_get_scroll_x(parent);
    empty->dy = c[1] - p[1] - ((p[3]-p[1]) - (c[3]-c[1])) / 2
                + canopus_fw_lv_obj_get_scroll_y(parent);
    empty->child = child;
    return empty;
}

#if FW_LV_IMAGE_SET_SCALE != 0u
typedef void (*fn_hc_img_scale_t)(void *obj, uint32_t scale);
#endif

static void hc_apply_layout_to_lsub(void *lsub)
{
    uint32_t n, i;
    if (!fg_ptr_valid(lsub)) return;
    n = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(lsub);
    if (n > HC_MAX_ITEMS) return;
    if (n != g_hc.item_count) {
        hc_gen_hex_cluster(&g_hc, n);
        hc_compute_layout(&g_hc);
    }

    for (i = 0u; i < n; i++) {
        void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(lsub, (int32_t)i);
        const hc_item_t *it = &g_hc.items[i];
        int32_t dx, dy;
        if (!fg_ptr_valid(ch)) continue;

        /* Stable child order is the common animation path. */
        if (g_hc.orig_rects[i].child != ch && !hc_saved_rect(ch, lsub)) continue;

        /* Verified LVGL API: lv_obj_align(ch, FG_ALIGN_CENTER, dx, dy) */
        dx = hc_round_i32(it->cx - HC_CENTER_X);
        dy = hc_round_i32(it->cy - HC_CENTER_Y);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(ch, FG_ALIGN_CENTER, dx, dy);

        /* Verified LVGL API: opacity fade near outer corners */
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            ch, FG_STYLE_IMAGE_OPA, (uint32_t)it->opa, 0u);

#if FW_LV_IMAGE_SET_SCALE != 0u
        if (fg_image_class && *(const uintptr_t *)ch == fg_image_class) {
            uint32_t lv_scale = (uint32_t)hc_round_i32(it->scale * 256.0f);
            CALL_FW(fn_hc_img_scale_t, FW_LV_IMAGE_SET_SCALE)(ch, lv_scale);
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
    for (i = 0u; i < n; i++) {
        void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(lsub, (int32_t)i);
        if (!fg_ptr_valid(ch)) continue;
        hc_orig_rect_t *saved = hc_saved_rect(ch, 0);
        if (!saved) continue;
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(ch, FG_ALIGN_CENTER, saved->dx, saved->dy);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            ch, FG_STYLE_IMAGE_OPA, 255u, 0u);
#if FW_LV_IMAGE_SET_SCALE != 0u
        if (fg_image_class && *(const uintptr_t *)ch == fg_image_class) {
            CALL_FW(fn_hc_img_scale_t, FW_LV_IMAGE_SET_SCALE)(ch, 256u);
        }
#elif FW_LV_OBJ_SET_STYLE_TRANSFORM_SCALE != 0u
        typedef void (*fn_xform_scale_t)(void *, int32_t, uint32_t);
        CALL_FW(fn_xform_scale_t, FW_LV_OBJ_SET_STYLE_TRANSFORM_SCALE)(ch, 256, 0u);
#endif
        saved->child = 0;
    }
    CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(lsub);
}

/* During teardown check membership even if the child count has shrunk.
 * Only traverse live roots, never dereference a cached target to validate it. */
static void *hc_find_icon_container(void *lroot, void *lsub, void *wanted)
{
    void *best = (void *)0;
    uint32_t best_n = 0u;
    if (wanted && wanted == lsub) return wanted;
    if (!wanted && fg_ptr_valid(lsub)) {
        uint32_t n = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(lsub);
        if (n >= 6u && n <= HC_MAX_ITEMS) return lsub;
    }
    if (fg_ptr_valid(lroot)) {
        uint32_t rn = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(lroot);
        if (rn > 8u) rn = 8u;
        for (uint32_t i = 0u; i < rn; ++i) {
            void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(lroot, (int32_t)i);
            uint32_t cn;
            if (!fg_ptr_valid(ch)) continue;
            if (wanted && ch == wanted) return ch;
            cn = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(ch);
            if (!wanted && cn >= 6u && cn <= HC_MAX_ITEMS && cn > best_n) {
                best = ch;
                best_n = cn;
            }
            if (cn > 0u && (cn <= 6u || wanted)) {
                for (uint32_t j = 0u; j < cn && j < 6u; ++j) {
                    void *gc = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(ch, (int32_t)j);
                    uint32_t gcn;
                    if (!fg_ptr_valid(gc)) continue;
                    if (wanted) {
                        if (gc == wanted) return gc;
                        continue;
                    }
                    gcn = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(gc);
                    if (gcn >= 6u && gcn <= HC_MAX_ITEMS && gcn > best_n) {
                        best = gc;
                        best_n = gcn;
                    }
                }
            }
        }
    }
    return best;
}

static int hc_container_current(void)
{
    return g_hc.attached && fg_ptr_valid(g_hc.attached_lsub) &&
        hc_find_icon_container(*(void * volatile *)(uintptr_t)FW_LAUNCHER_ROOT_PTR,
                               *(void * volatile *)(uintptr_t)FW_LAUNCHER_SUB_PTR,
                               g_hc.attached_lsub) != 0;
}

static void hc_anim_timer_cb(void *timer)
{
    uint32_t now = fg_now_ms();
    float dt = HC_FRAME_DT_DEFAULT;
    int active;
    if (!timer || timer != g_hc.anim_timer) return;

    if (!g_hc.enabled || !hc_container_current()) {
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
    if ((uintptr_t)canopus_fw_lv_event_get_user_data(event) != g_hc.generation) return;
    code = CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event);
    if (code == FG_EVENT_DELETE) {
        hc_stop_anim_timer();
        g_hc.dragging = 0u;
        g_hc.attached = 0u;
        g_hc.attached_lsub = (void *)0;
        return;
    }
    if (!hc_container_current()) return;
    if (code == FG_EVENT_SCROLL_BEGIN || code == FG_EVENT_SCROLL) {
        void *indev = mvg_lv_indev_active();
        if (!fg_ptr_valid(indev)) return;
        CALL_FW(fn_lv_indev_get_point_t, FW_LV_INDEV_GET_POINT)(indev, pt);
        if (pt[0] < 0 || pt[1] < 0) return;
        if (code == FG_EVENT_SCROLL_BEGIN || !g_hc.dragging)
            hc_on_drag_start(&g_hc, (float)pt[0], (float)pt[1]);
        else
            hc_on_drag_move(&g_hc, (float)pt[0], (float)pt[1]);
        hc_ensure_anim_timer();
    } else if (code == FG_EVENT_SCROLL_END && g_hc.dragging) {
        hc_on_drag_end(&g_hc, g_hc.drag_vel_x, g_hc.drag_vel_y);
        hc_ensure_anim_timer();
#if (FW_LV_EVENT_GET_PARAM != 0u) && (FW_LV_INDEV_GET_VECT != 0u)
    } else if (code == HC_EVENT_CROWN_MOVE) {
        typedef void *(*fn_ev_param_t)(void *ev);
        typedef void (*fn_indev_vect_t)(void *indev, int32_t *vect);
        void *crown_indev = CALL_FW(fn_ev_param_t, FW_LV_EVENT_GET_PARAM)(event);
        int32_t vect[2] = {0, 0};
        if (fg_ptr_valid(crown_indev)) {
            CALL_FW(fn_indev_vect_t, FW_LV_INDEV_GET_VECT)(crown_indev, vect);
            if (vect[1] != 0) {
                int32_t step = (vect[1] > 0) ? 1 : -1;
                hc_on_crown_delta(&g_hc, step);
                hc_ensure_anim_timer();
            }
        }
#endif
    }
}

static void hc_detach_lsub(void)
{
    hc_stop_anim_timer();
    g_hc.dragging = 0u;
    if (hc_container_current()) {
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
    if (n == 0u || n > HC_MAX_ITEMS) return;
    hc_engine_init(&g_hc, n);
    hc_compute_layout(&g_hc);

    for (unsigned i = 0; i < HC_MAX_ITEMS; ++i) g_hc.orig_rects[i].child = 0;
    if (++g_hc.generation == 0) ++g_hc.generation;
    g_hc.attached_lsub = lsub;
    g_hc.attached = 1u;
    if (!CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            lsub, (void *)hc_on_lsub_event, FG_EVENT_ALL, (void *)g_hc.generation)) {
        g_hc.attached = 0u;
        g_hc.attached_lsub = 0;
        return;
    }
    hc_apply_layout_to_lsub(lsub);
}
