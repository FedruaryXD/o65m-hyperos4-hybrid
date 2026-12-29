#ifndef SLEEP_H4_PARSER_H
#define SLEEP_H4_PARSER_H

#include <stdint.h>

/*
 * o65m (REDMI Watch 5 eSIM 3.110.078) stock & legacy sleep + HRV layouts
 * Verified from vela_ap.bin (long_cont_content_create @ 0x609dae34,
 * is_long_sleep @ 0x608fc224) & hrv_daemon.c:
 *
 *   - /data/fitness/view/sleep/view_sleep_v1: 28-byte (0x1c) records
 *       +0x00 u32 date_yyyymmdd
 *       +0x04 u32 valid_sleep_time (SECONDS; > 10799s [>=180m] = long sleep,
 *                                   <= 10799s = daytime nap / short sleep;
 *                                   legacy fallback: stop_ts - start_ts if 0)
 *       +0x08 u32 start_ts (UTC seconds)
 *       +0x0c u32 stop_ts  (UTC seconds)
 *       +0x10 u8  ave_heart_rate   (bpm; 0 if unavailable)
 *       +0x11 u8  ave_blood_oxygen (SpO2 %; 0 if unavailable)
 *       +0x13 i8  tzoff            (timezone in 15-min units, e.g. +32 = UTC+8)
 *
 *   - /data/fitness/view/sleep/<YYYYMMDD>_stage_for_ui: 0x5b8-byte block
 *       +0x000..+0x59f: up to 120 x 12-byte stage entries
 *           +0x00 u8  stage (0=Awake, 1=Light, 2=Deep, 3=REM)
 *           +0x04 u32 start_ts
 *           +0x08 u32 end_ts
 *       +0x5a0 u32 stage_count (<= 120)
 *       +0x5a4 u16 total_slp_dur (minutes)
 *       +0x5a6 u8  wk_cnt
 *       +0x5a7 u8  has_stage
 *       +0x5a8 u64 in_slp
 *       +0x5b0 u64 out_slp
 *
 *   - /data/hrv/hrv_live.json, /data/hrv/hrv_history.jsonl
 *     (legacy fallback: /data/quickapp/files/com.hrv.o65m/)
 */

#define O65M_SLEEP_REC_SIZE         28u
#define O65M_SLEEP_LONG_MIN_SEC     10800u /* > 10799s (0x2a2f) = 3h main sleep */
#define O65M_SLEEP_STAGE_MAX        120u
#define O65M_SLEEP_STAGE_STRIDE     12u
#define O65M_SLEEP_STAGE_BLK_SIZE   0x5b8u
#define SLEEP_H4_TIMELINE_MAX       48u
#define SLEEP_H4_NAP_MAX            6u
#define SLEEP_H4_RECENT_MAX         5u
#define SLEEP_H4_HISTORY_MAX        7u
#define SLEEP_H4_WINDOW_PAD_SEC     900u    /* +/- 15 min tolerance around official sleep window */
#define SLEEP_H4_CLUSTER_GAP_SEC    21600u  /* 6h gap separates distinct overnight sleep clusters */

struct sleep_h4_nap_item {
    uint32_t start_ts_local;
    uint32_t end_ts_local;
    uint16_t dur_min;
    uint8_t  avg_hr;
    uint8_t  avg_spo2;
};

struct sleep_h4_stage_seg {
    uint8_t  stage;          /* 0=Awake, 1=Light, 2=Deep, 3=REM */
    uint16_t start_permille; /* 0..1000 normalized across sleep window */
    uint16_t end_permille;   /* 0..1000 normalized across sleep window */
};

struct sleep_h4_day_item {
    uint32_t date_yyyymmdd;
    uint32_t total_min;      /* main long sleep minutes */
    uint16_t nap_min;        /* daytime nap minutes */
    uint32_t start_ts_local;
    uint32_t end_ts_local;
    uint8_t  avg_hr;
    uint8_t  avg_spo2;
    uint8_t  score;          /* OS4 sleep score 0..100 */
    uint8_t  animal;
    uint8_t  segment_count;
    uint8_t  nap_count;
};

struct sleep_h4_history {
    uint8_t  count;
    uint32_t avg_min;
    uint8_t  avg_score;
    uint8_t  avg_hr;
    uint8_t  avg_spo2;
    struct sleep_h4_day_item days[SLEEP_H4_HISTORY_MAX]; /* newest first */
};

enum sleep_h4_animal {
    SLEEP_ANIMAL_NONE = 0,
    SLEEP_ANIMAL_KOALA,
    SLEEP_ANIMAL_SHEEP,
    SLEEP_ANIMAL_PENGUIN,
    SLEEP_ANIMAL_SHARK,
    SLEEP_ANIMAL_BEAR,
    SLEEP_ANIMAL_OWL,
};

struct sleep_h4_summary {
    uint8_t  has_data;
    uint8_t  has_stages;
    uint8_t  wake_count;
    uint8_t  animal;
    uint8_t  sleep_score;    /* HyperOS 4 weighted sleep score 0..100 */
    uint8_t  avg_hr;         /* stock ave_heart_rate (bpm) */
    uint8_t  avg_spo2;       /* stock ave_blood_oxygen (%) */
    uint8_t  nap_count;
    uint16_t nap_total_min;
    uint32_t date_yyyymmdd;
    uint32_t total_min;      /* main long sleep duration (minutes) */
    uint32_t start_ts_local;
    uint32_t end_ts_local;
    uint32_t start_ts_utc;
    uint32_t end_ts_utc;
    int32_t  tz_sec;
    uint32_t deep_min;
    uint32_t light_min;
    uint32_t rem_min;
    uint32_t awake_min;
    uint8_t  deep_pct;
    uint8_t  light_pct;
    uint8_t  rem_pct;
    uint8_t  efficiency_pct;
    uint8_t  segment_count;
    struct sleep_h4_nap_item naps[SLEEP_H4_NAP_MAX];
    uint8_t  timeline_count;
    struct sleep_h4_stage_seg timeline[SLEEP_H4_TIMELINE_MAX];
};

struct sleep_h4_hrv {
    uint8_t  valid;
    uint8_t  running;
    uint8_t  is_sleeping;
    uint8_t  sync_ok;
    uint32_t rmssd;
    uint32_t sdnn;
    uint32_t hr;
    uint32_t score;
    uint32_t sec;
    uint32_t beats;
    uint32_t pairs;
    uint32_t mode;
    uint32_t sync_ts;
    uint32_t ts;
    char     status[24];
};

struct sleep_h4_recent_item {
    uint32_t ts;
    uint16_t rmssd;
    uint16_t bpm;
    uint8_t  is_sleep;
    uint8_t  is_manual;
};

struct sleep_h4_night_hrv {
    /* Query parameters */
    uint32_t win_start_utc;
    uint32_t win_end_utc;
    uint32_t sync_cursor_ts;

