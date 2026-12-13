/*
 * procev_win.c - the Kernel-Process real-time session (procev_win.h; build\p7-design.md 2).
 *
 * Sources (Microsoft Learn): StartTraceW, EVENT_TRACE_PROPERTIES, EnableTraceEx2,
 * OpenTraceW, EVENT_TRACE_LOGFILEW, ProcessTrace, CloseTrace, ControlTraceW,
 * QueryThreadCycleTime. Learn: only administrators, Performance Log Users and services
 * running as LocalSystem, LocalService or NetworkService can control trace sessions; whether
 * the service's cut-down token (D14) still can is what the Step 0 probe measures.
 *
 * Timestamps: Wnode.ClientContext = 1 asks for QPC timestamps, and the consumer opens with
 * PROCESS_TRACE_MODE_RAW_TIMESTAMP so EventHeader.TimeStamp stays a raw QPC value, which the
 * dump compares with QueryPerformanceCounter to measure the delivery delay.
 */
#include "core/procev_win.h"

#include "core/atomic32.h"

#include <stddef.h> /* offsetof: a member's distance in bytes from the start of its struct */
#include <string.h>

/* {22FB2CD6-0E7B-422B-A0C7-2FAD1FD0E716}, Microsoft-Windows-Kernel-Process. Checked against
 * `logman query providers` in Step 0 (the dump prints it). */
const GUID procev_provider_guid = {0x22fb2cd6, 0x0e7b, 0x422b, {0xa0, 0xc7, 0x2f, 0xad, 0x1f, 0xd0, 0xe7, 0x16}};
const GUID procev_lost_event_guid = {0x6a399ae0, 0x4bc6, 0x4de9, {0x87, 0x0b, 0x36, 0x57, 0xf8, 0x94, 0x7e, 0x7e}};
const GUID procev_session_guid = {0xf7188795, 0x0df9, 0x4ee9, {0x91, 0x2e, 0x66, 0xa0, 0xc8, 0x0f, 0xc2, 0xad}};

#define QPC_TIMESTAMPS 1u
#ifndef EVENT_TRACE_INDEPENDENT_SESSION_MODE
#define EVENT_TRACE_INDEPENDENT_SESSION_MODE 0x08000000u /* Learn, Logging Mode Constants (8.1 and later) */
#endif

/* Reset the properties buffer before each call: ControlTrace and StartTrace read its sizes
 * and offsets, and write the session's figures back into it. */
static void props_reset(procev_session *s)
{
    memset(&s->props, 0, sizeof s->props);
    s->props.p.Wnode.BufferSize = (ULONG)sizeof s->props;
    s->props.p.LoggerNameOffset = (ULONG)offsetof(procev_props, logger_name);
    s->props.p.LogFileNameOffset = (ULONG)offsetof(procev_props, log_file_name);
}

static void counts_from_props(const EVENT_TRACE_PROPERTIES *p, procev_counts *out)
{
    out->buffer_kb = p->BufferSize;
    out->minimum_buffers = p->MinimumBuffers;
    out->maximum_buffers = p->MaximumBuffers;
    out->number_of_buffers = p->NumberOfBuffers;
    out->free_buffers = p->FreeBuffers;
    out->events_lost = p->EventsLost;
    out->buffers_written = p->BuffersWritten;
    out->log_buffers_lost = p->LogBuffersLost;
    out->realtime_buffers_lost = p->RealTimeBuffersLost;
}

/* Stop a session by name only (a leftover from a crash, or our own at stop). */
static ULONG stop_by_name(procev_session *s)
{
    props_reset(s);
    return ControlTraceW(0, s->name, &s->props.p, EVENT_TRACE_CONTROL_STOP);
}

