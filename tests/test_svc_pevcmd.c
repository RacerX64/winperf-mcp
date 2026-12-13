/*
 * test_svc_pevcmd.c - `--process-events on|off` (src/svc/svc_pevcmd.h) on fake operations:
 * every outcome and its exit code (owner, 2026-12-02, P2-3), the order of the steps (on: write,
 * grant, reload, wait; off: write, reload, confirmed stop, then the permission), nothing changed
 * when already there, the fallback's wording, and the three state lines at the end of every run.
 */
#include <stdio.h>
#include <string.h>

#include "support/check.h"
#include "svc/svc_pevcmd.h"

/* ---- a fake service --------------------------------------------------------------------------- */

static struct {
    bool elevated;
    inst_svc_state svc;
    int param_present;       /* 1 present, 0 absent, -1 unreadable */
    uint32_t param;
    bool grant;
    const char *fail_at;     /* write, grant, grant_remove, reload */
    bool pipe_ok;            /* the greeting can be read */
    uint8_t state;           /* what the service reports now */
    uint8_t state_after;     /* ... and after the reload has been handled */
    pevcmd_presence session, session_after;
    unsigned delay_s;        /* how long the service takes to act on the reload */
    bool reloaded;
    unsigned since_reload, sleeps;
    char calls[512];
    char said[16384];
} F;

static void rec(const char *what)
{
    size_t n = strlen(F.calls);
    (void)snprintf(F.calls + n, sizeof F.calls - n, "%s%s", n > 0 ? " " : "", what);
}

static bool failing(const char *what) { return F.fail_at != NULL && strcmp(F.fail_at, what) == 0; }

static bool f_elevated(void *c) { (void)c; return F.elevated; }
static int f_param_read(void *c, uint32_t *v) { (void)c; *v = F.param; return F.param_present; }

static wp_status f_param_write(void *c, uint32_t v)
{
    char what[16];
    (void)c;
    (void)snprintf(what, sizeof what, "write:%u", (unsigned)v);
    rec(what);
    if (failing("write")) return WP_ERR_IO;
    F.param_present = 1;
    F.param = v;
    return WP_OK;
}

static bool f_grant_present(void *c) { (void)c; return F.grant; }

static wp_status f_grant(void *c)
{
    (void)c;
    rec("grant");
    if (failing("grant")) return WP_ERR_IO;
    F.grant = true;
    return WP_OK;
}

static wp_status f_grant_remove(void *c)
{
    (void)c;
    rec("grant_remove");
    if (failing("grant_remove")) return WP_ERR_IO;
    F.grant = false;
    return WP_OK;
}

static inst_svc_state f_service_state(void *c) { (void)c; return F.svc; }

static wp_status f_send_reload(void *c)
{
    (void)c;
    rec("reload");
    if (failing("reload")) return WP_ERR_IO;
    F.reloaded = true;
    return WP_OK;
}

static bool f_report(void *c, procev_report *out, char *why, size_t cap)
{
    (void)c;
    if (!F.pipe_ok || F.svc != SS_RUNNING) {
        (void)snprintf(why, cap, "%s", "the pipe answered refused (Windows error 5)");
        return false;
    }
    memset(out, 0, sizeof *out);
    out->present = true;
    out->state = F.state;
    out->win_error = F.state == PEV_STATE_FAILED ? 1450u : 0u;
    out->step = F.state == PEV_STATE_FAILED ? 1u : 0u;
    return true;
}

static pevcmd_presence f_session_query(void *c) { (void)c; return F.session; }

static void f_sleep(void *c, uint32_t ms)
{
    (void)c;
    (void)ms;
    F.sleeps++;
    if (F.reloaded && ++F.since_reload >= F.delay_s) {
        F.state = F.state_after;
        F.session = F.session_after;
    }
}

static void f_say(void *c, const char *line)
{
    size_t n = strlen(F.said);
    (void)c;
    (void)snprintf(F.said + n, sizeof F.said - n, "%s\n", line);
}

static const pevcmd_ops OPS = {NULL, f_elevated, f_param_read, f_param_write, f_grant_present, f_grant, f_grant_remove,
                               f_service_state, f_send_reload, f_report, f_session_query, f_sleep, f_say};

