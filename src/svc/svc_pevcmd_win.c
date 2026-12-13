/*
 * svc_pevcmd_win.c - the Windows operations behind `--process-events on|off` (svc_pevcmd.h
 * decides the order and the outcomes).
 *
 * Sources (Microsoft Learn): OpenSCManagerW, OpenServiceW (SERVICE_USER_DEFINED_CONTROL),
 * ControlService (a control code from 128 to 255 is user-defined; the service's handler gets
 * it), RegGetValueW / RegSetKeyValueW (svc_install_win.c), ControlTraceW QUERY by name
 * (procev_win.c), Sleep. The state comes from the service's pipe greeting (svc_client_win.c),
 * the same one server_info reads.
 */
#include "svc/svc_install_win.h"
#include "svc/svc_main.h"
#include "svc/svc_pevcmd.h"
#include "svc/svc_win.h"

#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/platform.h"
#include "core/procev_win.h"
#include "svc/svc_client_win.h"
#include "svc/svc_pending.h" /* SVC_CONTROL_RELOAD */
#include "svc/svc_policy.h"  /* svc_state_names */

static bool p_elevated(void *ctx) { (void)ctx; return platform_is_elevated(); }
static bool p_grant_present(void *ctx) { (void)ctx; return svc_etw_access_present(); }
static wp_status p_grant(void *ctx) { (void)ctx; return svc_etw_access_grant_install(); }
static wp_status p_grant_remove(void *ctx) { (void)ctx; return svc_etw_access_remove(); }
static void p_sleep(void *ctx, uint32_t ms) { (void)ctx; Sleep(ms); }

static wp_status p_send_reload(void *ctx)
{
    inst_win *w = ctx;
    SERVICE_STATUS st;
    SC_HANDLE s;
    BOOL ok;
    if (w->scm == NULL || (s = OpenServiceW(w->scm, SVC_NAME, SERVICE_USER_DEFINED_CONTROL)) == NULL) {
        char line[160];
        (void)snprintf(line, sizeof line, "  OpenServiceW (user-defined control): Windows error %lu", (unsigned long)GetLastError());
        inst_win_say(w, line);
        return WP_ERR_IO;
    }
    ok = ControlService(s, SVC_CONTROL_RELOAD, &st);
    if (!ok) {
        char line[160];
        (void)snprintf(line, sizeof line, "  ControlService(%u): Windows error %lu", (unsigned)SVC_CONTROL_RELOAD,
                       (unsigned long)GetLastError());
        inst_win_say(w, line);
    }
    CloseServiceHandle(s);
    return ok ? WP_OK : WP_ERR_IO;
}

/* The greeting, read exactly as the front-end reads it for server_info. */
static bool p_report(void *ctx, procev_report *out, char *why, size_t cap)
{
    arena a;
    HANDLE pipe = INVALID_HANDLE_VALUE;
    svc_client_info info;
    svc_state st;
    (void)ctx;
    memset(out, 0, sizeof *out);
    memset(&info, 0, sizeof info);
    arena_init(&a, 256u * 1024u);
    st = svc_client_open(&a, &pipe, &info);
    if (pipe != INVALID_HANDLE_VALUE) svc_client_close(pipe); /* the greeting is all we need */
    if (info.pev.present && (st == SVC_STATE_RUNNING || st == SVC_STATE_VERSION_MISMATCH)) {
        *out = info.pev;
        arena_free(&a);
        return true;
    }
    if (st == SVC_STATE_RUNNING || st == SVC_STATE_VERSION_MISMATCH) {
        (void)snprintf(why, cap, "%s", "its greeting had no process-event state (an older service)");
    } else {
        (void)snprintf(why, cap, "the pipe answered %s%s (Windows error %lu)", svc_state_names[st],
                       st == SVC_STATE_REFUSED ? ": this account is not the service's allowed user" : "",
                       (unsigned long)info.win_error);
    }
    arena_free(&a);
    return false;
}

static pevcmd_presence p_session_query(void *ctx)
{
    unsigned long rc = 0;
    int r = procev_present_by_name(PROCEV_NAME_SERVICE, &rc);
    if (r < 0) {
        char line[160];
        (void)snprintf(line, sizeof line, "  session query by name: Windows error %lu", rc);
        inst_win_say(ctx, line);
        return PEV_SESSION_UNKNOWN;
    }
    return r == 1 ? PEV_SESSION_PRESENT : PEV_SESSION_ABSENT;
}

int svc_pevcmd_main(bool on)
{
    static inst_win w; /* the SCM handle and the service SID; about 20 KiB, off the stack */
    pevcmd_ops o;
    int code;
    memset(&w, 0, sizeof w);
    memset(&o, 0, sizeof o);
    w.scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT); /* NULL unelevated: refused first anyway */
    o.ctx = &w;
    o.elevated = p_elevated;
    o.param_read = inst_win_pev_read;
    o.param_write = inst_win_pev_write;
    o.grant_present = p_grant_present;
    o.grant = p_grant;
    o.grant_remove = p_grant_remove;
    o.service_state = inst_win_service_state;
    o.send_reload = p_send_reload;
    o.report = p_report;
    o.session_query = p_session_query;
    o.sleep_ms = p_sleep;
    o.say = inst_win_say;
    code = pevcmd_run(&o, on);
    if (w.scm != NULL) CloseServiceHandle(w.scm);
    return code;
}