int procev_present_by_name(const wchar_t *name, unsigned long *rc)
{
    static procev_props props; /* 4 KiB: not on the stack; only the terminal command calls this */
    ULONG r;
    memset(&props, 0, sizeof props);
    props.p.Wnode.BufferSize = (ULONG)sizeof props;
    props.p.LoggerNameOffset = (ULONG)offsetof(procev_props, logger_name);
    props.p.LogFileNameOffset = (ULONG)offsetof(procev_props, log_file_name);
    r = ControlTraceW(0, name, &props.p, EVENT_TRACE_CONTROL_QUERY);
    *rc = r;
    return r == ERROR_SUCCESS ? 1 : r == ERROR_WMI_INSTANCE_NOT_FOUND ? 0 : -1;
}

int procev_stop_by_name(const wchar_t *name, unsigned long *rc)
{
    static procev_props props;
    ULONG r;
    memset(&props, 0, sizeof props);
    props.p.Wnode.BufferSize = (ULONG)sizeof props;
    props.p.LoggerNameOffset = (ULONG)offsetof(procev_props, logger_name);
    props.p.LogFileNameOffset = (ULONG)offsetof(procev_props, log_file_name);
    r = ControlTraceW(0, name, &props.p, EVENT_TRACE_CONTROL_STOP);
    *rc = r;
    return r == ERROR_SUCCESS ? 1 : r == ERROR_WMI_INSTANCE_NOT_FOUND ? 0 : -1;
}

static ULONG start_session(procev_session *s, const procev_config *cfg)
{
    ULONG rc;
    props_reset(s);
    s->props.p.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    s->props.p.Wnode.ClientContext = QPC_TIMESTAMPS;
    if (cfg->session_guid != NULL) {
        s->props.p.Wnode.Guid = *cfg->session_guid; /* its permissions: --etw-access */
    }
    s->props.p.BufferSize = cfg->buffer_kb;
    s->props.p.MinimumBuffers = cfg->min_buffers;
    s->props.p.MaximumBuffers = cfg->max_buffers;
    s->props.p.FlushTimer = cfg->flush_s;
    s->props.p.LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    if (cfg->shared_buffers) {
        s->props.p.LogFileMode |= EVENT_TRACE_NO_PER_PROCESSOR_BUFFERING;
    }
    if (cfg->independent) {
        s->props.p.LogFileMode |= EVENT_TRACE_INDEPENDENT_SESSION_MODE;
    }
    s->props.p.LogFileNameOffset = 0; /* real-time only: no file (design 2.1) */
    rc = StartTraceW(&s->control, s->name, &s->props.p);
    if (rc != ERROR_SUCCESS) {
        s->control = 0;
    }
    return rc;
}

/* ETW calls this on the consumer thread for every event; it passes the record on. */
static VOID WINAPI on_event(PEVENT_RECORD rec)
{
    procev_session *s = rec->UserContext;
    s->callback(rec, s->context);
}

static DWORD WINAPI consume(LPVOID param)
{
    procev_session *s = param;
    wp_store_release_u32(&s->in_process_trace, 1u);
    s->codes.process_trace = ProcessTrace(&s->consumer, 1, NULL, NULL);
    wp_store_release_u32(&s->in_process_trace, 0u); /* returned: the session ended or was closed */
    return 0;
}

static wp_status open_consumer(procev_session *s, int priority)
{
    EVENT_TRACE_LOGFILEW lf;
    memset(&lf, 0, sizeof lf);
    lf.LoggerName = s->name;
    lf.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD |
                          PROCESS_TRACE_MODE_RAW_TIMESTAMP;
    lf.EventRecordCallback = on_event;
    lf.Context = s;
    s->consumer = OpenTraceW(&lf);
    if (s->consumer == INVALID_PROCESSTRACE_HANDLE) {
        s->codes.open = GetLastError();
        return WP_ERR_IO;
    }
    s->codes.open = ERROR_SUCCESS;
    s->thread = CreateThread(NULL, 0, consume, s, 0, NULL);
    if (s->thread == NULL) {
        s->codes.thread = GetLastError();
        return WP_ERR_IO;
    }
    s->codes.thread = ERROR_SUCCESS;
    s->codes.priority = ERROR_SUCCESS;
    if (priority != THREAD_PRIORITY_NORMAL && !SetThreadPriority(s->thread, priority)) {
        s->codes.priority = GetLastError(); /* recorded; the session runs at normal priority */
    }
    return WP_OK;
}