static bool said(const char *t) { return strstr(F.said, t) != NULL; }

static unsigned count(const char *t)
{
    unsigned n = 0;
    const char *p = F.said;
    while ((p = strstr(p, t)) != NULL) {
        n++;
        p += strlen(t);
    }
    return n;
}

/* Process events off, the service running and answering on the pipe. */
static void off_running(void)
{
    memset(&F, 0, sizeof F);
    F.elevated = true;
    F.svc = SS_RUNNING;
    F.param_present = 1;
    F.param = 0;
    F.pipe_ok = true;
    F.state = F.state_after = PEV_STATE_DISABLED;
    F.session = F.session_after = PEV_SESSION_ABSENT;
    F.delay_s = 1;
}

/* Process events on and running. */
static void on_running(void)
{
    off_running();
    F.param = 1;
    F.grant = true;
    F.state = F.state_after = PEV_STATE_RUNNING;
    F.session = F.session_after = PEV_SESSION_PRESENT;
}

/* Every run ends with the three state lines (owner, P2-3). */
static bool three_lines(void) { return count("\nnow: ") + (strncmp(F.said, "now: ", 5) == 0) == 3u; }

/* ---- refusals ---------------------------------------------------------------------------------- */

static void test_refused(void)
{
    off_running();
    F.elevated = false;
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_NOT_ELEVATED && F.calls[0] == '\0' && said("elevated terminal"));
    off_running();
    F.svc = SS_NONE;
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_NOT_INSTALLED && F.calls[0] == '\0' &&
          said("--install-service --process-events on"));
    off_running();
    F.svc = SS_UNKNOWN;
    CHECK(pevcmd_run(&OPS, false) == PEVCMD_WIN_ERROR && F.calls[0] == '\0');
}

/* ---- on ---------------------------------------------------------------------------------------- */

static void test_on(void)
{
    /* the order: write, grant, reload, then wait for the service's own report */
    off_running();
    F.state_after = PEV_STATE_RUNNING;
    F.delay_s = 2;
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_OK);
    CHECK(strcmp(F.calls, "write:1 grant reload") == 0 && F.sleeps == 2);
    CHECK(said("set ProcessEvents 0 -> 1   (undo: winperf-mcp.exe --process-events off)"));
    CHECK(said("granted the session permission (printed above)   (undo: winperf-mcp.exe --process-events off)"));
    CHECK(said("the service reports the session running (after 2 s)"));
    CHECK(three_lines() && said("now: ProcessEvents = 1 (on)") && said("now: session permission present") &&
          said("now: session: running (the service's own report, from its greeting)"));

    /* already on: nothing changed */
    on_running();
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_OK && F.calls[0] == '\0' && said("already on: nothing changed") && three_lines());

    /* absent before: worded so */
    off_running();
    F.param_present = 0;
    F.state_after = PEV_STATE_RUNNING;
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_OK && said("set ProcessEvents absent -> 1"));

    /* switched on but failing: not "already on"; the reload retries; the failure is believed
     * only after PEVCMD_FAILED_AFTER_S */
    on_running();
    F.state = F.state_after = PEV_STATE_FAILED;
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_FAILED);
    CHECK(strcmp(F.calls, "reload") == 0 && F.sleeps == PEVCMD_FAILED_AFTER_S);
    CHECK(said("Windows error 1450 at StartTrace") && said("tries again every 10 minutes") && three_lines());

    /* an earlier failure still reported for a moment, then running: success */
    on_running();
    F.state = PEV_STATE_FAILED;
    F.state_after = PEV_STATE_RUNNING;
    F.delay_s = 2;
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_OK && F.sleeps == 2);

    /* no answer: 30 s, then exit 5 with where to look */
    off_running();
    F.state_after = PEV_STATE_DISABLED;
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_NO_ANSWER && F.sleeps == PEVCMD_WAIT_S && said("service.log") && three_lines());

    /* the service not running: only the switch and the permission */
    off_running();
    F.svc = SS_STOPPED;
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_NOT_RUNNING && strcmp(F.calls, "write:1 grant") == 0 && F.sleeps == 0);
    CHECK(said("the service is not running") && said("now: session: (the service is not running) ") && three_lines());

    /* the fallback: the pipe refuses; a session query by name, worded as presence */
    off_running();
    F.pipe_ok = false;
    F.session_after = PEV_SESSION_PRESENT;
    F.delay_s = 2;
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_OK);
    CHECK(said("a session named winperf-mcp-procevents is present (after 2 s; from a session query by name"));
    CHECK(said("the service's greeting could not be used: the pipe answered refused"));
    CHECK(!said("reports the session running"));

    /* Windows refusals stop at the step that failed */
    off_running();
    F.fail_at = "write";
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_WIN_ERROR && strcmp(F.calls, "write:1") == 0 && three_lines());
    off_running();
    F.fail_at = "grant";
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_WIN_ERROR && strcmp(F.calls, "write:1 grant") == 0 && said("Undo: --process-events off"));
    off_running();
    F.fail_at = "reload";
    CHECK(pevcmd_run(&OPS, true) == PEVCMD_WIN_ERROR && strcmp(F.calls, "write:1 grant reload") == 0 && F.sleeps == 0);
}

