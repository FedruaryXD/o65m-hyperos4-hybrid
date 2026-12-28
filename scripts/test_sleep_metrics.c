#include <assert.h>
#include <string.h>
#include "sleep_parser.h"

typedef uint8_t record[O65M_SLEEP_REC_SIZE];
static void put32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}
static void set_record(record r, uint32_t day, uint32_t start, uint32_t hours, uint8_t hr,
                       uint8_t oxygen)
{
    memset(r, 0, O65M_SLEEP_REC_SIZE);
    put32(r, day);
    put32(r + 4, hours * 3600);
    put32(r + 8, start);
    put32(r + 12, start + hours * 3600);
    r[16] = hr;
    r[17] = oxygen;
}
static void check(record *r, unsigned n, unsigned hr, unsigned oxygen)
{
    struct sleep_h4_summary summary = {0};
    struct sleep_h4_history history = {0};
    assert(sleep_h4_parse_view_file(r[0], n * sizeof(record), &summary) == 1);
    assert(sleep_h4_parse_view_history(r[0], n * sizeof(record), &history) > 0);
    assert(summary.avg_hr == hr && summary.avg_spo2 == oxygen);
    assert(history.days[0].avg_hr == hr && history.days[0].avg_spo2 == oxygen);
    assert(history.avg_hr == hr && history.avg_spo2 == oxygen);
}
int main(void)
{
    record r[10];
    set_record(r[0], 20261228, 1798416000, 4, 60, 98);
    set_record(r[1], 20261228, 1798431000, 4, 80, 94);
    check(r, 2, 70, 96);
    record tmp;
    memcpy(tmp, r[0], sizeof(tmp));
    memcpy(r[0], r[1], sizeof(tmp));
    memcpy(r[1], tmp, sizeof(tmp));
    check(r, 2, 70, 96);
    set_record(r[0], 20261228, 1798416000, 1, 120, 85);
    set_record(r[1], 20261228, 1798420000, 3, 60, 98);
    set_record(r[2], 20261228, 1798431000, 6, 90, 92);
    check(r, 3, 80, 94);
    r[1][17] = r[2][17] = 0;
    check(r, 3, 80, 85);
    set_record(r[1], 20261228, 1798420000, 2, 90, 100);
    check(r, 2, 100, 95);
    for (unsigned i = 0; i < 9; i++)
        set_record(r[i], 20261201 + i, 1798400000 + i * 86400, 4, 60 + i, 98);
    set_record(r[9], 20261208, 1799022100, 4, 87, 94);
    struct sleep_h4_history history = {0};
    assert(sleep_h4_parse_view_history(r[0], sizeof(r), &history) == 7);
    assert(history.days[0].avg_hr == 68 && history.days[1].avg_hr == 77 &&
           history.days[6].avg_hr == 62);
}