wp_status procev_start(procev_session *s, const procev_config *cfg, procev_callback cb, void *context)
{
    size_t len = wcslen(cfg->name);
    ULONG rc;

    memset(s, 0, sizeof *s);
    s->consumer = INVALID_PROCESSTRACE_HANDLE;
    s->codes.start = s->codes.leftover_stop = s->codes.enable = s->codes.open = s->codes.thread = PROCEV_NOT_REACHED;
    s->codes.priority = PROCEV_NOT_REACHED;
    s->codes.process_trace = s->codes.stop = s->codes.close = s->codes.query = PROCEV_NOT_REACHED;
    s->callback = cb;
    s->context = context;
    if (len == 0 || len >= PROCEV_NAME_MAX) {
        return WP_ERR_INVALID;
    }
    memcpy(s->name, cfg->name, (len + 1u) * sizeof(wchar_t));

    rc = start_session(s, cfg);
    if (rc == ERROR_ALREADY_EXISTS && cfg->stop_leftover) {
        /* Our own exact name: a session left by a crash of this same mode (design 2.4). */
        s->codes.leftover_found = true;
        s->codes.leftover_stop = stop_by_name(s);
        rc = start_session(s, cfg);
    }
    s->codes.start = rc;
    if (rc != ERROR_SUCCESS) {
        return WP_ERR_IO;
    }
    s->codes.enable = EnableTraceEx2(s->control, &procev_provider_guid, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                                     (UCHAR)PROCEV_LEVEL, PROCEV_KEYWORD_PROCESS, 0, 0, NULL);
    if (s->codes.enable != ERROR_SUCCESS || open_consumer(s, cfg->thread_priority) != WP_OK) {
        procev_stop(s, 5000u);
        return WP_ERR_IO;
    }
    return WP_OK;
}

bool procev_query(procev_session *s, procev_counts *out)
{
    if (s->control == 0) {
        return false;
    }
    props_reset(s);
    s->codes.query = ControlTraceW(s->control, NULL, &s->props.p, EVENT_TRACE_CONTROL_QUERY);
    if (s->codes.query != ERROR_SUCCESS) {
        return false;
    }
    counts_from_props(&s->props.p, out);
    return true;
}

void procev_stop(procev_session *s, uint32_t wait_ms)
{
    /* 1. Stop the session: providers stop writing, its final counters come back. */
    if (s->control != 0) {
        props_reset(s);
        s->codes.stop = ControlTraceW(s->control, NULL, &s->props.p, EVENT_TRACE_CONTROL_STOP);
        if (s->codes.stop == ERROR_SUCCESS) {
            counts_from_props(&s->props.p, &s->final_counts);
        }
        s->control = 0;
    }
    /* 2. Close the consumer, so ProcessTrace returns. */
    if (s->consumer != INVALID_PROCESSTRACE_HANDLE) {
        s->codes.close = CloseTrace(s->consumer);
        s->consumer = INVALID_PROCESSTRACE_HANDLE;
    }
    /* 3. Wait for the consumer thread to end. */
    if (s->thread != NULL) {
        if (WaitForSingleObject(s->thread, wait_ms) != WAIT_OBJECT_0) {
            s->codes.thread_timed_out = true; /* the thread still holds `s`: the caller
                                                 must not free it */
        }
        s->final_consumer_cycles = procev_consumer_cycles(s);
        CloseHandle(s->thread);
        s->thread = NULL;
    }
}

uint64_t procev_consumer_cycles(const procev_session *s)
{
    ULONG64 cycles = 0;
    if (s->thread == NULL) {
        return s->final_consumer_cycles;
    }
    if (!QueryThreadCycleTime(s->thread, &cycles)) {
        return 0;
    }
    return cycles;
}
