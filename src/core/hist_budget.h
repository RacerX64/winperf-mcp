/*
 * hist_budget.h - the history sampler's adaptive process interval (design 8.3, decision B2).
 *
 * The sampler reads system totals every second and takes a process snapshot every
 * `interval` seconds, one of 10, 15, 20 or 30. It reports the cost of each piece of work
 * here (in microseconds, measured with the thread's cycle counter), and once a minute asks
 * whether the interval should change. The budget is DESIGN.md section 4's: 0.1 % of one
 * core for the sampler as a whole.
 *
 * Rules (owner, 2026-11-29):
 *   - the window is the last 30 minutes of time, not a number of samples;
 *   - predicted(interval) = system cost per second + process-event cost per second + mean cost
 *     of one snapshot / interval, all over the window. The process-event cost (Phase 7, D20:
 *     the ETW consumer thread's cycles, added once a second) does not depend on the interval,
 *     so a heavy event load can leave the sampler at 30 s with over_budget (owner, 2026-12-01). A cost per snapshot does not depend on the rate it was taken
 *     at, so right after a step the old samples are still right;
 *   - no change in the first 30 minutes after start;
 *   - up one level if predicted(current) > 0.100 % and predicted(next) is lower;
 *   - down one level if predicted(next level down) <= 0.090 %;
 *   - at 30 s and still over 0.100 %: stay, and set over_budget.
 *
 * Pure C: the caller passes the time (a steady clock in microseconds), so tests can run
 * hours of samples in a moment (tests/test_hist_budget.c).
 */
#ifndef WP_CORE_HIST_BUDGET_H
#define WP_CORE_HIST_BUDGET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HIST_BUDGET_WINDOW_US (30ull * 60ull * 1000000ull)
#define HIST_BUDGET_EVAL_US (60ull * 1000000ull)
#define HIST_BUDGET_UP_PCT 0.100
#define HIST_BUDGET_DOWN_PCT 0.090
#define HIST_BUDGET_LEVELS 4u
/* 30 minutes of 1 Hz system reads (1 800), 1 Hz process-event costs (1 800) and the snapshots
 * at the shortest interval (180): 3 780, with room to spare. Older samples than the window are
 * dropped first. */
#define HIST_BUDGET_CAP 4096u

typedef enum hist_cost_kind { HIST_COST_SYSTEM = 0, HIST_COST_SNAPSHOT = 1, HIST_COST_EVENTS = 2 } hist_cost_kind;

typedef struct hist_cost_sample {
    uint64_t at_us;     /* when the work ended, steady clock */
    float cost_us;      /* `float` (4 bytes) is precise enough for a cost of a few ms */
    uint8_t kind;       /* hist_cost_kind */
} hist_cost_sample;

typedef struct hist_budget {
    hist_cost_sample samples[HIST_BUDGET_CAP]; /* a ring: oldest at `first` */
    size_t first;
    size_t count;
    uint64_t started_us;
    uint64_t next_eval_us;
    unsigned level;        /* index into hist_budget_levels_s */
    bool over_budget;      /* at 30 s and predicted over 0.100 % */
    double predicted_pct;  /* predicted(current interval) at the last evaluation; < 0 if none */
} hist_budget;

/* The intervals, in seconds: {10, 15, 20, 30}. */
extern const uint32_t hist_budget_levels_s[HIST_BUDGET_LEVELS];

/* C note: hist_budget is about 64 KiB (the sample ring), so keep it inside a larger struct
 * that is allocated, never as a local variable on the stack. */
void hist_budget_init(hist_budget *b, uint64_t now_us);

/* Record one piece of work: a system read (snapshot false) or a process snapshot with its
 * delta (snapshot true), `cost_us` microseconds of the sampler thread's CPU. */
void hist_budget_add(hist_budget *b, uint64_t now_us, bool snapshot, double cost_us);

/* Record the process-event consumer thread's cycles since the last call, as microseconds
 * (Phase 7, D20; once a second). Counted per second in the prediction, like a system read. */
void hist_budget_add_events(hist_budget *b, uint64_t now_us, double cost_us);

/* Over the window: the process-event cost, in percent of one core (0 if none recorded). For the
 * 10-minute log line. */
double hist_budget_events_pct(const hist_budget *b, uint64_t now_us);

/* The prediction for `interval_s`, in percent of one core; negative if the window holds no
 * snapshot yet. */
double hist_budget_predict(const hist_budget *b, uint64_t now_us, uint32_t interval_s);

/* Once a minute (it does nothing between): apply the rules above. True if the interval
 * changed. */
bool hist_budget_evaluate(hist_budget *b, uint64_t now_us);

/* The process interval in use, in seconds. */
uint32_t hist_budget_interval_s(const hist_budget *b);

#endif