    /* Primary window accumulators */
    uint32_t win_count;
    uint32_t win_rmssd_sum;
    uint32_t win_sdnn_sum;
    uint32_t win_sdnn_cnt;
    uint32_t win_bpm_sum;
    uint32_t win_bpm_cnt;
    uint32_t win_min_rmssd;
    uint32_t win_max_rmssd;
    uint32_t win_min_bpm;

    /* Fallback overnight slp==1 cluster accumulators */
    uint32_t cl_last_ts;
    uint32_t cl_count;
    uint32_t cl_rmssd_sum;
    uint32_t cl_sdnn_sum;
    uint32_t cl_sdnn_cnt;
    uint32_t cl_bpm_sum;
    uint32_t cl_bpm_cnt;
    uint32_t cl_min_rmssd;
    uint32_t cl_max_rmssd;
    uint32_t cl_min_bpm;

    /* Overall history summary */
    uint32_t total_records;
    uint32_t unsynced_records;
    uint32_t latest_ts;
    uint32_t latest_rmssd;
    uint32_t latest_sdnn;
    uint32_t latest_bpm;

    /* Rolling buffer of most recent records (newest at index 0 after finish) */
    struct sleep_h4_recent_item recent[SLEEP_H4_RECENT_MAX];
    uint32_t recent_count;

    /* Finalized nocturnal HRV outputs */
    uint8_t  has_night;
    uint8_t  used_fallback_cluster;
    uint32_t sample_count;
    uint32_t avg_rmssd;
    uint32_t min_rmssd;
    uint32_t max_rmssd;
    uint32_t avg_sdnn;
    uint32_t avg_bpm;
    uint32_t min_bpm;
    uint32_t recovery_score;
};

static inline uint16_t sleep_rd_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t sleep_rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0]
        | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16)
        | ((uint32_t)p[3] << 24);
}

static inline uint32_t sleep_h4_hrv_score(uint32_t rmssd)
{
    if (rmssd == 0u) return 0u;
    if (rmssd <= 15u) return 25u;
    if (rmssd <= 40u) return 25u + ((rmssd - 15u) * 40u) / 25u;
    if (rmssd <= 80u) return 65u + ((rmssd - 40u) * 28u) / 40u;
    {
        uint32_t bonus = (rmssd - 80u) / 8u;
        if (bonus > 7u) bonus = 7u;
        return 93u + bonus;
    }
}

static inline uint8_t sleep_classify_animal(uint32_t total_min, uint32_t start_ts_local)
{
    uint32_t start_hour = (start_ts_local % 86400u) / 3600u;
    if (total_min == 0u) return SLEEP_ANIMAL_NONE;
    if (total_min >= 480u && (start_hour >= 21u && start_hour <= 23u)) return SLEEP_ANIMAL_KOALA;
    if (total_min >= 420u && (start_hour >= 22u || start_hour == 0u)) return SLEEP_ANIMAL_SHEEP;
    if (start_hour >= 1u && start_hour <= 5u) return SLEEP_ANIMAL_OWL;
    if (total_min < 330u) return SLEEP_ANIMAL_SHARK;
    if (total_min >= 540u) return SLEEP_ANIMAL_BEAR;
    return SLEEP_ANIMAL_PENGUIN;
}

/*
 * HyperOS 4 weighted Sleep Score (0..100):
 *   - Duration (45 pts): optimal 7h..9h (420..540m)
 *   - Continuity & Efficiency (25 pts): efficiency_pct + wake_count penalty
 *   - Stage Architecture (20 pts): Deep 20..35% (10) + REM 18..28% (10)
 *   - Physiology / Recovery (10 pts): nocturnal HRV or resting HR + SpO2
 */
static inline uint8_t sleep_h4_compute_score(const struct sleep_h4_summary *s,
                                             const struct sleep_h4_night_hrv *nh)
{
    uint32_t dur_pts = 0u;
    uint32_t cont_pts = 0u;
    uint32_t arch_pts = 0u;
    uint32_t phys_pts = 0u;
    uint32_t total;

    if (s == 0 || !s->has_data || s->total_min == 0u) return 0u;

    /* 1. Duration (45 pts) */
    if (s->total_min >= 420u && s->total_min <= 540u) {
        dur_pts = 45u;
    } else if (s->total_min < 420u) {
        if (s->total_min <= 180u) {
            dur_pts = 12u;
        } else {
            dur_pts = 12u + ((s->total_min - 180u) * 33u) / 240u;
        }
    } else {
        uint32_t over = s->total_min - 540u;
        dur_pts = over >= 180u ? 32u : (45u - (over * 13u) / 180u);
    }

    /* 2. Continuity & Efficiency (25 pts) */
    if (s->has_stages && s->efficiency_pct > 0u) {
        if (s->efficiency_pct >= 92u) {
            cont_pts = 25u;
        } else if (s->efficiency_pct <= 60u) {
            cont_pts = 8u;
        } else {
            cont_pts = 8u + (((uint32_t)s->efficiency_pct - 60u) * 17u) / 32u;
        }
        if (s->wake_count > 2u) {
            uint32_t pen = ((uint32_t)s->wake_count - 2u) * 2u;
            if (pen > 8u) pen = 8u;
            cont_pts = (cont_pts > pen) ? (cont_pts - pen) : 4u;
        }
    } else {
        cont_pts = 20u;
    }

    /* 3. Stage Architecture (20 pts) */
    if (s->has_stages) {
        uint32_t dp = 0u;
        uint32_t rp = 0u;
        if (s->deep_pct >= 20u && s->deep_pct <= 35u) {
            dp = 10u;
        } else if (s->deep_pct < 20u) {
            dp = ((uint32_t)s->deep_pct * 10u) / 20u;
        } else {
            uint32_t ex = (uint32_t)s->deep_pct - 35u;
            dp = ex >= 20u ? 6u : (10u - (ex * 4u) / 20u);
        }
        if (s->rem_pct >= 18u && s->rem_pct <= 28u) {
            rp = 10u;
        } else if (s->rem_pct < 18u) {
            rp = ((uint32_t)s->rem_pct * 10u) / 18u;
        } else {
            uint32_t ex = (uint32_t)s->rem_pct - 28u;
            rp = ex >= 20u ? 6u : (10u - (ex * 4u) / 20u);
        }
        arch_pts = dp + rp;
    } else {
        arch_pts = 14u;
    }

    /* 4. Physiology / Recovery (10 pts) */
    if (nh != 0 && nh->has_night && nh->recovery_score > 0u) {
        phys_pts = (nh->recovery_score + 5u) / 10u;
        if (phys_pts > 10u) phys_pts = 10u;
    } else {
        uint32_t hr_p = 4u;
        uint32_t sp_p = 4u;
        if (s->avg_hr >= 45u && s->avg_hr <= 72u) hr_p = 5u;
        else if (s->avg_hr > 72u && s->avg_hr <= 85u) hr_p = 3u;
        else if (s->avg_hr > 0u) hr_p = 2u;
        if (s->avg_spo2 >= 95u) sp_p = 5u;
        else if (s->avg_spo2 >= 92u) sp_p = 3u;
        else if (s->avg_spo2 > 0u) sp_p = 1u;
        phys_pts = hr_p + sp_p;
    }

    total = dur_pts + cont_pts + arch_pts + phys_pts;
    if (total < 20u) total = 20u;
    if (total > 100u) total = 100u;
    return (uint8_t)total;
}

