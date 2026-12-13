/*
 * svc_main_win.c - the Windows service (design section 1; DESIGN.md D14, D18, D19).
 *
 * Sources (Microsoft Learn; COLLECTOR_NOTES 17.10): StartServiceCtrlDispatcherW,
 * ServiceMain, RegisterServiceCtrlHandlerExW, LPHANDLER_FUNCTION_EX, SetServiceStatus,
 * SERVICE_STATUS. The log folder and the token report: svc_files_win.c.
 *
 * Threads (D18): the SCM calls `handler` on the process's main thread, inside
 * StartServiceCtrlDispatcherW; everything else runs on the thread the SCM starts for
 * service_main. They share exactly three things, each safe without a lock:
 *   - `wake`, an auto-reset event (a kernel object): the handler sets it;
 *   - `pending`, a 32-bit word of SVC_PEND_* flags (svc_pending.h): OR-ed in by the handler,
 *     taken whole and cleared by the service thread. A request is a bit, not a count, so any
 *     number of reloads during a reload give exactly one more (tests/test_svc_pending.c);
 *   - `session_event`, a LONG with the last session change (type and session id) for one
 *     debug log line: InterlockedExchange both ways.
 * Every SetServiceStatus call is made by the service thread. Phase 7 (D18, D20): the ETW consumer
 * thread shares only its event queue with the service thread (svc_procev_win.c).
 *
 * The one file-level variable (`the_runtime`): service_main receives no context pointer from
 * the SCM, and the collector table's sleep_ms takes none, so both reach the service's state
 * through it. It is set once before the dispatcher starts and cleared after it returns.
 */
#include "svc/svc_main.h"

#include "svc/svc_win.h"

#include <winsvc.h>
#include <sddl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/mem.h"
#include "core/platform.h"
#include "core/sched.h"
#include "svc/pipe_win.h"
#include "svc/svc_dispatch.h"
#include "svc/svc_history.h"
#include "svc/svc_pending.h"
#include "svc/svc_procev.h"
#include "tools/schemas.h"
#include "tools/tool_ctx.h"
#include "version.h"

#define IDLE_WAIT_MS 1000u      /* the loop wakes at least this often */
#define PIPE_RETRY_MS 60000u    /* a taken pipe name is tried again this often (design 3.1) */
#define STOP_DRAIN_MS 2000u     /* last replies get this long to be read after a stop (SCM hint 5 s) */

/* Exit codes reported to the SCM as service-specific errors (sc.exe query shows them). */
enum { EXIT_NO_USER = 1, EXIT_BAD_USER = 2, EXIT_PIPE_SETUP = 3 };

typedef struct svc_runtime {
    log_level level;
    bool gpu_vendor_off;
    wp_log log;
    SERVICE_STATUS_HANDLE status_handle;
    SERVICE_STATUS status;
    HANDLE wake;                  /* shared with the handler */
    volatile uint32_t pending;    /* shared with the handler: SVC_PEND_* (svc_pending.h) */
    volatile LONG session_event;  /* shared with the handler */
    collector_ops ops;            /* collector_ops_win, with the service's sleep */
    tool_ctx tools;
    svc_loop loop;                /* 256 KiB: the runtime is allocated, never on the stack */
    ev_names names;               /* this PC's names, for the log lines' masks (Phase 12a item 5) */
    svc_loop_ops loop_ops;
    svc_pipe pipe;
    svc_history hist;             /* the history sampler and its ring (design 8) */
    svc_procev pev;               /* the process-event session (D20); its own thread shares only a queue */
    PSID allowed;                 /* LocalFree */
    char allowed_text[200];
    char service_text[200];       /* NT SERVICE\winperf-mcp as text */
    bool stopping;
    uint64_t pipe_retry_ms;
} svc_runtime;

static svc_runtime *the_runtime;

/* ---- status --------------------------------------------------------------------------------- */

