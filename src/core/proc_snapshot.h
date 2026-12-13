/*
 * proc_snapshot.h - one point-in-time copy of every process and thread on the machine.
 *
 * This header holds plain data only. Two halves use it, and they are kept apart on purpose
 * (DESIGN.md section 3, "Collectors"):
 *
 *   proc_snapshot_win.c  fills a snapshot from Windows (NtQuerySystemInformation). Win32 only.
 *   proc_delta.c         compares two snapshots and computes rates. Pure C, no Windows calls,
 *                        so unit tests can feed it hand-made ("synthetic") snapshots.
 *
 * Units: Windows counts CPU time and timestamps in 100-nanosecond "ticks" (10 000 000 per
 * second). We keep that unit, marked `_100ns` in field names, and only convert at the end.
 */
#ifndef WP_CORE_PROC_SNAPSHOT_H
#define WP_CORE_PROC_SNAPSHOT_H

#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

/* Process names longer than this are cut (at a UTF-8 character boundary). */
#define PROC_NAME_MAX 128u

typedef struct proc_thread {
    uint32_t tid;
    uint64_t create_time_100ns; /* with tid, identifies the thread: thread ids are reused */
    uint64_t kernel_100ns;
    uint64_t user_100ns;
    uint32_t context_switches;  /* a 32-bit counter in Windows; it can wrap around */
    int32_t priority;
    uint32_t state;             /* KTHREAD_STATE: 2 = Running, 5 = Waiting, ... */
    uint32_t wait_reason;       /* KWAIT_REASON; meaningful only when state is Waiting
                                 * (COLLECTOR_NOTES section 8) */
} proc_thread;

typedef struct proc_entry {
    uint32_t pid;
    uint64_t create_time_100ns; /* with pid, identifies the process: PIDs are reused */
    uint32_t parent_pid;
    uint32_t session_id;
    uint64_t kernel_100ns;
    uint64_t user_100ns;
    uint32_t handle_count;
    uint64_t private_ws_bytes;  /* private working set */
    uint64_t commit_bytes;      /* private commit ("PagefileUsage" in Windows' struct) */
    uint64_t io_read_bytes;
    uint64_t io_write_bytes;
    uint64_t io_other_bytes;
    char name[PROC_NAME_MAX];   /* UTF-8, control characters replaced, zero-terminated */

    /* This process's threads are snapshot->threads[first_thread .. first_thread+thread_count). */
    size_t first_thread;
    size_t thread_count;
} proc_entry;

typedef struct proc_snapshot {
    /*
     * When the snapshot was taken, on two clocks:
     *  - qpc: QueryPerformanceCounter ticks, a steady clock that never jumps. Window
     *    lengths are measured with it. We read it before and after the (few-millisecond)
     *    system call and use the midpoint.
     *  - system_time_100ns: wall-clock time (FILETIME, UTC). Only used to decide whether a
     *    process was created after this snapshot (it has the same clock as create times).
     */
    uint64_t qpc;
    uint64_t qpc_frequency;     /* ticks per second, fixed at boot */
    uint64_t qpc_call_ticks;    /* how long the system call took, in qpc ticks */
    uint64_t system_time_100ns;
    uint32_t logical_processors;

    proc_entry *procs;          /* sorted by pid, then create time */
    size_t proc_count;
    proc_thread *threads;
    size_t thread_count;
} proc_snapshot;

/*
 * Take a snapshot (proc_snapshot_win.c). All memory comes from `a`, so it is released with
 * the arena. Returns WP_ERR_NOMEM if the arena cap is hit, WP_ERR_IO if Windows refuses.
 */
wp_status proc_snapshot_take(arena *a, proc_snapshot *out);

/* Sleep for about `ms` milliseconds (proc_snapshot_win.c). The real length of a window is
 * always measured with the qpc fields, never assumed from this. */
void proc_window_sleep(uint32_t ms);

#endif
