/*
 * core_frosted_glass.inc.c — Embedded Liquid Glass Q12 Subsystem for o65m_core
 * Source: frosted-glass-o65m v1.1.1 (unified into o65m_core v1.0.0)
 */
#define FG_MODULE_ID      "frosted_glass"
#define FG_MODULE_VERSION   "1.1.1"
#define FG_NO_SYS_HOOK_PATH "/data/no_frosted_sys"
#define FG_ENABLE_WIDGET_GLASS_PATH "/data/enable_widget_glass"
#define FG_NO_CC_BLUR_PATH          "/data/no_cc_blur"
#define FG_NO_CC_ANIM_PATH          "/data/no_cc_anim"
#define FG_NO_WIDGET_PAGE_BLUR_PATH "/data/no_widget_page_blur"
#define FG_NO_LAUNCHER_BLUR_PATH    "/data/no_launcher_blur"
#define FG_NO_NOTIFY_BLUR_PATH      "/data/no_notify_blur"
#define FG_NO_WIDGET_CARD_BLUR_PATH "/data/no_widget_card_blur"
#define FG_NO_NOTIFY_CARD_BLUR_PATH "/data/no_notify_card_blur"
#define FG_ENABLE_LIVE_BLUR_PATH    "/data/enable_live_blur"
#define FG_NO_LIVE_BLUR_PATH        "/data/no_live_blur"
#define FG_DIAG_ENABLE_PATH         "/data/fg_diag"
#define FG_DIAG_OUT_PATH            "/tmp/fg_diag.txt"
#define FG_LIVE_BLUR_REFRESH_MS       8000u
#define FG_LIVE_BLUR_SLOW_MS          16000u
#define FG_LIVE_BLUR_SLOW_COST_MS     40u
#define FG_LIVE_BLUR_RETURN_DELAY_MS  1200u
#define FG_WG_STYLE_STABLE_MS         400u
#define FG_LAUNCHER_STYLE_DEBOUNCE_MS 350u
#define FG_DIAG_INTERVAL_MS           2000u
#define FG_MAX_WG_PAGES             8u
#define FG_WIDGET_CORNER_R  14u /* legacy isotropic fallback radius */
#define FG_WIDGET_CORNER_RX 11u /* ~40.9px on 416px card width from 112px canvas */
#define FG_WIDGET_CORNER_RY 26u /* ~40.6px on 200px card height from 128px canvas */

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID "redmi-watch-5-esim-3.110.078"
#endif

/* --------------------------------------------------------------------------
 * Verified o65m 3.110.078 Firmware Addresses (base 0x605C0000)
 * -------------------------------------------------------------------------- */
#ifndef FW_IMG_FS_DRV
#define FW_IMG_FS_DRV                  0x61ba5650u
#endif
#ifndef FW_LV_GLOBAL_PTR
#define FW_LV_GLOBAL_PTR               0x61b8d9b8u /* disp_default @ +0x14 (0x61b8d9cc) */
#endif

#ifndef FW_LV_LAYER_TOP
#define FW_LV_LAYER_TOP                0x609b91d9u
#endif
#ifndef FW_LV_OBJ_CREATE
#define FW_LV_OBJ_CREATE               0x609ae2b9u
#endif
#ifndef FW_LV_OBJ_DELETE
#define FW_LV_OBJ_DELETE               0x609b6d41u
#endif
#ifndef FW_LV_OBJ_SET_SIZE
#define FW_LV_OBJ_SET_SIZE             0x609af875u
#endif
#ifndef FW_LV_OBJ_ALIGN
#define FW_LV_OBJ_ALIGN                0x609afaadu
#endif
#ifndef FW_LV_OBJ_ADD_FLAG
#define FW_LV_OBJ_ADD_FLAG             0x609ae2d9u
#endif
#ifndef FW_LV_OBJ_CLEAR_FLAG
#define FW_LV_OBJ_CLEAR_FLAG           0x609ae385u
#endif
#ifndef FW_LV_OBJ_ADD_EVENT_CB
#define FW_LV_OBJ_ADD_EVENT_CB         0x609af391u
#endif
#ifndef FW_LV_OBJ_SET_LOCAL_STYLE_PROP
#define FW_LV_OBJ_SET_LOCAL_STYLE_PROP 0x609b53b1u
#endif
#ifndef FW_LV_OBJ_REMOVE_STYLE_ALL
#define FW_LV_OBJ_REMOVE_STYLE_ALL     0x609b50d1u
#endif
#ifndef FW_LV_OBJ_INVALIDATE
#define FW_LV_OBJ_INVALIDATE           0x609b07f1u
#endif
#ifndef FW_LV_IMAGE_CREATE
#define FW_LV_IMAGE_CREATE             0x60aa214du
#endif
#ifndef FW_LV_IMAGE_SET_SRC
#define FW_LV_IMAGE_SET_SRC            0x60aa2655u
#endif
#ifndef FW_CC_CONT_PTR
#define FW_CC_CONT_PTR                 0x61b86544u /* static lv_obj_t *cc_cont */
#endif
#ifndef FW_CC_FUSION_CONT_PTR
#define FW_CC_FUSION_CONT_PTR          0x61b860c8u /* control_center_fusion.fusion_icon_cont (408x124) */
#endif
#ifndef FW_CC_FUSION_PARENT_PTR
#define FW_CC_FUSION_PARENT_PTR        0x61b8651cu /* cc_ui_struct+0x08 (fusion parent container) */
#endif
#ifndef FW_CC_STATUS_BAR_PTR
#define FW_CC_STATUS_BAR_PTR           0x61b86518u /* cc_ui_base+0x04 (status bar container) */
#endif
#ifndef FW_CC_EDIT_WRAP_PTR
#define FW_CC_EDIT_WRAP_PTR            0x61b86524u /* cc_ui_base+0x10 (edit button wrapper) */
#endif
#ifndef FW_CC_EDIT_BTN_PTR
#define FW_CC_EDIT_BTN_PTR             0x61b86528u /* cc_ui_base+0x14 (edit button 160x62) */
#endif
#ifndef FW_LVX_BATTERY_CLASS
#define FW_LVX_BATTERY_CLASS           0x612df51cu /* LvxBattery class descriptor */
#endif
#ifndef FW_STYLE_BAT_FONT
#define FW_STYLE_BAT_FONT              0x61ba5284u /* stock LvxBattery MiSans Demibold style */
#endif
#ifndef FW_WF_ROOT_PTR
#define FW_WF_ROOT_PTR                 0x61b9d220u /* active watchface root */
#endif
#ifndef FW_WF_DESC_PTR
#define FW_WF_DESC_PTR                 0x61b9d224u /* active watchface descriptor/ID */
#endif
#ifndef FW_HOME_PAUSED_FLAG
#define FW_HOME_PAUSED_FLAG            0x61b896d0u /* uint8_t: 0=live watchface, 1=paused */
#endif
#ifndef FW_CV_NOTIFY_PAGE_PTR
#define FW_CV_NOTIFY_PAGE_PTR          0x61b89674u /* *(0x61b89668 + 0x0c): cross_view Notification Center root */
#endif
#ifndef FW_NOTIFY_LIST_PTR
#define FW_NOTIFY_LIST_PTR             0x61b8bfc4u /* notifications main list_view */
#endif
#ifndef FW_NOTIFY_DETAIL_ROOT_PTR
#define FW_NOTIFY_DETAIL_ROOT_PTR      0x61b8bfa0u /* notification 2nd-level detail page root (set in on_create 0x60a2860e, cleared in on_destroy 0x60a28552) */
#endif
#ifndef FW_NOTIFY_DETAIL_ACTIVE_PTR
#define FW_NOTIFY_DETAIL_ACTIVE_PTR    0x61b8bfa4u /* uint8_t notification detail active flag (0x60a28614 / 0x60a28554) */
#endif
#ifndef FW_CV_WIDGET_PAGE_PTR
#define FW_CV_WIDGET_PAGE_PTR          0x61b895ecu /* *(0x61b895e0 + 0x0c): cross_view Widgets (wfm) root */
#endif
#ifndef FW_LAUNCHER_ROOT_PTR
#define FW_LAUNCHER_ROOT_PTR           0x61b898c8u /* launcher main page root (432x514, zeroed in on_destroy) */
#endif
#ifndef FW_LAUNCHER_SUB_PTR
#define FW_LAUNCHER_SUB_PTR            0x61b898ccu /* launcher grid/list container */
#endif
#ifndef FW_LV_OBJ_REMOVE_EVENT_CB
#define FW_LV_OBJ_REMOVE_EVENT_CB      0x609af3f5u /* lv_obj_remove_event_cb(obj, cb) */
#endif
#ifndef FW_LV_TIMER_CREATE
#define FW_LV_TIMER_CREATE             0x60a616f5u /* lv_timer_create */
#endif
#ifndef FW_LV_TIMER_DEL
#define FW_LV_TIMER_DEL                0x60a61769u /* lv_timer_del */
#endif
#ifndef FW_LV_SCREEN_ACTIVE
#define FW_LV_SCREEN_ACTIVE            0x609b9159u /* lv_display_get_screen_active */
#endif
#ifndef FW_LV_OBJ_GET_SCREEN
#define FW_LV_OBJ_GET_SCREEN           0x609b6955u /* lv_obj_get_screen */
#endif
#ifndef FW_LV_OBJ_GET_PARENT
#define FW_LV_OBJ_GET_PARENT           0x609b6f09u /* lv_obj_get_parent */
#endif
#ifndef FW_LV_OBJ_GET_CHILD_COUNT
#define FW_LV_OBJ_GET_CHILD_COUNT      0x609b6fadu /* lv_obj_get_child_count */
#endif
#ifndef FW_LV_OBJ_GET_CHILD
#define FW_LV_OBJ_GET_CHILD            0x609b6f19u /* lv_obj_get_child */
#endif
#ifndef FW_LV_OBJ_MOVE_TO_INDEX
#define FW_LV_OBJ_MOVE_TO_INDEX        0x609b66a5u /* lv_obj_move_to_index */
#endif
#ifndef FW_LV_IMAGE_SET_INNER_ALIGN
#define FW_LV_IMAGE_SET_INNER_ALIGN    0x60aa2fb9u /* lv_image_set_inner_align */
#endif
#ifndef FW_LV_LABEL_CREATE
#define FW_LV_LABEL_CREATE             0x60aa3509u
#endif
#ifndef FW_LV_LABEL_SET_TEXT
#define FW_LV_LABEL_SET_TEXT           0x60aa40b5u
#endif
#ifndef FW_LV_EVENT_GET_CODE
#define FW_LV_EVENT_GET_CODE           0x60a5d931u
#endif
#ifndef FW_LVX_STYLE_APPLY
#define FW_LVX_STYLE_APPLY             0x60b4a5bdu
#endif
/* Do NOT reuse FW_STYLE_MISANS_MEDIUM_24 (canopus_target_config.h defines it as 0x61ba53ec MiSansF Latin-only) */
#define CORE_STYLE_CJK_24              0x61ba5290u /* MiSans-Demibold 24px full CJK (font_idx=0) */

#define FG_SCREEN_W                    432u
#define FG_SCREEN_H                    514u
#define FG_CANVAS_W                    112u /* 112*4 = 448 B (64-byte VG-Lite aligned) */
#define FG_CANVAS_H                    O65M_FG_DEFAULT_H /* 128 */
#define FG_CANVAS_PIXELS               (FG_CANVAS_W * FG_CANVAS_H)
#define FG_LVBIN_SIZE                  ((uint32_t)sizeof(o65m_fg_lv_bin_hdr_t) + FG_CANVAS_PIXELS * 4u)
#define FG_FRAME_CACHE_MS              150u
#define FG_IPC_POLL_MS                 500u
#define FG_CC_BG_W                     96u  /* 96*4 = 384 B (64B VG-Lite aligned) */
#define FG_CC_BG_H                     112u /* matches 432:514 screen aspect ratio */
#define FG_CC_BG_PIXELS                (FG_CC_BG_W * FG_CC_BG_H)
#define FG_CC_BG_BYTES                 (FG_CC_BG_PIXELS * 4u)
#define FG_CC_BG_BOOT_DELAY_MS         1000u
#define FG_CC_BG_REFRESH_MS            30000u
#define FG_EVENT_DELETE                0x23u
#define FG_IMAGE_ALIGN_STRETCH         11u

/* LVGL v9 constants */
#define LV_FS_RES_OK                   0u
#define LV_FS_RES_INV_PAR              11u
#define LV_FS_SEEK_SET                 0u
#define LV_FS_SEEK_CUR                 1u
#define LV_FS_SEEK_END                 2u

#define FG_ALIGN_CENTER                9u
#define FG_ALIGN_LEFT_MID              7u
#define FG_ALIGN_BOTTOM_MID            5u
#define FG_ALIGN_TOP_MID               2u
#define FG_STATE_PRESSED               0x20u
#define FG_CHARGE_W                    16u
#define FG_CHARGE_H                    20u
#define FG_CHARGE_BYTES                (FG_CHARGE_W * FG_CHARGE_H * 4u)
#define FG_FLAG_HIDDEN                 (1u << 0)
#define FG_FLAG_CLICKABLE              (1u << 1)
#define FG_FLAG_SCROLLABLE             (1u << 4)
#define FG_EVENT_ALL                   0u
#define FG_EVENT_CLICKED               7u
#define FG_EVENT_SCROLL_BEGIN          9u
#define FG_EVENT_SCROLL_END            11u
#define FG_EVENT_SCROLL                12u
#define FG_STYLE_RADIUS                12u
#define FG_STYLE_PAD_TOP               16u /* 0x10: stock cc_cont = 6 */
#define FG_STYLE_PAD_ROW               20u /* 0x14: verified 0x609b5e54 (22/0x16 is LV_STYLE_LAYOUT!) */
#define FG_STYLE_BG_COLOR              28u
#define FG_STYLE_BG_OPA                29u
#define FG_STYLE_BORDER_WIDTH          48u
#define FG_STYLE_BORDER_COLOR          49u
#define FG_STYLE_BORDER_OPA            50u
#define FG_STYLE_TEXT_COLOR            88u
#define FG_STYLE_IMAGE_OPA             89u /* 0x59: verified 0x609b630e */

/* Canopus Manager UI Event IDs */
#define EV_TOGGLE_SYS_HOOK             401u
#define EV_CYCLE_RADIUS                402u
#define EV_TOGGLE_RIM                  403u
#define EV_OPEN_PREVIEW                404u
#define EV_RUN_BENCHMARK               405u

#define CALL_FW(type, addr) ((type)(uintptr_t)(addr))

/* Verified o65m 3.110.078 lv_fs_drv_t layout */
typedef struct fg_lv_fs_drv fg_lv_fs_drv_t;
typedef uint8_t (*fn_lv_fs_ready_cb_t)(fg_lv_fs_drv_t *drv);
typedef void   *(*fn_lv_fs_open_cb_t)(fg_lv_fs_drv_t *drv, const char *path, uint32_t mode);
typedef uint8_t (*fn_lv_fs_close_cb_t)(fg_lv_fs_drv_t *drv, void *file_p);
typedef uint8_t (*fn_lv_fs_read_cb_t)(fg_lv_fs_drv_t *drv, void *file_p, void *buf, uint32_t btr, uint32_t *br);
typedef uint8_t (*fn_lv_fs_write_cb_t)(fg_lv_fs_drv_t *drv, void *file_p, const void *buf, uint32_t btw, uint32_t *bw);
typedef uint8_t (*fn_lv_fs_seek_cb_t)(fg_lv_fs_drv_t *drv, void *file_p, uint32_t pos, uint32_t whence);
typedef uint8_t (*fn_lv_fs_tell_cb_t)(fg_lv_fs_drv_t *drv, void *file_p, uint32_t *pos_p);

struct fg_lv_fs_drv {
    char                 letter;
    uint8_t              _pad_01[3];
    uint32_t             cache_size;
    fn_lv_fs_ready_cb_t  ready_cb;
    fn_lv_fs_open_cb_t   open_cb;
    fn_lv_fs_close_cb_t  close_cb;
    fn_lv_fs_read_cb_t   read_cb;
    fn_lv_fs_write_cb_t  write_cb;
    fn_lv_fs_seek_cb_t   seek_cb;
    fn_lv_fs_tell_cb_t   tell_cb;
    void                *dir_open_cb;
    void                *dir_read_cb;
    void                *dir_close_cb;
};

/* Verified o65m 3.110.078 lv_draw_buf_t layout (from lv_draw_buf_reshape/clear) */
typedef struct {
    o65m_fg_lv_bin_hdr_t header;       /* +0x00 (12 B) */
    uint32_t             data_size;    /* +0x0c (4 B) */
    uint8_t             *data;         /* +0x10 (4 B) */
    void                *unaligned;    /* +0x14 (4 B) */
    const void          *handlers;     /* +0x18 (4 B) */
} fg_lv_draw_buf_t;

/* Verified o65m 3.110.078 lv_display_t head layout (from 0x609b9146: buf_2 @ +0x20) */
typedef struct {
    int32_t           hor_res;          /* +0x00 */
    int32_t           ver_res;          /* +0x04 */
    int32_t           physical_hor_res; /* +0x08 */
    int32_t           physical_ver_res; /* +0x0c */
    int32_t           offset_x;         /* +0x10 */
    int32_t           offset_y;         /* +0x14 */
    uint32_t          dpi;              /* +0x18 */
    fg_lv_draw_buf_t *buf_1;            /* +0x1c */
    fg_lv_draw_buf_t *buf_2;            /* +0x20 */
    fg_lv_draw_buf_t *buf_act;          /* +0x24 */
} fg_lv_display_t;

/* LVGL v9 image descriptor (28 B) for live preview overlay */
typedef struct {
    uint32_t magic : 8;
    uint32_t cf    : 8;
    uint32_t flags : 16;
    uint32_t w     : 16;
    uint32_t h     : 16;
    uint32_t stride: 16;
    uint32_t rsv2  : 16;
    uint32_t data_size;
    const uint8_t *data;
    const void *reserved;
    const void *reserved_2;
} fg_lv_image_dsc_t;

