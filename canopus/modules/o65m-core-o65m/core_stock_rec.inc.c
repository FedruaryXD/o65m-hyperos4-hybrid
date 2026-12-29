/*
 * core_stock_rec.inc.c — Stock Voice Recorder Screen-Off Keep-Alive Subsystem
 * Part of o65m_core (REDMI Watch 5 eSIM, FW 3.110.078)
 *
 * Root cause verified on o65m 3.110.078 (vela_ap.bin, base 0x605c0000):
 *   - Stock `com.xiaomi.miwear.recorder` (`recorder_ing`) only acquires a
 *     screen-on session (`screen_session_start`), never a PM wakelock.
 *   - `recorder_ing.on_pause` (0x60a4e5fc) releases the screen-on session
 *     without stopping mediad capture, so screen-off lets AP enter deep sleep
 *     and interrupts recording.
 *
 * Approach A (zero firmware patch):
 *   - Poll stock recorder RAM state (`0x61b8d3b0` uint8_t[3] + `0x61b8d454`
 *     active/unsaved flag) inside `o65m_core`'s existing 500 ms shared tick.
 *   - Hold a PM wakelock (`wakelock_create/acquire/release`) strictly while
 *     stock recorder is actively capturing (`cur_mode == 2`, or transitioning
 *     `expect_mode == 2` with `unsaved == 1`).
 *   - Immediately release the wakelock on pause (`mode == 3`), stop/close
 *     (`mode == 4` / `0`), switch toggle OFF, or module deactivate — zero
 *     deep-sleep penalty when idle or paused.
 *   - Display a non-intrusive Super Island confirmation pill when screen-off
 *     keep-alive engages (strictly gated on `g_mvg.screen_on`).
 */

#ifndef O65M_CORE_STOCK_REC_INC_C
#define O65M_CORE_STOCK_REC_INC_C

/* Verified o65m 3.110.078 Thumb-2 firmware PM wakelock & stock recorder RAM */
#define FW_SREC_WL_CREATE   0x60f0498du /* void *wakelock_create(const char *name) */
#define FW_SREC_WL_ACQUIRE  0x60f04ae1u /* void  wakelock_acquire(void *wl) */
#define FW_SREC_WL_RELEASE  0x60f04badu /* void  wakelock_release(void *wl) */
#define FW_SREC_STATE_ADDR  0x61b8d3b0u /* uint8_t[3]: [expect, current, busy] */
#define FW_SREC_FLAG_ADDR   0x61b8d454u /* uint32_t: 1 = active/unsaved session */

#define SREC_MODE_INIT      1u
#define SREC_MODE_START     2u
#define SREC_MODE_PAUSE     3u
#define SREC_MODE_CLOSE     4u

typedef void *(*fn_srec_wl_create_t)(const char *name);
typedef void  (*fn_srec_wl_op_t)(void *wl);

typedef struct {
    uint8_t  enabled;
    uint8_t  wl_held;
    uint8_t  last_active;
    uint8_t  reserved;
    void    *wl_handle;
    uint32_t guard_count;
} stock_rec_state_t;

static stock_rec_state_t g_stock_rec;

static void stock_rec_hold_wakelock(void)
{
    if (g_stock_rec.wl_held) return;
    if (!g_stock_rec.wl_handle) {
        g_stock_rec.wl_handle =
            ((fn_srec_wl_create_t)(uintptr_t)FW_SREC_WL_CREATE)("o65m_srec");
    }
    if (g_stock_rec.wl_handle) {
        ((fn_srec_wl_op_t)(uintptr_t)FW_SREC_WL_ACQUIRE)(g_stock_rec.wl_handle);
        g_stock_rec.wl_held = 1u;
    }
}

static void stock_rec_release_wakelock(void)
{
    if (!g_stock_rec.wl_held) return;
    if (g_stock_rec.wl_handle) {
        ((fn_srec_wl_op_t)(uintptr_t)FW_SREC_WL_RELEASE)(g_stock_rec.wl_handle);
    }
    g_stock_rec.wl_held = 0u;
}

static uint8_t stock_rec_is_capturing(void)
{
    const volatile uint8_t  *st   = (const volatile uint8_t *)(uintptr_t)FW_SREC_STATE_ADDR;
    const volatile uint32_t *flag = (const volatile uint32_t *)(uintptr_t)FW_SREC_FLAG_ADDR;
    uint8_t  expect_mode = st[0];
    uint8_t  cur_mode    = st[1];
    uint32_t unsaved     = *flag;

    if (cur_mode == SREC_MODE_START) {
        return 1u;
    }
    if (expect_mode == SREC_MODE_START && unsaved == 1u) {
        return 1u;
    }
    return 0u;
}

static void stock_rec_subsys_activate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    g_stock_rec.enabled     = 1u;
    g_stock_rec.wl_held     = 0u;
    g_stock_rec.last_active = 0u;
    g_stock_rec.guard_count = 0u;
}

static void stock_rec_subsys_deactivate(const struct canopus_context_v1 *ctx)
{
    (void)ctx;
    stock_rec_release_wakelock();
    g_stock_rec.last_active = 0u;
}

static void stock_rec_toggle_enabled(void)
{
    if (g_stock_rec.enabled) {
        g_stock_rec.enabled = 0u;
        stock_rec_release_wakelock();
        g_stock_rec.last_active = 0u;
    } else {
        g_stock_rec.enabled = 1u;
    }
}

static void stock_rec_subsys_tick(const struct canopus_context_v1 *ctx)
{
    uint8_t active;
    (void)ctx;

    if (!g_stock_rec.enabled) {
        if (g_stock_rec.wl_held) {
            stock_rec_release_wakelock();
        }
        g_stock_rec.last_active = 0u;
        return;
    }

    active = stock_rec_is_capturing();
    if (active) {
        if (!g_stock_rec.wl_held) {
            stock_rec_hold_wakelock();
            g_stock_rec.guard_count++;
            if (!g_core.sleeping && !g_core.conflict_mvg && g_mvg.status_island_enabled &&
                g_mvg.screen_on && !g_mvg.overlay_root) {
                (void)mvg_show_island(
                    "原厂录音息屏保活中",
                    "已锁定唤醒 · 息屏不断录",
                    2800u, 0xEF4444u, -1, 0u,
                    (o65m_mvg_pill_cb_t)0, (void *)0);
            }
        }
    } else {
        if (g_stock_rec.wl_held) {
            stock_rec_release_wakelock();
        }
    }
    g_stock_rec.last_active = active;
}

#endif /* O65M_CORE_STOCK_REC_INC_C */