/* ---- off --------------------------------------------------------------------------------------- */

static void test_off(void)
{
    /* the order: write, reload, a confirmed stop, and only then the permission */
    on_running();
    F.state_after = PEV_STATE_DISABLED;
    F.delay_s = 3;
    CHECK(pevcmd_run(&OPS, false) == PEVCMD_OK);
    CHECK(strcmp(F.calls, "write:0 reload grant_remove") == 0 && F.sleeps == 3);
    CHECK(said("the service reports the session stopped (disabled) (after 3 s)"));
    CHECK(said("removed the session permission (printed above)   (undo: winperf-mcp.exe --process-events on)"));
    CHECK(three_lines() && said("now: ProcessEvents = 0 (off)") && said("now: session permission absent") &&
          said("now: session: disabled"));

    /* a stop not confirmed: the permission is kept, and how to remove it later */
    on_running();
    CHECK(pevcmd_run(&OPS, false) == PEVCMD_STOP_UNCONFIRMED);
    CHECK(strcmp(F.calls, "write:0 reload") == 0 && F.sleeps == PEVCMD_WAIT_S && F.grant);
    CHECK(said("--etw-access remove") && said("now: session permission present") && three_lines());

    /* already off (0, or absent): nothing changed */
    off_running();
    CHECK(pevcmd_run(&OPS, false) == PEVCMD_OK && F.calls[0] == '\0' && said("already off: nothing changed"));
    off_running();
    F.param_present = 0;
    CHECK(pevcmd_run(&OPS, false) == PEVCMD_OK && F.calls[0] == '\0' && said("now: ProcessEvents absent (off)"));

    /* off, but a permission left behind: removed after the confirmed stop */
    off_running();
    F.grant = true;
    CHECK(pevcmd_run(&OPS, false) == PEVCMD_OK && strcmp(F.calls, "reload grant_remove") == 0 &&
          said("ProcessEvents is already 0"));

    /* the service not running: the switch, then the permission; a leftover session is named */
    on_running();
    F.svc = SS_STOPPED;
    F.session = PEV_SESSION_PRESENT;
    CHECK(pevcmd_run(&OPS, false) == PEVCMD_NOT_RUNNING && strcmp(F.calls, "write:0 grant_remove") == 0);
    CHECK(said("logman stop winperf-mcp-procevents -ets") && three_lines());

    /* the fallback confirms a stop by absence, worded so */
    on_running();
    F.pipe_ok = false;
    F.session_after = PEV_SESSION_ABSENT;
    CHECK(pevcmd_run(&OPS, false) == PEVCMD_OK && strcmp(F.calls, "write:0 reload grant_remove") == 0);
    CHECK(said("a session named winperf-mcp-procevents is absent (from a session query by name) (after 1 s)"));

    /* a permission that cannot be removed after the stop */
    on_running();
    F.state_after = PEV_STATE_DISABLED;
    F.fail_at = "grant_remove";
    CHECK(pevcmd_run(&OPS, false) == PEVCMD_WIN_ERROR && said("--etw-access remove"));
}

int main(void)
{
    test_refused();
    test_on();
    test_off();
    return CHECK_DONE();
}
