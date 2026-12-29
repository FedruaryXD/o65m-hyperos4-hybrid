/* Shared host fixture. Include one production module per translation unit. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "canopus_module_entry.h"
#include "canopus_ui.h"

/* Do not run device constructors on the host. */
#undef CANOPUS_MODULE_ENTRY
#define CANOPUS_MODULE_ENTRY(descriptor)
#define constructor unused

static int start_error, creates, destroys, stops;
static uint32_t clock_ms;
static uint32_t now_ms(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    return clock_ms;
}

static int32_t make_timer(const struct canopus_context_v1 *ctx, uint32_t interval,
                          int periodic, canopus_timer_callback_t cb, void *data)
{
    (void)ctx; (void)data;
    assert(interval && periodic && cb);
    return creates++;
}

static int32_t start_timer(const struct canopus_context_v1 *ctx, int32_t id)
{
    (void)ctx;
    assert(id >= 0);
    return start_error;
}

static int32_t halt_timer(const struct canopus_context_v1 *ctx, int32_t id)
{
    (void)ctx;
    assert(id >= 0);
    stops++;
    return 0;
}

static int32_t destroy_timer(const struct canopus_context_v1 *ctx, int32_t id)
{
    (void)ctx;
    assert(id >= 0 && ++destroys <= creates);
    return 0;
}

static struct canopus_time_obj time_ops = {
    .monotonic_ms = now_ms, .timer_create = make_timer, .timer_start = start_timer,
    .timer_stop = halt_timer, .timer_destroy = destroy_timer
};

static int apply_page(void *cookie, const struct canopus_ui_snapshot_v1 *page)
{
    (void)cookie;
    assert(page->node_count <= 32 && page->string_used <= 1536);
    return 0;
}

static struct canopus_ui_context_v1 page_ui;
static struct canopus_ui_backend_v1 backend = {
    .struct_size = sizeof(backend), .abi_major = CANOPUS_UI_ABI_MAJOR,
    .abi_minor = CANOPUS_UI_ABI_MINOR, .apply = apply_page,
    .capabilities = CANOPUS_UI_CAP_EXTENDED_COMPONENTS | CANOPUS_UI_CAP_STYLE |
        CANOPUS_UI_CAP_LAYOUT | CANOPUS_UI_CAP_IMAGE | CANOPUS_UI_CAP_VALUES |
        CANOPUS_UI_CAP_PROGRESS | CANOPUS_UI_CAP_VISUAL
};
static struct canopus_ui_obj ui_ops = {
    .tree_begin = canopus_ui_tree_begin, .navigation_page = canopus_ui_navigation_page,
    .section = canopus_ui_section, .status_row = canopus_ui_status_row,
    .end = canopus_ui_end, .action_row = canopus_ui_action_row,
    .switch_row = canopus_ui_switch_row, .tree_commit = canopus_ui_tree_commit,
    .tree_abort = canopus_ui_tree_abort, .component = canopus_ui_component,
    .text = canopus_ui_text, .button = canopus_ui_button,
    .node_set_visual = canopus_ui_node_set_visual, .node_set_layout = canopus_ui_node_set_layout,
    .node_set_style = canopus_ui_node_set_style
};
static struct canopus_context_v1 context = { .ui = &ui_ops, .time = &time_ops };

static void init_page(void)
{
    assert(!canopus_ui_context_init(&page_ui, &backend, 0, 0, 0));
}

static int page_has(unsigned key)
{
    for (unsigned i = 0; i < page_ui.committed.node_count; i++)
        if (page_ui.committed.nodes[i].key == key) return 1;
    return 0;
}