static void report(svc_runtime *rt, DWORD state, DWORD wait_hint)
{
    rt->status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    rt->status.dwCurrentState = state;
    rt->status.dwControlsAccepted = state == SERVICE_RUNNING
                                        ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN | SERVICE_ACCEPT_POWEREVENT |
                                              SERVICE_ACCEPT_SESSIONCHANGE | SERVICE_ACCEPT_TIMECHANGE
                                        : 0u;
    rt->status.dwWaitHint = wait_hint;
    rt->status.dwCheckPoint = state == SERVICE_RUNNING || state == SERVICE_STOPPED ? 0u : rt->status.dwCheckPoint + 1u;
    (void)SetServiceStatus(rt->status_handle, &rt->status);
}

static void report_stopped(svc_runtime *rt, DWORD code)
{
    rt->status.dwWin32ExitCode = code != 0 ? ERROR_SERVICE_SPECIFIC_ERROR : NO_ERROR;
    rt->status.dwServiceSpecificExitCode = code;
    log_msg(&rt->log, code != 0 ? LOG_ERROR : LOG_INFO, "service stopped%s", code != 0 ? " after a start failure" : "");
    log_close(&rt->log); /* after STOPPED the SCM may end the process at any time */
    report(rt, SERVICE_STOPPED, 0);
}

/* ---- the control handler (main thread) ------------------------------------------------------ */

static DWORD WINAPI handler(DWORD control, DWORD type, LPVOID data, LPVOID context)
{
    svc_runtime *rt = context;
    uint32_t flag;
    switch (control) {
    case SERVICE_CONTROL_INTERROGATE:
        return NO_ERROR;
    case SERVICE_CONTROL_STOP:
    case SERVICE_CONTROL_SHUTDOWN:
        flag = SVC_PEND_STOP;
        break;
    case SERVICE_CONTROL_POWEREVENT:
        if (type == PBT_APMSUSPEND) {
            flag = SVC_PEND_SUSPEND;
        } else if (type == PBT_APMRESUMEAUTOMATIC) {
            flag = SVC_PEND_RESUME;
        } else {
            return NO_ERROR;
        }
        break;
    case SERVICE_CONTROL_SESSIONCHANGE:
        if (data != NULL) {
            DWORD id = ((const WTSSESSION_NOTIFICATION *)data)->dwSessionId;
            (void)InterlockedExchange(&rt->session_event, (LONG)(((type & 0x7Fu) << 24) | (id & 0xFFFFFFu)));
        }
        flag = SVC_PEND_SESSION;
        break;
    case SERVICE_CONTROL_TIMECHANGE:
        flag = SVC_PEND_TIME;
        break;
    case SVC_CONTROL_RELOAD: /* re-read ProcessEvents, nothing else (COLLECTOR_NOTES 21) */
        flag = SVC_PEND_RELOAD;
        break;
    default:
        return ERROR_CALL_NOT_IMPLEMENTED;
    }
    svc_pending_set(&rt->pending, flag);
    (void)SetEvent(rt->wake);
    return NO_ERROR;
}

/* ---- the service thread's wait -------------------------------------------------------------- */

static void take_pending(svc_runtime *rt)
{
    uint32_t f = svc_pending_take(&rt->pending); /* before the work: a request during it comes next time */
    if ((f & SVC_PEND_SUSPEND) != 0) {
        log_msg(&rt->log, LOG_INFO, "power: suspend");
        svc_loop_suspend(&rt->loop);
        svc_history_power(&rt->hist, true);
    }
    if ((f & SVC_PEND_RESUME) != 0) {
        log_msg(&rt->log, LOG_INFO, "power: resumed");
        svc_history_power(&rt->hist, false);
        svc_procev_resumed(&rt->pev, &rt->log);
    }
    if ((f & SVC_PEND_RELOAD) != 0 && !rt->stopping) {
        svc_procev_reload(&rt->pev, &rt->log);
    }
    if ((f & SVC_PEND_TIME) != 0) {
        log_msg(&rt->log, LOG_INFO, "the system time was changed");
        svc_history_break(&rt->hist, HIST_GAP_CLOCK_CHANGED);
    }
    if ((f & SVC_PEND_SESSION) != 0) {
        LONG s = InterlockedExchange(&rt->session_event, 0);
        log_msg(&rt->log, LOG_DEBUG, "session change: type %ld, session %ld", (long)((s >> 24) & 0x7F), (long)(s & 0xFFFFFF));
    }
    if ((f & SVC_PEND_STOP) != 0 && !rt->stopping) {
        rt->stopping = true;
        log_msg(&rt->log, LOG_INFO, "stop requested");
        report(rt, SERVICE_STOP_PENDING, 5000);
        svc_loop_stop(&rt->loop);
    }
}

