/*
 * o65m_core.c — REDMI Watch 5 eSIM (o65m, FW 3.110.078)
 * Unified HyperOS 4 Core Engine (Canopus ABI v2)
 *
 * Consolidates three previously separate core Canopus modules into ONE
 * conflict-free module sharing a single 500 ms foreground timer and direct
 * in-process C calls:
 *
 *   1. Liquid Glass Q12 Blur Engine (`frosted_glass` v1.1.1):
 *      - LVGL S: drive whitelist hook (`gaussian_blur_1/2.bin`, `S:/frosted/<preset>.bin`)
 *      - Exports `/tmp/frosted_glass.abi` for backward compatibility (`sleep_h4`,
 *        `pressure_h4`, `breath_h4`)
 *      - QuickApp `/tmp/frosted_req.txt` -> PNG bridge
 *
 *   2. VelaMotion 60 FPS VG-Lite + Dynamic Pill Engine (`motion_vg` v0.5.1):
 *      - Vivante VG-Lite vector morphing + damped spring physics
 *      - Interactive Dynamic Pill (`show_pill` / `show_pill_ex` / `update_pill_text`
 *        / `dismiss_pill`) with zero-overhead direct Liquid Glass backdrop
 *      - Exports `/tmp/motion_vg.abi` for backward compatibility
 *      - System uORB charging/HR events default OFF for deep-sleep hygiene
 *
 *   3. Delegated QuickApp Notification & Dynamic Pill Bridge (`notify_bridge` v0.1.1):
 *      - Watches `/data/quickapp/files/<pkg>/notify_cmd.json` & `/data/canopus/m.o65m_core/notify_cmd.json`
 *      - `CLOCK_REALTIME` persistent scheduled reminders & live countdown pills
 *      - Tap-to-launch QuickApp route handoff (`quickapp_launch_app` @ 0x60A49E85)
 *      - Calls `mvg_api_show_pill_ex` directly in C (zero cross-module ABI file hops)
 *
 *   4. Built-In HRV Read-Only Status Reader:
 *      - Zero background polling (PPG sampling remains in firmware-builtin `hrv_daemon.wasm`)
 *      - Reads `/data/quickapp/files/com.hrv.o65m/hrv_history.jsonl` on demand in UI
 */

#include <stdint.h>
#include <stddef.h>

#include "canopus_module_entry.h"
#include "canopus_ui.h"
#include "canopus_target_config.h"

#define O65M_FG_IMPLEMENTATION
#include "o65m_frosted_glass.h"
#include "o65m_vg_lite.h"
#include "o65m_motion_vg.h"
#include "vmot_demos.h"
#include "motion_backdrop.h"

#define O65M_CORE_MODULE_ID       "o65m_core"
#define O65M_CORE_MODULE_VERSION  "1.5.31"
#define O65M_CORE_VER_TMP_PATH    "/tmp/o65m_core_ver.txt"
#define O65M_CORE_TICK_MS         500u
#define CORE_IDLE_DIV             (2000u / O65M_CORE_TICK_MS)

#ifndef CANOPUS_TARGET_ID
#define CANOPUS_TARGET_ID "redmi-watch-5-esim-3.110.078"
#endif

/* --------------------------------------------------------------------------
 * Unified Core State & Single Shared 500 ms Foreground Timer
 * -------------------------------------------------------------------------- */
typedef struct {
    const struct canopus_context_v1 *ctx;
    struct canopus_ui_context_v1    *ui_ctx;
    void                            *ui_scr;
    int32_t  shared_timer_id;
    uint32_t base_ticks;
    uint32_t last_work_tick;
    uint32_t last_command_tick;
    uint32_t last_nb_tick;
    uint32_t last_clock_ms;
    uint32_t remainder_ms;
    uint8_t  clock_valid;
    uint8_t  ticking;
    uint8_t  sleeping;
    uint8_t  activated;
    uint8_t  ui_open;
    uint8_t  tools_open;
    uint8_t  glass_opts_open;
    uint8_t  conflict_fg;
    uint8_t  conflict_mvg;
} o65m_core_state_t;