typedef void *(*fn_lv_layer_top_t)(void *);
typedef void *(*fn_lv_obj_create_t)(void *, const void *);
typedef void  (*fn_lv_obj_delete_t)(void *);
typedef void  (*fn_lv_obj_set_size_t)(void *, int32_t, int32_t);
typedef void  (*fn_lv_obj_align_t)(void *, uint32_t, int32_t, int32_t);
typedef void  (*fn_lv_obj_flag_t)(void *, uint32_t);
typedef void *(*fn_lv_obj_add_event_cb_t)(void *, void *, uint32_t, void *);
typedef uint32_t (*fn_lv_obj_remove_event_cb_t)(void *, void *);
typedef void *(*fg_fn_lv_timer_create_t)(void (*)(void *), uint32_t, void *);
typedef void  (*fg_fn_lv_timer_del_t)(void *);
typedef void  (*fn_lv_obj_set_local_style_prop_t)(void *, uint32_t, uint32_t, uint32_t);
typedef void  (*fn_lv_obj_remove_style_all_t)(void *);
typedef void  (*fn_lv_obj_invalidate_t)(void *);
typedef void *(*fn_lv_image_create_t)(void *, const void *);
/* Cache the class descriptor, never the image object. Mixed launcher trees
 * can contain labels and buttons which cannot accept lv_image_set_scale. */
static uintptr_t fg_image_class;
static void *fg_create_image(void *parent)
{
    void *img = CALL_FW(fn_lv_image_create_t, FW_LV_IMAGE_CREATE)(parent, (const void *)0);
    if (img && !fg_image_class) fg_image_class = *(const uintptr_t *)img;
    return img;
}

typedef void  (*fn_lv_image_set_src_t)(void *, const void *);
typedef void *(*fn_lv_screen_active_t)(void *);
typedef void *(*fn_lv_obj_get_screen_t)(const void *);
typedef void *(*fn_lv_obj_get_parent_t)(const void *);
typedef uint32_t (*fn_lv_obj_get_child_cnt_t)(const void *);
typedef void *(*fn_lv_obj_get_child_t)(const void *, int32_t);
typedef void  (*fn_lv_obj_move_to_index_t)(void *, int32_t);
typedef void  (*fn_lv_image_set_inner_align_t)(void *, uint32_t);
typedef void *(*fn_lv_label_create_t)(void *, const void *);
typedef void  (*fn_lv_label_set_text_t)(void *, const char *);
typedef uint32_t (*fn_lv_event_get_code_t)(void *);
typedef void  (*fn_lvx_style_apply_t)(void *, const void *, uint32_t, uint32_t);

#define FG_MAX_HANDLES 4u

typedef struct {
    uint32_t in_use;
    uint32_t pos;
    uint32_t size;
} fg_vfile_handle_t;

/* Scratch union: lin_b (82,944 B) is reused as PNG output buffer (max ~42 KB) after blur */
typedef union {
    uint16_t lin_b[FG_CANVAS_PIXELS * 3u];
    uint8_t  png_buf[FG_CANVAS_PIXELS * 3u * 2u];
} fg_scratch_b_u;

typedef struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;
    uint32_t                         initialized;
    uint32_t                         ui_open;

    /* Engine settings */
    uint32_t                         sys_hook_enabled;
    uint32_t                         widget_glass_enabled;
    uint8_t                          radius;
    uint8_t                          rim_highlight;
    uint8_t                          dark_lift;
    uint8_t                          _pad0;

    /* Telemetry */
    uint32_t                         last_cost_ms;
    uint32_t                         capture_count;
    uint32_t                         sys_intercept_count;
    uint32_t                         widget_intercept_count;
    uint32_t                         ipc_count;
    uint32_t                         last_capture_ms;
    uint8_t                          last_variant;
    uint8_t                          in_capture;
    uint8_t                          fallback;
    uint8_t                          _pad1;

    /* S: drive hook state */
    uint32_t                         hook_installed;
    fn_lv_fs_open_cb_t               orig_open_cb;
    fn_lv_fs_close_cb_t              orig_close_cb;
    fn_lv_fs_read_cb_t               orig_read_cb;
    fn_lv_fs_seek_cb_t               orig_seek_cb;
    fn_lv_fs_tell_cb_t               orig_tell_cb;
    fg_vfile_handle_t                handles[FG_MAX_HANDLES];

    /* QuickApp IPC timer */
    int32_t                          ipc_timer_id;

    /* Live preview overlay */
    void                            *preview_root;
    fg_lv_image_dsc_t                preview_dsc;

    /* Control Center pre-rendered watchface blur backdrop (ping-pong, zero malloc) */
    uint32_t                         cc_blur_enabled;
    void                            *cc_bg_img;
    void                            *cc_bg_parent;
    void                            *cc_bg_cont;
    uint32_t                         cc_bg_styled_cnt;
    uint32_t                         cc_anim_enabled;
    uint8_t                          cc_scroll_hooked;
    uint8_t                          cc_anim_active;
    void                            *cc_last_wf_root;
    void                            *cc_last_wf_desc;
    void                            *cc_anim_timer;
    uint32_t                         cc_anim_start_ms;
    uint32_t                         cc_anim_last_ms;
    float                            cc_sp_pad_pos;
    float                            cc_sp_pad_vel;
    float                            cc_sp_opa_pos;
    float                            cc_sp_opa_vel;
    float                            cc_sp_opa_target;
    uint32_t                         cc_bg_attach_ms;
    uint32_t                         cc_bg_last_ms;
    uint32_t                         cc_bg_capture_count;
    uint8_t                          cc_bg_slot;
    uint8_t                          cc_bg_valid;
    uint8_t                          cc_bg_in_delete;
    uint8_t                          _pad_cc;
    fg_lv_image_dsc_t                cc_bg_dsc[2];
    uint8_t                          cc_bg_pixels[2][FG_CC_BG_BYTES] __attribute__((aligned(64)));

    /* Shared Watchface Liquid Glass extended to Widget Pages & Main Menu (0 extra RAM!) */
    uint32_t                         wg_blur_enabled;
    uint8_t                          wg_bg_in_delete;
    uint8_t                          _pad_wg[3];
    uint32_t                         wg_bg_styled_cnt;
    uint32_t                         wg_bg_pending_cnt;
    uint32_t                         wg_bg_pending_ms;
    uint32_t                         wg_bg_last_style_ms;
    void                            *wg_bg_img[FG_MAX_WG_PAGES];
    void                            *wg_bg_parent[FG_MAX_WG_PAGES];

    uint32_t                         launcher_blur_enabled;
    uint32_t                         launcher_seen_ms;
    uint8_t                          launcher_bg_in_delete;
    uint8_t                          _pad_ln[3];
    uint32_t                         launcher_bg_styled_cnt;
    void                            *launcher_bg_img;
    void                            *launcher_scr;
    void                            *launcher_lroot_hooked;
    void                            *launcher_labels_app_list;
    uint32_t                         launcher_labels_styled_cnt;
    uint8_t                          launcher_bg_on_home;
    uint8_t                          launcher_pending_detach;
    uint8_t                          _pad_ln2[2];
    uint32_t                         launcher_pending_ms;
    uint32_t                         launcher_label_last_ms;

    uint32_t                         notify_blur_enabled;
    uint8_t                          notify_bg_in_delete;
    uint8_t                          cc_refresh_pending;
    uint8_t                          _pad_nt[2];
    uint32_t                         notify_bg_styled_cnt;
    uint32_t                         notify_list_styled_cnt;
    uint8_t                          notify_last_visible;
    uint8_t                          _pad_nt2[3];
    uint32_t                         cc_returned_ms;
    void                            *notify_bg_img;
    void                            *notify_bg_parent;
    void                            *notify_list_styled;
    void                            *notify_detail_bg_img;
    void                            *notify_detail_bg_parent;
    uint8_t                          notify_detail_bg_in_delete;
    uint8_t                          _pad_ntd[3];
    void                            *cc_status_bar_styled;
    void                            *cc_last_act_scr;

    uint32_t                         wg_card_blur_enabled;
    uint32_t                         notify_card_blur_enabled;
    uint32_t                         live_blur_enabled;
    uint32_t                         live_blur_refresh_count;
    uint32_t                         fg_diag_enabled;
    uint32_t                         fg_diag_last_ms;

    /* Control Center Liquid Glass battery pill & transparent charging icon */
    void                            *cc_bat_obj;
    void                            *cc_bat_body;
    void                            *cc_bat_fill;
    void                            *cc_bat_nub;
    void                            *cc_bat_lbl;
    uint8_t                          cc_bat_last_pct;
    uint8_t                          cc_bat_last_chg;
    uint8_t                          cc_charge_ready;
    uint8_t                          _pad_bat;
    fg_lv_image_dsc_t                cc_charge_dsc;
    uint8_t                          cc_charge_pixels[FG_CHARGE_BYTES] __attribute__((aligned(64)));

    /* Buffers (zero malloc, static BSS; 52B pad + 12B hdr = 64B aligned pixels) */
    struct {
        uint8_t pad[52];
        uint8_t buf[FG_LVBIN_SIZE];
    } __attribute__((aligned(64))) lvbin_aligned;
    uint16_t                         lin_a[FG_CANVAS_PIXELS * 3u];
    fg_scratch_b_u                   scratch_b;
} fg_state_t;

static fg_state_t g_fg;

/* --------------------------------------------------------------------------
 * Zero-libc helpers
 * -------------------------------------------------------------------------- */
static void fg_dcache_clean_invalidate(const void *addr, uint32_t len)
{
#if defined(__arm__) || defined(__thumb__)
    volatile uint32_t *dccimvac = (volatile uint32_t *)(uintptr_t)0xE000EF70u;
    uint32_t a, end;
    if (!addr || len == 0u) return;
    a   = (uint32_t)(uintptr_t)addr & ~31u;
    end = ((uint32_t)(uintptr_t)addr + len + 31u) & ~31u;
    __asm__ volatile ("dsb sy" ::: "memory");
    for (; a < end; a += 32u) {
        *dccimvac = a;
    }
    __asm__ volatile ("dsb sy\n\tisb" ::: "memory");
#else
    (void)addr;
    (void)len;
#endif
}

static void fg_zero(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static void fg_memcpy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    uint32_t i;
    for (i = 0u; i < n; i++) d[i] = s[i];
}

static uint32_t fg_strlen(const char *s)
{
    uint32_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') n++;
    return n;
}

static int fg_streq(const char *a, const char *b)
{
    uint32_t i = 0u;
    if (!a || !b) return 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return (a[i] == '\0' && b[i] == '\0');
}

static int fg_ends_with(const char *s, const char *suffix)
{
    uint32_t slen = fg_strlen(s);
    uint32_t suflen = fg_strlen(suffix);
    if (slen < suflen) return 0;
    return fg_streq(s + (slen - suflen), suffix);
}