static inline int sleep_rec_extract(const uint8_t *rec,
                                    uint32_t *date_out,
                                    uint32_t *dur_sec_out,
                                    uint32_t *start_utc_out,
                                    uint32_t *stop_utc_out,
                                    int32_t  *tz_sec_out,
                                    uint8_t  *hr_out,
                                    uint8_t  *spo2_out)
{
    uint32_t date = sleep_rd_u32(rec + 0x00);
    uint32_t valid_sec = sleep_rd_u32(rec + 0x04);
    uint32_t start_ts = sleep_rd_u32(rec + 0x08);
    uint32_t stop_ts = sleep_rd_u32(rec + 0x0c);
    uint8_t  ave_hr = rec[0x10];
    uint8_t  ave_spo2 = rec[0x11];
    int8_t   tz_15m = (int8_t)rec[0x13];
    uint32_t span_sec;
    uint32_t dur_sec;
    int32_t  tz_sec;

    if (date < 20200101u || date > 20991231u) return 0;
    if (stop_ts <= start_ts) return 0;
    span_sec = stop_ts - start_ts;
    if (span_sec > 86400u || span_sec < 60u) return 0;

    /*
     * Stock o65m stores valid_sleep_time in SECONDS at +0x04.
     * Legacy fallback: if +0x04 is 0 or out of range, use stop_ts - start_ts.
     */
    if (valid_sec > 0u && valid_sec <= 86400u) {
        dur_sec = valid_sec;
    } else {
        dur_sec = span_sec;
    }

    if (tz_15m >= -48 && tz_15m <= 56) {
        tz_sec = (int32_t)tz_15m * 900;
    } else {
        tz_sec = 28800; /* default UTC+8 */
    }

    if (ave_hr < 30u || ave_hr > 200u) ave_hr = 0u;
    if (ave_spo2 < 70u || ave_spo2 > 100u) ave_spo2 = 0u;

    *date_out = date;
    *dur_sec_out = dur_sec;
    *start_utc_out = start_ts;
    *stop_utc_out = stop_ts;
    *tz_sec_out = tz_sec;
    *hr_out = ave_hr;
    *spo2_out = ave_spo2;
    return 1;
}

/* Prefer main sleep independently for each metric. When all main segments
 * lack the metric, aggregate naps instead. Only round after accumulation. */
struct sleep_weighted_metric {
    uint32_t sum;
    uint32_t minutes;
    uint8_t main_only;
};

struct sleep_daily_metrics {
    struct sleep_weighted_metric hr;
    struct sleep_weighted_metric spo2;
};

static inline void sleep_metric_add(struct sleep_weighted_metric *m,
                                    uint8_t value, uint32_t minutes, int main)
{
    if (!value || (!main && m->main_only)) return;
    if (main && !m->main_only) {
        m->main_only = 1u;
        m->sum = m->minutes = 0u;
    }
    m->sum += value * minutes;
    m->minutes += minutes;
}

static inline uint8_t sleep_metric_mean(const struct sleep_weighted_metric *m)
{
    return m->minutes ? (uint8_t)((m->sum + m->minutes / 2u) / m->minutes) : 0u;
}

static inline void sleep_daily_add(struct sleep_daily_metrics *m, uint8_t hr,
                                   uint8_t spo2, uint32_t minutes, int main)
{
    sleep_metric_add(&m->hr, hr, minutes, main);
    sleep_metric_add(&m->spo2, spo2, minutes, main);
}

static inline int sleep_h4_parse_view_file(const uint8_t *buf, uint32_t len,
                                           struct sleep_h4_summary *out)
{
    uint32_t count;
    uint32_t latest_date = 0u;
    uint32_t i;
    struct sleep_daily_metrics metrics = {0};

    if (buf == 0 || out == 0 || len < O65M_SLEEP_REC_SIZE) {
        return -1;
    }

    out->has_data = 0u;
    out->has_stages = 0u;
    out->wake_count = 0u;
    out->animal = SLEEP_ANIMAL_NONE;
    out->sleep_score = 0u;
    out->avg_hr = 0u;
    out->avg_spo2 = 0u;
    out->nap_count = 0u;
    out->nap_total_min = 0u;
    out->date_yyyymmdd = 0u;
    out->total_min = 0u;
    out->start_ts_local = 0u;
    out->end_ts_local = 0u;
    out->start_ts_utc = 0u;
    out->end_ts_utc = 0u;
    out->tz_sec = 28800; /* default UTC+8 */
    out->deep_min = 0u;
    out->light_min = 0u;
    out->rem_min = 0u;
    out->awake_min = 0u;
    out->deep_pct = 0u;
    out->light_pct = 0u;
    out->rem_pct = 0u;
    out->efficiency_pct = 0u;
    out->segment_count = 0u;
    out->timeline_count = 0u;

    count = len / O65M_SLEEP_REC_SIZE;
    for (i = 0u; i < count; i++) {
        uint32_t date, dur_sec, start_ts, stop_ts;
        int32_t tz_sec;
        uint8_t hr, spo2;
        if (!sleep_rec_extract(buf + i * O65M_SLEEP_REC_SIZE,
                               &date, &dur_sec, &start_ts, &stop_ts,
                               &tz_sec, &hr, &spo2)) {
            continue;
        }
        if (date > latest_date) {
            latest_date = date;
        }
    }

    if (latest_date == 0u) {
        return 0;
    }

