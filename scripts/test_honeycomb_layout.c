/*
 * Host unit test for core_honeycomb.inc.c (no firmware pointers, zero mocks).
 *
 * Build & run:
 *   cc -std=c99 -O2 -Wall -Wextra -Werror -DO65M_HC_HOST_TEST \
 *      -Icanopus/modules/o65m-core-o65m \
 *      scripts/test_honeycomb_layout.c -lm -o /tmp/test_honeycomb_layout && \
 *      /tmp/test_honeycomb_layout
 */

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "core_honeycomb.inc.c"

static void test_30_icon_cluster_no_overlap(void)
{
    hc_state_t st;
    uint32_t i, j;
    hc_engine_init(&st, 30u);
    st.enabled = 1u;
    hc_compute_layout(&st);

    assert(st.item_count == 30u);
    assert(st.items[0].q == 0 && st.items[0].r == 0);
    assert(fabsf(st.items[0].cx - HC_CENTER_X) < 0.01f);
    assert(fabsf(st.items[0].cy - HC_CENTER_Y) < 0.01f);
    assert(fabsf(st.items[0].scale - HC_SCALE_CENTER) < 0.001f);
    assert(st.items[0].opa == HC_OPA_CENTER);

    /* Verify exact ring distribution for 30 items: 1 + 6 + 12 + 11 */
    {
        int ring_counts[5] = {0, 0, 0, 0, 0};
        for (i = 0u; i < st.item_count; i++) {
            int q = st.items[i].q;
            int r = st.items[i].r;
            int s = -q - r;
            int ring = abs(q);
            if (abs(r) > ring) ring = abs(r);
            if (abs(s) > ring) ring = abs(s);
            assert(ring >= 0 && ring <= 3);
            ring_counts[ring]++;
        }
        assert(ring_counts[0] == 1);
        assert(ring_counts[1] == 6);
        assert(ring_counts[2] == 12);
        assert(ring_counts[3] == 11);
    }

    /* No pairwise overlap in base hex coordinates (min distance >= HC_HEX_SPACING) */
    for (i = 0u; i < st.item_count; i++) {
        for (j = i + 1u; j < st.item_count; j++) {
            float dx = st.items[i].base_x - st.items[j].base_x;
            float dy = st.items[i].base_y - st.items[j].base_y;
            float dist = sqrtf(dx * dx + dy * dy);
            assert(dist >= HC_HEX_SPACING - 0.5f);
            assert(dist >= HC_ICON_BASE_PX);
        }
    }
    printf("PASS: test_30_icon_cluster_no_overlap\n");
}

static void test_elliptical_falloff_monotonic_and_portrait(void)
{
    hc_state_t st;
    uint32_t i, j;
    hc_engine_init(&st, 30u);
    st.enabled = 1u;
    hc_compute_layout(&st);

    /* Monotonicity: larger normalized distance never has larger scale or opa */
    for (i = 0u; i < st.item_count; i++) {
        assert(st.items[i].scale >= HC_SCALE_MIN - 0.0001f);
        assert(st.items[i].scale <= HC_SCALE_CENTER + 0.0001f);
        assert(st.items[i].opa >= HC_OPA_MIN);
        assert(st.items[i].opa <= HC_OPA_CENTER);
        for (j = 0u; j < st.item_count; j++) {
            if (st.items[i].dist_n + 0.001f < st.items[j].dist_n) {
                assert(st.items[i].scale + 0.0001f >= st.items[j].scale);
                assert(st.items[i].opa >= st.items[j].opa);
            }
        }
    }

    /* Portrait preference (ry > rx): same 200px offset retains larger scale on Y than X */
    st.item_count = 2u;
    st.items[0].base_x = 200.0f; st.items[0].base_y = 0.0f;
    st.items[1].base_x = 0.0f;   st.items[1].base_y = 200.0f;
    hc_compute_layout(&st);
    assert(st.items[1].scale > st.items[0].scale);
    assert(st.items[1].dist_n < st.items[0].dist_n);
    printf("PASS: test_elliptical_falloff_monotonic_and_portrait\n");
}