static int fg_contains(const char *haystack, const char *needle)
{
    uint32_t i, j;
    if (!haystack || !needle) return 0;
    if (needle[0] == '\0') return 1;
    for (i = 0u; haystack[i] != '\0'; i++) {
        for (j = 0u; needle[j] != '\0' && haystack[i + j] == needle[j]; j++) {
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

static uint32_t fg_append_str(char *dst, uint32_t pos, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u || !src) return pos;
    while (src[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = src[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static uint32_t fg_append_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[16];
    uint32_t n = 0u;
    if (val == 0u) {
        tmp[n++] = '0';
    } else {
        while (val > 0u && n < sizeof(tmp)) {
            tmp[n++] = (char)('0' + (val % 10u));
            val /= 10u;
        }
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static uint32_t fg_now_ms(void)
{
    if (g_fg.ctx && g_fg.ctx->time && g_fg.ctx->time->monotonic_ms) {
        return (uint32_t)g_fg.ctx->time->monotonic_ms(g_fg.ctx);
    }
    return 0u;
}

static int32_t fg_write_file_all(const char *path, const void *data, uint32_t len)
{
    int32_t fd;
    uint32_t off = 0u;
    const uint8_t *p = (const uint8_t *)data;

    if (!g_fg.ctx || !g_fg.ctx->fs || !path || !data) return -1;
    fd = g_fg.ctx->fs->open(
        g_fg.ctx, path,
        CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd < 0) return -2;
    while (off < len) {
        uint32_t chunk = len - off;
        int32_t w;
        if (chunk > 4096u) chunk = 4096u;
        w = g_fg.ctx->fs->write(g_fg.ctx, fd, p + off, chunk);
        if (w <= 0) {
            (void)g_fg.ctx->fs->close(g_fg.ctx, fd);
            return -3;
        }
        off += (uint32_t)w;
    }
    (void)g_fg.ctx->fs->close(g_fg.ctx, fd);
    return 0;
}

/* --------------------------------------------------------------------------
 * Zero-Copy Live Framebuffer Acquisition (LVGL 9.1 disp->buf_act / buf_1)
 * -------------------------------------------------------------------------- */
static const fg_lv_draw_buf_t *fg_get_active_fb(void)
{
    const uint32_t *lv_global = (const uint32_t *)(uintptr_t)FW_LV_GLOBAL_PTR;
    const fg_lv_display_t *disp;
    const fg_lv_draw_buf_t *cand[3];
    uint32_t i;

    if (!lv_global) return (const fg_lv_draw_buf_t *)0;
    /* _lv_global->disp_default is at +0x14 (0x61b8d9cc) */
    disp = (const fg_lv_display_t *)(uintptr_t)(lv_global[5]);
    if (!disp) return (const fg_lv_draw_buf_t *)0;

    cand[0] = disp->buf_act;
    cand[1] = disp->buf_1;
    cand[2] = disp->buf_2;
    for (i = 0u; i < 3u; i++) {
        const fg_lv_draw_buf_t *b = cand[i];
        if (!b || !b->data) continue;
        if (b->header.w == FG_SCREEN_W && b->header.h == FG_SCREEN_H &&
            o65m_fg_frame_fits(b->header.w, b->header.h, b->header.stride,
                               b->header.cf, b->data_size)) {
            return b;
        }
    }
    return (const fg_lv_draw_buf_t *)0;
}

/* Flashlight has no verified page ID. Sample the interior of the validated
 * draw buffer, tolerating a few glyphs and rounded screen corners. */
static int fg_white_screen(const fg_lv_draw_buf_t *fb)
{
    uint32_t bright = 0u;
    if (!fb) return 0;
    uint32_t bpp = o65m_fg_row_bytes(1u, fb->header.cf);
    if (!bpp) return 0;
    for (uint32_t y = 1u; y <= 5u; ++y) {
        const uint8_t *row = fb->data + (y * fb->header.h / 6u) * fb->header.stride;
        for (uint32_t x = 1u; x <= 5u; ++x) {
            const uint8_t *px = row + (x * fb->header.w / 6u) * bpp;
            if (bpp == 2u) {
                uint32_t rgb = px[0] | ((uint32_t)px[1] << 8);
                bright += (rgb & 0xf79eu) == 0xf79eu; /* RGB565 channels >= 240 */
            } else {
                bright += px[0] >= 240u && px[1] >= 240u && px[2] >= 240u;
            }
        }
    }
    return bright >= 23u;
}

/* Fallback subtle dark-blue gradient if framebuffer is momentarily unavailable during boot */
static void fg_fill_fallback_bgra(uint8_t *dst, uint16_t w, uint16_t h)
{
    uint32_t y, x;
    for (y = 0u; y < h; y++) {
        uint8_t b = (uint8_t)(28u + (y * 36u) / h);
        uint8_t g = (uint8_t)(18u + (y * 20u) / h);
        uint8_t r = (uint8_t)(16u + (y * 16u) / h);
        for (x = 0u; x < w; x++) {
            uint8_t *p = dst + (y * (uint32_t)w + x) * 4u;
            p[0] = b; p[1] = g; p[2] = r; p[3] = 0xFFu;
        }
    }
}

/* --------------------------------------------------------------------------
 * Core Shared ABI v1 Implementations
 * -------------------------------------------------------------------------- */
static int32_t fg_api_blur_buffer(const uint8_t *src, uint16_t src_w, uint16_t src_h,
                                  uint16_t src_stride, uint8_t src_cf,
                                  uint8_t *dst_bgra, uint16_t dst_w, uint16_t dst_h,
                                  const o65m_fg_params_t *params)
{
    uint32_t t0, t1;
    int32_t rc;

    if (!src || !dst_bgra || dst_w == 0u || dst_h == 0u) return -1;
    if ((uint32_t)dst_w * (uint32_t)dst_h > FG_CANVAS_PIXELS) return -2;

    t0 = fg_now_ms();
    rc = o65m_fg_downsample_to_bgra(src, src_w, src_h, src_stride, src_cf,
                                    dst_bgra, dst_w, dst_h);
    if (rc != 0) return rc;

    rc = o65m_fg_blur_q12_inplace(dst_bgra, dst_w, dst_h,
                                  g_fg.lin_a, g_fg.scratch_b.lin_b, params);
    t1 = fg_now_ms();
    if (t1 >= t0) g_fg.last_cost_ms = t1 - t0;
    g_fg.capture_count++;
    return rc;
}

static int32_t fg_api_capture_and_blur(uint8_t *dst_bgra, uint16_t dst_w, uint16_t dst_h,
                                       const o65m_fg_params_t *params)
{
    const fg_lv_draw_buf_t *fb;
    uint32_t t0, t1;
    int32_t rc;

    if (!dst_bgra || dst_w == 0u || dst_h == 0u) return -1;
    if ((uint32_t)dst_w * (uint32_t)dst_h > FG_CANVAS_PIXELS) return -2;
    if (g_fg.in_capture) return -3;

    g_fg.in_capture = 1u;
    t0 = fg_now_ms();
    fb = fg_get_active_fb();
    g_fg.fallback = !fb;
    if (fb) {
        fg_dcache_clean_invalidate(fb->data, fb->data_size);
        rc = o65m_fg_downsample_to_bgra(fb->data, fb->header.w, fb->header.h,
                                        fb->header.stride, fb->header.cf,
                                        dst_bgra, dst_w, dst_h);
    } else {
        fg_fill_fallback_bgra(dst_bgra, dst_w, dst_h);
        rc = 0;
    }

    if (rc == 0) {
        rc = o65m_fg_blur_q12_inplace(dst_bgra, dst_w, dst_h,
                                      g_fg.lin_a, g_fg.scratch_b.lin_b, params);
    }
    t1 = fg_now_ms();
    if (t1 >= t0) g_fg.last_cost_ms = t1 - t0;
    g_fg.capture_count++;
    g_fg.in_capture = 0u;
    return rc;
}

static void fg_fill_lvbin_header(o65m_fg_lv_bin_hdr_t *hdr, uint16_t w, uint16_t h)
{
    hdr->magic      = O65M_FG_LV_MAGIC;
    hdr->cf         = O65M_FG_LV_CF_ARGB8888;
    hdr->flags      = 0u;
    hdr->w          = w;
    hdr->h          = h;
    hdr->stride     = (uint16_t)(w * 4u);
    hdr->reserved_2 = 0u;
}

/* Virtual files and the preview borrow lvbin_buf until close. Do not change
 * its contents underneath a reader or cache a small export as a full frame. */
static int fg_frame_borrowed(void)
{
    if (g_fg.preview_root) return 1;
    for (uint32_t i = 0; i < FG_MAX_HANDLES; ++i) {
        if (g_fg.handles[i].in_use) return 1;
    }
    return 0;
}

static int32_t fg_api_capture_to_png(const char *out_path, uint16_t dst_w, uint16_t dst_h,
                                     const o65m_fg_params_t *params)
{
    uint8_t *bgra = g_fg.lvbin_aligned.buf + sizeof(o65m_fg_lv_bin_hdr_t);
    uint32_t png_len;
    int32_t rc;

    if (!out_path) out_path = O65M_FG_DEFAULT_PNG_PATH;
    if (dst_w == 0u || dst_w > FG_CANVAS_W) dst_w = FG_CANVAS_W;
    if (dst_h == 0u || dst_h > FG_CANVAS_H) dst_h = FG_CANVAS_H;

    if (fg_frame_borrowed()) return -3;
    g_fg.last_capture_ms = 0u;
    rc = fg_api_capture_and_blur(bgra, dst_w, dst_h, params);
    if (rc != 0) return rc;

    fg_fill_lvbin_header((o65m_fg_lv_bin_hdr_t *)g_fg.lvbin_aligned.buf, dst_w, dst_h);
    png_len = o65m_fg_encode_rgb_png(bgra, dst_w, dst_h,
                                     g_fg.scratch_b.png_buf,
                                     (uint32_t)sizeof(g_fg.scratch_b.png_buf));
    if (png_len == 0u) return -4;
    return fg_write_file_all(out_path, g_fg.scratch_b.png_buf, png_len);
}

static int32_t fg_api_capture_to_lvbin(const char *out_path, uint16_t dst_w, uint16_t dst_h,
                                       const o65m_fg_params_t *params)
{
    uint8_t *bgra = g_fg.lvbin_aligned.buf + sizeof(o65m_fg_lv_bin_hdr_t);
    uint32_t total_len;
    int32_t rc;

    if (!out_path) out_path = O65M_FG_DEFAULT_BIN_PATH;
    if (dst_w == 0u || dst_w > FG_CANVAS_W) dst_w = FG_CANVAS_W;
    if (dst_h == 0u || dst_h > FG_CANVAS_H) dst_h = FG_CANVAS_H;

    if (fg_frame_borrowed()) return -3;
    g_fg.last_capture_ms = 0u;
    rc = fg_api_capture_and_blur(bgra, dst_w, dst_h, params);
    if (rc != 0) return rc;

    fg_fill_lvbin_header((o65m_fg_lv_bin_hdr_t *)g_fg.lvbin_aligned.buf, dst_w, dst_h);
    total_len = (uint32_t)sizeof(o65m_fg_lv_bin_hdr_t) + (uint32_t)dst_w * (uint32_t)dst_h * 4u;
    return fg_write_file_all(out_path, g_fg.lvbin_aligned.buf, total_len);
}

static uint32_t fg_api_get_last_cost_ms(void) { return g_fg.last_cost_ms; }
static uint32_t fg_api_get_capture_count(void) { return g_fg.capture_count; }
static int32_t  fg_api_set_system_hook(uint32_t en) { g_fg.sys_hook_enabled = en ? 1u : 0u; return 0; }
static uint32_t fg_api_get_system_hook(void) { return g_fg.sys_hook_enabled; }

static const o65m_fg_api_v1_t s_fg_api_v1 = {
    O65M_FG_ABI_MAGIC,
    O65M_FG_ABI_VERSION,
    (uint32_t)sizeof(o65m_fg_api_v1_t),
    fg_api_capture_and_blur,
    fg_api_blur_buffer,
    fg_api_capture_to_png,
    fg_api_capture_to_lvbin,
    fg_api_get_last_cost_ms,
    fg_api_get_capture_count,
    fg_api_set_system_hook,
    fg_api_get_system_hook,
};

static void fg_publish_abi(void)
{
    o65m_fg_abi_desc_t desc;
    desc.magic    = O65M_FG_ABI_MAGIC;
    desc.version  = O65M_FG_ABI_VERSION;
    desc.api_ptr  = (uint32_t)(uintptr_t)&s_fg_api_v1;
    desc.checksum = desc.magic ^ desc.version ^ desc.api_ptr;
    (void)fg_write_file_all(O65M_FG_ABI_PATH, &desc, (uint32_t)sizeof(desc));
}

static void fg_unpublish_abi(void)
{
    if (g_fg.ctx && g_fg.ctx->fs && g_fg.ctx->fs->remove) {
        (void)g_fg.ctx->fs->remove(g_fg.ctx, O65M_FG_ABI_PATH);
    }
}

/* --------------------------------------------------------------------------
 * LVGL S: Drive Virtual Filesystem Hook (System UI & Native Apps)
 * -------------------------------------------------------------------------- */
#define FG_VAR_NONE   0u
#define FG_VAR_SYS    1u
#define FG_VAR_SCREEN 2u
#define FG_VAR_CARD   3u
#define FG_VAR_LIGHT  4u
#define FG_VAR_HEAVY  5u
#define FG_VAR_WIDGET 6u

/* Zero-heap freestanding matcher for 416x200 HyperOS 4 widget card backgrounds.
 * Returns 1 when widget_glass is enabled and path belongs to a supported widget family. */
static int core_fg_is_widget_card_path(const char *path)
{
    if (!g_fg.widget_glass_enabled || !path || path[0] == '\0') {
        return 0;
    }

    /* 1. Activities widget (ui20 / 12.bin cards) */
    if (fg_contains(path, "activities/widget/") &&
        (fg_contains(path, "ui20") || fg_contains(path, "12.bin"))) {
        return 1;
    }
    /* 2. Heartrate */
    if (fg_contains(path, "heartrate/heartrate_widget")) return 1;
    /* 3. Sleep */
    if (fg_contains(path, "sleep/widget12_bg")) return 1;
    /* 4. Oxygen */
    if (fg_contains(path, "oxygen/oxygen_widget")) return 1;
    /* 5. Pressure */
    if (fg_contains(path, "pressure/pressure_widget_chartbg") ||
        fg_contains(path, "pressure/pressure_widget_emojibg")) {
        return 1;
    }
    /* 6. Breath */
    if (fg_contains(path, "breath/abdominal_widgetbg") ||
        fg_contains(path, "breath/box_widgetbg") ||
        fg_contains(path, "breath/buzz_widgetbg") ||
        fg_contains(path, "breath/yogo_widgetbg")) {
        return 1;
    }
    /* 7. Media */
    if (fg_contains(path, "media/widget12_light_bg_")) return 1;
    /* 8. Sport Record */
    if (fg_contains(path, "sport_record/widgets/sprd_widget_bg") ||
        fg_contains(path, "sport_record/widgets/sprd_record_bg")) {
        return 1;
    }
    /* 9. Calendar */
    if (fg_contains(path, "calendar/cal_widget_bg") ||
        fg_contains(path, "calendar/no_cal_widget_bg")) {
        return 1;
    }
    /* 10. Timer */
    if (fg_contains(path, "timer/widget_bg")) return 1;
    /* 11. Phone (exclude alipay/wxpay payment cards: solid brand cards get black border artifacts) */
    if (fg_contains(path, "phone/icon/widget_bg")) {
        return 1;
    }

    return 0;
}

/* Apply OS4 rounded-corner alpha mask (supports anisotropic rx/ry for stretched
 * 112x128 widget buffers rendered at 416x200) and subtle 1px translucent rim highlight. */
static void fg_apply_rounded_corner_mask_ex(uint8_t *bgra, uint16_t w, uint16_t h,
                                            uint16_t rx, uint16_t ry)
{
    uint32_t y, x;
    uint32_t rx2, ry2, thr, thr_outer, thr_inner;

    if (!bgra || w < 8u || h < 8u || rx == 0u || ry == 0u) return;
    if ((uint32_t)rx * 2u > w) rx = (uint16_t)(w / 2u);
    if ((uint32_t)ry * 2u > h) ry = (uint16_t)(h / 2u);

    rx2       = (uint32_t)rx * (uint32_t)rx;
    ry2       = (uint32_t)ry * (uint32_t)ry;
    thr       = rx2 * ry2;
    thr_outer = (uint32_t)(rx + 1u) * (uint32_t)(rx + 1u) * ry2;
    thr_inner = (rx > 1u && ry > 1u)
        ? ((uint32_t)(rx - 1u) * (uint32_t)(rx - 1u) * ry2)
        : 0u;

    for (y = 0u; y < h; y++) {
        uint32_t in_top = (y < ry);
        uint32_t in_bot = (y >= (uint32_t)(h - ry));
        for (x = 0u; x < w; x++) {
            uint8_t *px = bgra + (y * (uint32_t)w + x) * 4u;
            uint32_t in_left  = (x < rx);
            uint32_t in_right = (x >= (uint32_t)(w - rx));
            uint32_t boost = 0u;

            if ((in_top || in_bot) && (in_left || in_right)) {
                uint32_t cx = in_left ? (uint32_t)(rx - 1u) : (uint32_t)(w - rx);
                uint32_t cy = in_top  ? (uint32_t)(ry - 1u) : (uint32_t)(h - ry);
                uint32_t dx = (x > cx) ? (x - cx) : (cx - x);
                uint32_t dy = (y > cy) ? (y - cy) : (cy - y);
                uint32_t lhs = (dx * dx) * ry2 + (dy * dy) * rx2;

                if (lhs > thr_outer) {
                    px[0] = 0u;
                    px[1] = 0u;
                    px[2] = 0u;
                    px[3] = 0u;
                    continue;
                }
                if (lhs > thr) {
                    px[3] = 128u;
                    boost = 36u;
                } else if (lhs >= thr_inner) {
                    boost = in_top ? 48u : 30u;
                }
            } else if (y == 0u || x == 0u) {
                boost = 48u;
            } else if (y + 1u == h || x + 1u == w) {
                boost = 28u;
            }

            if (boost > 0u) {
                uint32_t b = (uint32_t)px[0] + boost;
                uint32_t g = (uint32_t)px[1] + boost;
                uint32_t r = (uint32_t)px[2] + boost;
                px[0] = (uint8_t)(b > 255u ? 255u : b);
                px[1] = (uint8_t)(g > 255u ? 255u : g);
                px[2] = (uint8_t)(r > 255u ? 255u : r);
            }
        }
    }
}

static void __attribute__((unused)) fg_apply_rounded_corner_mask(uint8_t *bgra, uint16_t w, uint16_t h, uint16_t cr)
{
    fg_apply_rounded_corner_mask_ex(bgra, w, h, cr, cr);
}

static uint8_t fg_match_virtual_path(const char *path)
{
    if (!path) return FG_VAR_NONE;
    if (fg_ends_with(path, "/frosted/screen.bin")) return FG_VAR_SCREEN;
    if (fg_ends_with(path, "/frosted/card.bin"))   return FG_VAR_CARD;
    if (fg_ends_with(path, "/frosted/light.bin"))  return FG_VAR_LIGHT;
    if (fg_ends_with(path, "/frosted/heavy.bin"))  return FG_VAR_HEAVY;
    if (core_fg_is_widget_card_path(path)) {
        return FG_VAR_WIDGET;
    }
    if (g_fg.sys_hook_enabled) {
        /* Only hook full-screen blur backdrops; list_bg.bin is rendered 1:1 centered
         * inside native list/toggle rows (e.g. Sleep auto-detect settings), where a
         * 112x128 blurred framebuffer appears as a vertical smudge in the middle of the row. */
        if (fg_ends_with(path, "/common/bg/gaussian_blur_1.bin") ||
            fg_ends_with(path, "/common/bg/gaussian_blur_2.bin")) {
            return FG_VAR_SYS;
        }
    }
    return FG_VAR_NONE;
}

static int fg_is_our_handle(void *file_p)
{
    uintptr_t p = (uintptr_t)file_p;
    uintptr_t lo = (uintptr_t)&g_fg.handles[0];
    uintptr_t hi = (uintptr_t)&g_fg.handles[FG_MAX_HANDLES];
    return (p >= lo && p < hi);
}

static int fg_refresh_vfile_buf(uint8_t variant)
{
    uint32_t now = fg_now_ms();
    o65m_fg_params_t params;
    uint8_t *bgra = g_fg.lvbin_aligned.buf + sizeof(o65m_fg_lv_bin_hdr_t);

    if (g_fg.preview_root || g_fg.in_capture) return 0;
    if (fg_frame_borrowed()) return g_fg.last_variant == variant;

    /* Serve cached frame within 150ms if same variant (LVGL probes header then reopens to decode) */
    if (g_fg.last_capture_ms != 0u &&
        g_fg.last_variant == variant &&
        (now - g_fg.last_capture_ms) < FG_FRAME_CACHE_MS) {
        return 1;
    }

    /* Widget card glass falls back cleanly to stock/ported .res when FB capture is unavailable */
    if (variant == FG_VAR_WIDGET && !fg_get_active_fb()) {
        return 0;
    }

    o65m_fg_params_default(&params);
    params.radius        = g_fg.radius;
    params.dark_lift     = g_fg.dark_lift;
    params.rim_highlight = g_fg.rim_highlight;

    if (variant == FG_VAR_LIGHT) {
        params.radius = 3u;
        params.rim_highlight = 0u;
    } else if (variant == FG_VAR_HEAVY) {
        params.radius = 10u;
        params.rim_highlight = 0u;
    } else if (variant == FG_VAR_CARD) {
        params.rim_highlight = 1u;
    } else if (variant == FG_VAR_WIDGET) {
        params.rim_highlight = 0u; /* Rounded OS4 corner rim applied after blur */
        g_fg.widget_intercept_count++;
    } else if (variant == FG_VAR_SYS) {
        g_fg.sys_intercept_count++;
    }

    if (fg_api_capture_and_blur(bgra, FG_CANVAS_W, FG_CANVAS_H, &params) == 0) {
        if (variant == FG_VAR_WIDGET) {
            fg_apply_rounded_corner_mask_ex(bgra, FG_CANVAS_W, FG_CANVAS_H, FG_WIDGET_CORNER_RX, FG_WIDGET_CORNER_RY);
        }
        fg_fill_lvbin_header((o65m_fg_lv_bin_hdr_t *)g_fg.lvbin_aligned.buf, FG_CANVAS_W, FG_CANVAS_H);
        g_fg.last_capture_ms = now;
        g_fg.last_variant = variant;
        return 1;
    }
    return 0;
}

static void *fg_fs_open_cb(fg_lv_fs_drv_t *drv, const char *path, uint32_t mode)
{
    uint8_t variant = FG_VAR_NONE;
    uint32_t i, plen;

    if (!path) {
        return g_fg.orig_open_cb ? g_fg.orig_open_cb(drv, path, mode) : (void *)0;
    }
    /* Fast O(1) short-circuit for dynamic watchface & non-.bin assets */
    plen = fg_strlen(path);
    if (plen < 12u || path[plen - 1u] != 'n' || path[plen - 2u] != 'i' ||
        path[plen - 3u] != 'b' || path[plen - 4u] != '.') {
        return g_fg.orig_open_cb ? g_fg.orig_open_cb(drv, path, mode) : (void *)0;
    }
    if (g_fg.launcher_blur_enabled && fg_contains(path, "/app/launcher/")) {
        g_fg.launcher_seen_ms = fg_now_ms();
    }
    variant = fg_match_virtual_path(path);
    if (variant == FG_VAR_NONE || (variant == FG_VAR_SYS && fg_white_screen(fg_get_active_fb()))) {
        return g_fg.orig_open_cb ? g_fg.orig_open_cb(drv, path, mode) : (void *)0;
    }

    for (i = 0u; i < FG_MAX_HANDLES; i++) {
        if (!g_fg.handles[i].in_use) {
            if (!fg_refresh_vfile_buf(variant)) break;
            g_fg.handles[i].in_use = 1u;
            g_fg.handles[i].pos    = 0u;
            g_fg.handles[i].size   = FG_LVBIN_SIZE;
            return &g_fg.handles[i];
        }
    }
    return g_fg.orig_open_cb ? g_fg.orig_open_cb(drv, path, mode) : (void *)0;
}

static uint8_t fg_fs_close_cb(fg_lv_fs_drv_t *drv, void *file_p)
{
    if (!fg_is_our_handle(file_p)) {
        return g_fg.orig_close_cb ? g_fg.orig_close_cb(drv, file_p) : LV_FS_RES_INV_PAR;
    }
    ((fg_vfile_handle_t *)file_p)->in_use = 0u;
    return LV_FS_RES_OK;
}

static uint8_t fg_fs_read_cb(fg_lv_fs_drv_t *drv, void *file_p, void *buf, uint32_t btr, uint32_t *br)
{
    fg_vfile_handle_t *h;
    uint32_t rem, n;

    if (!fg_is_our_handle(file_p)) {
        return g_fg.orig_read_cb ? g_fg.orig_read_cb(drv, file_p, buf, btr, br) : LV_FS_RES_INV_PAR;
    }
    h = (fg_vfile_handle_t *)file_p;
    if (!buf || h->pos >= h->size) {
        if (br) *br = 0u;
        return LV_FS_RES_OK;
    }
    rem = h->size - h->pos;
    n = (btr < rem) ? btr : rem;
    fg_memcpy(buf, g_fg.lvbin_aligned.buf + h->pos, n);
    h->pos += n;
    if (br) *br = n;
    return LV_FS_RES_OK;
}

static uint8_t fg_fs_seek_cb(fg_lv_fs_drv_t *drv, void *file_p, uint32_t pos, uint32_t whence)
{
    fg_vfile_handle_t *h;
    uint32_t target = 0u;

    if (!fg_is_our_handle(file_p)) {
        return g_fg.orig_seek_cb ? g_fg.orig_seek_cb(drv, file_p, pos, whence) : LV_FS_RES_INV_PAR;
    }
    h = (fg_vfile_handle_t *)file_p;
    if (whence == LV_FS_SEEK_SET) target = pos;
    else if (whence == LV_FS_SEEK_CUR) target = h->pos + pos;
    else if (whence == LV_FS_SEEK_END) target = (pos <= h->size) ? (h->size - pos) : 0u;
    else return LV_FS_RES_INV_PAR;

    if (target > h->size) target = h->size;
    h->pos = target;
    return LV_FS_RES_OK;
}

static uint8_t fg_fs_tell_cb(fg_lv_fs_drv_t *drv, void *file_p, uint32_t *pos_p)
{
    if (!fg_is_our_handle(file_p)) {
        return g_fg.orig_tell_cb ? g_fg.orig_tell_cb(drv, file_p, pos_p) : LV_FS_RES_INV_PAR;
    }
    if (pos_p) *pos_p = ((fg_vfile_handle_t *)file_p)->pos;
    return LV_FS_RES_OK;
}

static void fg_install_fs_hook(void)
{
    fg_lv_fs_drv_t *drv = (fg_lv_fs_drv_t *)(uintptr_t)FW_IMG_FS_DRV;
    if (g_fg.hook_installed || !drv || drv->letter != 'S') return;

    g_fg.orig_open_cb  = drv->open_cb;
    g_fg.orig_close_cb = drv->close_cb;
    g_fg.orig_read_cb  = drv->read_cb;
    g_fg.orig_seek_cb  = drv->seek_cb;
    g_fg.orig_tell_cb  = drv->tell_cb;

    drv->open_cb  = fg_fs_open_cb;
    drv->close_cb = fg_fs_close_cb;
    drv->read_cb  = fg_fs_read_cb;
    drv->seek_cb  = fg_fs_seek_cb;
    drv->tell_cb  = fg_fs_tell_cb;
    g_fg.hook_installed = 1u;
}

static void fg_uninstall_fs_hook(void)
{
    fg_lv_fs_drv_t *drv = (fg_lv_fs_drv_t *)(uintptr_t)FW_IMG_FS_DRV;
    if (!g_fg.hook_installed || !drv) return;

    /* Only restore if we are still the top of the callback chain */
    if (drv->open_cb  == fg_fs_open_cb)  drv->open_cb  = g_fg.orig_open_cb;
    if (drv->close_cb == fg_fs_close_cb) drv->close_cb = g_fg.orig_close_cb;
    if (drv->read_cb  == fg_fs_read_cb)  drv->read_cb  = g_fg.orig_read_cb;
    if (drv->seek_cb  == fg_fs_seek_cb)  drv->seek_cb  = g_fg.orig_seek_cb;
    if (drv->tell_cb  == fg_fs_tell_cb)  drv->tell_cb  = g_fg.orig_tell_cb;
    g_fg.hook_installed = 0u;
}

/* --------------------------------------------------------------------------
 * QuickApp File-Based IPC Bridge (/tmp/frosted_req.txt -> /tmp/frosted_status.json)
 * Request syntax (whitespace-separated key=value):
 *   seq=1 fmt=png out=/tmp/frosted_out.png w=108 h=128 r=6 rim=1 tint=18FFFFFF
 * -------------------------------------------------------------------------- */
static uint32_t fg_parse_u32(const char *s)
{
    uint32_t v = 0u;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return v;
}

static uint32_t fg_parse_hex32(const char *s)
{
    uint32_t v = 0u;
    while (*s) {
        uint32_t d;
        if (*s >= '0' && *s <= '9') d = (uint32_t)(*s - '0');
        else if (*s >= 'a' && *s <= 'f') d = (uint32_t)(*s - 'a' + 10);
        else if (*s >= 'A' && *s <= 'F') d = (uint32_t)(*s - 'A' + 10);
        else break;
        v = (v << 4) | d;
        s++;
    }
    return v;
}

static void fg_poll_quickapp_ipc(const struct canopus_context_v1 *ctx, int32_t timer_id, void *user_data)
{
    (void)ctx;
    (void)timer_id;
    int32_t fd;
    /* The UI timer pump serializes requests. Reuse the input after parsing. */
    static char req[256];
    int32_t n;
    uint32_t seq = 0u;
    uint16_t w = FG_CANVAS_W, h = FG_CANVAS_H;
    int is_bin = 0;
    char out_path[128];
    o65m_fg_params_t params;
    char *p;
    int32_t rc;
    char *status_json = req;
    uint32_t spos = 0u;

    (void)user_data;
    if (!g_fg.ctx || !g_fg.ctx->fs) return;

    fd = g_fg.ctx->fs->open(g_fg.ctx, O65M_FG_REQ_PATH, CANOPUS_FS_READ);
    if (fd < 0) return; /* Fast-path: no QuickApp request pending */

    n = g_fg.ctx->fs->read(g_fg.ctx, fd, req, (uint32_t)(sizeof(req) - 1u));
    (void)g_fg.ctx->fs->close(g_fg.ctx, fd);
    (void)g_fg.ctx->fs->remove(g_fg.ctx, O65M_FG_REQ_PATH);
    if (n <= 0) return;
    req[n] = '\0';

    o65m_fg_params_default(&params);
    params.radius        = g_fg.radius;
    params.rim_highlight = g_fg.rim_highlight;
    params.dark_lift     = g_fg.dark_lift;
    out_path[0] = '\0';

    p = req;
    while (*p) {
        char *key, *val;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        key = p;
        while (*p && *p != '=' && *p != ' ' && *p != '\n' && *p != '\r') p++;
        if (*p != '=') {
            while (*p && *p != ' ' && *p != '\n' && *p != '\r') p++;
            continue;
        }
        *p++ = '\0';
        val = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = '\0';

        if (fg_streq(key, "seq")) seq = fg_parse_u32(val);
        else if (fg_streq(key, "w")) w = (uint16_t)fg_parse_u32(val);
        else if (fg_streq(key, "h")) h = (uint16_t)fg_parse_u32(val);
        else if (fg_streq(key, "r")) params.radius = (uint8_t)fg_parse_u32(val);
        else if (fg_streq(key, "rim")) params.rim_highlight = (uint8_t)(fg_parse_u32(val) ? 1u : 0u);
        else if (fg_streq(key, "lift")) params.dark_lift = (uint8_t)(fg_parse_u32(val) ? 1u : 0u);
        else if (fg_streq(key, "fmt")) is_bin = fg_streq(val, "bin");
        else if (fg_streq(key, "tint")) {
            uint32_t argb = fg_parse_hex32(val);
            params.tint_argb  = argb;
            params.tint_alpha = (uint8_t)((argb >> 24) & 0xFFu);
        } else if (fg_streq(key, "out")) {
            (void)fg_append_str(out_path, 0u, (uint32_t)sizeof(out_path), val);
        }
    }

    if (w == 0u || w > FG_CANVAS_W) w = FG_CANVAS_W;
    if (h == 0u || h > FG_CANVAS_H) h = FG_CANVAS_H;
    if (out_path[0] == '\0') {
        (void)fg_append_str(out_path, 0u, (uint32_t)sizeof(out_path),
                            is_bin ? O65M_FG_DEFAULT_BIN_PATH : O65M_FG_DEFAULT_PNG_PATH);
    }

    rc = is_bin ? fg_api_capture_to_lvbin(out_path, w, h, &params)
                : fg_api_capture_to_png(out_path, w, h, &params);
    if (rc == 0) g_fg.ipc_count++;

    spos = fg_append_str(status_json, 0u, sizeof(req), "{\"ok\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), (rc == 0) ? 1u : 0u);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"seq\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), seq);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"w\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), w);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"h\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), h);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"cost_ms\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), g_fg.last_cost_ms);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"fallback\":");
    spos = fg_append_u32(status_json, spos, sizeof(req), g_fg.fallback);
    spos = fg_append_str(status_json, spos, sizeof(req), ",\"out\":\"");
    spos = fg_append_str(status_json, spos, sizeof(req), out_path);
    spos = fg_append_str(status_json, spos, sizeof(req), "\"}");
    (void)fg_write_file_all(O65M_FG_STATUS_PATH, status_json, spos);
}

/* --------------------------------------------------------------------------
 * Live Liquid-Glass Card Preview Overlay (lv_layer_top)
 * -------------------------------------------------------------------------- */
static void fg_close_preview(void)
{
    if (g_fg.preview_root) {
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(g_fg.preview_root);
        g_fg.preview_root = (void *)0;
    }
}

static void fg_on_preview_click(void *event)
{
    if (CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event) == FG_EVENT_CLICKED) {
        fg_close_preview();
    }
}

static void fg_open_preview(void)
{
    void *top;
    void *root;
    void *card;
    void *img;
    void *lbl;
    o65m_fg_params_t params;
    uint8_t *bgra = g_fg.lvbin_aligned.buf + sizeof(o65m_fg_lv_bin_hdr_t);
    static char info[96];
    uint32_t pos = 0u;

    fg_close_preview();
    if (fg_frame_borrowed()) return;
    g_fg.last_capture_ms = 0u;

    o65m_fg_params_default(&params);
    params.radius        = g_fg.radius;
    params.dark_lift     = g_fg.dark_lift;
    params.rim_highlight = 1u;
    if (fg_api_capture_and_blur(bgra, FG_CANVAS_W, FG_CANVAS_H, &params) != 0) return;
    fg_dcache_clean_invalidate(bgra, FG_CANVAS_PIXELS * 4u);

    fg_zero(&g_fg.preview_dsc, (uint32_t)sizeof(g_fg.preview_dsc));
    g_fg.preview_dsc.magic     = O65M_FG_LV_MAGIC;
    g_fg.preview_dsc.cf        = O65M_FG_LV_CF_ARGB8888;
    g_fg.preview_dsc.flags     = 0x0001u | 0x0002u; /* PREMULTIPLIED | MODIFIABLE */
    g_fg.preview_dsc.w         = FG_CANVAS_W;
    g_fg.preview_dsc.h         = FG_CANVAS_H;
    g_fg.preview_dsc.stride    = FG_CANVAS_W * 4u;
    g_fg.preview_dsc.data_size = FG_CANVAS_PIXELS * 4u;
    g_fg.preview_dsc.data      = bgra;

    top = CALL_FW(fn_lv_layer_top_t, FW_LV_LAYER_TOP)((void *)0);
    if (!top) return;

    root = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(top, (const void *)0);
    if (!root) return;
    g_fg.preview_root = root;

    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(root);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(root, (int32_t)FG_SCREEN_W, (int32_t)FG_SCREEN_H);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(root, FG_ALIGN_CENTER, 0, 0);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(root, FG_STYLE_BG_COLOR, 0x000000u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(root, FG_STYLE_BG_OPA, 120u, 0u);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(root, FG_FLAG_CLICKABLE);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(root, FG_FLAG_SCROLLABLE);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        root, (void *)fg_on_preview_click, FG_EVENT_CLICKED, (void *)0);

    /* Rounded liquid-glass card container */
    card = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(root, (const void *)0);
    if (card) {
        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(card);
        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(card, 324, 384);
        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(card, FG_ALIGN_CENTER, 0, 0);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(card, FG_STYLE_RADIUS, 28u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(card, FG_STYLE_BG_COLOR, 0x1E293Bu, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(card, FG_STYLE_BG_OPA, 220u, 0u);
        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(card, FG_FLAG_CLICKABLE);
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            card, (void *)fg_on_preview_click, FG_EVENT_CLICKED, (void *)0);

        img = fg_create_image(card);
        if (img) {
            CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(img, &g_fg.preview_dsc);
            CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(img, 324, 384);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(img, FG_ALIGN_CENTER, 0, 0);
        }

        lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(card, (const void *)0);
        if (lbl) {
            pos = fg_append_str(info, 0u, sizeof(info), g_fg.fallback ? "Fallback " : "Q12 Frosted ");
            pos = fg_append_u32(info, pos, sizeof(info), g_fg.last_cost_ms);
            pos = fg_append_str(info, pos, sizeof(info), " ms\nr=");
            pos = fg_append_u32(info, pos, sizeof(info), g_fg.radius);
            (void)fg_append_str(info, pos, sizeof(info), " | Tap close");
            CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(
                lbl, (const void *)(uintptr_t)CORE_STYLE_CJK_24, 255u, 0u);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                lbl, FG_STYLE_TEXT_COLOR, 0xFFFFFFu, 0u);
            CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(lbl, info);
            CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(lbl, FG_ALIGN_CENTER, 0, 0);
        }
    }
    CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(root);
}


/* --------------------------------------------------------------------------
 * Control Center Pre-Rendered Watchface Blur Backdrop
 * Pre-captures & blurs the active Watchface into a static 96x112 ping-pong
 * buffer while resting on the Watchface (cc_page->coords.x1 == -432, y1 == 0),
 * attached behind Control Center's scroll container (index 0) so swiping into
 * Control Center shows the blurred watchface at 60 FPS with 0 ms stall.
 * -------------------------------------------------------------------------- */
static int fg_ptr_valid(const void *p)
{
#ifdef CANOPUS_HOST
    return p != NULL;
#else
    uintptr_t a = (uintptr_t)p;
    return (a >= (uintptr_t)0x10000000u && a < (uintptr_t)0xE0000000u);
#endif
}

static void fg_cc_bg_init_dsc(uint8_t slot)
{
    fg_lv_image_dsc_t *d = &g_fg.cc_bg_dsc[slot & 1u];
    fg_zero(d, (uint32_t)sizeof(*d));
    d->magic     = O65M_FG_LV_MAGIC;
    d->cf        = O65M_FG_LV_CF_XRGB8888; /* Opaque fast-path: skips VG-Lite SRC_OVER alpha blend */
    d->flags     = 0x0002u; /* MODIFIABLE (no premul needed for opaque XRGB8888) */
    d->w         = FG_CC_BG_W;
    d->h         = FG_CC_BG_H;
    d->stride    = FG_CC_BG_W * 4u;
    d->data_size = FG_CC_BG_BYTES;
    d->data      = g_fg.cc_bg_pixels[slot & 1u];
}

static void fg_on_cc_page_scroll(void *event);

static void fg_cc_anim_apply(uint32_t pad_top, uint32_t img_opa)
{
    void *live_cc_cont = *(void * volatile *)(uintptr_t)FW_CC_CONT_PTR;
    if (fg_ptr_valid(g_fg.cc_bg_cont) && g_fg.cc_bg_cont == live_cc_cont) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_fg.cc_bg_cont, FG_STYLE_PAD_TOP, pad_top, 0u);
    }
    if (fg_ptr_valid(g_fg.cc_bg_img)) {
        if (img_opa > 255u) img_opa = 255u;
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            g_fg.cc_bg_img, FG_STYLE_IMAGE_OPA, img_opa, 0u);
    }
}

