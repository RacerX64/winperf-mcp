/*
 * svc_pevcmd.c - `--process-events on|off` (svc_pevcmd.h). Pure.
 * Tests: tests/test_svc_pevcmd.c (fake operations: every outcome, the order of the steps).
 */
#include "svc/svc_pevcmd.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static void sayf(const pevcmd_ops *o, const char *fmt, ...)
{
    char line[640];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    o->say(o->ctx, line);
}

/* What the command can see of the session right now, and from where. */
typedef struct observed {
    bool from_service;       /* the service's own report, from its greeting */
    procev_report rep;
    pevcmd_presence presence;/* otherwise: a session query by exact name */
    char why[200];           /* why the greeting was not used */
} observed;

static void observe(const pevcmd_ops *o, observed *ob)
{
    memset(ob, 0, sizeof *ob);
    if (o->report(o->ctx, &ob->rep, ob->why, sizeof ob->why) && ob->rep.present) {
        ob->from_service = true;
        return;
    }
    if (ob->why[0] == '\0') {
        (void)snprintf(ob->why, sizeof ob->why, "%s", "its greeting had no process-event state (an older service)");
    }
    ob->presence = o->session_query(o->ctx);
}

static void describe(const observed *ob, char *buf, size_t cap)
{
    if (ob->from_service) {
        if (ob->rep.state == PEV_STATE_FAILED) {
            (void)snprintf(buf, cap, "failed: Windows error %lu at %s (the service's own report, from its greeting)",
                           (unsigned long)ob->rep.win_error, procev_step_name(ob->rep.step));
        } else {
            (void)snprintf(buf, cap, "%s (the service's own report, from its greeting)", procev_state_name(ob->rep.state));
        }
        return;
    }
    (void)snprintf(buf, cap, "%s (from a session query by name; the service's greeting could not be used: %s)",
                   ob->presence == PEV_SESSION_PRESENT  ? "a session named " PROCEV_SESSION_NAME " is present"
                   : ob->presence == PEV_SESSION_ABSENT ? "a session named " PROCEV_SESSION_NAME " is absent"
                                                        : "unknown, the session query failed too",
                   ob->why);
}

/* Whatever happened: the resulting state in three lines (owner, P2-3). */
static void final_state(const pevcmd_ops *o)
{
    uint32_t v = 0;
    int r = o->param_read(o->ctx, &v);
    char state[400];
    observed ob;
    inst_svc_state ss = o->service_state(o->ctx);
    if (r == 1) {
        sayf(o, "now: ProcessEvents = %u (%s)", (unsigned)v, v == 1u ? "on" : v == 0u ? "off" : "off: only 1 is on");
    } else {
        sayf(o, "now: ProcessEvents %s (off)", r == 0 ? "absent" : "unreadable");
    }
    sayf(o, "now: session permission %s", o->grant_present(o->ctx)
                                              ? "present (NT SERVICE\\winperf-mcp, TRACELOG_CREATE_REALTIME on the session GUID)"
                                              : "absent");
    observe(o, &ob);
    describe(&ob, state, sizeof state);
    sayf(o, "now: session: %s%s", ss == SS_RUNNING ? "" : "(the service is not running) ", state);
}

static int done(const pevcmd_ops *o, int code)
{
    final_state(o);
    return code;
}

static const char *param_text(int r, uint32_t v, char *buf, size_t cap)
{
    if (r == 1) {
        (void)snprintf(buf, cap, "%u", (unsigned)v);
    } else {
        (void)snprintf(buf, cap, "%s", r == 0 ? "absent" : "unreadable");
    }
    return buf;
}