    for (i = 0u; i < count; i++) {
        uint32_t date, dur_sec, start_ts, stop_ts;
        int32_t tz_sec;
        uint8_t hr, spo2;
        uint32_t dur_min;
        uint32_t s_loc;
        uint32_t e_loc;

        if (!sleep_rec_extract(buf + i * O65M_SLEEP_REC_SIZE,
                               &date, &dur_sec, &start_ts, &stop_ts,
                               &tz_sec, &hr, &spo2)) {
            continue;
        }
        if (date != latest_date) continue;

        dur_min = (dur_sec + 30u) / 60u;
        if (dur_min == 0u) dur_min = 1u;
        s_loc = (uint32_t)((int64_t)start_ts + (int64_t)tz_sec);
        e_loc = (uint32_t)((int64_t)stop_ts + (int64_t)tz_sec);
        out->tz_sec = tz_sec;
        sleep_daily_add(&metrics, hr, spo2, dur_min, dur_sec >= O65M_SLEEP_LONG_MIN_SEC);

        if (dur_sec >= O65M_SLEEP_LONG_MIN_SEC) {
            /* Main long sleep (>= 3h, matching stock is_long_sleep @ 0x608fc224) */
            out->total_min += dur_min;
            if (out->segment_count == 0u || s_loc < out->start_ts_local) {
                out->start_ts_local = s_loc;
            }
            if (out->segment_count == 0u || e_loc > out->end_ts_local) {
                out->end_ts_local = e_loc;
            }
            if (out->segment_count == 0u || start_ts < out->start_ts_utc) {
                out->start_ts_utc = start_ts;
            }
            if (out->segment_count == 0u || stop_ts > out->end_ts_utc) {
                out->end_ts_utc = stop_ts;
            }
            if (out->segment_count < 255u) {
                out->segment_count++;
            }
        } else {
            /* Daytime nap / short sleep (< 3h) */
            if (out->nap_count < SLEEP_H4_NAP_MAX) {
                struct sleep_h4_nap_item *np = &out->naps[out->nap_count++];
                np->start_ts_local = s_loc;
                np->end_ts_local = e_loc;
                np->dur_min = (uint16_t)(dur_min > 65535u ? 65535u : dur_min);
                np->avg_hr = hr;
                np->avg_spo2 = spo2;
            }
            out->nap_total_min = (uint16_t)(out->nap_total_min + dur_min);
        }
    }

    out->avg_hr = sleep_metric_mean(&metrics.hr);
    out->avg_spo2 = sleep_metric_mean(&metrics.spo2);

    if (out->segment_count > 0u && out->total_min > 0u) {
        out->has_data = 1u;
        out->date_yyyymmdd = latest_date;
        out->animal = sleep_classify_animal(out->total_min, out->start_ts_local);
        out->sleep_score = sleep_h4_compute_score(out, 0);
        return 1;
    }
    if (out->nap_count > 0u && out->nap_total_min > 0u) {
        out->has_data = 1u;
        out->date_yyyymmdd = latest_date;
        return 1;
    }
    return 0;
}

static inline uint16_t sleep_scale_permille_u32(uint32_t num, uint32_t den)
{
    uint32_t res;
    if (den == 0u || num == 0u) return 0u;
    if (num >= den) return 1000u;
    if (den <= 4000000u) {
        res = (num * 1000u) / den;
    } else {
        uint32_t nd = num >> 10;
        uint32_t dd = den >> 10;
        res = (dd > 0u) ? ((nd * 1000u) / dd) : 0u;
    }
    return (uint16_t)(res > 1000u ? 1000u : res);
}

static inline int sleep_h4_parse_stage_file(const uint8_t *buf, uint32_t len,
                                            struct sleep_h4_summary *out)
{
    uint32_t stage_cnt;
    uint32_t deep_sec = 0u;
    uint32_t light_sec = 0u;
    uint32_t rem_sec = 0u;
    uint32_t awake_sec = 0u;
    uint32_t sleep_sec_total;
    uint32_t bed_sec_total;
    uint32_t t_min = 0xFFFFFFFFu;
    uint32_t t_max = 0u;
    uint32_t i;

    if (buf == 0 || out == 0 || len < O65M_SLEEP_STAGE_BLK_SIZE) {
        return -1;
    }

    stage_cnt = sleep_rd_u32(buf + 0x5a0);
    if (stage_cnt > O65M_SLEEP_STAGE_MAX) {
        stage_cnt = O65M_SLEEP_STAGE_MAX;
    }

    for (i = 0u; i < stage_cnt; i++) {
        const uint8_t *ent = buf + i * O65M_SLEEP_STAGE_STRIDE;
        uint8_t st = ent[0];
        uint32_t s_ts = sleep_rd_u32(ent + 4);
        uint32_t e_ts = sleep_rd_u32(ent + 8);
        uint32_t delta;
        if (e_ts <= s_ts) continue;
        delta = e_ts - s_ts;
        if (delta > 86400u) continue;
        if (s_ts < t_min) t_min = s_ts;
        if (e_ts > t_max) t_max = e_ts;
        switch (st) {
        case 0u: awake_sec += delta; break;
        case 1u: light_sec += delta; break;
        case 2u: deep_sec  += delta; break;
        case 3u: rem_sec   += delta; break;
        default: break;
        }
    }

    /* Extract normalized hypnogram timeline segments for OS4 animation */
    out->timeline_count = 0u;
    if (t_max > t_min && t_min != 0xFFFFFFFFu) {
        uint32_t span = t_max - t_min;
        for (i = 0u; i < stage_cnt; i++) {
            const uint8_t *ent = buf + i * O65M_SLEEP_STAGE_STRIDE;
            uint8_t st = ent[0];
            uint32_t s_ts = sleep_rd_u32(ent + 4);
            uint32_t e_ts = sleep_rd_u32(ent + 8);
            uint16_t sp;
            uint16_t ep;
            if (st > 3u || e_ts <= s_ts || (e_ts - s_ts) > 86400u) continue;
            sp = sleep_scale_permille_u32(s_ts - t_min, span);
            ep = sleep_scale_permille_u32(e_ts - t_min, span);
            if (ep <= sp) ep = (uint16_t)(sp + 1u);
            if (ep > 1000u) ep = 1000u;

            /* Coalesce adjacent identical stages to keep timeline compact */
            if (out->timeline_count > 0u &&
                out->timeline[out->timeline_count - 1u].stage == st &&
                sp <= out->timeline[out->timeline_count - 1u].end_permille + 4u) {
                if (ep > out->timeline[out->timeline_count - 1u].end_permille) {
                    out->timeline[out->timeline_count - 1u].end_permille = ep;
                }
            } else if (out->timeline_count < SLEEP_H4_TIMELINE_MAX) {
                struct sleep_h4_stage_seg *seg = &out->timeline[out->timeline_count++];
                seg->stage = st;
                seg->start_permille = sp;
                seg->end_permille = ep;
            }
        }
    }

    out->deep_min  = (deep_sec + 30u) / 60u;
    out->light_min = (light_sec + 30u) / 60u;
    out->rem_min   = (rem_sec + 30u) / 60u;
    out->awake_min = (awake_sec + 30u) / 60u;
    out->wake_count = buf[0x5a6];