static void fg_cc_anim_stop(int snap_stock)
{
    if (g_fg.cc_anim_timer) {
        void *t = g_fg.cc_anim_timer;
        g_fg.cc_anim_timer = (void *)0;
        CALL_FW(fg_fn_lv_timer_del_t, FW_LV_TIMER_DEL)(t);
    }
    g_fg.cc_anim_active = 0u;
    if (snap_stock) {
        fg_cc_anim_apply(6u, 255u);
    }
}

static void fg_cc_anim_timer_cb(void *timer)
{
    uint32_t now, dt_ms;
    float dt, f_pad, f_opa;
    int32_t pt, opa;
    void *live_cc_cont;
    (void)timer;

    live_cc_cont = *(void * volatile *)(uintptr_t)FW_CC_CONT_PTR;
    if (!g_fg.cc_anim_active || !fg_ptr_valid(g_fg.cc_bg_cont) ||
        g_fg.cc_bg_cont != live_cc_cont || !fg_ptr_valid(g_fg.cc_bg_img)) {
        fg_cc_anim_stop(1);
        return;
    }

    now = fg_now_ms();
    if ((now - g_fg.cc_anim_start_ms) >= 600u) {
        fg_cc_anim_stop(1);
        return;
    }

    dt_ms = (now >= g_fg.cc_anim_last_ms) ? (now - g_fg.cc_anim_last_ms) : 16u;
    if (dt_ms == 0u) dt_ms = 1u;
    if (dt_ms > 50u) dt_ms = 50u;
    g_fg.cc_anim_last_ms = now;
    dt = (float)dt_ms * 0.001f;

    /* Critically-damped snappy spring (k=380, c=36) toward 0.0f for pad offset */
    f_pad = -380.0f * g_fg.cc_sp_pad_pos - 36.0f * g_fg.cc_sp_pad_vel;
    g_fg.cc_sp_pad_vel += f_pad * dt;
    g_fg.cc_sp_pad_pos += g_fg.cc_sp_pad_vel * dt;
    if (g_fg.cc_sp_pad_pos < 0.0f) g_fg.cc_sp_pad_pos = 0.0f;

    /* Snappy spring for leaf cc_bg_img opacity toward 255 */
    f_opa = 380.0f * (g_fg.cc_sp_opa_target - g_fg.cc_sp_opa_pos) - 36.0f * g_fg.cc_sp_opa_vel;
    g_fg.cc_sp_opa_vel += f_opa * dt;
    g_fg.cc_sp_opa_pos += g_fg.cc_sp_opa_vel * dt;
    if (g_fg.cc_sp_opa_pos < 0.0f) g_fg.cc_sp_opa_pos = 0.0f;
    if (g_fg.cc_sp_opa_pos > 255.0f) g_fg.cc_sp_opa_pos = 255.0f;

    pt  = 6 + (int32_t)(g_fg.cc_sp_pad_pos + 0.5f);
    opa = (int32_t)(g_fg.cc_sp_opa_pos + 0.5f);
    fg_cc_anim_apply((uint32_t)pt, (uint32_t)opa);

    if (g_fg.cc_sp_pad_pos < 0.4f &&
        g_fg.cc_sp_pad_vel > -1.0f && g_fg.cc_sp_pad_vel < 1.0f &&
        (g_fg.cc_sp_opa_target - g_fg.cc_sp_opa_pos) < 1.5f &&
        (g_fg.cc_sp_opa_target - g_fg.cc_sp_opa_pos) > -1.5f) {
        fg_cc_anim_stop(1);
    }
}