static int turn_on(const pevcmd_ops *o, int r, uint32_t v, bool grant, bool running, const observed *ob)
{
    char was[16];
    uint32_t t;
    bool is_on = r == 1 && v == 1u;
    if (is_on && grant &&
        (!running || (ob->from_service && ob->rep.state == PEV_STATE_RUNNING) ||
         (!ob->from_service && ob->presence == PEV_SESSION_PRESENT))) {
        o->say(o->ctx, "process events are already on: nothing changed");
        return done(o, PEVCMD_OK);
    }
    if (!is_on) {
        if (o->param_write(o->ctx, 1u) != WP_OK) {
            o->say(o->ctx, "error: ProcessEvents could not be written. Nothing else was changed.");
            return done(o, PEVCMD_WIN_ERROR);
        }
        sayf(o, "set ProcessEvents %s -> 1   (undo: winperf-mcp.exe --process-events off)", param_text(r, v, was, sizeof was));
    } else {
        o->say(o->ctx, "ProcessEvents is already 1");
    }
    if (!grant) {
        if (o->grant(o->ctx) != WP_OK) {
            o->say(o->ctx, "error: the session permission could not be granted (printed above). ProcessEvents is 1; "
                           "the service cannot start its session without the permission. Undo: --process-events off");
            return done(o, PEVCMD_WIN_ERROR);
        }
        o->say(o->ctx, "granted the session permission (printed above)   (undo: winperf-mcp.exe --process-events off)");
    } else {
        o->say(o->ctx, "the session permission is already present");
    }
    if (!running) {
        o->say(o->ctx, "the service is not running: it starts the session when it starts (Start-Service winperf-mcp)");
        return done(o, PEVCMD_NOT_RUNNING);
    }
    if (o->send_reload(o->ctx) != WP_OK) {
        o->say(o->ctx, "error: the service refused the reload (control code 200); it reads ProcessEvents again when it restarts");
        return done(o, PEVCMD_WIN_ERROR);
    }
    sayf(o, "asked the service to read ProcessEvents again (control code 200); waiting up to %u s", (unsigned)PEVCMD_WAIT_S);
    for (t = 1; t <= PEVCMD_WAIT_S; t++) {
        observed now;
        o->sleep_ms(o->ctx, 1000u);
        observe(o, &now);
        if (now.from_service && now.rep.state == PEV_STATE_RUNNING) {
            sayf(o, "the service reports the session running (after %u s)", (unsigned)t);
            return done(o, PEVCMD_OK);
        }
        if (now.from_service && now.rep.state == PEV_STATE_FAILED && t >= PEVCMD_FAILED_AFTER_S) {
            sayf(o, "the service reports the session failed: Windows error %lu at %s. It tries again every 10 minutes; "
                    "ProcessEvents and the permission stay on (undo: winperf-mcp.exe --process-events off)",
                 (unsigned long)now.rep.win_error, procev_step_name(now.rep.step));
            return done(o, PEVCMD_FAILED);
        }
        if (!now.from_service && now.presence == PEV_SESSION_PRESENT) {
            sayf(o, "a session named " PROCEV_SESSION_NAME " is present (after %u s; from a session query by name, "
                    "which does not prove events are delivered: server_info shows the service's own report)",
                 (unsigned)t);
            return done(o, PEVCMD_OK);
        }
    }
    sayf(o, "no answer within %u s: the service log says what happened "
            "(%%ProgramData%%\\winperf-mcp\\logs\\service.log). ProcessEvents and the permission stay on.",
         (unsigned)PEVCMD_WAIT_S);
    return done(o, PEVCMD_NO_ANSWER);
}

static int remove_grant(const pevcmd_ops *o)
{
    if (o->grant_remove(o->ctx) != WP_OK) {
        o->say(o->ctx, "error: the session permission could not be removed (printed above); try again with "
                       "winperf-mcp.exe --etw-access remove");
        return PEVCMD_WIN_ERROR;
    }
    o->say(o->ctx, "removed the session permission (printed above)   (undo: winperf-mcp.exe --process-events on)");
    return PEVCMD_OK;
}