    sleep_sec_total = deep_sec + light_sec + rem_sec;
    bed_sec_total = sleep_sec_total + awake_sec;
    if (sleep_sec_total > 0u) {
        out->deep_pct  = (uint8_t)((deep_sec * 100u + sleep_sec_total / 2u) / sleep_sec_total);
        out->rem_pct   = (uint8_t)((rem_sec * 100u + sleep_sec_total / 2u) / sleep_sec_total);
        if ((uint32_t)out->deep_pct + (uint32_t)out->rem_pct <= 100u) {
            out->light_pct = (uint8_t)(100u - out->deep_pct - out->rem_pct);
        } else {
            out->light_pct = 0u;
        }
        if (bed_sec_total > 0u) {
            uint32_t eff = (sleep_sec_total * 100u + bed_sec_total / 2u) / bed_sec_total;
            out->efficiency_pct = (uint8_t)(eff > 100u ? 100u : eff);
        }
        out->has_stages = 1u;
        if (out->total_min == 0u) {
            uint16_t total_dur = sleep_rd_u16(buf + 0x5a4);
            out->total_min = total_dur > 0u ? (uint32_t)total_dur : (sleep_sec_total / 60u);
            out->has_data = 1u;
            if (out->start_ts_utc == 0u && t_min != 0xFFFFFFFFu && t_max > t_min) {
                out->start_ts_utc = t_min;
                out->end_ts_utc = t_max;
                out->start_ts_local = (uint32_t)((int64_t)t_min + (int64_t)out->tz_sec);
                out->end_ts_local = (uint32_t)((int64_t)t_max + (int64_t)out->tz_sec);
            }
            if (out->animal == SLEEP_ANIMAL_NONE) {
                out->animal = sleep_classify_animal(out->total_min, out->start_ts_local);
            }
        }
        out->sleep_score = sleep_h4_compute_score(out, 0);
        return 1;
    }
    return 0;
}

static inline int sleep_h4_json_find_u32(const char *json, uint32_t len,
                                         const char *key, uint32_t *out_val)
{
    uint32_t klen = 0u;
    uint32_t i;
    while (key[klen] != '\0') klen++;
    if (klen == 0u || len <= klen + 2u) return 0;

    for (i = 0u; i + klen + 2u < len; i++) {
        uint32_t j = 0u;
        if (json[i] != '"') continue;
        while (j < klen && json[i + 1u + j] == key[j]) j++;
        if (j == klen && json[i + 1u + klen] == '"') {
            uint32_t p = i + 2u + klen;
            uint32_t val = 0u;
            int found_digit = 0;
            while (p < len && (json[p] == ' ' || json[p] == ':' || json[p] == '\t')) p++;
            if (p < len && json[p] == '-') return 0;
            while (p < len && json[p] >= '0' && json[p] <= '9') {
                val = val * 10u + (uint32_t)(json[p] - '0');
                found_digit = 1;
                p++;
            }
            if (found_digit && p + 1u < len && json[p] == '.' &&
                json[p + 1u] >= '5' && json[p + 1u] <= '9') {
                val++;
            }
            if (found_digit) {
                *out_val = val;
                return 1;
            }
        }
    }
    return 0;
}

static inline int sleep_h4_json_find_str(const char *json, uint32_t len,
                                         const char *key, char *out_buf, uint32_t out_cap)
{
    uint32_t klen = 0u;
    uint32_t i;
    if (out_buf == 0 || out_cap == 0u) return 0;
    out_buf[0] = '\0';
    while (key[klen] != '\0') klen++;
    if (klen == 0u || len <= klen + 3u) return 0;

    for (i = 0u; i + klen + 3u < len; i++) {
        uint32_t j = 0u;
        if (json[i] != '"') continue;
        while (j < klen && json[i + 1u + j] == key[j]) j++;
        if (j == klen && json[i + 1u + klen] == '"') {
            uint32_t p = i + 2u + klen;
            uint32_t w = 0u;
            while (p < len && (json[p] == ' ' || json[p] == ':' || json[p] == '\t')) p++;
            if (p >= len || json[p] != '"') return 0;
            p++;
            while (p < len && json[p] != '"') {
                if (w + 1u < out_cap) out_buf[w++] = json[p];
                p++;
            }
            out_buf[w] = '\0';
            return 1;
        }
    }
    return 0;
}

static inline int sleep_h4_parse_hrv_json(const char *json, uint32_t len,
                                          struct sleep_h4_hrv *out)
{
    uint32_t rmssd = 0u, sdnn = 0u, hr = 0u, score = 0u;
    uint32_t run = 0u, sec = 0u, beats = 0u, pairs = 0u, slp = 0u;
    uint32_t mode = 1u, sync_ok = 0u, sync_ts = 0u, ts = 0u;
    int got_rmssd;

    if (json == 0 || out == 0 || len < 8u) return 0;
    out->valid = 0u;
    out->running = 0u;
    out->is_sleeping = 0u;
    out->sync_ok = 0u;
    out->rmssd = 0u;
    out->sdnn = 0u;
    out->hr = 0u;
    out->score = 0u;
    out->sec = 0u;
    out->beats = 0u;
    out->pairs = 0u;
    out->mode = 1u;
    out->sync_ts = 0u;
    out->ts = 0u;
    out->status[0] = '\0';

    (void)sleep_h4_json_find_str(json, len, "st", out->status, sizeof(out->status));
    if (sleep_h4_json_find_u32(json, len, "run", &run)) out->running = (uint8_t)(run != 0u);
    (void)sleep_h4_json_find_u32(json, len, "sec", &sec);
    (void)sleep_h4_json_find_u32(json, len, "beats", &beats);
    (void)sleep_h4_json_find_u32(json, len, "pairs", &pairs);
    if (sleep_h4_json_find_u32(json, len, "slp", &slp)) out->is_sleeping = (uint8_t)(slp != 0u);
    (void)sleep_h4_json_find_u32(json, len, "mode", &mode);
    if (sleep_h4_json_find_u32(json, len, "sync_ok", &sync_ok)) out->sync_ok = (uint8_t)(sync_ok != 0u);
    (void)sleep_h4_json_find_u32(json, len, "sync_ts", &sync_ts);
    (void)sleep_h4_json_find_u32(json, len, "ts", &ts);

    out->sec = sec;
    out->beats = beats;
    out->pairs = pairs;
    out->mode = mode;
    out->sync_ts = sync_ts;
    out->ts = ts;

    got_rmssd = sleep_h4_json_find_u32(json, len, "rmssd", &rmssd);
    (void)sleep_h4_json_find_u32(json, len, "sdnn", &sdnn);
    if (!sleep_h4_json_find_u32(json, len, "bpm", &hr)) {
        (void)sleep_h4_json_find_u32(json, len, "hr", &hr);
    }
    if (!sleep_h4_json_find_u32(json, len, "score", &score) && got_rmssd && rmssd > 0u) {
        score = sleep_h4_hrv_score(rmssd);
    }

    if (got_rmssd && rmssd > 0u) {
        out->valid = 1u;
        out->rmssd = rmssd;
        out->sdnn = sdnn;
        out->hr = hr;
        out->score = score;
        return 1;
    }
    return 0;
}