static void fg_cc_anim_start(float init_pad_offset, float init_opa)
{
    uint32_t now;
    if (!g_fg.cc_anim_enabled || !g_fg.cc_bg_valid) return;
    if (!fg_ptr_valid(g_fg.cc_bg_cont) || !fg_ptr_valid(g_fg.cc_bg_img)) return;

    now = fg_now_ms();
    g_fg.cc_sp_pad_pos    = init_pad_offset;
    g_fg.cc_sp_pad_vel    = 0.0f;
    g_fg.cc_sp_opa_pos    = init_opa;
    g_fg.cc_sp_opa_vel    = 0.0f;
    g_fg.cc_sp_opa_target = 255.0f;
    g_fg.cc_anim_start_ms = now;
    g_fg.cc_anim_last_ms  = now;
    g_fg.cc_anim_active   = 1u;

    if (!g_fg.cc_anim_timer) {
        g_fg.cc_anim_timer = CALL_FW(fg_fn_lv_timer_create_t, FW_LV_TIMER_CREATE)(
            fg_cc_anim_timer_cb, 16u, (void *)0);
        if (!g_fg.cc_anim_timer) {
            fg_cc_anim_stop(1);
        }
    }
}

static void fg_cc_unhook_scroll(void)
{
    if (g_fg.cc_scroll_hooked && fg_ptr_valid(g_fg.cc_bg_parent)) {
        (void)CALL_FW(fn_lv_obj_remove_event_cb_t, FW_LV_OBJ_REMOVE_EVENT_CB)(
            g_fg.cc_bg_parent, (void *)fg_on_cc_page_scroll);
    }
    g_fg.cc_scroll_hooked = 0u;
}

static void fg_on_cc_page_scroll(void *event)
{
    uint32_t code;
    int32_t cc_x1;
    if (!g_fg.cc_anim_enabled || !g_fg.cc_bg_valid) return;
    if (!fg_ptr_valid(g_fg.cc_bg_parent) || !fg_ptr_valid(g_fg.cc_bg_img)) return;

    code = CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event);
    cc_x1 = *(const int32_t *)((const uint8_t *)g_fg.cc_bg_parent + 0x1cu);

    if (code == FG_EVENT_SCROLL_BEGIN) {
        if (cc_x1 <= -400) {
            /* Pulling in from Watchface: prime backdrop transparent & subtle pad offset */
            fg_cc_anim_stop(0);
            fg_cc_anim_apply(24u, 24u);
        }
    } else if (code == FG_EVENT_SCROLL) {
        /* Real-time drag-coupled leaf IMAGE_OPA (0..255) — zero offscreen layer */
        if (cc_x1 > -(int32_t)FG_SCREEN_W && cc_x1 <= 0) {
            int32_t progress = (cc_x1 + (int32_t)FG_SCREEN_W) * 255 / (int32_t)FG_SCREEN_W;
            if (progress < 0) progress = 0;
            if (progress > 255) progress = 255;
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                g_fg.cc_bg_img, FG_STYLE_IMAGE_OPA, (uint32_t)progress, 0u);
        }
    } else if (code == FG_EVENT_SCROLL_END) {
        if (cc_x1 >= -16) {
            /* Settled open on Control Center: finish spring slide-up + opa -> 255 */
            fg_cc_anim_start(18.0f, 200.0f);
        } else if (cc_x1 <= -416) {
            /* Settled closed back on Watchface: restore stock padding immediately */
            fg_cc_anim_stop(1);
        }
    }
}

static void fg_on_cc_bg_delete(void *event)
{
    if (CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event) == FG_EVENT_DELETE) {
        fg_cc_anim_stop(0);
        fg_cc_unhook_scroll();
        g_fg.cc_bg_img        = (void *)0;
        g_fg.cc_bg_parent     = (void *)0;
        g_fg.cc_bg_cont       = (void *)0;
        g_fg.cc_bg_styled_cnt = 0u;
    g_fg.cc_status_bar_styled = (void *)0;
    }
}

/* Exact 16x20 luminance-alpha map extracted from stock charge_white.bin */
static const uint8_t k_fg_charge_alpha[FG_CHARGE_W * FG_CHARGE_H] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x8f, 0xff, 0x70, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7f, 0xff, 0xff, 0xbf, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0xff, 0xff, 0xff, 0x90, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0xdf, 0xff, 0xff, 0xff, 0x4f, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xcf, 0xff, 0xff, 0xff, 0xff, 0x30, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x7f, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x60, 0xff, 0xff, 0xff, 0xff, 0xff, 0xbf, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x20, 0xef, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x8f, 0x00,
    0x00, 0x00, 0x10, 0xdf, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00,
    0x00, 0x00, 0xa0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x80, 0x00,
    0x00, 0x7f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x9f, 0x00, 0x00,
    0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xdf, 0x10, 0x00, 0x00,
    0x00, 0x90, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xef, 0x20, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0xbf, 0xff, 0xff, 0xff, 0xff, 0xff, 0x5f, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0xef, 0xff, 0xff, 0xff, 0xff, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x30, 0xff, 0xff, 0xff, 0xff, 0xcf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x50, 0xff, 0xff, 0xff, 0xdf, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x90, 0xff, 0xff, 0xff, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xbf, 0xff, 0xff, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x70, 0xff, 0x90, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static void fg_cc_charge_init_dsc(void)
{
    uint32_t i;
    if (g_fg.cc_charge_ready) return;
    for (i = 0u; i < FG_CHARGE_W * FG_CHARGE_H; i++) {
        uint8_t a = k_fg_charge_alpha[i];
        uint8_t *p = &g_fg.cc_charge_pixels[i * 4u];
        if (a == 0u) {
            p[0] = 0u;
            p[1] = 0u;
            p[2] = 0u;
            p[3] = 0u;
        } else {
            p[0] = 0xFFu;
            p[1] = 0xFFu;
            p[2] = 0xFFu;
            p[3] = a;
        }
    }
    fg_dcache_clean_invalidate(g_fg.cc_charge_pixels, FG_CHARGE_BYTES);
    g_fg.cc_charge_dsc.magic      = 0x19u;
    g_fg.cc_charge_dsc.cf         = 0x10u; /* LV_COLOR_FORMAT_ARGB8888 (BGRA bytes) */
    g_fg.cc_charge_dsc.flags      = 0u;
    g_fg.cc_charge_dsc.w          = FG_CHARGE_W;
    g_fg.cc_charge_dsc.h          = FG_CHARGE_H;
    g_fg.cc_charge_dsc.stride     = FG_CHARGE_W * 4u;
    g_fg.cc_charge_dsc.rsv2       = 0u;
    g_fg.cc_charge_dsc.data_size  = FG_CHARGE_BYTES;
    g_fg.cc_charge_dsc.data       = g_fg.cc_charge_pixels;
    g_fg.cc_charge_dsc.reserved   = (const void *)0;
    g_fg.cc_charge_dsc.reserved_2 = (const void *)0;
    g_fg.cc_charge_ready          = 1u;
}

static void fg_on_cc_bat_delete(void *event)
{
    if (CALL_FW(fn_lv_event_get_code_t, FW_LV_EVENT_GET_CODE)(event) == FG_EVENT_DELETE) {
        g_fg.cc_bat_obj      = (void *)0;
        g_fg.cc_bat_body     = (void *)0;
        g_fg.cc_bat_fill     = (void *)0;
        g_fg.cc_bat_nub      = (void *)0;
        g_fg.cc_bat_lbl      = (void *)0;
        g_fg.cc_bat_last_pct = 0xFFu;
        g_fg.cc_bat_last_chg = 0xFFu;
    }
}

static void fg_cc_bat_fmt_pct(uint8_t pct, char out[8])
{
    uint32_t idx = 0u;
    if (pct >= 100u) {
        out[idx++] = '1';
        out[idx++] = '0';
        out[idx++] = '0';
    } else if (pct >= 10u) {
        out[idx++] = (char)('0' + (pct / 10u));
        out[idx++] = (char)('0' + (pct % 10u));
    } else {
        out[idx++] = (char)('0' + pct);
    }
    out[idx] = '\0';
}

static void fg_cc_bg_sync_status_bar(void)
{
    void *status_bar;
    uint32_t cnt;

    status_bar = *(void * volatile *)(uintptr_t)FW_CC_STATUS_BAR_PTR;
    if (!fg_ptr_valid(status_bar)) return;

    if (g_fg.cc_status_bar_styled != status_bar) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            status_bar, FG_STYLE_BG_OPA, 0u, 0u);
        g_fg.cc_status_bar_styled = status_bar;
    }

    cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(status_bar);

    /* Child index 6: LvxBattery (64x34) -> Liquid Glass rounded pill + centered label */
    if (cnt > 6u) {
        void *bat = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(status_bar, 6);
        if (fg_ptr_valid(bat) && *(const uint32_t *)bat == FW_LVX_BATTERY_CLASS) {
            uint8_t pct, chg;

            /* Keep stock LvxBattery stencil fields muted (pure RAM writes, zero LVGL invalidate) */
            *(void **)((uint8_t *)bat + 0x38u) = (void *)0; /* around_img */
            *((uint8_t *)bat + 0x54u) = 0u;
            *((uint8_t *)bat + 0x58u) = 0u;
            *((uint8_t *)bat + 0x5cu) = 0u;
            *((uint8_t *)bat + 0x60u) = 0u;
            *((uint8_t *)bat + 0x61u) &= (uint8_t)~0x02u; /* disable stock uncentered text */

            if (g_fg.cc_bat_obj != bat || !g_fg.cc_bat_body) {
                CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                    bat, FG_STYLE_BG_OPA, 0u, 0u);
                CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                    bat, FG_STYLE_BG_OPA, 0u, 0x20000u);
                void *body, *fill, *lbl, *nub;
                body = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(bat, (const void *)0);
                if (fg_ptr_valid(body)) {
                    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(body);
                    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(body, 54, 30);
                    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(body, FG_ALIGN_LEFT_MID, 2, 0);
                    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(body, FG_FLAG_CLICKABLE | FG_FLAG_SCROLLABLE);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                        body, FG_STYLE_RADIUS, 9u, 0u);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                        body, FG_STYLE_BG_COLOR, 0x6E737Du, 0u);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                        body, FG_STYLE_BG_OPA, 135u, 0u);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                        body, FG_STYLE_BORDER_WIDTH, 1u, 0u);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                        body, FG_STYLE_BORDER_COLOR, 0xFFFFFFu, 0u);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                        body, FG_STYLE_BORDER_OPA, 140u, 0u);
                    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
                        body, (void *)fg_on_cc_bat_delete, FG_EVENT_DELETE, (void *)0);

                    fill = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(body, (const void *)0);
                    if (fg_ptr_valid(fill)) {
                        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(fill);
                        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(fill, 0, 26);
                        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(fill, FG_ALIGN_LEFT_MID, 2, 0);
                        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(fill, FG_FLAG_CLICKABLE | FG_FLAG_SCROLLABLE);
                        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                            fill, FG_STYLE_RADIUS, 7u, 0u);
                    } else {
                        fill = (void *)0;
                    }

                    lbl = CALL_FW(fn_lv_label_create_t, FW_LV_LABEL_CREATE)(body, (const void *)0);
                    if (fg_ptr_valid(lbl)) {
                        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(lbl, FG_FLAG_CLICKABLE | FG_FLAG_SCROLLABLE);
                        CALL_FW(fn_lvx_style_apply_t, FW_LVX_STYLE_APPLY)(
                            lbl, (const void *)(uintptr_t)FW_STYLE_BAT_FONT, 0xFFu, 0u);
                        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(lbl, FG_ALIGN_CENTER, 0, 0);
                    } else {
                        lbl = (void *)0;
                    }

                    nub = CALL_FW(fn_lv_obj_create_t, FW_LV_OBJ_CREATE)(bat, (const void *)0);
                    if (fg_ptr_valid(nub)) {
                        CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(nub);
                        CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(nub, 4, 10);
                        CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(nub, FG_ALIGN_LEFT_MID, 57, 0);
                        CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(nub, FG_FLAG_CLICKABLE | FG_FLAG_SCROLLABLE);
                        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                            nub, FG_STYLE_RADIUS, 2u, 0u);
                        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                            nub, FG_STYLE_BG_COLOR, 0xFFFFFFu, 0u);
                        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                            nub, FG_STYLE_BG_OPA, 165u, 0u);
                    } else {
                        nub = (void *)0;
                    }

                    g_fg.cc_bat_obj      = bat;
                    g_fg.cc_bat_body     = body;
                    g_fg.cc_bat_fill     = fill;
                    g_fg.cc_bat_lbl      = lbl;
                    g_fg.cc_bat_nub      = nub;
                    g_fg.cc_bat_last_pct = 0xFFu;
                    g_fg.cc_bat_last_chg = 0xFFu;
                }
            }

            pct = *((const uint8_t *)bat + 0x4cu);
            if (pct > 100u) pct = 100u;
            chg = *((const uint8_t *)bat + 0x61u) & 1u;

            if (g_fg.cc_bat_obj == bat &&
                (pct != g_fg.cc_bat_last_pct || chg != g_fg.cc_bat_last_chg)) {
                uint32_t fill_w, fill_col, fill_opa, txt_col;
                char buf[8];

                fill_w = (pct == 0u) ? 0u : (((uint32_t)pct * 50u + 50u) / 100u);
                if (pct > 0u && fill_w < 6u) fill_w = 6u;
                if (fill_w > 50u) fill_w = 50u;

                if (chg) {
                    fill_col = 0x21BD3Au;
                    fill_opa = 245u;
                    txt_col  = 0xFFFFFFu;
                } else if (pct <= 10u) {
                    fill_col = 0xFF453Au;
                    fill_opa = 245u;
                    txt_col  = 0xFFFFFFu;
                } else if (pct <= 20u) {
                    fill_col = 0xFF9F0Au;
                    fill_opa = 245u;
                    txt_col  = 0xFFFFFFu;
                } else {
                    fill_col = 0xFFFFFFu;
                    fill_opa = 235u;
                    txt_col  = 0x000000u;
                }

                if (fg_ptr_valid(g_fg.cc_bat_fill)) {
                    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(g_fg.cc_bat_fill, (int32_t)fill_w, 26);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                        g_fg.cc_bat_fill, FG_STYLE_BG_COLOR, fill_col, 0u);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                        g_fg.cc_bat_fill, FG_STYLE_BG_OPA, (fill_w > 0u) ? fill_opa : 0u, 0u);
                }
                if (fg_ptr_valid(g_fg.cc_bat_lbl)) {
                    fg_cc_bat_fmt_pct(pct, buf);
                    CALL_FW(fn_lv_label_set_text_t, FW_LV_LABEL_SET_TEXT)(g_fg.cc_bat_lbl, buf);
                    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                        g_fg.cc_bat_lbl, FG_STYLE_TEXT_COLOR, txt_col, 0u);
                }
                g_fg.cc_bat_last_pct = pct;
                g_fg.cc_bat_last_chg = chg;
            }
        }
    }

    /* Child index 7: charging lightning bolt image -> replace opaque-black charge_white.bin */
    if (cnt > 7u) {
        void *chg_img = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(status_bar, 7);
        if (fg_ptr_valid(chg_img)) {
            const void *cur_src;
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                chg_img, FG_STYLE_BG_OPA, 0u, 0u);
            cur_src = *(const void * const *)((const uint8_t *)chg_img + 0x34u);
            if (cur_src != (const void *)0 && cur_src != (const void *)&g_fg.cc_charge_dsc) {
                fg_cc_charge_init_dsc();
                CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(chg_img, &g_fg.cc_charge_dsc);
            }
        }
    }
}

static void fg_cc_bg_detach(void)
{
    void *bat_obj  = g_fg.cc_bat_obj;
    void *bat_body = g_fg.cc_bat_body;
    void *bat_nub  = g_fg.cc_bat_nub;

    g_fg.cc_bat_obj      = (void *)0;
    g_fg.cc_bat_body     = (void *)0;
    g_fg.cc_bat_fill     = (void *)0;
    g_fg.cc_bat_lbl      = (void *)0;
    g_fg.cc_bat_nub      = (void *)0;
    g_fg.cc_bat_last_pct = 0xFFu;
    g_fg.cc_bat_last_chg = 0xFFu;

    if (!g_fg.cc_bg_in_delete) {
        if (fg_ptr_valid(bat_body)) {
            CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(bat_body);
        }
        if (fg_ptr_valid(bat_nub)) {
            CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(bat_nub);
        }
        if (fg_ptr_valid(bat_obj)) {
            *((uint8_t *)bat_obj + 0x61u) |= 0x02u;
        }
    }

    fg_cc_anim_stop(1);
    fg_cc_unhook_scroll();
    if (g_fg.cc_bg_img && !g_fg.cc_bg_in_delete) {
        void *img = g_fg.cc_bg_img;
        g_fg.cc_bg_in_delete  = 1u;
        g_fg.cc_bg_img        = (void *)0;
        g_fg.cc_bg_parent     = (void *)0;
        g_fg.cc_bg_cont       = (void *)0;
        g_fg.cc_bg_styled_cnt = 0u;
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(img);
        g_fg.cc_bg_in_delete  = 0u;
    }
}

static uint32_t fg_cc_bg_mean_luma(const uint8_t *bgra, uint32_t pixels)
{
    uint32_t i, sum = 0u;
    if (!bgra || pixels == 0u) return 0u;
    for (i = 0u; i < pixels; i += 4u) {
        const uint8_t *p = bgra + i * 4u;
        sum += ((uint32_t)p[0] + ((uint32_t)p[1] << 1) + (uint32_t)p[2]) >> 2;
    }
    return sum / (pixels >> 2);
}

static void fg_cc_bg_apply_glass_pill(void *obj)
{
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BG_COLOR, 0xFFFFFFu, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BG_OPA, 42u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BORDER_WIDTH, 2u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BORDER_COLOR, 0xFFFFFFu, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BORDER_OPA, 95u, 0u);
}

/* Restyle verified fusion_icon_cont (0x61b860c8, 408x124, radius=40) & clear
 * its parent container (0x61b8651c) opaque background, plus fallback scan for
 * any wide opaque wrapper band inside cc_cont. Never alters fusion height. */