static int turn_off(const pevcmd_ops *o, int r, uint32_t v, bool grant, bool running, const observed *ob)
{
    char was[16];
    uint32_t t;
    bool is_off = !(r == 1 && v == 1u);
    int code;
    if (is_off && !grant &&
        (!running || (ob->from_service && ob->rep.state == PEV_STATE_DISABLED) ||
         (!ob->from_service && ob->presence == PEV_SESSION_ABSENT))) {
        o->say(o->ctx, "process events are already off: nothing changed");
        return done(o, PEVCMD_OK);
    }
    if (!(r == 1 && v == 0u)) {
        if (o->param_write(o->ctx, 0u) != WP_OK) {
            o->say(o->ctx, "error: ProcessEvents could not be written. Nothing else was changed.");
            return done(o, PEVCMD_WIN_ERROR);
        }
        sayf(o, "set ProcessEvents %s -> 0   (undo: winperf-mcp.exe --process-events on)", param_text(r, v, was, sizeof was));
    } else {
        o->say(o->ctx, "ProcessEvents is already 0");
    }
    if (!running) {
        code = grant ? remove_grant(o) : PEVCMD_OK;
        if (!grant) o->say(o->ctx, "the session permission is already absent");
        if (o->session_query(o->ctx) == PEV_SESSION_PRESENT) {
            o->say(o->ctx, "note: a session named " PROCEV_SESSION_NAME " is present although the service is not running "
                           "(left by a crash?). It keeps its kernel buffers until stopped: "
                           "logman stop " PROCEV_SESSION_NAME " -ets   (elevated)");
        }
        o->say(o->ctx, "the service is not running: it reads ProcessEvents when it starts");
        return done(o, code != PEVCMD_OK ? code : PEVCMD_NOT_RUNNING);
    }
    if (o->send_reload(o->ctx) != WP_OK) {
        o->say(o->ctx, "error: the service refused the reload (control code 200); the session permission is kept until "
                       "a stop is confirmed (winperf-mcp.exe --process-events off again, or Restart-Service winperf-mcp)");
        return done(o, PEVCMD_WIN_ERROR);
    }
    sayf(o, "asked the service to read ProcessEvents again (control code 200); waiting up to %u s for the stop",
         (unsigned)PEVCMD_WAIT_S);
    for (t = 1; t <= PEVCMD_WAIT_S; t++) {
        observed now;
        o->sleep_ms(o->ctx, 1000u);
        observe(o, &now);
        if ((now.from_service && now.rep.state == PEV_STATE_DISABLED) ||
            (!now.from_service && now.presence == PEV_SESSION_ABSENT)) {
            sayf(o, "%s (after %u s)",
                 now.from_service ? "the service reports the session stopped (disabled)"
                                  : "a session named " PROCEV_SESSION_NAME " is absent (from a session query by name)",
                 (unsigned)t);
            code = grant ? remove_grant(o) : PEVCMD_OK;
            if (!grant) o->say(o->ctx, "the session permission is already absent");
            return done(o, code);
        }
    }
    sayf(o, "the stop was not confirmed within %u s: the session permission is kept. Once the session has stopped "
            "(server_info, or logman query -ets), remove it with:  winperf-mcp.exe --etw-access remove",
         (unsigned)PEVCMD_WAIT_S);
    return done(o, PEVCMD_STOP_UNCONFIRMED);
}

int pevcmd_run(const pevcmd_ops *o, bool on)
{
    uint32_t v = 0;
    int r;
    bool grant, running;
    inst_svc_state ss;
    observed ob;

    if (!o->elevated(o->ctx)) {
        sayf(o, "error: --process-events %s changes the system: run it from an elevated terminal (Run as administrator). "
                "Nothing changed.", on ? "on" : "off");
        return PEVCMD_NOT_ELEVATED;
    }
    ss = o->service_state(o->ctx);
    if (ss == SS_NONE) {
        sayf(o, "error: the service is not installed. Nothing changed. To install it with this setting: "
                "winperf-mcp.exe --install-service --process-events %s", on ? "on" : "off");
        return PEVCMD_NOT_INSTALLED;
    }
    if (ss == SS_UNKNOWN) {
        o->say(o->ctx, "error: the Service Control Manager could not be asked about the service. Nothing changed.");
        return PEVCMD_WIN_ERROR;
    }
    r = o->param_read(o->ctx, &v);
    grant = o->grant_present(o->ctx);
    running = ss == SS_RUNNING;
    memset(&ob, 0, sizeof ob);
    if (running) observe(o, &ob);
    return on ? turn_on(o, r, v, grant, running, &ob) : turn_off(o, r, v, grant, running, &ob);
}