/* Wait at most `timeout` ms for one event, handle it, then the deadlines. */
static void pump(svc_runtime *rt, DWORD timeout)
{
    HANDLE hs[1 + SVC_MAX_CONNS];
    DWORD n = 0, r;
    size_t i;
    hs[n++] = rt->wake;
    if (rt->pipe.ready) {
        const HANDLE *ev = svc_pipe_events(&rt->pipe);
        for (i = 0; i < SVC_MAX_CONNS; i++) hs[n++] = ev[i];
    }
    r = WaitForMultipleObjects(n, hs, FALSE, timeout);
    if (r > WAIT_OBJECT_0 && r < WAIT_OBJECT_0 + n) {
        svc_pipe_complete(&rt->pipe, (size_t)(r - WAIT_OBJECT_0 - 1u));
    } else if (r == WAIT_FAILED) {
        log_msg(&rt->log, LOG_ERROR, "wait failed (error %lu)", (unsigned long)GetLastError());
        Sleep(100); /* never spin */
    }
    take_pending(rt);
    svc_loop_check_timeouts(&rt->loop);
    svc_procev_tick(&rt->pev, &rt->log, rt->hist.ready ? &rt->hist.budget : NULL, platform_steady_us());
    svc_history_tick(&rt->hist, &rt->log, &rt->pev, rt->loop.counts.calls,
                     tool_ctx_vendor_loaded(&rt->tools)); /* also inside a tool's window: never misses a tick */
}

/* At most `cap` ms, and no later than the next connection deadline. */
static DWORD wait_ms(const svc_runtime *rt, uint64_t cap)
{
    uint64_t now = GetTickCount64(), next = svc_loop_next_deadline(&rt->loop);
    cap = svc_history_wait_ms(&rt->hist, cap > UINT32_MAX ? UINT32_MAX : (uint32_t)cap);
    cap = svc_procev_wait_ms(&rt->pev, (uint32_t)cap); /* the drain's due time too */
    if (next != UINT64_MAX) {
        if (next <= now) return 0;
        if (next - now < cap) cap = next - now;
    }
    return (DWORD)cap;
}

/* The collector table's sleep in the service: the loop keeps running (no calls start), and a
 * stop or a suspend ends the window early (design section 7). */
static void svc_sleep(uint32_t ms)
{
    svc_runtime *rt = the_runtime;
    uint64_t end = GetTickCount64() + ms;
    if (rt == NULL) {
        Sleep(ms);
        return;
    }
    for (;;) {
        uint64_t now = GetTickCount64();
        if (now >= end || svc_loop_window_aborted(&rt->loop)) return;
        pump(rt, wait_ms(rt, end - now));
    }
}

/* ---- the loop's operations -------------------------------------------------------------------- */

static uint64_t op_now(void *ctx) { (void)ctx; return GetTickCount64(); }
static svc_refusal op_identify(void *ctx, size_t i) { return svc_pipe_identify(&((svc_runtime *)ctx)->pipe, i); }
static void op_close(void *ctx, size_t i) { svc_pipe_disconnect(&((svc_runtime *)ctx)->pipe, i); }

static void op_pev(void *ctx, procev_report *out) { svc_procev_report_fill(&((svc_runtime *)ctx)->pev, out); }

static wp_status op_write(void *ctx, size_t i, const uint8_t *data, size_t len)
{
    return svc_pipe_write(&((svc_runtime *)ctx)->pipe, i, data, len);
}

static wp_status op_dispatch(void *ctx, size_t conn, arena *a, const pipe_request *q, uint8_t **frame, size_t *len)
{
    svc_runtime *rt = ctx;
    uint32_t session = conn < SVC_MAX_CONNS ? (uint32_t)rt->pipe.client_session[conn] : 0xFFFFFFFFu;
    return svc_dispatch(&rt->tools, &rt->log, a, q, session, frame, len);
}

/* ---- start ------------------------------------------------------------------------------------ */