static void fg_cc_bg_style_children(void *cc_cont)
{
    void *fusion_cont;
    void *fusion_parent;
    void *edit_wrap;
    void *edit_btn;
    uint32_t cnt, i;
    if (!fg_ptr_valid(cc_cont)) return;

    cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(cc_cont);
    if (cnt == g_fg.cc_bg_styled_cnt && g_fg.cc_bg_cont == cc_cont) return;
    g_fg.cc_bg_styled_cnt = cnt;

    /* 1. Direct verified pointers from o65m 3.110.078 control_center_create */
    fusion_parent = *(void * volatile *)(uintptr_t)FW_CC_FUSION_PARENT_PTR;
    if (fg_ptr_valid(fusion_parent)) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            fusion_parent, FG_STYLE_BG_OPA, 0u, 0u);
    }
    fusion_cont = *(void * volatile *)(uintptr_t)FW_CC_FUSION_CONT_PTR;
    if (fg_ptr_valid(fusion_cont)) {
        fg_cc_bg_apply_glass_pill(fusion_cont);
    }

    /* 1b. Bottom edit button wrapper (0x61b86524) & button (0x61b86528, 160x62) */
    edit_wrap = *(void * volatile *)(uintptr_t)FW_CC_EDIT_WRAP_PTR;
    if (fg_ptr_valid(edit_wrap)) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            edit_wrap, FG_STYLE_BG_OPA, 0u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            edit_wrap, FG_STYLE_BORDER_OPA, 0u, 0u);
    }
    edit_btn = *(void * volatile *)(uintptr_t)FW_CC_EDIT_BTN_PTR;
    if (fg_ptr_valid(edit_btn)) {
        fg_cc_bg_apply_glass_pill(edit_btn);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            edit_btn, FG_STYLE_RADIUS, 31u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            edit_btn, FG_STYLE_BG_COLOR, 0xFFFFFFu, FG_STATE_PRESSED);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            edit_btn, FG_STYLE_BG_OPA, 84u, FG_STATE_PRESSED);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            edit_btn, FG_STYLE_BORDER_OPA, 140u, FG_STATE_PRESSED);
    }

    /* 2. Fallback: clear any full-width opaque wrapper band inside cc_cont */
    if (cnt > 24u) cnt = 24u;
    for (i = 0u; i < cnt; i++) {
        void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(cc_cont, (int32_t)i);
        int32_t x1, y1, x2, y2, w, h;
        if (!fg_ptr_valid(ch) || ch == fusion_cont) continue;

        x1 = *(const int32_t *)((const uint8_t *)ch + 0x1cu);
        y1 = *(const int32_t *)((const uint8_t *)ch + 0x20u);
        x2 = *(const int32_t *)((const uint8_t *)ch + 0x24u);
        y2 = *(const int32_t *)((const uint8_t *)ch + 0x28u);
        w = x2 - x1 + 1;
        h = y2 - y1 + 1;

        if (w >= 418 && h >= 85 && h <= 220) {
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                ch, FG_STYLE_BG_OPA, 0u, 0u);
        }
    }
}

static int fg_cc_bg_ensure_attached(void *cc_cont, void *cc_page)
{
    void *img;
    if (g_fg.cc_bg_img && g_fg.cc_bg_parent == cc_page) {
        if (g_fg.cc_bg_cont != cc_cont) {
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                cc_cont, FG_STYLE_BG_OPA, 0u, 0u);
            g_fg.cc_bg_cont = cc_cont;
            g_fg.cc_bg_styled_cnt = 0u;
        }
        fg_cc_bg_style_children(cc_cont);
        fg_cc_bg_sync_status_bar();
        return 1;
    }

    fg_cc_bg_detach();

    if (!g_fg.cc_bg_valid) {
        g_fg.cc_bg_slot = 0u;
        fg_fill_fallback_bgra(g_fg.cc_bg_pixels[0], FG_CC_BG_W, FG_CC_BG_H);
        fg_dcache_clean_invalidate(g_fg.cc_bg_pixels[0], FG_CC_BG_BYTES);
        fg_cc_bg_init_dsc(0u);
    }

    img = fg_create_image(cc_page);
    if (!img) return 0;

    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(img);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(img, (int32_t)FG_SCREEN_W, (int32_t)FG_SCREEN_H);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(img, FG_ALIGN_CENTER, 0, 0);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(img, FG_FLAG_CLICKABLE);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(img, FG_FLAG_SCROLLABLE);
    CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(img, &g_fg.cc_bg_dsc[g_fg.cc_bg_slot]);
    CALL_FW(fn_lv_image_set_inner_align_t, FW_LV_IMAGE_SET_INNER_ALIGN)(img, FG_IMAGE_ALIGN_STRETCH);
    CALL_FW(fn_lv_obj_move_to_index_t, FW_LV_OBJ_MOVE_TO_INDEX)(img, 0);
    CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
        img, (void *)fg_on_cc_bg_delete, FG_EVENT_DELETE, (void *)0);

    /* Keep Control Center scroll container transparent so cc_bg_img shows through */
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        cc_cont, FG_STYLE_BG_OPA, 0u, 0u);

    g_fg.cc_bg_img        = img;
    g_fg.cc_bg_parent     = cc_page;
    g_fg.cc_bg_cont       = cc_cont;
    g_fg.cc_bg_styled_cnt = 0u;
    fg_cc_bg_style_children(cc_cont);
    fg_cc_bg_sync_status_bar();
    g_fg.cc_bg_attach_ms  = fg_now_ms();

    /* Hook native scroll events on cc_page for zero-polling drag fade + spring entry */
    if (g_fg.cc_anim_enabled && !g_fg.cc_scroll_hooked) {
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            cc_page, (void *)fg_on_cc_page_scroll, FG_EVENT_ALL, (void *)0);
        g_fg.cc_scroll_hooked = 1u;
    }
    return 1;
}

static void fg_clear_fullscreen_wrappers_rec(void *obj, void *skip_img, uint32_t depth)
{
    uint32_t cnt, i;
    if (!fg_ptr_valid(obj)) return;
    if (depth == 0u) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            obj, FG_STYLE_BG_OPA, 0u, 0u);
    }
    cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(obj);
    if (cnt > 24u) cnt = 24u;
    for (i = 0u; i < cnt; i++) {
        void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(obj, (int32_t)i);
        int32_t x1, y1, x2, y2, w, h;
        if (!fg_ptr_valid(ch) || ch == skip_img) continue;
        x1 = *(const int32_t *)((const uint8_t *)ch + 0x1cu);
        y1 = *(const int32_t *)((const uint8_t *)ch + 0x20u);
        x2 = *(const int32_t *)((const uint8_t *)ch + 0x24u);
        y2 = *(const int32_t *)((const uint8_t *)ch + 0x28u);
        w = x2 - x1 + 1;
        h = y2 - y1 + 1;
        /* Only clear full-screen opaque wrapper containers; leave all cards/icons untouched */
        if (w >= 400 && h >= 440) {
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                ch, FG_STYLE_BG_OPA, 0u, 0u);
            if (depth < 3u) {
                fg_clear_fullscreen_wrappers_rec(ch, skip_img, depth + 1u);
            }
        }
    }
}

static void fg_make_fullscreen_wrappers_transparent(void *root, void *skip_img)
{
    fg_clear_fullscreen_wrappers_rec(root, skip_img, 0u);
}

static void fg_clear_ancestor_chain(void *obj, void *stop_root)
{
    void *cur = obj;
    void *lsub = *(void * volatile *)(uintptr_t)FW_LAUNCHER_SUB_PTR;
    uint32_t hops = 0u;
    while (fg_ptr_valid(cur) && cur != stop_root && cur != lsub && hops < 8u) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            cur, FG_STYLE_BG_OPA, 0u, 0u);
        cur = CALL_FW(fn_lv_obj_get_parent_t, FW_LV_OBJ_GET_PARENT)(cur);
        hops++;
    }
}

static void fg_apply_card_glass_style(void *obj, uint32_t radius)
{
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BG_COLOR, 0xFFFFFFu, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BG_OPA, 36u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BORDER_WIDTH, 1u, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BORDER_COLOR, 0xFFFFFFu, 0u);
    CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
        obj, FG_STYLE_BORDER_OPA, 72u, 0u);
    if (radius > 0u) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            obj, FG_STYLE_RADIUS, radius, 0u);
    }
}

static void fg_style_list_cards_rec(void *root, void *skip_img,
                                    int32_t min_w, int32_t max_w,
                                    int32_t min_h, int32_t max_h,
                                    uint32_t radius,
                                    uint32_t depth)
{
    uint32_t cnt, i;
    if (!fg_ptr_valid(root) || depth > 2u) return;
    cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(root);
    if (cnt > 24u) cnt = 24u;
    for (i = 0u; i < cnt; i++) {
        void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(root, (int32_t)i);
        int32_t x1, y1, x2, y2, w, h;
        if (!fg_ptr_valid(ch) || ch == skip_img) continue;
        x1 = *(const int32_t *)((const uint8_t *)ch + 0x1cu);
        y1 = *(const int32_t *)((const uint8_t *)ch + 0x20u);
        x2 = *(const int32_t *)((const uint8_t *)ch + 0x24u);
        y2 = *(const int32_t *)((const uint8_t *)ch + 0x28u);
        w = x2 - x1 + 1;
        h = y2 - y1 + 1;
        if (w >= min_w && w <= max_w && h >= min_h && h <= max_h) {
            fg_apply_card_glass_style(ch, radius);
        } else if (depth < 2u && w >= 400 && h >= 320) {
            fg_style_list_cards_rec(ch, skip_img, min_w, max_w, min_h, max_h, radius, depth + 1u);
        }
    }
}

/* Walk only the notification page. Stacks can replace children without
 * changing the list count. Paint the innermost card/pill, never its wrapper.
 * Return 1 for a badge, 2 for a row or button (which clears its ancestors). */
static int fg_style_notify_node(void *node, void *skip_img, uint32_t depth, uint32_t *budget)
{
    if (!fg_ptr_valid(node) || node == skip_img || depth > 6u || !*budget) return 0;
    --*budget;
    uint32_t cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(node);
    if (!cnt) return 0; /* Leave icons and text alone. */
    const int32_t *r = (const int32_t *)((const uint8_t *)node + 0x1cu);
    int32_t w = r[2] - r[0] + 1, h = r[3] - r[1] + 1;
    int nested = 0;
    for (uint32_t i = 0; i < cnt && i < 24u && *budget; ++i) {
        void *ch = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(node, (int32_t)i);
        int kind = fg_style_notify_node(ch, skip_img, depth + 1u, budget);
        if (kind > nested) nested = kind;
    }
    int badge = w >= 28 && w <= 112 && h >= 20 && h <= 56 && cnt <= 2u;
    int button = w >= 120 && w <= 316 && h >= 44 && h <= 88 && cnt <= 3u;
    int card = w >= 320 && w <= 432 && h >= 72 && h <= 560 && cnt >= 2u;
    int wrapper = w >= 400 && h >= 440;
    if (nested == 2 || (nested && badge) || wrapper || !depth) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            node, FG_STYLE_BG_OPA, 0u, 0u);
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            node, FG_STYLE_BORDER_WIDTH, 0u, 0u);
        return nested;
    }
    if (button || badge) {
        fg_apply_card_glass_style(node, (uint32_t)h / 2u);
        return button ? 2 : 1;
    }
    if (card) {
        fg_apply_card_glass_style(node, 36u);
        return 2;
    }
    if (nested || (w >= 320 && h >= 44 && h <= 96)) {
        CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
            node, FG_STYLE_BG_OPA, 0u, 0u);
    }
    return nested;
}

static void fg_style_notify_cards(void *root, void *skip_img)
{
    uint32_t budget = 96u;
    (void)fg_style_notify_node(root, skip_img, 0u, &budget);
}

static uint32_t fg_append_hex32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    static const char hex[] = "0123456789abcdef";
    int i;
    pos = fg_append_str(dst, pos, cap, "0x");
    for (i = 28; i >= 0 && pos + 1u < cap; i -= 4) {
        dst[pos++] = hex[(val >> i) & 0xFu];
    }
    if (pos < cap) dst[pos] = '\0';
    return pos;
}

static void fg_diag_maybe_dump(void *home_scr, void *act_scr, uint32_t now)
{
    static char buf[320];
    void *lroot, *lsub, *lroot_scr, *lparent, *wg_page, *nt_page, *nt_list;
    uint32_t pos = 0u;

    if (!g_fg.fg_diag_enabled) return;
    if (g_fg.fg_diag_last_ms != 0u && (now - g_fg.fg_diag_last_ms) < FG_DIAG_INTERVAL_MS) return;
    g_fg.fg_diag_last_ms = now;

    lroot     = *(void * volatile *)(uintptr_t)FW_LAUNCHER_ROOT_PTR;
    lsub      = *(void * volatile *)(uintptr_t)FW_LAUNCHER_SUB_PTR;
    lroot_scr = fg_ptr_valid(lroot) ? CALL_FW(fn_lv_obj_get_screen_t, FW_LV_OBJ_GET_SCREEN)(lroot) : (void *)0;
    lparent   = fg_ptr_valid(lroot) ? CALL_FW(fn_lv_obj_get_parent_t, FW_LV_OBJ_GET_PARENT)(lroot) : (void *)0;
    wg_page   = *(void * volatile *)(uintptr_t)FW_CV_WIDGET_PAGE_PTR;
    nt_page   = *(void * volatile *)(uintptr_t)FW_CV_NOTIFY_PAGE_PTR;
    nt_list   = *(void * volatile *)(uintptr_t)FW_NOTIFY_LIST_PTR;

    pos = fg_append_str(buf, pos, sizeof(buf), "home=");
    pos = fg_append_hex32(buf, pos, sizeof(buf), (uint32_t)(uintptr_t)home_scr);
    pos = fg_append_str(buf, pos, sizeof(buf), " act=");
    pos = fg_append_hex32(buf, pos, sizeof(buf), (uint32_t)(uintptr_t)act_scr);
    pos = fg_append_str(buf, pos, sizeof(buf), " lroot=");
    pos = fg_append_hex32(buf, pos, sizeof(buf), (uint32_t)(uintptr_t)lroot);
    pos = fg_append_str(buf, pos, sizeof(buf), " lscr=");
    pos = fg_append_hex32(buf, pos, sizeof(buf), (uint32_t)(uintptr_t)lroot_scr);
    pos = fg_append_str(buf, pos, sizeof(buf), " lpar=");
    pos = fg_append_hex32(buf, pos, sizeof(buf), (uint32_t)(uintptr_t)lparent);
    pos = fg_append_str(buf, pos, sizeof(buf), " lsub=");
    pos = fg_append_hex32(buf, pos, sizeof(buf), (uint32_t)(uintptr_t)lsub);
    pos = fg_append_str(buf, pos, sizeof(buf), " wg=");
    pos = fg_append_hex32(buf, pos, sizeof(buf), (uint32_t)(uintptr_t)wg_page);
    pos = fg_append_str(buf, pos, sizeof(buf), " ntp=");
    pos = fg_append_hex32(buf, pos, sizeof(buf), (uint32_t)(uintptr_t)nt_page);
    pos = fg_append_str(buf, pos, sizeof(buf), " ntl=");
    pos = fg_append_hex32(buf, pos, sizeof(buf), (uint32_t)(uintptr_t)nt_list);
    pos = fg_append_str(buf, pos, sizeof(buf), " valid=");
    pos = fg_append_u32(buf, pos, sizeof(buf), g_fg.cc_bg_valid);
    pos = fg_append_str(buf, pos, sizeof(buf), " cost=");
    pos = fg_append_u32(buf, pos, sizeof(buf), g_fg.last_cost_ms);
    pos = fg_append_str(buf, pos, sizeof(buf), " live=");
    pos = fg_append_u32(buf, pos, sizeof(buf), g_fg.live_blur_refresh_count);
    pos = fg_append_str(buf, pos, sizeof(buf), " ln_img=");
    pos = fg_append_u32(buf, pos, sizeof(buf), g_fg.launcher_bg_img ? 1u : 0u);
    pos = fg_append_str(buf, pos, sizeof(buf), " nt_img=");
    pos = fg_append_u32(buf, pos, sizeof(buf), g_fg.notify_bg_img ? 1u : 0u);
    pos = fg_append_str(buf, pos, sizeof(buf), "\n");
    (void)fg_write_file_all(FG_DIAG_OUT_PATH, buf, pos);
}

static int fg_is_descendant(void *root, void *node)
{
    for (unsigned i = 0u; i < 8u && fg_ptr_valid(node); ++i) {
        if (node == root) return 1;
        node = CALL_FW(fn_lv_obj_get_parent_t, FW_LV_OBJ_GET_PARENT)(node);
    }
    return 0;
}

static void *fg_create_shared_blur_img(void *parent, void (*on_del_cb)(void *), void *ud)
{
    void *img = fg_create_image(parent);
    if (!img) return (void *)0;
    CALL_FW(fn_lv_obj_remove_style_all_t, FW_LV_OBJ_REMOVE_STYLE_ALL)(img);
    CALL_FW(fn_lv_obj_set_size_t, FW_LV_OBJ_SET_SIZE)(img, (int32_t)FG_SCREEN_W, (int32_t)FG_SCREEN_H);
    CALL_FW(fn_lv_obj_align_t, FW_LV_OBJ_ALIGN)(img, FG_ALIGN_CENTER, 0, 0);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(img, FG_FLAG_CLICKABLE);
    CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(img, FG_FLAG_SCROLLABLE);
    CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(img, &g_fg.cc_bg_dsc[g_fg.cc_bg_slot]);
    CALL_FW(fn_lv_image_set_inner_align_t, FW_LV_IMAGE_SET_INNER_ALIGN)(img, FG_IMAGE_ALIGN_STRETCH);
    CALL_FW(fn_lv_obj_move_to_index_t, FW_LV_OBJ_MOVE_TO_INDEX)(img, 0);
    if (on_del_cb) {
        CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
            img, (void *)on_del_cb, FG_EVENT_DELETE, ud);
    }
    return img;
}

static void fg_on_wg_bg_delete_slot(void *event)
{
    uint32_t idx;
    void *cur, *orig;
    if (g_fg.wg_bg_in_delete || !fg_ptr_valid(event)) return;
    /* LVGL v9 lv_event_t: current_target @ +0x00, original_target @ +0x04 */
    cur  = *(void * const *)event;
    orig = *((void * const *)event + 1);
    for (idx = 0u; idx < FG_MAX_WG_PAGES; idx++) {
        if (g_fg.wg_bg_img[idx] &&
            (g_fg.wg_bg_img[idx] == cur || g_fg.wg_bg_img[idx] == orig)) {
            g_fg.wg_bg_img[idx]    = (void *)0;
            g_fg.wg_bg_parent[idx] = (void *)0;
        }
    }
}

static void fg_wg_bg_detach_all(void)
{
    uint32_t i;
    if (g_fg.wg_bg_in_delete) return;
    g_fg.wg_bg_in_delete = 1u;
    for (i = 0u; i < FG_MAX_WG_PAGES; i++) {
        void *img = g_fg.wg_bg_img[i];
        g_fg.wg_bg_img[i]    = (void *)0;
        g_fg.wg_bg_parent[i] = (void *)0;
        if (fg_ptr_valid(img)) {
            CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(img);
        }
    }
    g_fg.wg_bg_in_delete = 0u;
}