static inline void sleep_h4_night_hrv_init(struct sleep_h4_night_hrv *nh,
                                           uint32_t win_start_utc,
                                           uint32_t win_end_utc,
                                           uint32_t sync_cursor_ts)
{
    uint32_t i;
    if (nh == 0) return;
    nh->win_start_utc = win_start_utc;
    nh->win_end_utc = win_end_utc;
    nh->sync_cursor_ts = sync_cursor_ts;

    nh->win_count = 0u;
    nh->win_rmssd_sum = 0u;
    nh->win_sdnn_sum = 0u;
    nh->win_sdnn_cnt = 0u;
    nh->win_bpm_sum = 0u;
    nh->win_bpm_cnt = 0u;
    nh->win_min_rmssd = 0xFFFFFFFFu;
    nh->win_max_rmssd = 0u;
    nh->win_min_bpm = 0xFFFFFFFFu;

    nh->cl_last_ts = 0u;
    nh->cl_count = 0u;
    nh->cl_rmssd_sum = 0u;
    nh->cl_sdnn_sum = 0u;
    nh->cl_sdnn_cnt = 0u;
    nh->cl_bpm_sum = 0u;
    nh->cl_bpm_cnt = 0u;
    nh->cl_min_rmssd = 0xFFFFFFFFu;
    nh->cl_max_rmssd = 0u;
    nh->cl_min_bpm = 0xFFFFFFFFu;

    nh->total_records = 0u;
    nh->unsynced_records = 0u;
    nh->latest_ts = 0u;
    nh->latest_rmssd = 0u;
    nh->latest_sdnn = 0u;
    nh->latest_bpm = 0u;

    nh->recent_count = 0u;
    for (i = 0u; i < SLEEP_H4_RECENT_MAX; i++) {
        nh->recent[i].ts = 0u;
        nh->recent[i].rmssd = 0u;
        nh->recent[i].bpm = 0u;
        nh->recent[i].is_sleep = 0u;
        nh->recent[i].is_manual = 0u;
    }

    nh->has_night = 0u;
    nh->used_fallback_cluster = 0u;
    nh->sample_count = 0u;
    nh->avg_rmssd = 0u;
    nh->min_rmssd = 0u;
    nh->max_rmssd = 0u;
    nh->avg_sdnn = 0u;
    nh->avg_bpm = 0u;
    nh->min_bpm = 0u;
    nh->recovery_score = 0u;
}

static inline void sleep_h4_night_hrv_feed_line(struct sleep_h4_night_hrv *nh,
                                                const char *line, uint32_t len)
{
    uint32_t ts = 0u, rmssd = 0u, sdnn = 0u, bpm = 0u, slp = 0u, man = 0u;
    int clean;

    if (nh == 0 || line == 0 || len < 10u) return;
    if (line[0] != '{') return;
    if (!sleep_h4_json_find_u32(line, len, "ts", &ts) || ts == 0u) return;
    if (!sleep_h4_json_find_u32(line, len, "rmssd", &rmssd) || rmssd == 0u) return;

    (void)sleep_h4_json_find_u32(line, len, "sdnn", &sdnn);
    if (!sleep_h4_json_find_u32(line, len, "bpm", &bpm)) {
        (void)sleep_h4_json_find_u32(line, len, "hr", &bpm);
    }
    (void)sleep_h4_json_find_u32(line, len, "slp", &slp);
    (void)sleep_h4_json_find_u32(line, len, "man", &man);

    nh->total_records++;
    if (ts > nh->sync_cursor_ts) {
        nh->unsynced_records++;
    }

    clean = (rmssd > 0u && rmssd <= 250u && (bpm == 0u || (bpm >= 35u && bpm <= 130u)));
    if (!clean) return;

    if (ts >= nh->latest_ts) {
        nh->latest_ts = ts;
        nh->latest_rmssd = rmssd;
        nh->latest_sdnn = sdnn;
        nh->latest_bpm = bpm;
    }

    /* Push into rolling recent list (shift right, newest at index 0) */
    {
        uint32_t k;
        uint32_t limit = nh->recent_count < SLEEP_H4_RECENT_MAX
            ? nh->recent_count : (SLEEP_H4_RECENT_MAX - 1u);
        for (k = limit; k > 0u; k--) {
            nh->recent[k] = nh->recent[k - 1u];
        }
        nh->recent[0].ts = ts;
        nh->recent[0].rmssd = (uint16_t)(rmssd > 65535u ? 65535u : rmssd);
        nh->recent[0].bpm = (uint16_t)(bpm > 65535u ? 65535u : bpm);
        nh->recent[0].is_sleep = (uint8_t)(slp != 0u);
        nh->recent[0].is_manual = (uint8_t)(man != 0u);
        if (nh->recent_count < SLEEP_H4_RECENT_MAX) {
            nh->recent_count++;
        }
    }

    /* 1. Primary official sleep window slice */
    if (nh->win_end_utc > nh->win_start_utc && nh->win_start_utc > 0u) {
        uint32_t lo = nh->win_start_utc > SLEEP_H4_WINDOW_PAD_SEC
            ? (nh->win_start_utc - SLEEP_H4_WINDOW_PAD_SEC) : 0u;
        uint32_t hi = nh->win_end_utc + SLEEP_H4_WINDOW_PAD_SEC;
        if (ts >= lo && ts <= hi) {
            nh->win_count++;
            nh->win_rmssd_sum += rmssd;
            if (rmssd < nh->win_min_rmssd) nh->win_min_rmssd = rmssd;
            if (rmssd > nh->win_max_rmssd) nh->win_max_rmssd = rmssd;
            if (sdnn > 0u) {
                nh->win_sdnn_sum += sdnn;
                nh->win_sdnn_cnt++;
            }
            if (bpm > 0u) {
                nh->win_bpm_sum += bpm;
                nh->win_bpm_cnt++;
                if (bpm < nh->win_min_bpm) nh->win_min_bpm = bpm;
            }
        }
    }

    /* 2. Fallback overnight slp==1 cluster (most recent night) */
    if (slp != 0u) {
        if (nh->cl_count > 0u && ts > nh->cl_last_ts &&
            (ts - nh->cl_last_ts) > SLEEP_H4_CLUSTER_GAP_SEC) {
            nh->cl_count = 0u;
            nh->cl_rmssd_sum = 0u;
            nh->cl_sdnn_sum = 0u;
            nh->cl_sdnn_cnt = 0u;
            nh->cl_bpm_sum = 0u;
            nh->cl_bpm_cnt = 0u;
            nh->cl_min_rmssd = 0xFFFFFFFFu;
            nh->cl_max_rmssd = 0u;
            nh->cl_min_bpm = 0xFFFFFFFFu;
        }
        nh->cl_last_ts = ts;
        nh->cl_count++;
        nh->cl_rmssd_sum += rmssd;
        if (rmssd < nh->cl_min_rmssd) nh->cl_min_rmssd = rmssd;
        if (rmssd > nh->cl_max_rmssd) nh->cl_max_rmssd = rmssd;
        if (sdnn > 0u) {
            nh->cl_sdnn_sum += sdnn;
            nh->cl_sdnn_cnt++;
        }
        if (bpm > 0u) {
            nh->cl_bpm_sum += bpm;
            nh->cl_bpm_cnt++;
            if (bpm < nh->cl_min_bpm) nh->cl_min_bpm = bpm;
        }
    }
}

