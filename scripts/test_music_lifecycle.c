#include "test_standalone_safety.h"
#include "../canopus/modules/music-player-o65m/music_player.c"

static int32_t read_config(const struct canopus_context_v1 *ctx, const char *file,
                           void *out, uint32_t cap)
{
    (void)ctx;
    if (strcmp(file, MP_SYNC_CFG_FILE)) return -1;
    assert(cap >= 9);
    memcpy(out, "http://a/", 9);
    return 9;
}

int main(void)
{
    init_page();
    struct canopus_fs_obj fs = {.read_all = read_config};
    context.fs = &fs;
    strcpy(s_pl.sync_base_url, "http://previous-address");
    mp_load_cfg(&context);
    assert(!strcmp(s_pl.sync_base_url, "http://a"));
    s_pl.poll_timer_id = s_pl.fg_timer_id = -1;
    s_pl.ctx = &context;
    s_pl.ui_open = 1;
    s_pl.ui_ctx = &page_ui;
    assert(!mp_need_fg_timer());
    s_pl.track_count = MP_MAX_TRACKS;
    for (unsigned i = 0; i < MP_MAX_TRACKS; ++i) {
        memset(s_pl.tracks[i].name, 'a', MP_NAME_MAX - 1);
        memset(s_pl.tracks[i].path, 'b', MP_PATH_MAX - 1);
    }
    for (unsigned i = 0; i < MP_MAX_TRACKS; i += MP_LIB_PAGE_SIZE) {
        s_pl.lib_page = i / MP_LIB_PAGE_SIZE;
        assert(!render_library_ui(&context, &page_ui));
        assert(page_has(100 + i));
    }
    assert(page_has(100 + MP_MAX_TRACKS - 1));
    start_error = -1;
    assert(mp_start_sync(0) < 0);
    assert(!s_pl.sync_active && s_pl.poll_timer_id < 0 && destroys == 1);
    start_error = 0;
    s_pl.fs_open = 1;
    s_pl.fs_root = s_pl.fs_title_lbl = &context;
    mp_sync_timers(&context);
    assert(s_pl.fg_timer_id >= 0);
    mp_fs_on_delete(0);
    assert(!s_pl.fs_open && !s_pl.fs_title_lbl && !s_pl.fs_root);
    s_ui_entry.on_pause(&context, 0, 0);
    assert(!s_pl.ui_ctx && !s_pl.ui_open && creates == destroys);
    s_pl.paused = s_pl.island_dirty = 1;
    mp_sync_island(&context, 0);
    assert(!mp_need_fg_timer());
    s_pl.ui_ctx = &page_ui;
    s_pl.ui_open = 1;
    mod_deactivate(&context);
    mod_stop(&context);
    assert(!s_pl.ui_ctx && !s_pl.ui_open && creates == destroys);
}