static int32_t fg_obj_find_child_index(void *parent, void *target)
{
    uint32_t cnt, i;
    if (!fg_ptr_valid(parent) || !target) return -1;
    cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(parent);
    if (cnt > 32u) cnt = 32u;
    for (i = 0u; i < cnt; i++) {
        if (CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(parent, (int32_t)i) == target) {
            return (int32_t)i;
        }
    }
    return -1;
}

static void fg_launcher_fix_grid_labels(void *lroot, int hide_snapshots)
{
    void *app_list;
    uint32_t cnt, i, matched = 0u;

    if (!fg_ptr_valid(lroot)) return;
    if (CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(lroot) == 0u) return;
    app_list = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(lroot, 0);
    if (!fg_ptr_valid(app_list) || app_list == g_fg.launcher_bg_img) return;

    cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(app_list);
    if (cnt > 64u) cnt = 64u;
    for (i = 0u; i < cnt; i++) {
        void *icon = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(app_list, (int32_t)i);
        void *ch0, *ch1;
        int32_t x0_1, x0_2, w0, x1_1, y1_1, x1_2, y1_2, w1, h1;
        if (!fg_ptr_valid(icon)) continue;
        if (CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(icon) < 2u) continue;
        ch0 = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(icon, 0);
        ch1 = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(icon, 1);
        if (!fg_ptr_valid(ch0) || !fg_ptr_valid(ch1)) continue;
        x0_1 = *(const int32_t *)((const uint8_t *)ch0 + 0x1cu);
        x0_2 = *(const int32_t *)((const uint8_t *)ch0 + 0x24u);
        w0   = x0_2 - x0_1 + 1;
        x1_1 = *(const int32_t *)((const uint8_t *)ch1 + 0x1cu);
        y1_1 = *(const int32_t *)((const uint8_t *)ch1 + 0x20u);
        x1_2 = *(const int32_t *)((const uint8_t *)ch1 + 0x24u);
        y1_2 = *(const int32_t *)((const uint8_t *)ch1 + 0x28u);
        w1   = x1_2 - x1_1 + 1;
        h1   = y1_2 - y1_1 + 1;
        /* Only 4-col grid items have 104px label + 104x(2*line_h+3) opaque RGB565 snapshot */
        if (w0 < 80 || w0 > 128 || w1 < 80 || w1 > 128 || h1 < 14 || h1 > 100) continue;
        matched++;
        if (hide_snapshots) {
            void *ud0 = *(void * const *)((const uint8_t *)ch0 + 0x18u);
            CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(ch0, FG_FLAG_HIDDEN);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                ch0, FG_STYLE_BG_OPA, 0u, 0u);
            if (fg_ptr_valid(ud0)) {
                /* Clear skip_draw flag checked by launcher_child_cb_609f3c84 */
                ((uint8_t *)ud0)[0x12u] = 0u;
            }
            CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_ADD_FLAG)(ch1, FG_FLAG_HIDDEN);
        } else {
            CALL_FW(fn_lv_obj_flag_t, FW_LV_OBJ_CLEAR_FLAG)(ch1, FG_FLAG_HIDDEN);
        }
    }
    if (hide_snapshots) {
        if (matched > 0u) {
            g_fg.launcher_labels_app_list   = app_list;
            g_fg.launcher_labels_styled_cnt = cnt;
            CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(app_list);
        }
    } else {
        g_fg.launcher_labels_app_list   = (void *)0;
        g_fg.launcher_labels_styled_cnt = 0u;
    }
}

static void fg_on_launcher_bg_delete(void *event)
{
    (void)event;
    if (g_fg.launcher_bg_in_delete) return;
    g_fg.launcher_bg_img     = (void *)0;
    g_fg.launcher_scr        = (void *)0;
    g_fg.launcher_bg_on_home = 0u;
}

static void fg_launcher_bg_detach(void);

static void fg_on_launcher_lroot_delete(void *event)
{
    (void)event;
    if (g_fg.launcher_bg_in_delete) return;
    g_fg.launcher_lroot_hooked      = (void *)0;
    g_fg.launcher_labels_app_list   = (void *)0;
    g_fg.launcher_labels_styled_cnt = 0u;
    fg_launcher_bg_detach();
}

static void fg_launcher_bg_detach(void)
{
    if (g_fg.launcher_bg_in_delete) return;
    g_fg.launcher_bg_in_delete = 1u;

    if (fg_ptr_valid(g_fg.launcher_lroot_hooked)) {
        void *lroot_now = *(void * volatile *)(uintptr_t)FW_LAUNCHER_ROOT_PTR;
        void *hooked    = g_fg.launcher_lroot_hooked;
        g_fg.launcher_lroot_hooked = (void *)0;
        if (hooked == lroot_now) {
            fg_launcher_fix_grid_labels(hooked, 0);
            (void)CALL_FW(fn_lv_obj_remove_event_cb_t, FW_LV_OBJ_REMOVE_EVENT_CB)(
                hooked, (void *)fg_on_launcher_lroot_delete);
        }
    }

    if (g_fg.launcher_bg_img) {
        void *img = g_fg.launcher_bg_img;
        g_fg.launcher_bg_img = (void *)0;
        g_fg.launcher_scr    = (void *)0;
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(img);
    } else {
        g_fg.launcher_scr = (void *)0;
    }

    g_fg.launcher_bg_on_home        = 0u;
    g_fg.launcher_pending_detach    = 0u;
    g_fg.launcher_pending_ms        = 0u;
    g_fg.launcher_label_last_ms     = 0u;
    g_fg.launcher_bg_styled_cnt     = 0u;
    g_fg.launcher_labels_app_list   = (void *)0;
    g_fg.launcher_labels_styled_cnt = 0u;
    g_fg.launcher_bg_in_delete      = 0u;
}

static void fg_wg_bg_sync_tiles(void *home_scr)
{
    void *wg_page;
    uint32_t now;

    if (!g_fg.wg_blur_enabled || !g_fg.cc_bg_valid || !fg_ptr_valid(home_scr)) return;
    wg_page = *(void * volatile *)(uintptr_t)FW_CV_WIDGET_PAGE_PTR;
    if (!fg_ptr_valid(wg_page)) return;
    if (CALL_FW(fn_lv_obj_get_screen_t, FW_LV_OBJ_GET_SCREEN)(wg_page) != home_scr) return;
    now = fg_now_ms();

    if (g_fg.wg_bg_parent[0] == wg_page && fg_ptr_valid(g_fg.wg_bg_img[0])) {
        uint32_t cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(wg_page);
        void *first  = (cnt > 0u) ? CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(wg_page, 0) : (void *)0;
        if (first != g_fg.wg_bg_img[0]) {
            CALL_FW(fn_lv_obj_move_to_index_t, FW_LV_OBJ_MOVE_TO_INDEX)(g_fg.wg_bg_img[0], 0);
        }
        if (cnt != g_fg.wg_bg_styled_cnt) {
            if (cnt != g_fg.wg_bg_pending_cnt) {
                g_fg.wg_bg_pending_cnt = cnt;
                g_fg.wg_bg_pending_ms  = now;
                return;
            }
            if ((now - g_fg.wg_bg_pending_ms) < FG_WG_STYLE_STABLE_MS ||
                (g_fg.wg_bg_last_style_ms != 0u && (now - g_fg.wg_bg_last_style_ms) < FG_WG_STYLE_STABLE_MS)) {
                return;
            }
            fg_make_fullscreen_wrappers_transparent(wg_page, g_fg.wg_bg_img[0]);
            if (g_fg.wg_card_blur_enabled) {
                fg_style_list_cards_rec(wg_page, g_fg.wg_bg_img[0], 360, 428, 90, 280, 40u, 0u);
            }
            g_fg.wg_bg_styled_cnt    = cnt;
            g_fg.wg_bg_pending_cnt   = cnt;
            g_fg.wg_bg_last_style_ms = now;
        }
        return;
    }

    fg_wg_bg_detach_all();
    {
        void *img = fg_create_shared_blur_img(wg_page, fg_on_wg_bg_delete_slot, (void *)0);
        if (img) {
            uint32_t cnt;
            g_fg.wg_bg_img[0]    = img;
            g_fg.wg_bg_parent[0] = wg_page;
            fg_make_fullscreen_wrappers_transparent(wg_page, img);
            if (g_fg.wg_card_blur_enabled) {
                fg_style_list_cards_rec(wg_page, img, 360, 428, 90, 280, 40u, 0u);
            }
            cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(wg_page);
            g_fg.wg_bg_styled_cnt    = cnt;
            g_fg.wg_bg_pending_cnt   = cnt;
            g_fg.wg_bg_pending_ms    = now;
            g_fg.wg_bg_last_style_ms = now;
        }
    }
}

static int fg_page_visible(void *page, void *screen)
{
    if (!fg_ptr_valid(page) || !fg_ptr_valid(screen) ||
        CALL_FW(fn_lv_obj_get_screen_t, FW_LV_OBJ_GET_SCREEN)(page) != screen ||
        canopus_fw_lv_obj_has_flag(page, FG_FLAG_HIDDEN)) return 0;
    const int32_t *r = (const int32_t *)((const uint8_t *)page + 0x1cu);
    return r[0] < (int32_t)FG_SCREEN_W && r[1] < (int32_t)FG_SCREEN_H &&
           r[2] >= 0 && r[3] >= 0;
}

/* A pushed app may share the launcher's screen. Do not insert a background
 * behind a page that has been covered by another full-screen sibling. */
static int fg_page_exposed(void *page, void *screen)
{
    for (unsigned depth = 0; page != screen && depth < 8u; ++depth) {
        if (!fg_page_visible(page, screen)) return 0;
        void *parent = CALL_FW(fn_lv_obj_get_parent_t, FW_LV_OBJ_GET_PARENT)(page);
        int32_t index = fg_obj_find_child_index(parent, page);
        if (index < 0) return 0;
        uint32_t count = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(parent);
        if (count > 32u) return 0;
        for (uint32_t i = (uint32_t)index + 1u; i < count; ++i) {
            void *sib = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(parent, (int32_t)i);
            if (!fg_page_visible(sib, screen)) continue;
            const int32_t *r = (const int32_t *)((const uint8_t *)sib + 0x1cu);
            if (r[0] <= 0 && r[1] <= 0 && r[2] >= (int32_t)FG_SCREEN_W - 1 &&
                r[3] >= (int32_t)FG_SCREEN_H - 1) return 0;
        }
        page = parent;
    }
    return page == screen;
}

static void fg_launcher_bg_sync(void *home_scr, void *act_scr)
{
    void *lroot;
    void *lsub;
    void *lparent;
    void *wg_page;
    void *nt_page;
    void *cc_page;
    void *bg_parent = (void *)0;
    void *app_list = (void *)0;
    uint8_t on_home = 0u;

    if (!g_fg.launcher_blur_enabled || !g_fg.cc_bg_valid) {
        if (g_fg.launcher_bg_img || g_fg.launcher_lroot_hooked) {
            fg_launcher_bg_detach();
        }
        return;
    }

    lroot = *(void * volatile *)(uintptr_t)FW_LAUNCHER_ROOT_PTR;
    lsub  = *(void * volatile *)(uintptr_t)FW_LAUNCHER_SUB_PTR;
    if (!fg_ptr_valid(lroot) || !fg_ptr_valid(act_scr) || !fg_page_exposed(lroot, act_scr)) {
        if (g_fg.launcher_bg_img || g_fg.launcher_lroot_hooked) {
            uint32_t now = fg_now_ms();
            if (!g_fg.launcher_pending_detach) {
                g_fg.launcher_pending_detach = 1u;
                g_fg.launcher_pending_ms     = now;
                return;
            }
            if ((now - g_fg.launcher_pending_ms) < FG_LAUNCHER_STYLE_DEBOUNCE_MS) {
                return;
            }
            fg_launcher_bg_detach();
        }
        return;
    }
    g_fg.launcher_pending_detach = 0u;

    lparent = CALL_FW(fn_lv_obj_get_parent_t, FW_LV_OBJ_GET_PARENT)(lroot);
    wg_page = *(void * volatile *)(uintptr_t)FW_CV_WIDGET_PAGE_PTR;
    nt_page = *(void * volatile *)(uintptr_t)FW_CV_NOTIFY_PAGE_PTR;
    cc_page = g_fg.cc_bg_parent;

    /* HARD GUARD: NEVER attach launcher_bg_img inside lroot or lsub!
     * launcher_page_on_destroy (0x609f6ba0) assumes lv_obj_get_child(lroot, 0)
     * is MiWear's persistent lv_app_list_t and dereferences *(child0 + 0x5c). */
    if (act_scr != home_scr && act_scr != lroot && act_scr != lsub) {
        bg_parent = act_scr;
        on_home   = 0u;
    } else if (fg_ptr_valid(lparent) && lparent != lroot && lparent != lsub) {
        if (lparent != home_scr && lparent != wg_page &&
            lparent != nt_page && lparent != cc_page) {
            bg_parent = lparent;
            on_home   = 0u;
        } else if (lparent == home_scr) {
            if (fg_obj_find_child_index(home_scr, lroot) < 0) return;
            bg_parent = home_scr;
            on_home   = 1u;
        } else {
            return;
        }
    } else {
        /* lroot is top-level screen with no safe parent wrapper: detach & refuse */
        if (g_fg.launcher_bg_img || g_fg.launcher_lroot_hooked) {
            fg_launcher_bg_detach();
        }
        return;
    }

    if (bg_parent == lroot || bg_parent == lsub) return;

    {
        int need_style = 0;
        uint32_t cnt;

        if (g_fg.launcher_scr != bg_parent || !fg_ptr_valid(g_fg.launcher_bg_img)) {
            void *img;
            fg_launcher_bg_detach();
            img = fg_create_shared_blur_img(bg_parent, fg_on_launcher_bg_delete, (void *)0);
            if (!img) return;
            if (on_home) {
                int32_t lidx = fg_obj_find_child_index(bg_parent, lroot);
                if (lidx >= 0) {
                    int32_t want = (lidx > 0) ? (lidx - 1) : 0;
                    CALL_FW(fn_lv_obj_move_to_index_t, FW_LV_OBJ_MOVE_TO_INDEX)(img, want);
                }
            }
            g_fg.launcher_bg_img     = img;
            g_fg.launcher_scr        = bg_parent;
            g_fg.launcher_bg_on_home = on_home;
            g_fg.launcher_lroot_hooked = lroot;
            CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
                lroot, (void *)fg_on_launcher_lroot_delete, FG_EVENT_DELETE, (void *)0);
            need_style = 1;
        } else {
            if (on_home) {
                int32_t lidx = fg_obj_find_child_index(bg_parent, lroot);
                int32_t iidx = fg_obj_find_child_index(bg_parent, g_fg.launcher_bg_img);
                if (lidx > 0 && iidx >= 0 && iidx != lidx - 1) {
                    int32_t want = (iidx < lidx) ? (lidx - 1) : lidx;
                    CALL_FW(fn_lv_obj_move_to_index_t, FW_LV_OBJ_MOVE_TO_INDEX)(
                        g_fg.launcher_bg_img, want);
                }
            } else {
                void *first = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(bg_parent, 0);
                if (first != g_fg.launcher_bg_img) {
                    CALL_FW(fn_lv_obj_move_to_index_t, FW_LV_OBJ_MOVE_TO_INDEX)(
                        g_fg.launcher_bg_img, 0);
                    need_style = 1;
                }
            }
            if (g_fg.launcher_lroot_hooked != lroot) {
                /* Do not call remove_event_cb on old launcher_lroot_hooked: it may
                 * already be destroyed and freed if lroot changed without DELETE firing. */
                g_fg.launcher_lroot_hooked = lroot;
                CALL_FW(fn_lv_obj_add_event_cb_t, FW_LV_OBJ_ADD_EVENT_CB)(
                    lroot, (void *)fg_on_launcher_lroot_delete, FG_EVENT_DELETE, (void *)0);
                need_style = 1;
            }
        }

        cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(bg_parent);
        if (cnt != g_fg.launcher_bg_styled_cnt) {
            need_style = 1;
        }

        if (CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(lroot) > 0u) {
            app_list = CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(lroot, 0);
        }

        if (need_style) {
            /* Leave the shared screen background (including Flashlight) intact. */
            fg_clear_ancestor_chain(lroot, bg_parent);
            CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                lroot, FG_STYLE_BG_OPA, 0u, 0u);
            if (fg_ptr_valid(app_list) && app_list != g_fg.launcher_bg_img) {
                CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                    app_list, FG_STYLE_BG_OPA, 0u, 0u);
            }
            CALL_FW(fn_lv_obj_invalidate_t, FW_LV_OBJ_INVALIDATE)(bg_parent);
            g_fg.launcher_bg_styled_cnt = cnt;
        }

        if (fg_ptr_valid(app_list) && app_list != g_fg.launcher_bg_img) {
            uint32_t al_cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(app_list);
            uint32_t now    = fg_now_ms();
            int list_changed = (need_style || app_list != g_fg.launcher_labels_app_list);
            if (list_changed ||
                (al_cnt != g_fg.launcher_labels_styled_cnt &&
                 (g_fg.launcher_label_last_ms == 0u ||
                  (now - g_fg.launcher_label_last_ms) >= FG_LAUNCHER_STYLE_DEBOUNCE_MS))) {
                fg_launcher_fix_grid_labels(lroot, 1);
                g_fg.launcher_label_last_ms = now;
            }
        }
    }
}

static void fg_on_notify_bg_delete(void *event)
{
    (void)event;
    if (g_fg.notify_bg_in_delete) return;
    g_fg.notify_bg_img    = (void *)0;
    g_fg.notify_bg_parent = (void *)0;
}

static void fg_on_notify_detail_bg_delete(void *event)
{
    (void)event;
    if (g_fg.notify_detail_bg_in_delete) return;
    g_fg.notify_detail_bg_img     = (void *)0;
    g_fg.notify_detail_bg_parent  = (void *)0;
}

static void fg_notify_detail_bg_detach(void)
{
    if (g_fg.notify_detail_bg_img && !g_fg.notify_detail_bg_in_delete) {
        void *img = g_fg.notify_detail_bg_img;
        g_fg.notify_detail_bg_in_delete = 1u;
        g_fg.notify_detail_bg_img       = (void *)0;
        g_fg.notify_detail_bg_parent    = (void *)0;
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(img);
        g_fg.notify_detail_bg_in_delete = 0u;
    }
}

