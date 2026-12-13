/*
 * procev_win.h - a real-time ETW session on Microsoft-Windows-Kernel-Process, process events
 * only (Phase 7, A7; build\p7-design.md section 2). Windows-only: it hands the caller each
 * EVENT_RECORD as Windows delivers it, so this header includes the ETW headers.
 *
 * What a session is: Windows keeps a named "trace session" in the kernel. Providers that are
 * enabled for it write events into its buffers; a consumer (our thread) reads them. The
 * session outlives our process if we crash, so every mode uses its own exact name and stops
 * only that name (design 2.1).
 *
 * Threads: procev_start creates one thread, which runs ProcessTrace and calls the callback
 * for every event. Everything the callback touches must be safe to touch from that thread.
 */
#ifndef WP_CORE_PROCEV_WIN_H
#define WP_CORE_PROCEV_WIN_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>

#include <stdbool.h>
#include <stdint.h>

#include "core/status.h"

/* Session names (design 2.1). The dump appends "-<pid>". */
#define PROCEV_NAME_SERVICE L"winperf-mcp-procevents"
#define PROCEV_NAME_PROBE L"winperf-mcp-procevents-probe"
#define PROCEV_NAME_DUMP_PREFIX L"winperf-mcp-procevents-dump-"
#define PROCEV_NAME_MAX 64u

#define PROCEV_KEYWORD_PROCESS 0x10ull
#define PROCEV_LEVEL 4u /* TRACE_LEVEL_INFORMATION */

/* The provider's GUID, also printed by the dump so it can be checked against
 * `logman query providers Microsoft-Windows-Kernel-Process` (Step 0; it matched). */
extern const GUID procev_provider_guid;

/* Lost_Event {6A399AE0-4BC6-4DE9-870B-3657F8947E7E} (Learn, Lost_Event / RT_LostEvent): ETW
 * delivers its RTLostEvent (opcode 32), RTLostBuffer (33) and RTLostFile (34) before the events
 * of a buffer that had losses. Seen in the busy Step 0 dump: 158 of opcode 32. */
extern const GUID procev_lost_event_guid;
#define PROCEV_LOST_EVENT 32u
#define PROCEV_LOST_BUFFER 33u
#define PROCEV_LOST_FILE 34u

/* Our own session's GUID (Wnode.Guid), fixed so that its permissions can be granted to the
 * service SID (`--etw-access`, owner's decision 2026-11-30, design section 7 option 1). Used by
 * the service's session and the probe, never by the dump; nothing else uses it.
 * {F7188795-0DF9-4EE9-912E-66A0C80FC2AD}, made for this project. */
extern const GUID procev_session_guid;
#define PROCEV_SESSION_GUID_TEXT L"f7188795-0df9-4ee9-912e-66a0c80fc2ad"

/* A code that was never reached: the step before it failed. */
#define PROCEV_NOT_REACHED 0xFFFFFFFFu

/* Called on the consumer thread for every event. */
typedef void (*procev_callback)(const EVENT_RECORD *rec, void *context);

typedef struct procev_config {
    const wchar_t *name;      /* the mode's own session name */
    const GUID *session_guid; /* Wnode.Guid; NULL lets Windows make one (the dump) */
    uint32_t buffer_kb;       /* BufferSize */
    uint32_t min_buffers;     /* MinimumBuffers (Windows may raise it) */
    uint32_t max_buffers;     /* MaximumBuffers */
    uint32_t flush_s;         /* FlushTimer: the longest an event waits in a buffer */
    bool shared_buffers;      /* EVENT_TRACE_NO_PER_PROCESSOR_BUFFERING */
    bool independent;         /* EVENT_TRACE_INDEPENDENT_SESSION_MODE (Learn, Logging Mode Constants:
                                 without it, an event that cannot be published to one of the
                                 sessions a provider is enabled to is published to none) */
    bool stop_leftover;       /* on ERROR_ALREADY_EXISTS, stop this exact name and retry once */
    int thread_priority;      /* the consumer thread's SetThreadPriority level; 0 = normal (under
                                 test, COLLECTOR_NOTES 20: is the consumer starved under load?) */
} procev_config;

