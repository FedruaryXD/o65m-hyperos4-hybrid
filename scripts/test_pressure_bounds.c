#include "test_standalone_safety.h"
#include "../canopus/modules/pressure-h4-o65m/src/pressure_h4.c"

int main(void)
{
    init_page();
    assert(!render(&context, &page_ui));
    uint8_t detail[O65M_PRESSURE_DETAIL_SIZE] = {[16] = 99, [20] = 1};
    uint8_t dist[O65M_PRESSURE_DIST_SIZE] = {[10] = 4, [12] = 1, [14] = 1, [16] = 1, [18] = 1};
    assert(pressure_h4_parse_detail_file(detail, sizeof(detail)-1, &s_pr) < 0);
    assert(pressure_h4_parse_dist_file(dist, sizeof(dist)-1, &s_pr) < 0);
    assert(pressure_h4_parse_detail_file(detail, sizeof(detail), &s_pr) == 1);
    assert(pressure_h4_parse_dist_file(dist, sizeof(dist), &s_pr) == 1);
    assert(!render(&context, &page_ui));
    assert(page_ui.committed.node_count == 17 && s_pr.severe_pct == 25);
}