static void fg_notify_bg_detach(void)
{
    fg_notify_detail_bg_detach();
    if (g_fg.notify_bg_img && !g_fg.notify_bg_in_delete) {
        void *img = g_fg.notify_bg_img;
        g_fg.notify_bg_in_delete = 1u;
        g_fg.notify_bg_img       = (void *)0;
        g_fg.notify_bg_parent    = (void *)0;
        CALL_FW(fn_lv_obj_delete_t, FW_LV_OBJ_DELETE)(img);
        g_fg.notify_bg_in_delete = 0u;
    }
}

static void fg_notify_detail_bg_sync(void *act_scr)
{
    void *root = *(void * volatile *)(uintptr_t)FW_NOTIFY_DETAIL_ROOT_PTR;
    if (!g_fg.notify_blur_enabled || !g_fg.cc_bg_valid ||
        !*(const uint8_t volatile *)(uintptr_t)FW_NOTIFY_DETAIL_ACTIVE_PTR ||
        !fg_ptr_valid(root) || root == act_scr || !fg_page_exposed(root, act_scr)) {
        fg_notify_detail_bg_detach();
        return;
    }

    /* Never clear act_scr or a shared parent. Only style the verified
     * detail subtree once the glass image is actually behind it. */
    if (g_fg.notify_detail_bg_parent != root || !fg_ptr_valid(g_fg.notify_detail_bg_img)) {
        fg_notify_detail_bg_detach();
        void *img = fg_create_shared_blur_img(root, fg_on_notify_detail_bg_delete, (void *)0);
        if (!img) return;
        g_fg.notify_detail_bg_img = img;
        g_fg.notify_detail_bg_parent = root;
        fg_make_fullscreen_wrappers_transparent(root, img);
    } else if (CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(root, 0) != g_fg.notify_detail_bg_img) {
        CALL_FW(fn_lv_obj_move_to_index_t, FW_LV_OBJ_MOVE_TO_INDEX)(g_fg.notify_detail_bg_img, 0);
    }
    if (g_fg.notify_card_blur_enabled) fg_style_notify_cards(root, g_fg.notify_detail_bg_img);
}

static void fg_notify_bg_sync_tile(void *home_scr)
{
    void *notify_page;
    void *notify_list;

    if (!g_fg.notify_blur_enabled || !g_fg.cc_bg_valid || !fg_ptr_valid(home_scr)) return;
    notify_page = *(void * volatile *)(uintptr_t)FW_CV_NOTIFY_PAGE_PTR;
    if (!fg_ptr_valid(notify_page)) return;
    if (CALL_FW(fn_lv_obj_get_screen_t, FW_LV_OBJ_GET_SCREEN)(notify_page) != home_scr) return;

    {
        uint32_t cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(notify_page);
        if (g_fg.notify_bg_parent == notify_page && fg_ptr_valid(g_fg.notify_bg_img)) {
            void *first = (cnt > 0u) ? CALL_FW(fn_lv_obj_get_child_t, FW_LV_OBJ_GET_CHILD)(notify_page, 0) : (void *)0;
            if (first != g_fg.notify_bg_img) {
                CALL_FW(fn_lv_obj_move_to_index_t, FW_LV_OBJ_MOVE_TO_INDEX)(g_fg.notify_bg_img, 0);
            }
            if (cnt != g_fg.notify_bg_styled_cnt) {
                fg_make_fullscreen_wrappers_transparent(notify_page, g_fg.notify_bg_img);
                g_fg.notify_bg_styled_cnt = cnt;
            }
        } else {
            void *img;
            fg_notify_bg_detach();
            img = fg_create_shared_blur_img(notify_page, fg_on_notify_bg_delete, (void *)0);
            if (!img) return;
            g_fg.notify_bg_img        = img;
            g_fg.notify_bg_parent     = notify_page;
            g_fg.notify_list_styled     = (void *)0;
            g_fg.notify_list_styled_cnt = 0u;
            fg_make_fullscreen_wrappers_transparent(notify_page, img);
            g_fg.notify_bg_styled_cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(notify_page);
        }
    }

    notify_list = *(void * volatile *)(uintptr_t)FW_NOTIFY_LIST_PTR;
    if (fg_is_descendant(notify_page, notify_list)) {
        int np_visible = fg_page_visible(notify_page, home_scr);
        uint8_t np_vis_u8 = np_visible ? 1u : 0u;
        uint32_t nl_cnt = CALL_FW(fn_lv_obj_get_child_cnt_t, FW_LV_OBJ_GET_CHILD_COUNT)(notify_list);
        if (np_vis_u8 != g_fg.notify_last_visible ||
            notify_list != g_fg.notify_list_styled ||
            nl_cnt != g_fg.notify_list_styled_cnt) {
            if (np_visible ||
                notify_list != g_fg.notify_list_styled ||
                nl_cnt != g_fg.notify_list_styled_cnt) {
                fg_clear_ancestor_chain(notify_list, notify_page);
                CALL_FW(fn_lv_obj_set_local_style_prop_t, FW_LV_OBJ_SET_LOCAL_STYLE_PROP)(
                    notify_list, FG_STYLE_BG_OPA, 0u, 0u);
                if (g_fg.notify_card_blur_enabled) {
                    /* Clear All can be a sibling of the scrolling list. */
                    fg_style_notify_cards(notify_page, g_fg.notify_bg_img);
                }
            }
            g_fg.notify_last_visible    = np_vis_u8;
            g_fg.notify_list_styled     = notify_list;
            g_fg.notify_list_styled_cnt = nl_cnt;
        }
    }
}

static int fg_cc_bg_capture_watchface(void)
{
    const fg_lv_draw_buf_t *fb;
    o65m_fg_params_t params;
    uint8_t next_slot;
    uint8_t *dst;
    uint32_t t0, t1;
    int32_t rc;

    if (!g_fg.cc_bg_img || g_fg.in_capture || g_fg.cc_anim_active) return 0;
    fb = fg_get_active_fb();
    if (!fb || fg_white_screen(fb)) return 0;

    next_slot = (uint8_t)(g_fg.cc_bg_slot ^ 1u);
    dst = g_fg.cc_bg_pixels[next_slot];

    g_fg.in_capture = 1u;
    t0 = fg_now_ms();
    fg_dcache_clean_invalidate(fb->data, fb->data_size);
    rc = o65m_fg_downsample_to_bgra(fb->data, fb->header.w, fb->header.h,
                                    fb->header.stride, fb->header.cf,
                                    dst, FG_CC_BG_W, FG_CC_BG_H);
    if (rc == 0) {
        /* Never overwrite a good watchface blur with an all-black AOD/wake frame */
        if (g_fg.cc_bg_valid && fg_cc_bg_mean_luma(dst, FG_CC_BG_PIXELS) < 6u) {
            g_fg.in_capture = 0u;
            return 0;
        }
        o65m_fg_params_default(&params);
        params.radius        = (g_fg.radius <= 3u) ? 5u : ((g_fg.radius <= 6u) ? 8u : 11u);
        params.passes        = (g_fg.radius <= 3u) ? 1u : 2u;
        params.dark_lift     = 0u;
        params.rim_highlight = 0u;
        params.tint_argb     = 0xFF000000u;
        params.tint_alpha    = 88u; /* ~34% dark scrim for crisp white glyphs & glass rims */
        rc = o65m_fg_blur_q12_inplace(dst, FG_CC_BG_W, FG_CC_BG_H,
                                      g_fg.lin_a, g_fg.scratch_b.lin_b, &params);
    }
    t1 = fg_now_ms();
    g_fg.in_capture = 0u;

    if (rc != 0) return 0;
    if (t1 >= t0) g_fg.last_cost_ms = t1 - t0;

    fg_dcache_clean_invalidate(dst, FG_CC_BG_BYTES);
    fg_cc_bg_init_dsc(next_slot);
    g_fg.cc_bg_slot = next_slot;
    g_fg.cc_bg_valid = 1u;
    g_fg.cc_bg_last_ms = t1;
    g_fg.cc_bg_capture_count++;
    CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(
        g_fg.cc_bg_img, &g_fg.cc_bg_dsc[next_slot]);
    {
        uint32_t wi;
        for (wi = 0u; wi < FG_MAX_WG_PAGES; wi++) {
            if (fg_ptr_valid(g_fg.wg_bg_img[wi])) {
                CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(
                    g_fg.wg_bg_img[wi], &g_fg.cc_bg_dsc[next_slot]);
            }
        }
        if (fg_ptr_valid(g_fg.launcher_bg_img)) {
            CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(
                g_fg.launcher_bg_img, &g_fg.cc_bg_dsc[next_slot]);
        }
        if (fg_ptr_valid(g_fg.notify_bg_img)) {
            CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(
                g_fg.notify_bg_img, &g_fg.cc_bg_dsc[next_slot]);
        }
        if (fg_ptr_valid(g_fg.notify_detail_bg_img)) {
            CALL_FW(fn_lv_image_set_src_t, FW_LV_IMAGE_SET_SRC)(
                g_fg.notify_detail_bg_img, &g_fg.cc_bg_dsc[next_slot]);
        }
    }
    return 1;
}

typedef struct {
    void *cc_cont, *cc_page, *home_scr, *act_scr;
    uint8_t paused, obscured;
} fg_scene_t;

/* Sample the live tile geometry independently of which blur options are on.
 * A partially dragged notification/widget tile already covers the framebuffer. */
static fg_scene_t fg_read_scene(void)
{
    fg_scene_t scene = {0};
    scene.paused = *(const volatile uint8_t *)(uintptr_t)FW_HOME_PAUSED_FLAG;
    scene.act_scr = CALL_FW(fn_lv_screen_active_t, FW_LV_SCREEN_ACTIVE)((void *)0);
    scene.cc_cont = *(void * volatile *)(uintptr_t)FW_CC_CONT_PTR;
    if (!fg_ptr_valid(scene.cc_cont)) return scene;
    scene.cc_page = CALL_FW(fn_lv_obj_get_parent_t, FW_LV_OBJ_GET_PARENT)(scene.cc_cont);
    if (!fg_ptr_valid(scene.cc_page)) return scene;
    scene.home_scr = CALL_FW(fn_lv_obj_get_screen_t, FW_LV_OBJ_GET_SCREEN)(scene.cc_page);
    if (scene.act_scr != scene.home_scr || !fg_ptr_valid(scene.home_scr)) return scene;
    const int32_t *cc = (const int32_t *)((const uint8_t *)scene.cc_page + 0x1cu);
    scene.obscured = cc[0] != -(int32_t)FG_SCREEN_W || cc[1] != 0 ||
        *(const volatile uint8_t *)(uintptr_t)FW_NOTIFY_DETAIL_ACTIVE_PTR ||
        fg_page_visible(*(void * volatile *)(uintptr_t)FW_CV_NOTIFY_PAGE_PTR, scene.home_scr) ||
        fg_page_visible(*(void * volatile *)(uintptr_t)FW_CV_WIDGET_PAGE_PTR, scene.home_scr) ||
        fg_page_visible(*(void * volatile *)(uintptr_t)FW_LAUNCHER_ROOT_PTR, scene.home_scr);
    return scene;
}

static int fg_capture_due(const fg_scene_t *scene, void *wf_root, void *wf_desc, uint32_t now)
{
    if (!fg_ptr_valid(scene->home_scr) || scene->act_scr != scene->home_scr ||
        scene->paused || scene->obscured || g_fg.preview_root || g_fg.cc_anim_active ||
        g_fg.in_capture || g_fg.launcher_bg_on_home || g_fg.notify_detail_bg_img) return 0;
    if (!g_fg.cc_bg_valid) return now - g_fg.cc_bg_attach_ms >= FG_CC_BG_BOOT_DELAY_MS;
    uint32_t age = now - g_fg.cc_bg_last_ms;
    if (wf_root != g_fg.cc_last_wf_root || wf_desc != g_fg.cc_last_wf_desc) return age >= 1500u;
    if (g_fg.cc_returned_ms != 0u && (now - g_fg.cc_returned_ms) < FG_LIVE_BLUR_RETURN_DELAY_MS) return 0;
    if (g_fg.cc_refresh_pending) return age >= 500u;
    uint32_t interval = g_fg.last_cost_ms > FG_LIVE_BLUR_SLOW_COST_MS
        ? FG_LIVE_BLUR_SLOW_MS : FG_LIVE_BLUR_REFRESH_MS;
    return g_fg.live_blur_enabled && age >= interval;
}

static void fg_cc_bg_tick(const fg_scene_t *scene)
{
    void *home_scr = scene->home_scr;
    void *act_scr = scene->act_scr;
    if (!g_fg.cc_blur_enabled) {
        fg_cc_bg_detach();
        return;
    }
    if (scene->paused || act_scr != home_scr || g_fg.cc_last_act_scr != home_scr) {
        g_fg.cc_refresh_pending = 1u;
        g_fg.cc_returned_ms = fg_now_ms();
    }
    g_fg.cc_last_act_scr = act_scr;
    if (g_fg.preview_root || g_fg.in_capture || g_fg.cc_anim_active) return;
    if (!fg_ptr_valid(home_scr) || !fg_ptr_valid(act_scr)) return;
    if ((act_scr != home_scr || scene->obscured) && fg_white_screen(fg_get_active_fb())) {
        fg_launcher_bg_detach();
        fg_notify_detail_bg_detach();
        return;
    }
    if (!fg_cc_bg_ensure_attached(scene->cc_cont, scene->cc_page)) return;
    uint32_t now = fg_now_ms();
    fg_diag_maybe_dump(home_scr, act_scr, now);
    if (g_fg.cc_bg_valid) {
        if (act_scr == home_scr) {
            fg_wg_bg_sync_tiles(home_scr);
            fg_notify_bg_sync_tile(home_scr);
        }
        fg_notify_detail_bg_sync(act_scr);
        fg_launcher_bg_sync(home_scr, act_scr);
    }
    void *wf_root = *(void * volatile *)(uintptr_t)FW_WF_ROOT_PTR;
    void *wf_desc = *(void * volatile *)(uintptr_t)FW_WF_DESC_PTR;
    if (!fg_capture_due(scene, wf_root, wf_desc, now)) return;
    int initial = !g_fg.cc_bg_valid;
    if (!fg_cc_bg_capture_watchface()) return;
    /* Consume an event only after a good frame, including when live blur is off. */
    g_fg.cc_refresh_pending = 0u;
    g_fg.cc_returned_ms = 0u;
    g_fg.cc_last_wf_root = wf_root;
    g_fg.cc_last_wf_desc = wf_desc;
    if (initial) {
        fg_wg_bg_sync_tiles(home_scr);
        fg_notify_bg_sync_tile(home_scr);
    } else {
        g_fg.live_blur_refresh_count++;
    }
}

static void fg_subsys_ensure_init(const struct canopus_context_v1 *ctx)
{
    if (!g_fg.initialized) {
        fg_zero(&g_fg, (uint32_t)sizeof(g_fg));
        g_fg.sys_hook_enabled = 1u;
        g_fg.cc_blur_enabled       = 1u;
        g_fg.cc_anim_enabled       = 0u; /* Opaque XRGB8888 fast-path & zero PAD_TOP reflow on dynamic watchfaces */
        g_fg.wg_blur_enabled          = 1u;
        g_fg.wg_card_blur_enabled     = 1u;
        g_fg.launcher_blur_enabled    = 1u;
        g_fg.notify_blur_enabled      = 1u;
        g_fg.notify_card_blur_enabled = 1u;
        g_fg.live_blur_enabled        = 0u;
        g_fg.fg_diag_enabled          = 0u;
        /* Native o65m 416x200 widget cards render 1:1 without auto-scaling (and Heartrate
         * expects 416x200 I8), so serving the 112x128 BGRA8888 canvas causes a top-left
         * 112x128 smudge on Activities and horizontal stripe corruption on Heartrate while
         * masking Phase 1 native 416x200 OS4 .res cards. Keep OFF by default (opt-in only). */
        g_fg.widget_glass_enabled = 0u;
        if (ctx && ctx->fs && ctx->fs->open && ctx->fs->close) {
            int32_t kfd = ctx->fs->open(ctx, FG_NO_SYS_HOOK_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.sys_hook_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_ENABLE_WIDGET_GLASS_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.widget_glass_enabled = 1u;
            }
            kfd = ctx->fs->open(ctx, FG_NO_CC_BLUR_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.cc_blur_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_NO_CC_ANIM_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.cc_anim_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_NO_WIDGET_PAGE_BLUR_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.wg_blur_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_NO_LAUNCHER_BLUR_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.launcher_blur_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_NO_NOTIFY_BLUR_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.notify_blur_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_NO_WIDGET_CARD_BLUR_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.wg_card_blur_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_NO_NOTIFY_CARD_BLUR_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.notify_card_blur_enabled = 0u;
            }
            /* Legacy opt-out wins if both flags exist. */
            g_fg.live_blur_enabled = core_path_exists(ctx, FG_ENABLE_LIVE_BLUR_PATH);
            kfd = ctx->fs->open(ctx, FG_NO_LIVE_BLUR_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.live_blur_enabled = 0u;
            }
            kfd = ctx->fs->open(ctx, FG_DIAG_ENABLE_PATH, CANOPUS_FS_READ);
            if (kfd >= 0) {
                (void)ctx->fs->close(ctx, kfd);
                g_fg.fg_diag_enabled = 1u;
            }
        }
        g_fg.radius        = 6u;
        g_fg.rim_highlight = 0u;
        g_fg.dark_lift     = 1u;
        g_fg.ipc_timer_id  = -1;
        g_fg.initialized   = 1u;
    }
    g_fg.ctx = ctx;
}

static void fg_subsys_activate(const struct canopus_context_v1 *ctx)
{
    fg_subsys_ensure_init(ctx);
    fg_install_fs_hook();
    fg_publish_abi();
}

static void fg_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    fg_wg_bg_detach_all();
    fg_launcher_bg_detach();
    fg_notify_bg_detach();
    fg_cc_bg_detach();
    fg_close_preview();
    fg_unpublish_abi();
    fg_uninstall_fs_hook();
}

static void fg_subsys_tick(const struct canopus_context_v1 *ctx, const fg_scene_t *scene, int poll_commands)
{
    fg_cc_bg_tick(scene);
    if (poll_commands) fg_poll_quickapp_ipc(ctx, 0, (void *)0);
}
