/*
 * hist_ring.h - the history kept by the service: the last hour, in memory only (design 8,
 * decisions A7, B1, B2). Pure data and storage; what goes in is decided by hist_sampler.c,
 * what comes out by the `history` tool.
 *
 * Five rings, each a fixed array allocated once at start (no allocation afterwards):
 *   sys     one row a second: CPU and memory for the whole machine;
 *   proc    one row per process snapshot (every 10-30 s): the top processes by CPU and I/O;
 *   events  a process's start and exit: from the process-event session (exact times, one row
 *           per process, D20), or seen between two snapshots when that session is not the
 *           source;
 *   gaps    a period with no valid rates, and why (sleep, late ticks, clock change);
 *   pev     a period in which the process-event session was not the complete source of starts
 *           and exits (Phase 7, D20): switched off, failed, or events lost. Snapshot events
 *           cover such a period; outside them, the session's events are complete.
 * When a ring is full, the next row overwrites the oldest one.
 *
 * Times: every row carries the QPC value of its reading. QPC is a steady clock that keeps
 * counting through sleep and hibernation and never jumps (COLLECTOR_NOTES 17.9), so "three
 * minutes ago" is found by QPC age, unaffected by a change of the wall clock. The wall clock
 * (FILETIME) is kept beside it only to show.
 *
 * Nothing here is written to disk or to the log (design 8.3, 10). No paths, arguments,
 * titles or user data: process names only (D16).
 */
#ifndef WP_CORE_HIST_RING_H
#define WP_CORE_HIST_RING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define HIST_RETENTION_S 3600u
#define HIST_SYS_CAP 4096u      /* an hour at 1 s, with room for ticks that come early */
#define HIST_PROC_CAP 512u      /* an hour at the shortest process interval (10 s) is 360 */
#define HIST_EVENT_CAP 16384u
#define HIST_GAP_CAP 256u
#define HIST_PEV_CAP 256u
#define HIST_TOP_CPU 5u
#define HIST_TOP_IO 3u
#define HIST_NAME_MAX 48u       /* names are cut to 47 bytes at a UTF-8 boundary */

/* Why a period has no rates. The last two are decided when `history` is asked, not stored:
 * before the service's first reading, and older than the ring holds. */
typedef enum hist_gap_reason {
    HIST_GAP_SLEEP = 0,
    HIST_GAP_LATE_TICKS,        /* an interval over twice the nominal one */
    HIST_GAP_CLOCK_CHANGED,
    HIST_GAP_SERVICE_STARTED,
    HIST_GAP_WRAPPED
} hist_gap_reason;

typedef struct hist_sys_row {
    uint64_t qpc;
    uint64_t wall_100ns;
    uint64_t available_bytes;
    uint64_t commit_bytes;
    uint64_t commit_limit_bytes;
    float cpu_total_pct;        /* since the previous row; meaningful only if has_rates */
    float cpu_kernel_pct;
    uint8_t has_rates;          /* 0 for a baseline: the first row, or the first after a gap */
} hist_sys_row;

/* One process in a top list. For CPU: a = % of one core, b = hottest thread % of one core.
 * For I/O: a = read bytes/s, b = write bytes/s. */
typedef struct hist_top {
    uint32_t pid;
    uint64_t create_100ns;      /* with the pid, the process's identity */
    char name[HIST_NAME_MAX];
    float a;
    float b;
} hist_top;

typedef struct hist_proc_row {
    uint64_t qpc;
    uint64_t wall_100ns;
    uint64_t window_100ns;      /* since the previous snapshot, by QPC */
    uint32_t seq;               /* snapshot number, counted from 1 */
    uint16_t interval_s;        /* the process interval in use when it was taken */
    uint8_t has_rates;
    uint8_t cpu_count;
    uint8_t io_count;
    hist_top cpu[HIST_TOP_CPU];
    hist_top io[HIST_TOP_IO];
} hist_proc_row;

typedef enum hist_event_kind { HIST_EV_STARTED = 0, HIST_EV_EXITED } hist_event_kind;

/* Where a row came from (Phase 7). */
typedef enum hist_event_source { HIST_SRC_SNAPSHOT = 0, HIST_SRC_ETW } hist_event_source;

/*
 * One row. From snapshots (HIST_SRC_SNAPSHOT): a start row (first seen) or an exit row (last
 * seen, gone by the next snapshot), merged by identity (pid + create time) when asked.
 * From the process-event session (HIST_SRC_ETW, D20): one row per process with exact times:
 * a start row that its exit completes (`exited` set), or an exit-only row for a process whose
 * start is not among the recent ETW rows (it started before the session, or long ago).
 */