static inline void sleep_h4_night_hrv_finish(struct sleep_h4_night_hrv *nh)
{
    if (nh == 0) return;
    if (nh->win_count > 0u) {
        nh->has_night = 1u;
        nh->used_fallback_cluster = 0u;
        nh->sample_count = nh->win_count;
        nh->avg_rmssd = (nh->win_rmssd_sum + nh->win_count / 2u) / nh->win_count;
        nh->min_rmssd = nh->win_min_rmssd;
        nh->max_rmssd = nh->win_max_rmssd;
        nh->avg_sdnn = nh->win_sdnn_cnt > 0u
            ? (nh->win_sdnn_sum + nh->win_sdnn_cnt / 2u) / nh->win_sdnn_cnt : 0u;
        nh->avg_bpm = nh->win_bpm_cnt > 0u
            ? (nh->win_bpm_sum + nh->win_bpm_cnt / 2u) / nh->win_bpm_cnt : 0u;
        nh->min_bpm = nh->win_bpm_cnt > 0u ? nh->win_min_bpm : 0u;
        nh->recovery_score = sleep_h4_hrv_score(nh->avg_rmssd);
    } else if (nh->cl_count > 0u) {
        nh->has_night = 1u;
        nh->used_fallback_cluster = 1u;
        nh->sample_count = nh->cl_count;
        nh->avg_rmssd = (nh->cl_rmssd_sum + nh->cl_count / 2u) / nh->cl_count;
        nh->min_rmssd = nh->cl_min_rmssd;
        nh->max_rmssd = nh->cl_max_rmssd;
        nh->avg_sdnn = nh->cl_sdnn_cnt > 0u
            ? (nh->cl_sdnn_sum + nh->cl_sdnn_cnt / 2u) / nh->cl_sdnn_cnt : 0u;
        nh->avg_bpm = nh->cl_bpm_cnt > 0u
            ? (nh->cl_bpm_sum + nh->cl_bpm_cnt / 2u) / nh->cl_bpm_cnt : 0u;
        nh->min_bpm = nh->cl_bpm_cnt > 0u ? nh->cl_min_bpm : 0u;
        nh->recovery_score = sleep_h4_hrv_score(nh->avg_rmssd);
    } else {
        nh->has_night = 0u;
        nh->used_fallback_cluster = 0u;
    }
}

static inline int sleep_h4_parse_sync_target(const char *txt, uint32_t len,
                                             uint8_t oct[4], uint16_t *port_out)
{
    uint32_t i = 0u;
    uint32_t part;
    uint32_t port = 8765u;

    if (txt == 0 || oct == 0 || port_out == 0 || len < 7u) return 0;
    while (i < len && (txt[i] == ' ' || txt[i] == '\t' || txt[i] == '\r' || txt[i] == '\n')) i++;

    for (part = 0u; part < 4u; part++) {
        uint32_t val = 0u;
        int digits = 0;
        while (i < len && txt[i] >= '0' && txt[i] <= '9') {
            val = val * 10u + (uint32_t)(txt[i] - '0');
            if (val > 255u) return 0;
            digits++;
            i++;
        }
        if (digits == 0) return 0;
        oct[part] = (uint8_t)val;
        if (part < 3u) {
            if (i >= len || txt[i] != '.') return 0;
            i++;
        }
    }

    if (i < len && txt[i] == ':') {
        uint32_t p = 0u;
        int digits = 0;
        i++;
        while (i < len && txt[i] >= '0' && txt[i] <= '9') {
            p = p * 10u + (uint32_t)(txt[i] - '0');
            if (p > 65535u) return 0;
            digits++;
            i++;
        }
        if (digits > 0 && p > 0u) port = p;
    }

    *port_out = (uint16_t)port;
    return 1;
}

static inline int sleep_h4_parse_view_history(const uint8_t *buf, uint32_t len,
                                              struct sleep_h4_history *out)
{
    struct sleep_daily_metrics metrics[SLEEP_H4_HISTORY_MAX] = {0};
    uint32_t count;
    uint32_t i;
    uint32_t j;
    uint32_t sum_min = 0u;
    uint32_t sum_score = 0u;
    uint32_t score_cnt = 0u;
    uint32_t hr_sum = 0u;
    uint32_t hr_cnt = 0u;
    uint32_t sp_sum = 0u;
    uint32_t sp_cnt = 0u;

    if (buf == 0 || out == 0) {
        return -1;
    }

    out->count = 0u;
    out->avg_min = 0u;
    out->avg_score = 0u;
    out->avg_hr = 0u;
    out->avg_spo2 = 0u;
    for (i = 0u; i < SLEEP_H4_HISTORY_MAX; i++) {
        out->days[i].date_yyyymmdd = 0u;
        out->days[i].total_min = 0u;
        out->days[i].nap_min = 0u;
        out->days[i].start_ts_local = 0u;
        out->days[i].end_ts_local = 0u;
        out->days[i].avg_hr = 0u;
        out->days[i].avg_spo2 = 0u;
        out->days[i].score = 0u;
        out->days[i].animal = SLEEP_ANIMAL_NONE;
        out->days[i].segment_count = 0u;
        out->days[i].nap_count = 0u;
    }

    if (len < O65M_SLEEP_REC_SIZE) {
        return 0;
    }

