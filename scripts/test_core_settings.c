/* Exercise the production page builder against the actual Canopus UI limits. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "canopus_services.h"
#include "canopus_ui.h"

#define O65M_CORE_MODULE_VERSION "1.5.31"
#define fg_strlen strlen
#define fg_append_str(b, o, c, v) (snprintf((b) + (o), (c) - (o), "%s", (v)) + (o))
#define fg_append_u32(b, o, c, v) (snprintf((b) + (o), (c) - (o), "%u", (unsigned)(v)) + (o))
#define mvg_append_str fg_append_str
#define mvg_append_u32 fg_append_u32
#define nb_append_str fg_append_str
#define nb_append_i64 fg_append_u32
#define nb_count_active_tasks(a) 0
#define core_fw_ver_format(b, c) strcpy(b, "3.110.078")
#define gps_sync_format_detail(b, c) strcpy(b, "等待 GPS 定位")
#define eph_sync_format_detail(b, c) strcpy(b, "3/3 · 最短 72h · 米健同步")
enum { GPS_ST_SEARCHING = 1, GPS_ST_NTP_SYNCING = 2 };
enum { EPH_ST_IDLE = 0, EPH_ST_RUNNING = 1, EPH_ST_CANCEL = 4 };
static unsigned g_gps_diag_last_size;
static struct {
    unsigned state, auto_enabled;
} g_eph;
static struct {
    unsigned conflict_fg, conflict_mvg, tools_open, glass_opts_open;
} g_core;
static struct {
    unsigned disabled_by_flag, has_record, latest_rmssd, record_count;
} g_core_hrv;
static struct {
    unsigned cc_blur_enabled, fg_diag_enabled, hook_installed, last_cost_ms, launcher_blur_enabled,
        live_blur_enabled, notify_blur_enabled, notify_card_blur_enabled, radius, sys_hook_enabled,
        wg_card_blur_enabled;
} g_fg;
static struct {
    unsigned state;
} g_gps;
static struct {
    unsigned attached, enabled;
} g_hc;
static struct {
    unsigned media_island_enabled, spring_anim_enabled, spring_upgraded_count,
        status_island_enabled, sys_events_enabled, sys_notify_intercepted,
        sys_notify_island_enabled, sys_vol_pct;
} g_mvg;
static struct {
    unsigned fired_count;
} g_nb;
static struct {
    unsigned enabled, wl_held;
} g_stock_rec;
#include "core_settings.inc.c"

static int apply(void *cookie, const struct canopus_ui_snapshot_v1 *s)
{
    (void)cookie;
    assert(s->node_count <= 32u);
    printf("settings nodes=%u bytes=%u\n", s->node_count, s->string_used);
    return 0;
}

static int has_key(const struct canopus_ui_snapshot_v1 *s, unsigned key)
{
    for (unsigned i = 0; i < s->node_count; i++)
        if (s->nodes[i].key == key)
            return 1;
    return 0;
}
int main(void)
{
    struct canopus_ui_context_v1 ui = {0};
    struct canopus_ui_backend_v1 b = {.struct_size = sizeof(b),
                                      .abi_major = CANOPUS_UI_ABI_MAJOR,
                                      .abi_minor = CANOPUS_UI_ABI_MINOR,
                                      .apply = apply};
    struct canopus_ui_obj o = {.tree_begin = canopus_ui_tree_begin,
                               .navigation_page = canopus_ui_navigation_page,
                               .section = canopus_ui_section,
                               .status_row = canopus_ui_status_row,
                               .end = canopus_ui_end,
                               .action_row = canopus_ui_action_row,
                               .switch_row = canopus_ui_switch_row,
                               .tree_commit = canopus_ui_tree_commit,
                               .tree_abort = canopus_ui_tree_abort};
    struct canopus_context_v1 ctx = {.ui = &o};
    assert(!canopus_ui_context_init(&ui, &b, 0, 0, 0));
    for (unsigned i = 0; i < 4; i++) {
        g_core.tools_open = i % 2;
        g_hc.enabled = i / 2;
        g_gps_diag_last_size = i / 2 * 4096;
        assert(core_render_ui(&ctx, &ui) == CANOPUS_UI_OK);
        assert(has_key(&ui.committed, 37) == !g_core.tools_open);
        assert(has_key(&ui.committed, 38) == !g_core.tools_open);
        assert(has_key(&ui.committed, 28) == !g_core.tools_open);
        assert(has_key(&ui.committed, 43) == !g_core.tools_open);
        assert(has_key(&ui.committed, 42) == !!g_core.tools_open);
        assert(has_key(&ui.committed, 40) == !!g_core.tools_open);
        assert(has_key(&ui.committed, 55) == !!g_core.tools_open);
        assert(has_key(&ui.committed, 56) == !!g_core.tools_open);
    }
    g_core.tools_open = 0;
    g_core.glass_opts_open = 1;
    for (unsigned i = 0; i < 2; ++i) {
        g_fg.live_blur_enabled = i;
        assert(core_render_ui(&ctx, &ui) == CANOPUS_UI_OK);
        assert(has_key(&ui.committed, 49) && has_key(&ui.committed, 54));
    }
}