static uint8_t core_path_exists(const struct canopus_context_v1 *ctx, const char *path)
{
    int32_t fd;
    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->close) return 0u;
    fd = ctx->fs->open(ctx, path, CANOPUS_FS_READ);
    if (fd >= 0) {
        (void)ctx->fs->close(ctx, fd);
        return 1u;
    }
    return 0u;
}

static o65m_core_state_t g_core = { .shared_timer_id = -1 };

/* Embedded subsystems (single translation unit, zero duplicate descriptors/timers) */
#include "core_frosted_glass.inc.c"
#include "core_motion_vg.inc.c"
#include "core_notify_bridge.inc.c"
#include "core_hrv_reader.inc.c"
#include "core_fw_version.inc.c"
#include "core_mass_gc.inc.c"
#include "core_screenshot.inc.c"
#include "core_gps_diag.inc.c"
#include "core_gps_sync.inc.c"
#include "core_eph_sync.inc.c"
#include "core_stock_rec.inc.c"
#include "core_honeycomb.inc.c"

static int32_t core_render_ui(const struct canopus_context_v1 *ctx,
                              struct canopus_ui_context_v1 *ui);

/* One time sample for both maintenance jobs. Keep fractional seconds across
 * cadence changes. On failure advance the anchor too, so recovery cannot
 * count fallback ticks twice. Unsigned subtraction tolerates ms wrap. */