static void test_edge_rebound_convergence(void)
{
    hc_state_t st;
    int ticks;
    int active = 1;
    hc_engine_init(&st, 30u);
    st.enabled = 1u;
    hc_compute_layout(&st);

    /* Drag far beyond right/bottom cluster boundary and fling outward */
    hc_on_drag_start(&st, 216.0f, 257.0f);
    hc_on_drag_move(&st, 1500.0f, 1500.0f);
    hc_on_drag_end(&st, 2400.0f, 2400.0f);

    for (ticks = 0; ticks < 400 && active; ticks++) {
        active = hc_step(&st, 0.016f);
    }

    assert(active == 0);
    assert(fabsf(st.spring_pan_x.value) <= st.bound_max_x + 0.5f);
    assert(fabsf(st.spring_pan_y.value) <= st.bound_max_y + 0.5f);
    assert(fabsf(st.spring_pan_x.value - st.spring_pan_x.target) < 0.05f);
    assert(fabsf(st.spring_pan_y.value - st.spring_pan_y.target) < 0.05f);
    printf("PASS: test_edge_rebound_convergence (settled in %d ticks)\n", ticks);
}

static void test_zoom_bounds_and_haptic_detent(void)
{
    hc_state_t st;
    int ticks;
    hc_engine_init(&st, 30u);
    st.enabled = 1u;
    st.pending_haptic_tick = 0u;

    /* Clamp above max */
    hc_set_zoom(&st, 3.0f);
    assert(fabsf(st.spring_zoom.target - HC_ZOOM_MAX) < 0.0001f);
    assert(st.pending_haptic_tick == 1u);

    /* Clamp below min */
    st.pending_haptic_tick = 0u;
    hc_set_zoom(&st, 0.1f);
    assert(fabsf(st.spring_zoom.target - HC_ZOOM_MIN) < 0.0001f);
    assert(st.pending_haptic_tick == 1u);

    /* Crown delta steps smoothly inside bounds */
    st.pending_haptic_tick = 0u;
    hc_on_crown_delta(&st, 5);
    assert(st.spring_zoom.target >= HC_ZOOM_MIN && st.spring_zoom.target <= HC_ZOOM_MAX);
    assert(st.pending_haptic_tick == 1u);

    for (ticks = 0; ticks < 200; ticks++) {
        if (!hc_step(&st, 0.016f)) break;
    }
    assert(fabsf(st.spring_zoom.value - st.spring_zoom.target) < 0.01f);
    printf("PASS: test_zoom_bounds_and_haptic_detent\n");
}

static void test_disabled_zero_side_effects(void)
{
    hc_state_t st;
    hc_engine_init(&st, 30u);
    st.enabled = 0u;
    hc_compute_layout(&st);
    st.animating = 0u;

    hc_on_drag_start(&st, 100.0f, 100.0f);
    hc_on_drag_move(&st, 300.0f, 300.0f);
    hc_on_drag_end(&st, 1000.0f, 1000.0f);
    hc_set_zoom(&st, 1.3f);
    hc_on_crown_delta(&st, -3);

    assert(st.dragging == 0u);
    assert(st.animating == 0u);
    assert(st.pending_haptic_tick == 0u);
    assert(st.spring_pan_x.value == 0.0f && st.spring_pan_x.target == 0.0f);
    assert(st.spring_pan_y.value == 0.0f && st.spring_pan_y.target == 0.0f);
    assert(fabsf(st.spring_zoom.value - HC_ZOOM_DEFAULT) < 0.0001f);
    assert(hc_step(&st, 0.016f) == 0);
    printf("PASS: test_disabled_zero_side_effects\n");
}

int main(void)
{
    test_30_icon_cluster_no_overlap();
    test_elliptical_falloff_monotonic_and_portrait();
    test_edge_rebound_convergence();
    test_zoom_bounds_and_haptic_detent();
    test_disabled_zero_side_effects();
    printf("ALL HONEYCOMB TESTS PASSED\n");
    return 0;
}