typedef struct hist_event {
    uint8_t kind;               /* hist_event_kind: what the row began as */
    uint8_t source;             /* hist_event_source */
    uint8_t exited;             /* ETW start row: its exit came too (gone_*, exit_code) */
    uint8_t has_exit_code;      /* ETW: exit_code is the process's exit code */
    uint32_t seq;               /* started: first snapshot with it (ETW: the next snapshot);
                                 * exited: last snapshot with it (ETW: the last before the exit) */
    uint32_t pid;
    uint32_t parent_pid;        /* 0 when not known (an ETW exit-only row) */
    uint64_t create_100ns;      /* the exact start time (FILETIME, UTC) */
    uint64_t seen_qpc;          /* snapshot start: first seen; snapshot exit: last seen;
                                 * ETW: the start event's time (exit-only: the exit's) */
    uint64_t gone_qpc;          /* snapshot exit: the first snapshot without it;
                                 * ETW: the exit event's time */
    uint64_t seen_wall_100ns;
    uint64_t gone_wall_100ns;   /* ETW: ExitTime from the event */
    uint32_t exit_code;
    uint32_t exit_seq;          /* ETW start row with exited: the last snapshot before the exit */
    char name[HIST_NAME_MAX];
    char parent_name[HIST_NAME_MAX]; /* "" if the parent was not found */
} hist_event;

/* Why the session was not the complete source (Phase 7). DISABLED is a choice, not a loss
 * (owner, 2026-12-01). */
typedef enum hist_pev_kind {
    HIST_PEV_DISABLED = 0,      /* ProcessEvents is not 1 */
    HIST_PEV_FAILED,            /* could not start, or died: `error` is the Windows error */
    HIST_PEV_LOSS               /* running, but events were lost: `why` says how it was seen */
} hist_pev_kind;

/* How a loss was seen (bits of hist_pev_period.why). */
#define HIST_LOSS_NOTICE 0x01u      /* ETW's own lost-event or lost-buffer notice */
#define HIST_LOSS_QUEUE 0x02u       /* our queue was full */
#define HIST_LOSS_UNSUPPORTED 0x04u /* an event version with no table: not read (design 2.2) */
#define HIST_LOSS_MALFORMED 0x08u
#define HIST_LOSS_COUNTER 0x10u     /* the session's EventsLost or RealTimeBuffersLost rose */
#define HIST_LOSS_SNAPSHOT 0x20u    /* a snapshot saw a start the session did not deliver */

/* Which unread event versions a LOSS period saw (bits of hist_pev_period.unread). */
#define HIST_UNREAD_START 0x01u     /* unread_start_version holds the first one seen */
#define HIST_UNREAD_STOP 0x02u      /* unread_stop_version holds the first one seen */
#define HIST_UNREAD_MORE 0x04u      /* a second version of the same event in one period */

typedef struct hist_pev_period {
    uint64_t from_qpc;
    uint64_t to_qpc;            /* 0 while it is still open */
    uint64_t from_wall_100ns;
    uint64_t to_wall_100ns;
    uint32_t error;             /* FAILED: the Windows error */
    uint32_t count;             /* LOSS: events or notices counted as lost (at least) */
    uint8_t kind;               /* hist_pev_kind */
    uint8_t why;                /* LOSS: HIST_LOSS_* bits */
    uint8_t unread;             /* LOSS: HIST_UNREAD_* bits (design 2.2: named, never read) */
    uint8_t unread_start_version; /* ProcessStart (id 1) version not read, if HIST_UNREAD_START */
    uint8_t unread_stop_version;  /* ProcessStop (id 2) version not read, if HIST_UNREAD_STOP */
} hist_pev_period; /* 48 bytes: the three bytes above fill what was padding */

typedef struct hist_gap {
    uint64_t from_qpc;          /* the last valid reading before it */
    uint64_t to_qpc;            /* the first reading after it (a baseline) */
    uint64_t from_wall_100ns;
    uint64_t to_wall_100ns;
    uint8_t reason;             /* hist_gap_reason */
} hist_gap;

/*
 * A ring of fixed-size slots. `void *` is C's "pointer to anything": the same code stores
 * rows of any of the four types, and the caller turns the pointer back into its own type.
 */
typedef struct hist_slots {
    unsigned char *data;
    size_t size;                /* bytes per slot */
    size_t cap;
    size_t first;               /* the oldest slot */
    size_t count;
    uint64_t overwritten;       /* rows lost because the ring was full */
} hist_slots;

/* The next slot, zero-filled; when the ring is full it is the oldest one, reused. */
void *hist_slots_push(hist_slots *s);
/* Slot `i`, counted from the oldest (0) to the newest (count - 1); NULL if out of range. */
void *hist_slots_at(const hist_slots *s, size_t i);
/* The newest slot, or NULL if empty. */
void *hist_slots_last(const hist_slots *s);

typedef struct hist_ring {
    hist_slots sys;
    hist_slots proc;
    hist_slots events;
    hist_slots gaps;
    hist_slots pev;
    uint64_t qpc_frequency;
    uint64_t started_qpc;       /* the service's first reading: before it, a service_started gap */
    uint64_t started_wall_100ns;
    bool started;
} hist_ring;

/* Allocate the five rings from `a` (about 3.2 MB since Phase 7). WP_ERR_NOMEM if the arena's cap is too
 * small. The arena must outlive the ring. */
wp_status hist_ring_init(hist_ring *r, arena *a, uint64_t qpc_frequency);

/* Bytes the rings take, for the budget log line and `history`. */
size_t hist_ring_bytes(const hist_ring *r);

/* Copy a process name into a slot's field, cut to fit at a UTF-8 character boundary. */
void hist_copy_name(char dst[HIST_NAME_MAX], const char *src);

#endif