static uint32_t core_elapsed_seconds(uint32_t ticks)
{
    nb_timespec_t ts = {0};
    uint32_t elapsed = ticks * O65M_CORE_TICK_MS;
    if (canopus_fw_clock_gettime(1u, &ts) == 0 && ts.tv_sec >= 0 &&
        ts.tv_nsec >= 0 && ts.tv_nsec < 1000000000) {
        uint32_t now = (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
        uint32_t delta = now - g_core.last_clock_ms;
        if (g_core.clock_valid && delta <= INT32_MAX) elapsed = delta;
        g_core.last_clock_ms = now;
        g_core.clock_valid = 1u;
    } else {
        g_core.last_clock_ms += elapsed;
    }
    /* Foreground timers coalesce missed callbacks while LVGL sleeps. */
    if (elapsed > ticks * O65M_CORE_TICK_MS + 1500u) g_fg.cc_refresh_pending = 1u;
    elapsed += g_core.remainder_ms;
    g_core.remainder_ms = elapsed % 1000u;
    return elapsed / 1000u;
}

static void core_dispatch_tick(const struct canopus_context_v1 *ctx)
{
    uint8_t prev_gps_st = g_gps.state;
    uint8_t prev_eph_st = g_eph.state;
    uint8_t prev_eph_idx = g_eph.cur_idx;
    uint8_t prev_eph_fb = g_eph.using_fallback;
    uint8_t prev_srec_wl = g_stock_rec.wl_held;
    uint32_t tick = ++g_core.base_ticks;
    uint32_t ticks = tick - g_core.last_work_tick;
    int gps = g_gps.state == GPS_ST_SEARCHING || g_gps.state == GPS_ST_NTP_SYNCING || g_gps.ntp_pid > 0;
    int eph = g_eph.state == EPH_ST_RUNNING || g_eph.state == EPH_ST_CANCEL;
    int rec = g_stock_rec.wl_held || (g_stock_rec.enabled && stock_rec_is_capturing());
    int display = -1;
    if (canopus_services_has(ctx, CANOPUS_SVC_DISPLAY, 1) && ctx->display && ctx->display->is_screen_on)
        display = ctx->display->is_screen_on(ctx);
    fg_scene_t scene = {0};
    if (display != 0) scene = fg_read_scene();
    int foreground = fg_ptr_valid(scene.act_scr) && scene.act_scr != scene.home_scr;
    /* A paused watchface under a foreground app is normal. The display
     * service (when supported) can also report OFF/AOD away from Home. */
    int asleep = display == 0 || (scene.paused && !foreground);
    int idle = !foreground && !nb_count_active_tasks(0);
    int island = g_mvg.pill_root || g_mvg.overlay_root || g_mvg.pill_timer || g_mvg.anim_timer;
    int active = !idle || scene.obscured || g_core.ui_open || gps || eph || rec || island ||
        g_nb.pill_timeout_ms || g_shot.delay_ticks || g_shot.burst_remaining || g_shot.tap_enabled ||
        g_hc.enabled || g_fg.preview_root || g_core.sleeping;
    if (!asleep) {
        if (!active && ticks < CORE_IDLE_DIV) return;
        if (display >= 0) g_mvg.screen_on = (uint32_t)display;
        else if (!g_core.conflict_mvg) mvg_sample_screen();
        asleep = !g_mvg.screen_on;
    }
    if (asleep) {
        g_core.sleeping = 1u;
        g_fg.cc_refresh_pending = 1u;
        if (g_shot.fd_accel >= 0) {
            shot_accel_close();
            shot_tap_reset(&g_shot.tap);
        }
        if (gps) gps_sync_subsys_tick(ctx);
        if (eph) {
            /* Charge sleep time before a download can start a new cooldown.
             * Advance GC's wait without ever sweeping while asleep. */
            uint32_t elapsed_s = core_elapsed_seconds(ticks);
            g_core.last_work_tick = tick;
            mass_gc_advance(elapsed_s);
            eph_sync_subsys_tick(ctx, elapsed_s);
        }
        if (rec) stock_rec_subsys_tick(ctx);
        return;
    }

    g_core.sleeping = 0u;
    g_core.last_work_tick = tick;
    uint32_t elapsed_s = core_elapsed_seconds(ticks);
    int poll_commands = foreground || tick - g_core.last_command_tick >= CORE_IDLE_DIV;
    if (poll_commands) g_core.last_command_tick = tick;
    scene.obscured |= island || g_core.ui_open;
    if (!g_core.conflict_fg) fg_subsys_tick(ctx, &scene, poll_commands);
    if (!g_core.conflict_mvg) mvg_subsys_tick(ctx);
    uint32_t nb_ticks = tick - g_core.last_nb_tick;
    if (!idle || g_nb.pill_timeout_ms || nb_ticks >= CORE_IDLE_DIV) {
        nb_on_poll_tick(ctx, idle, nb_ticks);
        g_core.last_nb_tick = tick;
    }
    mass_gc_subsys_tick(ctx, elapsed_s);
    shot_subsys_tick(ctx, poll_commands);
    gps_sync_subsys_tick(ctx);
    eph_sync_subsys_tick(ctx, elapsed_s);
    stock_rec_subsys_tick(ctx);
    hc_subsys_tick(ctx);
    if (g_core.ui_open) {
        void *act_scr = scene.act_scr;
        if (!fg_ptr_valid(g_core.ui_scr) || act_scr != g_core.ui_scr) {
            g_core.ui_open = 0u;
            g_core.ui_ctx  = (struct canopus_ui_context_v1 *)0;
            g_core.ui_scr  = (void *)0;
        }
    }
    if (g_core.ui_open && g_core.ui_ctx != (struct canopus_ui_context_v1 *)0) {
        if (prev_gps_st != g_gps.state ||
            prev_eph_st != g_eph.state ||
            prev_eph_idx != g_eph.cur_idx ||
            prev_eph_fb != g_eph.using_fallback ||
            prev_srec_wl != g_stock_rec.wl_held ||
            ((g_gps.state == GPS_ST_SEARCHING || g_gps.state == GPS_ST_NTP_SYNCING) &&
             (g_gps.elapsed_ticks & 1u) == 0u)) {
            (void)core_render_ui(ctx, g_core.ui_ctx);
        }
    }
}

static void core_on_shared_tick(const struct canopus_context_v1 *ctx,
                                int32_t timer_id, void *user_data)
{
    (void)user_data;
    if (timer_id < 0 || timer_id != g_core.shared_timer_id || g_core.ticking) return;
    g_core.ticking = 1u;
    core_dispatch_tick(ctx);
    g_core.ticking = 0u;
}

/* --------------------------------------------------------------------------
 * Unified Canopus Manager Native UI ("HyperOS 4 核心引擎")
 * -------------------------------------------------------------------------- */
#include "core_settings.inc.c"

static int32_t core_ui_on_open(const struct canopus_context_v1 *ctx,
                               struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    g_core.ctx     = ctx;
    g_core.ui_ctx  = ui;
    g_core.ui_scr  = CALL_FW(fn_lv_screen_active_t, FW_LV_SCREEN_ACTIVE)((void *)0);
    g_core.tools_open = 0u;
    g_core.glass_opts_open = 0u;
    g_core.ui_open = 1u;
    g_fg.ctx       = ctx;
    g_fg.ui_ctx    = ui;
    g_mvg.ctx      = ctx;
    g_mvg.ui_ctx   = ui;
    core_fw_ver_refresh(ctx);
    core_hrv_refresh(ctx);
    eph_scan_local_status(0u);
    return core_render_ui(ctx, ui);
}

static void fg_set_flag_file(const struct canopus_context_v1 *ctx, const char *path, uint8_t create)
{
    if (!ctx || !ctx->fs || !path) return;
    if (create) {
        if (ctx->fs->open && ctx->fs->write && ctx->fs->close) {
            int32_t fd = ctx->fs->open(ctx, path,
                                       CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
            if (fd >= 0) {
                (void)ctx->fs->write(ctx, fd, "1\n", 2u);
                (void)ctx->fs->close(ctx, fd);
            }
        }
    } else if (ctx->fs->remove) {
        (void)ctx->fs->remove(ctx, path);
    }
}

static int32_t core_ui_on_event(const struct canopus_context_v1 *ctx,
                                struct canopus_ui_context_v1 *ui,
                                const struct canopus_ui_event_v1 *event, void *user_data)
{
    (void)user_data;
    if (!event) return CANOPUS_UI_OK;
    if (event->type != CANOPUS_UI_EVENT_ACTIVATE &&
        event->type != CANOPUS_UI_EVENT_VALUE_CHANGED) {
        return CANOPUS_UI_OK;
    }

    g_core.ui_ctx = ui;
    g_core.ui_scr = CALL_FW(fn_lv_screen_active_t, FW_LV_SCREEN_ACTIVE)((void *)0);
    if (event->event_id == CORE_EV_OPEN_TOOLS) {
        g_core.tools_open = 1u;
        g_core.glass_opts_open = 0u;
    } else if (event->event_id == CORE_EV_OPEN_GLASS_OPTS) {
        g_core.glass_opts_open = 1u;
        g_core.tools_open = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_LIVE_BLUR) {
        g_fg.live_blur_enabled = g_fg.live_blur_enabled ? 0u : 1u;
        fg_set_flag_file(ctx, FG_ENABLE_LIVE_BLUR_PATH, g_fg.live_blur_enabled);
        fg_set_flag_file(ctx, FG_NO_LIVE_BLUR_PATH, g_fg.live_blur_enabled ? 0u : 1u);
        g_fg.cc_bg_last_ms = 0u;
        g_fg.last_capture_ms = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_LAUNCHER_BLUR) {
        g_fg.launcher_blur_enabled = g_fg.launcher_blur_enabled ? 0u : 1u;
        fg_set_flag_file(ctx, FG_NO_LAUNCHER_BLUR_PATH, g_fg.launcher_blur_enabled ? 0u : 1u);
        g_fg.cc_bg_last_ms = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_WIDGET_CARD_BLUR) {
        g_fg.wg_card_blur_enabled = g_fg.wg_card_blur_enabled ? 0u : 1u;
        fg_set_flag_file(ctx, FG_NO_WIDGET_CARD_BLUR_PATH, g_fg.wg_card_blur_enabled ? 0u : 1u);
        g_fg.cc_bg_last_ms = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_NOTIFY_CARD_BLUR) {
        g_fg.notify_card_blur_enabled = g_fg.notify_card_blur_enabled ? 0u : 1u;
        fg_set_flag_file(ctx, FG_NO_NOTIFY_CARD_BLUR_PATH, g_fg.notify_card_blur_enabled ? 0u : 1u);
        g_fg.cc_bg_last_ms = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_NOTIFY_BLUR) {
        g_fg.notify_blur_enabled = g_fg.notify_blur_enabled ? 0u : 1u;
        fg_set_flag_file(ctx, FG_NO_NOTIFY_BLUR_PATH, g_fg.notify_blur_enabled ? 0u : 1u);
        if (!g_fg.notify_blur_enabled) fg_notify_bg_detach();
        g_fg.cc_bg_last_ms = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_FG_DIAG) {
        g_fg.fg_diag_enabled = g_fg.fg_diag_enabled ? 0u : 1u;
        fg_set_flag_file(ctx, FG_DIAG_ENABLE_PATH, g_fg.fg_diag_enabled ? 1u : 0u);
        g_fg.fg_diag_last_ms = 0u;
        if (g_fg.fg_diag_enabled) {
            (void)mvg_show_island("模糊诊断已开启", "进入目标页面几秒后用 rec_export 上传",
                                  2800u, 0x38BDF8u, -1, 0u,
                                  (o65m_mvg_pill_cb_t)0, (void *)0);
        }
    } else if (event->event_id == CORE_EV_TOGGLE_SPRING_ANIM) {
        if (g_mvg.spring_anim_enabled) {
            g_mvg.spring_anim_enabled = 0u;
            mvg_spring_hook_remove();
        } else {
            g_mvg.spring_anim_enabled = 1u;
            g_mvg.spring_retry_ticks = 0u;
            (void)mvg_spring_hook_install();
        }
    } else if (event->event_id == CORE_EV_TOGGLE_MEDIA_ISLAND) {
        if (g_mvg.media_island_enabled) {
            g_mvg.media_island_enabled = 0u;
            if (g_mvg.pill_is_media_mode) mvg_island_set_state(MVG_ISLAND_HIDDEN);
        } else {
            g_mvg.media_island_enabled = 1u;
            g_mvg.media_dismissed = 0u;
        }
    } else if (event->event_id == CORE_EV_TOGGLE_STATUS_ISLAND) {
        g_mvg.status_island_enabled = g_mvg.status_island_enabled ? 0u : 1u;
        g_mvg.status_island_inited = 0u;
    } else if (event->event_id == CORE_EV_SYS_VOL_UP5) {
        uint32_t v = (g_mvg.sys_vol_pct + 5u > 100u) ? 100u : (uint32_t)(g_mvg.sys_vol_pct + 5u);
        (void)mvg_api_set_media_volume(v, O65M_VOL_MASK_ALL_MEDIA);
    } else if (event->event_id == CORE_EV_SYS_VOL_DOWN5) {
        uint32_t v = (g_mvg.sys_vol_pct >= 5u) ? (uint32_t)(g_mvg.sys_vol_pct - 5u) : 0u;
        (void)mvg_api_set_media_volume(v, O65M_VOL_MASK_ALL_MEDIA);
    } else if (event->event_id == CORE_EV_TEST_MEDIA_ISLAND) {
        const uint8_t *info = CALL_FW(fn_get_active_music_info_t, FW_GET_ACTIVE_MUSIC_INFO)();
        int has_real = (mvg_ptr_valid(info) && info[1] != '\0');
        const char *st = has_real ? (const char *)(info + 1u) : "晴天 - 周杰伦";
        const char *sa = (has_real && info[0x41u] != '\0') ? (const char *)(info + 0x41u) : "HyperIsland 2.0 媒体播控";
        uint8_t playing = has_real ? ((info[0] == MVG_MEDIA_STATE_PLAYING) ? 1u : 0u) : 1u;
        (void)mvg_show_media_island(st, sa, playing, 1u);
    } else if (event->event_id == CORE_EV_TOGGLE_SYS_NOTIFY) {
        if (g_mvg.sys_notify_island_enabled) {
            g_mvg.sys_notify_island_enabled = 0u;
            mvg_notify_hook_remove();
        } else {
            g_mvg.sys_notify_island_enabled = 1u;
            g_mvg.notify_retry_ticks = 0u;
            (void)mvg_notify_hook_install();
        }
    } else if (event->event_id == CORE_EV_TEST_PILL) {
        (void)mvg_show_island_ex(
            "微信: 晚上七点老地方见面，顺便把方案...",
            "微信 · 产品讨论群",
            "晚上七点老地方见面，顺便把 HyperOS 4 超级岛的方案最终版带过来一起过一下。刚才已经把长文通知自动截断和点击展开滚动阅读都加上了，原通知中心记录也会完整保留，下滑可以继续看后面的完整内容。",
            5000u, 0x34D399u, -1, 0u,
            (o65m_mvg_pill_cb_t)0, (void *)0);
    } else if (event->event_id == CORE_EV_PREVIEW_GLASS) {
        fg_open_preview();
    } else if (event->event_id == CORE_EV_TOGGLE_SYS_HOOK) {
        g_fg.sys_hook_enabled = g_fg.sys_hook_enabled ? 0u : 1u;
        g_fg.last_capture_ms = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_CC_BLUR) {
        if (g_fg.cc_blur_enabled) {
            g_fg.cc_blur_enabled = 0u;
            fg_cc_bg_detach();
        } else {
            g_fg.cc_blur_enabled = 1u;
            g_fg.cc_bg_last_ms = 0u;
        }
    } else if (event->event_id == CORE_EV_CYCLE_RADIUS) {
        if (g_fg.radius <= 3u) g_fg.radius = 6u;
        else if (g_fg.radius <= 6u) g_fg.radius = 10u;
        else g_fg.radius = 3u;
        g_fg.last_capture_ms = 0u;
        g_fg.cc_bg_last_ms = 0u;
    } else if (event->event_id == CORE_EV_TOGGLE_SYS_EV) {
        mvg_set_sys_events_enabled(g_mvg.sys_events_enabled ? 0u : 1u);
    } else if (event->event_id == CORE_EV_DEMO_MORPH) {
        mvg_open_demo(MVG_MODE_LIQUID_PILL);
    } else if (event->event_id == CORE_EV_CLEAR_NOTIFY) {
        nb_subsys_clear_all();
    } else if (event->event_id == CORE_EV_GPS_TIME_SYNC) {
        gps_sync_toggle(ctx);
    } else if (event->event_id == CORE_EV_NTP_TIME_SYNC) {
        gps_ntp_toggle(ctx);
    } else if (event->event_id == CORE_EV_EPH_UPDATE) {
        eph_sync_toggle(ctx);
    } else if (event->event_id == CORE_EV_EPH_TOGGLE_AUTO) {
        eph_sync_toggle_auto();
    } else if (event->event_id == CORE_EV_EPH_CHECK) {
        eph_scan_local_status(1u);
        eph_diag_dump_snapshot("check");
        (void)mvg_show_island("星历深检完成", "结果已写入 gps_diag.log",
                              2800u, 0x38BDF8u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else if (event->event_id == CORE_EV_EPH_EXPORT) {
        uint8_t count = eph_export_local();
        (void)mvg_show_island(count == 3u ? "已导出三份星历" : "未全导出或已有副本",
                              "仅保存在手表 /data/canopus/",
                              3000u, 0x38BDF8u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else if (event->event_id == CORE_EV_TOGGLE_STOCK_REC_WL) {
        stock_rec_toggle_enabled();
    } else if (event->event_id == CORE_EV_TOGGLE_HONEYCOMB) {
        hc_toggle_enabled(ctx);
    } else if (event->event_id == CORE_EV_HONEYCOMB_DIAG) {
        hc_dump_diag(ctx, "manual_ui");
        (void)mvg_show_island("蜂窝诊断已写入", "/data/honeycomb_diag",
                              2500u, 0x38BDF8u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else if (event->event_id == CORE_EV_GPS_DIAG_SNAP) {
        eph_scan_local_status(1u);
        eph_diag_dump_snapshot("manual_ui");
        (void)mvg_show_island("GPS 诊断日志已采集", "请到导出模块一键上传反馈站",
                              3000u, 0x38BDF8u, -1, 0u,
                              (o65m_mvg_pill_cb_t)0, (void *)0);
    } else if (event->event_id == CORE_EV_REFRESH_HRV) {
        core_hrv_refresh(ctx);
    }
    return core_render_ui(ctx, ui);
}

static int32_t core_ui_on_back(const struct canopus_context_v1 *ctx,
                               struct canopus_ui_context_v1 *ui, void *user_data)
{
    (void)user_data;
    fg_close_preview();
    mvg_close_demo();
    if (g_core.tools_open || g_core.glass_opts_open) {
        g_core.tools_open = 0u;
        g_core.glass_opts_open = 0u;
        return core_render_ui(ctx, ui) == CANOPUS_UI_OK ? 0 : 1;
    }
    return 1;
}

static void core_ui_on_close(const struct canopus_context_v1 *ctx, void *user_data)
{
    (void)ctx; (void)user_data;
    fg_close_preview();
    mvg_close_demo();
    g_core.ui_open = 0u;
    g_core.ui_ctx  = (struct canopus_ui_context_v1 *)0;
    g_core.ui_scr  = (void *)0;
}

static const struct canopus_ui_entry_v1 s_core_ui_entry = {
    sizeof(struct canopus_ui_entry_v1),
    "HyperOS 4 核心引擎",
    core_ui_on_open,
    core_ui_on_event,
    core_ui_on_back,
    core_ui_on_close,
    0,
    0u,
    0,
    0,
};

/* --------------------------------------------------------------------------
 * Canopus Module Lifecycle
 * -------------------------------------------------------------------------- */
static void core_ensure_init(const struct canopus_context_v1 *ctx)
{
    g_core.ctx = ctx;
    fg_subsys_ensure_init(ctx);
    mvg_subsys_ensure_init(ctx);
    nb_subsys_ensure_init(ctx);
}

static int32_t core_prepare(const struct canopus_context_v1 *ctx)
{
    core_ensure_init(ctx);
    return 0;
}

static void core_publish_version_file(const struct canopus_context_v1 *ctx)
{
    int32_t fd;
    const char *ver = O65M_CORE_MODULE_VERSION;
    uint32_t len = 0u;
    if (!ctx || !ctx->fs || !ctx->fs->open || !ctx->fs->write || !ctx->fs->close) {
        return;
    }
    while (ver[len] != '\0') {
        len++;
    }
    fd = ctx->fs->open(ctx, O65M_CORE_VER_TMP_PATH,
                       CANOPUS_FS_WRITE | CANOPUS_FS_CREATE | CANOPUS_FS_TRUNC);
    if (fd >= 0) {
        (void)ctx->fs->write(ctx, fd, ver, len);
        (void)ctx->fs->close(ctx, fd);
    }
}

static int32_t core_deactivate(const struct canopus_context_v1 *ctx);

static int32_t core_start_timer(const struct canopus_context_v1 *ctx)
{
    if (!ctx || !ctx->time || !ctx->time->timer_create || !ctx->time->timer_start ||
        !ctx->time->timer_stop || !ctx->time->timer_destroy) return -1;
    if (g_core.shared_timer_id >= 0) return 0;
    int32_t id = ctx->time->timer_create(ctx, O65M_CORE_TICK_MS, 1, core_on_shared_tick, NULL);
    if (id < 0) return id;
    int32_t rc = ctx->time->timer_start(ctx, id);
    if (rc != CANOPUS_SVC_OK) {
        (void)ctx->time->timer_destroy(ctx, id);
        return rc;
    }
    g_core.shared_timer_id = id;
    return 0;
}

static void core_stop_timer(const struct canopus_context_v1 *ctx)
{
    int32_t id = g_core.shared_timer_id;
    if (id < 0) return;
    g_core.shared_timer_id = -1;
    (void)ctx->time->timer_stop(ctx, id);
    (void)ctx->time->timer_destroy(ctx, id);
}

static int32_t core_activate(const struct canopus_context_v1 *ctx)
{
    if (g_core.activated) return 0;
    g_core.activated = 1u;
    core_ensure_init(ctx);
    if (ctx && ctx->ui && ctx->ui->set_entry) {
        (void)ctx->ui->set_entry(ctx, &s_core_ui_entry);
    }
    /* Runtime conflict-yield guard: never double-hook S: or clobber legacy ABI if standalone module is active */
    g_core.conflict_fg  = core_path_exists(ctx, O65M_FG_ABI_PATH);
    g_core.conflict_mvg = core_path_exists(ctx, O65M_MVG_ABI_PATH);

    core_fw_ver_refresh(ctx);
    core_publish_version_file(ctx);

    /* Activate subsystems in dependency order: Glass -> Motion -> NotifyBridge */
    if (!g_core.conflict_fg) fg_subsys_activate(ctx);
    if (!g_core.conflict_mvg) mvg_subsys_activate(ctx);
    nb_subsys_activate(ctx);
    mass_gc_subsys_activate(ctx);
    shot_subsys_activate(ctx);
    gps_sync_subsys_activate(ctx);
    eph_sync_subsys_activate(ctx);
    stock_rec_subsys_activate(ctx);
    hc_subsys_activate(ctx);

    g_core.base_ticks = g_core.last_work_tick = g_core.last_command_tick = g_core.last_nb_tick = 0u;
    g_core.sleeping = g_core.clock_valid = 0u;
    g_core.remainder_ms = 0u;
    (void)core_elapsed_seconds(0u);
    int32_t rc = core_start_timer(ctx);
    if (rc != 0) (void)core_deactivate(ctx);
    return rc;
}

static int32_t core_deactivate(const struct canopus_context_v1 *ctx)
{
    if (g_core.ticking) return CANOPUS_SVC_ERR_BUSY;
    if (!g_core.activated) return 0;
    g_core.activated = 0u;
    if (!ctx) ctx = g_core.ctx;
    core_stop_timer(ctx);
    hc_subsys_deactivate(ctx);
    stock_rec_subsys_deactivate(ctx);
    eph_sync_subsys_deactivate(ctx);
    gps_sync_subsys_deactivate(ctx);
    shot_subsys_deactivate(ctx);
    mass_gc_subsys_deactivate(ctx);
    nb_subsys_deactivate(ctx);
    if (!g_core.conflict_mvg) mvg_subsys_deactivate(ctx);
    if (!g_core.conflict_fg) fg_subsys_deactivate(ctx);
    g_core.conflict_fg = 0u;
    g_core.conflict_mvg = 0u;
    if (ctx && ctx->fs && ctx->fs->remove) {
        (void)ctx->fs->remove(ctx, O65M_CORE_VER_TMP_PATH);
    }
    if (ctx && ctx->ui && ctx->ui->set_entry) {
        (void)ctx->ui->set_entry(ctx, (const struct canopus_ui_entry_v1 *)0);
    }
    g_core.ui_open = 0u;
    g_core.ui_ctx  = (struct canopus_ui_context_v1 *)0;
    g_core.ui_scr  = (void *)0;
    return 0;
}

static int32_t core_stop(const struct canopus_context_v1 *ctx)
{
    return core_deactivate(ctx);
}

static int32_t core_query(struct canopus_status_writer_v1 *writer)
{
    (void)writer;
    return 0;
}

static struct canopus_module_descriptor_v1 s_core_descriptor = {
    sizeof(struct canopus_module_descriptor_v1),
    CANOPUS_ABI_MAJOR,
    CANOPUS_ABI_MINOR,
    0u,
    O65M_CORE_MODULE_ID,
    O65M_CORE_MODULE_VERSION,
    "o65m-core-o65m",
    "",
    core_prepare,
    core_activate,
    core_deactivate,
    core_stop,
    core_query,
    0,
    0,
};

static int core_register_self(const struct canopus_context_v1 *ctx)
{
    const char *tid = CANOPUS_TARGET_ID;
    uint32_t i = 0u;
    while (tid[i] != '\0' && i + 1u < (uint32_t)sizeof(s_core_descriptor.target_id)) {
        s_core_descriptor.target_id[i] = (uint8_t)tid[i];
        i++;
    }
    s_core_descriptor.target_id[i] = 0u;
    return canopus_module_register(ctx, &s_core_descriptor);
}

#ifndef CANOPUS_HOST
__attribute__((constructor)) static void canopus_module_entry(
    const struct canopus_context_v1 *ctx)
{
    (void)core_register_self(ctx);
}
#endif

#ifdef CANOPUS_SUP_ET_REL_ENTRY
int module_initialize(void *modinfo);
int __attribute__((used)) module_initialize(void *modinfo)
{
    (void)modinfo;
    return core_register_self((const struct canopus_context_v1 *)0);
}
#endif