/* The installing user, from the service's Parameters key (written by --install-service). */
static DWORD read_allowed_user(svc_runtime *rt)
{
    wchar_t text[200];
    DWORD size = sizeof text;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, SVC_PARAMS_KEY, SVC_ALLOWED_USER_VALUE, RRF_RT_REG_SZ, NULL, text, &size) !=
        ERROR_SUCCESS) {
        log_msg(&rt->log, LOG_ERROR, "no %s in the service's Parameters key: reinstall the service", "AllowedUserSid");
        return EXIT_NO_USER;
    }
    if (!svc_utf8(text, rt->allowed_text, sizeof rt->allowed_text) || !ConvertStringSidToSidW(text, &rt->allowed)) {
        log_msg(&rt->log, LOG_ERROR, "AllowedUserSid is not a SID");
        return EXIT_BAD_USER;
    }
    return 0;
}

static DWORD start(svc_runtime *rt)
{
    DWORD code;
    log_init(&rt->log, rt->level);
    rt->log.to_stderr = 0; /* a service has no console */
    svc_open_log(&rt->log);
    log_msg(&rt->log, LOG_INFO, "%s %s service starting, build %s, pid %lu, %s", WP_SERVER_NAME, WP_SERVER_VERSION,
            wp_build_id, (unsigned long)GetCurrentProcessId(), platform_is_elevated() ? "elevated" : "not elevated");
    rt->loop_ops.write_restricted = svc_log_token(&rt->log); /* D14: reported in the hello, never a reason to stop */
    if ((code = read_allowed_user(rt)) != 0) return code;

    rt->ops = collector_ops_win;
    rt->ops.sleep_ms = svc_sleep;
    tool_ctx_init(&rt->tools, &rt->ops, &rt->log);
    rt->tools.gpu_vendor_off = rt->gpu_vendor_off;

    rt->loop_ops.ctx = rt;
    rt->loop_ops.now_ms = op_now;
    rt->loop_ops.identify = op_identify;
    rt->loop_ops.write = op_write;
    rt->loop_ops.close = op_close;
    rt->loop_ops.pev = op_pev; /* the hello carries the process-event state (P2-2) */
    rt->loop_ops.dispatch = op_dispatch;
    svc_loop_init(&rt->loop, &rt->loop_ops, &rt->log, WP_SERVER_VERSION, wp_build_id, (uint32_t)GetCurrentProcessId());
    ev_this_pc_names(&rt->names); /* read locally (GetComputerNameExW); the log's masks use them */
    rt->loop.names = &rt->names;
    if (!svc_own_sid(rt->service_text, sizeof rt->service_text)) {
        log_msg(&rt->log, LOG_ERROR, "the service's own SID could not be resolved");
        return EXIT_PIPE_SETUP;
    }
    if (svc_pipe_init(&rt->pipe, &rt->loop, &rt->log, rt->allowed, rt->allowed_text, rt->service_text) != WP_OK) {
        return EXIT_PIPE_SETUP;
    }
    if (svc_pipe_open(&rt->pipe) != WP_OK) {
        rt->pipe_retry_ms = GetTickCount64() + PIPE_RETRY_MS; /* keep running; try again (design 1.4) */
    }
    return 0;
}

/* ---- run and stop ------------------------------------------------------------------------------ */

static void run(svc_runtime *rt)
{
    while (!rt->stopping) {
        pump(rt, wait_ms(rt, IDLE_WAIT_MS));
        while (svc_loop_run_next(&rt->loop)) {
            /* each call runs to its end (its window pumps the loop meanwhile) */
        }
        if (!rt->pipe.ready && !rt->stopping && GetTickCount64() >= rt->pipe_retry_ms) {
            if (svc_pipe_open(&rt->pipe) != WP_OK) {
                /* every 60 s from the first failure, on that grid (core/sched.h) */
                rt->pipe_retry_ms = sched_after(rt->pipe_retry_ms, PIPE_RETRY_MS, GetTickCount64());
            }
        }
    }
}

/* A checkpoint while the process-event session stops (D20: the SCM gets a wait hint). */
static void stop_hint(void *ctx, uint32_t ms)
{
    report((svc_runtime *)ctx, SERVICE_STOP_PENDING, ms);
}