    count = len / O65M_SLEEP_REC_SIZE;
    for (i = 0u; i < count; i++) {
        uint32_t date, dur_sec, start_ts, stop_ts;
        int32_t tz_sec;
        uint8_t hr, spo2;
        uint32_t dur_min;
        uint32_t s_loc;
        uint32_t e_loc;
        int found = -1;
        int is_long;

        if (!sleep_rec_extract(buf + i * O65M_SLEEP_REC_SIZE,
                               &date, &dur_sec, &start_ts, &stop_ts,
                               &tz_sec, &hr, &spo2)) {
            continue;
        }

        dur_min = (dur_sec + 30u) / 60u;
        if (dur_min == 0u) dur_min = 1u;
        is_long = (dur_sec >= O65M_SLEEP_LONG_MIN_SEC);

        s_loc = (uint32_t)((int64_t)start_ts + (int64_t)tz_sec);
        e_loc = (uint32_t)((int64_t)stop_ts + (int64_t)tz_sec);

        for (j = 0u; j < out->count; j++) {
            if (out->days[j].date_yyyymmdd == date) {
                found = (int)j;
                break;
            }
        }

        if (found >= 0) {
            struct sleep_h4_day_item *d = &out->days[found];
            sleep_daily_add(&metrics[found], hr, spo2, dur_min, is_long);
            if (is_long) {
                d->total_min += dur_min;
                if (d->segment_count == 0u || s_loc < d->start_ts_local) d->start_ts_local = s_loc;
                if (d->segment_count == 0u || e_loc > d->end_ts_local) d->end_ts_local = e_loc;
                if (d->segment_count < 255u) d->segment_count++;
            } else {
                d->nap_min = (uint16_t)(d->nap_min + dur_min);
                if (d->nap_count < 255u) d->nap_count++;
            }
            continue;
        }

        /* Find insertion index keeping dates strictly descending (newest first). */
        {
            uint32_t ins = 0u;
            while (ins < out->count && out->days[ins].date_yyyymmdd > date) {
                ins++;
            }
            if (ins >= SLEEP_H4_HISTORY_MAX) {
                continue;
            }
            if (out->count < SLEEP_H4_HISTORY_MAX) {
                out->count++;
            }
            for (j = (uint32_t)out->count - 1u; j > ins; j--) {
                out->days[j] = out->days[j - 1u];
                metrics[j] = metrics[j - 1u];
            }
            out->days[ins].date_yyyymmdd = date;
            out->days[ins].total_min = is_long ? dur_min : 0u;
            out->days[ins].nap_min = is_long ? 0u : (uint16_t)dur_min;
            out->days[ins].start_ts_local = is_long ? s_loc : 0u;
            out->days[ins].end_ts_local = is_long ? e_loc : 0u;
            metrics[ins] = (struct sleep_daily_metrics){0};
            sleep_daily_add(&metrics[ins], hr, spo2, dur_min, is_long);
            out->days[ins].score = 0u;
            out->days[ins].animal = SLEEP_ANIMAL_NONE;
            out->days[ins].segment_count = is_long ? 1u : 0u;
            out->days[ins].nap_count = is_long ? 0u : 1u;
        }
    }

    {
        uint32_t main_days = 0u;
        for (i = 0u; i < out->count; i++) {
            struct sleep_h4_day_item *d = &out->days[i];
            d->avg_hr = sleep_metric_mean(&metrics[i].hr);
            d->avg_spo2 = sleep_metric_mean(&metrics[i].spo2);
            if (d->total_min > 0u) {
                /* Score scratch includes the entire timeline. The parser runs
                 * serially on the UI owner and assigns all score inputs below. */
                static struct sleep_h4_summary tmp;
                tmp.has_data = 1u;
                tmp.has_stages = 0u;
                tmp.total_min = d->total_min;
                tmp.avg_hr = d->avg_hr;
                tmp.avg_spo2 = d->avg_spo2;
                tmp.efficiency_pct = 0u;
                tmp.wake_count = 0u;
                tmp.deep_pct = 0u;
                tmp.rem_pct = 0u;
                d->animal = sleep_classify_animal(d->total_min, d->start_ts_local);
                d->score = sleep_h4_compute_score(&tmp, 0);
                sum_min += d->total_min;
                main_days++;
                sum_score += d->score;
                score_cnt++;
            }
            if (d->avg_hr > 0u) {
                hr_sum += d->avg_hr;
                hr_cnt++;
            }
            if (d->avg_spo2 > 0u) {
                sp_sum += d->avg_spo2;
                sp_cnt++;
            }
        }
        if (main_days > 0u) {
            out->avg_min = (sum_min + main_days / 2u) / main_days;
        }
        if (score_cnt > 0u) {
            out->avg_score = (uint8_t)((sum_score + score_cnt / 2u) / score_cnt);
        }
        if (hr_cnt > 0u) {
            out->avg_hr = (uint8_t)((hr_sum + hr_cnt / 2u) / hr_cnt);
        }
        if (sp_cnt > 0u) {
            out->avg_spo2 = (uint8_t)((sp_sum + sp_cnt / 2u) / sp_cnt);
        }
    }
    return (int)out->count;
}

static inline uint32_t sleep_fmt_str(char *dst, uint32_t pos, uint32_t cap, const char *s)
{
    uint32_t i = 0u;
    if (dst == 0 || s == 0 || cap == 0u) return pos;
    while (s[i] != '\0' && pos + 1u < cap) {
        dst[pos++] = s[i++];
    }
    dst[pos] = '\0';
    return pos;
}

static inline uint32_t sleep_fmt_u32(char *dst, uint32_t pos, uint32_t cap, uint32_t val)
{
    char tmp[12];
    uint32_t n = 0u;
    if (dst == 0 || cap == 0u) return pos;
    if (val == 0u) {
        if (pos + 1u < cap) dst[pos++] = '0';
        dst[pos] = '\0';
        return pos;
    }
    while (val > 0u && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    }
    while (n > 0u && pos + 1u < cap) {
        dst[pos++] = tmp[--n];
    }
    dst[pos] = '\0';
    return pos;
}

/*
 * Format a deterministic V6-ready sleep + nocturnal HRV JSONL snapshot line.
 * Pure formatter: no firmware addresses or I/O dependencies.
 */
static inline uint32_t sleep_h4_format_export_jsonl(
    char *dst, uint32_t cap,
    const struct sleep_h4_summary *slp,
    const struct sleep_h4_night_hrv *nh)
{
    uint32_t pos = 0u;
    if (dst == 0 || cap < 32u || slp == 0) return 0u;
    dst[0] = '\0';

    pos = sleep_fmt_str(dst, pos, cap, "{\"v\":6,\"date\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->date_yyyymmdd);
    pos = sleep_fmt_str(dst, pos, cap, ",\"dur\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->total_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"score\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->sleep_score);
    pos = sleep_fmt_str(dst, pos, cap, ",\"nap\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->nap_total_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"avg_hr\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->avg_hr);
    pos = sleep_fmt_str(dst, pos, cap, ",\"avg_spo2\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->avg_spo2);
    pos = sleep_fmt_str(dst, pos, cap, ",\"start\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->start_ts_utc);
    pos = sleep_fmt_str(dst, pos, cap, ",\"end\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->end_ts_utc);
    pos = sleep_fmt_str(dst, pos, cap, ",\"eff\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->efficiency_pct);
    pos = sleep_fmt_str(dst, pos, cap, ",\"deep\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->deep_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"light\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->light_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"rem\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->rem_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"awake\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->awake_min);
    pos = sleep_fmt_str(dst, pos, cap, ",\"wk\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->wake_count);
    pos = sleep_fmt_str(dst, pos, cap, ",\"animal\":");
    pos = sleep_fmt_u32(dst, pos, cap, slp->animal);
    if (nh != 0 && nh->has_night) {
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_rmssd\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->avg_rmssd);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_sdnn\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->avg_sdnn);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_bpm\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->avg_bpm);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_n\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->sample_count);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_score\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->recovery_score);
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_fb\":");
        pos = sleep_fmt_u32(dst, pos, cap, nh->used_fallback_cluster);
    } else {
        pos = sleep_fmt_str(dst, pos, cap, ",\"hrv_n\":0");
    }
    pos = sleep_fmt_str(dst, pos, cap, "}\n");
    return pos;
}

#endif /* SLEEP_H4_PARSER_H */