/* What a ControlTrace query or stop reports about the session. */
typedef struct procev_counts {
    uint32_t buffer_kb;
    uint32_t minimum_buffers;
    uint32_t maximum_buffers;
    uint32_t number_of_buffers;
    uint32_t free_buffers;
    uint32_t events_lost;
    uint32_t buffers_written;
    uint32_t log_buffers_lost;
    uint32_t realtime_buffers_lost;
} procev_counts;

/* Every Win32 result along the way, for the log and the dump: 0 success, PROCEV_NOT_REACHED
 * when an earlier step failed. */
typedef struct procev_codes {
    uint32_t start;           /* StartTraceW */
    uint32_t leftover_stop;   /* ControlTraceW(STOP) on a leftover of the same name */
    bool leftover_found;
    uint32_t enable;          /* EnableTraceEx2 */
    uint32_t open;            /* OpenTraceW (GetLastError if it failed) */
    uint32_t thread;          /* CreateThread (GetLastError if it failed) */
    uint32_t priority;        /* SetThreadPriority (GetLastError if it failed); 0 if not asked */
    uint32_t process_trace;   /* ProcessTrace's return, once the thread has ended */
    uint32_t stop;            /* ControlTraceW(STOP) */
    uint32_t close;           /* CloseTrace; ERROR_CTX_CLOSE_PENDING (7007) is success (Learn) */
    uint32_t query;           /* the last ControlTraceW(QUERY) */
    bool thread_timed_out;    /* the consumer thread did not end within the stop's wait */
} procev_codes;

/*
 * The session's state. The properties buffer must hold EVENT_TRACE_PROPERTIES followed by
 * room for the session name and a log file name (ControlTrace copies both into it), so it
 * is one struct with the names after it: `struct` members are laid out in order.
 */
typedef struct procev_props {
    EVENT_TRACE_PROPERTIES p;
    wchar_t logger_name[1024];
    wchar_t log_file_name[1024];
} procev_props;

typedef struct procev_session {
    wchar_t name[PROCEV_NAME_MAX];
    TRACEHANDLE control;      /* from StartTraceW; 0 when not running */
    TRACEHANDLE consumer;     /* from OpenTraceW; INVALID_PROCESSTRACE_HANDLE when not open */
    HANDLE thread;            /* runs ProcessTrace */
    procev_callback callback;
    void *context;
    procev_props props;       /* about 4.2 KiB: keep the session off small stacks */
    procev_codes codes;
    procev_counts final_counts; /* filled by procev_stop */
    uint64_t final_consumer_cycles; /* the consumer thread's cycles once it ended (procev_stop) */
    volatile uint32_t in_process_trace; /* 1 while the consumer thread is inside ProcessTrace;
                                         * written by that thread, read by the service thread
                                         * (core/atomic32.h; liveness condition 2, procev_live.h) */
} procev_session;

/* Start the session, enable the provider, open the consumer and start its thread. On any
 * failure everything started is stopped again, `s->codes` says where, and the result is
 * WP_ERR_IO. `s` must stay where it is until procev_stop returns (the thread uses it). */
wp_status procev_start(procev_session *s, const procev_config *cfg, procev_callback cb, void *context);

/* Is a session with exactly this name running? A query by name (ControlTraceW QUERY with no
 * handle): 1 present, 0 absent (ERROR_WMI_INSTANCE_NOT_FOUND), -1 any other answer, with the
 * Windows code in *rc. Presence does not prove that events are delivered (--process-events). */
int procev_present_by_name(const wchar_t *name, unsigned long *rc);

/* Stop a session with exactly this name (ControlTraceW STOP by name; --uninstall-service, D20):
 * 1 stopped, 0 none was running (ERROR_WMI_INSTANCE_NOT_FOUND), -1 any other answer (*rc). */
int procev_stop_by_name(const wchar_t *name, unsigned long *rc);

/* Read the session's counters now (ControlTraceW QUERY). false if Windows refused. */
bool procev_query(procev_session *s, procev_counts *out);

/* Stop in the design's order (2.4): ControlTrace STOP, CloseTrace, then wait up to `wait_ms`
 * for the consumer thread. Safe to call on a session that failed to start, and twice. */
void procev_stop(procev_session *s, uint32_t wait_ms);

/* CPU cycles the consumer thread has used so far (QueryThreadCycleTime on its handle); after
 * procev_stop, the final figure. */
uint64_t procev_consumer_cycles(const procev_session *s);

#endif
