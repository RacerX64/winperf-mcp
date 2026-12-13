/*
 * svc_etw_probe_win.c - Phase 7 Step 0: can the service's own token (D14: LocalSystem, no
 * privilege but SeChangeNotifyPrivilege, write-restricted SID) run the Kernel-Process
 * session? (build\p7-design.md sections 4.1 and 7)
 *
 * Runs only when both hold (owner's rule: no trace session in any build unless the
 * exception is enabled):
 *   - the service was started with the argument `probe-etw` (`sc start winperf-mcp probe-etw`,
 *     elevated), and
 *   - the switch is on: REG_DWORD `ProcessEvents` = 1 under the service's Parameters key
 *     (absent, 0 or unreadable: off).
 * It starts the probe session (winperf-mcp-procevents-probe) under our own session GUID, whose
 * permissions `--etw-access` grants to the service SID; enables the provider; opens a
 * consumer; counts events for 10 s; queries the session; stops in the design's order (2.4).
 * Each step's Win32 code goes to the service log on its own line ("not reached" when an
 * earlier step failed), next to the token lines the service writes at start. Then the service
 * carries on as usual. A plain start (boot, `sc start winperf-mcp`) never runs it.
 *
 * First run (2026-11-30, no grant): StartTrace 5 (access denied); nothing after it reached.
 *
 * The consumer thread only adds to `probe_counts`; the service thread reads it after
 * procev_stop has waited for that thread to end, so nothing is read while it is written.
 */
#include "svc/svc_win.h"

#include <string.h>

#include "core/procev_win.h"

#define PROBE_LISTEN_MS 10000u
#define PROBE_STOP_WAIT_MS 5000u

typedef struct probe_counts {
    unsigned long events;
    unsigned long start; /* event id 1 */
    unsigned long stop;  /* event id 2 */
} probe_counts;

static void on_probe_event(const EVENT_RECORD *rec, void *context)
{
    probe_counts *c = context;
    USHORT id = rec->EventHeader.EventDescriptor.Id;
    c->events++;
    c->start += id == 1u;
    c->stop += id == 2u;
}

/* argv[0] is the service's name; any later argument equal to "probe-etw" asks for the probe.
 * Compared by length first (lint rule 5: no strcmp-style compare in src/svc). */
bool svc_etw_probe_requested(DWORD argc, const LPWSTR *argv)
{
    static const wchar_t want[] = L"probe-etw";
    const size_t want_len = sizeof want / sizeof want[0] - 1u;
    DWORD i;
    for (i = 1; i < argc; i++) {
        if (argv[i] != NULL && wcslen(argv[i]) == want_len && memcmp(argv[i], want, want_len * sizeof(wchar_t)) == 0) {
            return true;
        }
    }
    return false;
}

/* The off switch (design 6): on only if the value exists, is a REG_DWORD and is 1. */
static bool switch_on(wp_log *log)
{
    DWORD value = 0, size = sizeof value;
    LSTATUS rc = RegGetValueW(HKEY_LOCAL_MACHINE, SVC_PARAMS_KEY, SVC_PROCESS_EVENTS_VALUE, RRF_RT_REG_DWORD, NULL, &value, &size);
    log_msg(log, LOG_INFO, "etw probe: switch ProcessEvents: %s (read %ld, value %lu)",
            rc == ERROR_SUCCESS && value == 1u ? "on" : "off", (long)rc, (unsigned long)value);
    return rc == ERROR_SUCCESS && value == 1u;
}

/* One line per step: its Win32 code, or "not reached". */
static void log_code(wp_log *log, const char *step, uint32_t code)
{
    if (code == PROCEV_NOT_REACHED) {
        log_msg(log, LOG_INFO, "etw probe: %s: not reached", step);
    } else {
        /* CloseTrace: ERROR_CTX_CLOSE_PENDING means success, ProcessTrace finishes what it holds */
        bool ok = code == ERROR_SUCCESS || code == ERROR_CTX_CLOSE_PENDING;
        log_msg(log, ok ? LOG_INFO : LOG_WARN, "etw probe: %s: %lu%s", step, (unsigned long)code,
                code == ERROR_CTX_CLOSE_PENDING ? " (ERROR_CTX_CLOSE_PENDING: success)" : "");
    }
}

void svc_etw_probe(wp_log *log)
{
    /* static: procev_session holds a 4 KiB properties buffer, kept off the stack; the probe
     * runs once, on the service thread only. */
    static procev_session s;
    static probe_counts c;
    procev_config cfg;
    procev_counts q;
    bool queried = false;
    wp_status st;

    if (!switch_on(log)) {
        log_msg(log, LOG_WARN, "etw probe: asked for, but the switch is off: no session started (D7)");
        return;
    }
    memset(&cfg, 0, sizeof cfg);
    memset(&c, 0, sizeof c);
    memset(&q, 0, sizeof q);
    cfg.name = PROCEV_NAME_PROBE;
    cfg.session_guid = &procev_session_guid;
    cfg.buffer_kb = 8u;
    cfg.min_buffers = 2u * GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    cfg.max_buffers = cfg.min_buffers + 16u;
    cfg.flush_s = 1u;
    cfg.stop_leftover = true; /* this exact name only */
    cfg.independent = true;   /* other sessions' failures must not drop our events (COLLECTOR_NOTES 20) */

    log_msg(log, LOG_INFO, "etw probe: starting %ls, session GUID %ls, keyword 0x10, level 4, independent, %lu x %lu KiB buffers (max %lu)",
            PROCEV_NAME_PROBE, PROCEV_SESSION_GUID_TEXT, (unsigned long)cfg.min_buffers, (unsigned long)cfg.buffer_kb,
            (unsigned long)cfg.max_buffers);
    st = procev_start(&s, &cfg, on_probe_event, &c);
    if (st == WP_OK) {
        Sleep(PROBE_LISTEN_MS);
        queried = procev_query(&s, &q);
    }
    procev_stop(&s, PROBE_STOP_WAIT_MS); /* safe after a failed start: stops what was started */

    log_code(log, "StartTrace", s.codes.start);
    if (s.codes.leftover_found) {
        log_code(log, "leftover of the same name, its stop", s.codes.leftover_stop);
    }
    log_code(log, "EnableTraceEx2", s.codes.enable);
    log_code(log, "OpenTrace", s.codes.open);
    log_code(log, "consumer thread", s.codes.thread);
    log_code(log, "ControlTrace QUERY", s.codes.query);
    log_code(log, "ControlTrace STOP", s.codes.stop);
    log_code(log, "CloseTrace", s.codes.close);
    log_code(log, "ProcessTrace", s.codes.process_trace);
    log_msg(log, LOG_INFO, "etw probe: consumer thread timed out: %s", s.codes.thread_timed_out ? "yes" : "no");
    if (st == WP_OK) {
        log_msg(log, LOG_INFO,
                "etw probe: %lu events in %lu s (id 1: %lu, id 2: %lu, other ids: %lu); query %s: %lu buffers of "
                "%lu KiB (min %lu, max %lu); at stop: lost %lu, realtime buffers lost %lu, buffers written %lu",
                c.events, (unsigned long)(PROBE_LISTEN_MS / 1000u), c.start, c.stop, c.events - c.start - c.stop,
                queried ? "ok" : "refused", (unsigned long)q.number_of_buffers, (unsigned long)q.buffer_kb,
                (unsigned long)q.minimum_buffers, (unsigned long)q.maximum_buffers,
                (unsigned long)s.final_counts.events_lost, (unsigned long)s.final_counts.realtime_buffers_lost,
                (unsigned long)s.final_counts.buffers_written);
    }
}