static void finish(svc_runtime *rt)
{
    uint64_t end = GetTickCount64() + STOP_DRAIN_MS;
    while (svc_loop_draining(&rt->loop) && GetTickCount64() < end) {
        pump(rt, wait_ms(rt, end - GetTickCount64()));
    }
    svc_loop_close_all(&rt->loop);
    svc_pipe_close(&rt->pipe);
    rt->tools.history = NULL;
    tool_ctx_close(&rt->tools);
    svc_procev_close(&rt->pev, &rt->log, stop_hint, rt); /* STOP, CloseTrace, the thread joined: then STOPPED */
    svc_history_close(&rt->hist);
    log_msg(&rt->log, LOG_INFO, "%lu calls, %lu refused connections, %lu timeouts, %lu bad frames",
            (unsigned long)rt->loop.counts.calls, (unsigned long)rt->loop.counts.refused,
            (unsigned long)rt->loop.counts.timeouts, (unsigned long)rt->loop.counts.bad_frames);
}

static VOID WINAPI service_main(DWORD argc, LPWSTR *argv)
{
    svc_runtime *rt = the_runtime;
    DWORD code;
    rt->status_handle = RegisterServiceCtrlHandlerExW(SVC_NAME, handler, rt);
    if (rt->status_handle == NULL) return;
    report(rt, SERVICE_START_PENDING, 10000);
    if ((code = start(rt)) != 0) {
        report_stopped(rt, code);
        return;
    }
    report(rt, SERVICE_RUNNING, 0); /* early: ServiceMain runs at the lowest priority until then */
    log_msg(&rt->log, LOG_INFO, "service running");
    if (svc_etw_probe_requested(argc, argv)) {
        svc_etw_probe(&rt->log); /* Phase 7 Step 0: `sc start winperf-mcp probe-etw` only */
    }
    svc_history_start(&rt->hist, &rt->log); /* after RUNNING: its calibration needs a normal priority */
    rt->tools.history = svc_history_view(&rt->hist); /* NULL if it did not start */
    svc_procev_init(&rt->pev, &rt->log, rt->hist.ready ? rt->hist.cycles_per_us : 0.0,
                    rt->hist.ready ? &rt->hist.sampler : NULL); /* D20: reads the switch */
    if (rt->tools.history != NULL) {
        rt->hist.view.refresh = svc_procev_refresh; /* history drains delivered events first */
        rt->hist.view.refresh_ctx = &rt->pev;
        rt->hist.view.pev_status = svc_procev_tool_status; /* liveness for metric=processes (P3) */
        rt->hist.view.pev_ctx = &rt->pev;
    }
    run(rt);
    finish(rt);
    report_stopped(rt, 0);
}

int svc_main(log_level level, bool gpu_vendor_off)
{
    static wchar_t name[] = SVC_NAME;
    SERVICE_TABLE_ENTRYW table[2];
    svc_runtime *rt = wp_mem_calloc(1, sizeof *rt); /* about 370 KiB, once; counted (core/mem.h) */
    int code = 0;
    if (rt == NULL) return 1;
    rt->level = level;
    rt->gpu_vendor_off = gpu_vendor_off;
    rt->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (rt->wake == NULL) {
        wp_mem_free(rt);
        return 1;
    }
    the_runtime = rt;
    table[0].lpServiceName = name;
    table[0].lpServiceProc = service_main;
    table[1].lpServiceName = NULL;
    table[1].lpServiceProc = NULL;
    if (!StartServiceCtrlDispatcherW(table)) {
        DWORD e = GetLastError();
        static const char msg[] = "error: --service runs only under the Windows Service Control Manager.\n"
                                  "Install it from an elevated terminal (docs/BUILDING.md); clients start the stdio mode.\n";
        if (e == ERROR_FAILED_SERVICE_CONTROLLER_CONNECT) {
            platform_write_stderr(msg, sizeof msg - 1u);
            code = 2;
        } else {
            code = 1;
        }
    }
    the_runtime = NULL;
    CloseHandle(rt->wake);
    if (rt->allowed != NULL) LocalFree(rt->allowed);
    wp_mem_free(rt);
    return code;
}
