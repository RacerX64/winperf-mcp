/*
 * svc_scm_win.c - registering, configuring, starting, stopping and deleting the service
 * (svc_install_win.h; design 1.3, 1.4, 2.2).
 *
 * Sources (Microsoft Learn): OpenSCManagerW, OpenServiceW, CreateServiceW,
 * ChangeServiceConfigW, ChangeServiceConfig2W with SERVICE_CONFIG_DESCRIPTION,
 * _DELAYED_AUTO_START_INFO, _FAILURE_ACTIONS (SC_ACTION_RESTART needs SERVICE_START on the
 * handle), _FAILURE_ACTIONS_FLAG, _REQUIRED_PRIVILEGES_INFO, _SERVICE_SID_INFO;
 * QueryServiceStatusEx, ControlService, StartServiceW, DeleteService, RegCreateKeyExW,
 * RegSetValueExW, LookupAccountNameW, ConvertSidToStringSidW.
 */
#include "svc/svc_install_win.h"

#include <sddl.h>
#include <stdio.h>
#include <string.h>

#define DISPLAY_NAME L"winperf-mcp diagnostics (read-only)"
#define DESCRIPTION L"Read-only Windows performance diagnostics for AI assistants (winperf-mcp). It measures; it never changes anything."
#define STOP_WAIT_MS 30000u

static void err(inst_win *w, const char *what)
{
    char line[200];
    (void)snprintf(line, sizeof line, "  %s failed: Windows error %lu", what, (unsigned long)GetLastError());
    inst_win_say(w, line);
}

static SC_HANDLE open_service(inst_win *w, DWORD access)
{
    return OpenServiceW(w->scm, SVC_NAME, access);
}

static void binary_path(const inst_win *w, wchar_t *out, size_t cap)
{
    /* quoted: a path with spaces must never be read as a shorter program (design 2) */
    (void)_snwprintf_s(out, cap, _TRUNCATE, L"\"%ls\" --service", w->wpath[INST_EXE]);
}

/* The service's own SID as text, once it is registered (SERVICE_SID_INFO remarks). */
static void resolve_service_sid(inst_win *w)
{
    union { SID v; BYTE b[SECURITY_MAX_SID_SIZE]; } sid;
    wchar_t domain[64];
    DWORD size = sizeof sid, dsize = sizeof domain / sizeof domain[0];
    SID_NAME_USE use;
    LPWSTR text = NULL;
    w->service_sid[0] = '\0';
    if (LookupAccountNameW(NULL, L"NT SERVICE\\" SVC_NAME, &sid, &size, domain, &dsize, &use) &&
        ConvertSidToStringSidW(&sid, &text)) {
        (void)svc_utf8(text, w->service_sid, sizeof w->service_sid);
    }
    if (text != NULL) LocalFree(text);
}

inst_svc_state inst_win_service_state(void *ctx)
{
    inst_win *w = ctx;
    SERVICE_STATUS_PROCESS sp;
    DWORD need = 0;
    SC_HANDLE s;
    inst_svc_state r = SS_UNKNOWN;
    if (w->scm == NULL) return SS_UNKNOWN;
    if ((s = open_service(w, SERVICE_QUERY_STATUS)) == NULL) {
        return GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST ? SS_NONE : SS_UNKNOWN;
    }
    if (QueryServiceStatusEx(s, SC_STATUS_PROCESS_INFO, (LPBYTE)&sp, sizeof sp, &need)) {
        r = sp.dwCurrentState == SERVICE_STOPPED ? SS_STOPPED : SS_RUNNING; /* pending states count as running */
    }
    CloseServiceHandle(s);
    if (r != SS_NONE && r != SS_UNKNOWN) resolve_service_sid(w);
    return r;
}

wp_status inst_win_stop_service(void *ctx)
{
    inst_win *w = ctx;
    SERVICE_STATUS st;
    SERVICE_STATUS_PROCESS sp;
    DWORD need = 0, waited = 0;
    SC_HANDLE s = open_service(w, SERVICE_STOP | SERVICE_QUERY_STATUS);
    wp_status r = WP_ERR_IO;
    if (s == NULL) {
        err(w, "OpenServiceW (stop)");
        return WP_ERR_IO;
    }
    if (!ControlService(s, SERVICE_CONTROL_STOP, &st) && GetLastError() != ERROR_SERVICE_NOT_ACTIVE) {
        err(w, "ControlService (stop)");
    }
    while (waited <= STOP_WAIT_MS && QueryServiceStatusEx(s, SC_STATUS_PROCESS_INFO, (LPBYTE)&sp, sizeof sp, &need)) {
        if (sp.dwCurrentState == SERVICE_STOPPED) {
            r = WP_OK;
            break;
        }
        Sleep(250);
        waited += 250;
    }
    CloseServiceHandle(s);
    return r;
}

wp_status inst_win_start_service(void *ctx)
{
    inst_win *w = ctx;
    SC_HANDLE s = open_service(w, SERVICE_START);
    BOOL ok;
    if (s == NULL) return WP_ERR_IO;
    ok = StartServiceW(s, 0, NULL) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING;
    if (!ok) err(w, "StartServiceW");
    CloseServiceHandle(s);
    return ok ? WP_OK : WP_ERR_IO;
}

wp_status inst_win_create_service(void *ctx)
{
    inst_win *w = ctx;
    wchar_t bin[INST_PATH_CHARS + 32];
    SC_HANDLE s;
    binary_path(w, bin, sizeof bin / sizeof bin[0]);
    /* lpServiceStartName NULL: LocalSystem (D14), cut down by configure_service */
    s = CreateServiceW(w->scm, SVC_NAME, DISPLAY_NAME, SERVICE_QUERY_STATUS, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START,
                       SERVICE_ERROR_NORMAL, bin, NULL, NULL, NULL, NULL, NULL);
    if (s == NULL) {
        err(w, "CreateServiceW");
        return WP_ERR_IO;
    }
    CloseServiceHandle(s);
    resolve_service_sid(w);
    return WP_OK;
}

wp_status inst_win_update_service(void *ctx)
{
    inst_win *w = ctx;
    wchar_t bin[INST_PATH_CHARS + 32];
    SC_HANDLE s = open_service(w, SERVICE_CHANGE_CONFIG);
    BOOL ok;
    if (s == NULL) {
        err(w, "OpenServiceW (update)");
        return WP_ERR_IO;
    }
    binary_path(w, bin, sizeof bin / sizeof bin[0]);
    ok = ChangeServiceConfigW(s, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, bin, NULL, NULL, NULL,
                              L"LocalSystem", L"", DISPLAY_NAME);
    if (!ok) err(w, "ChangeServiceConfigW");
    CloseServiceHandle(s);
    resolve_service_sid(w);
    return ok ? WP_OK : WP_ERR_IO;
}

static bool config2(inst_win *w, SC_HANDLE s, DWORD level, void *info, const char *what)
{
    if (ChangeServiceConfig2W(s, level, info)) return true;
    err(w, what);
    return false;
}

wp_status inst_win_configure_service(void *ctx)
{
    inst_win *w = ctx;
    static wchar_t description[] = DESCRIPTION;
    /* a multi-string: each string ends with \0, the list with one more (the literal's own) */
    static wchar_t privileges[] = L"SeChangeNotifyPrivilege\0";
    SC_ACTION actions[3] = {{SC_ACTION_RESTART, 60000}, {SC_ACTION_RESTART, 60000}, {SC_ACTION_NONE, 0}};
    SERVICE_DESCRIPTIONW d;
    SERVICE_DELAYED_AUTO_START_INFO delayed;
    SERVICE_FAILURE_ACTIONSW fa;
    SERVICE_FAILURE_ACTIONS_FLAG flag;
    SERVICE_REQUIRED_PRIVILEGES_INFOW rp;
    SERVICE_SID_INFO sid;
    SC_HANDLE s = open_service(w, SERVICE_CHANGE_CONFIG | SERVICE_START);
    bool ok;
    if (s == NULL) {
        err(w, "OpenServiceW (configure)");
        return WP_ERR_IO;
    }
    d.lpDescription = description;
    delayed.fDelayedAutostart = TRUE;
    fa.dwResetPeriod = 86400;  /* the failure count resets after a day (design 1.4) */
    fa.lpRebootMsg = NULL;
    fa.lpCommand = NULL;
    fa.cActions = 3;
    fa.lpsaActions = actions;
    flag.fFailureActionsOnNonCrashFailures = FALSE; /* a clean stop with an error is not restarted */
    rp.pmszRequiredPrivileges = privileges;
    sid.dwServiceSidType = SERVICE_SID_TYPE_RESTRICTED;
    ok = config2(w, s, SERVICE_CONFIG_DESCRIPTION, &d, "the description") &&
         config2(w, s, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &delayed, "the delayed start") &&
         config2(w, s, SERVICE_CONFIG_FAILURE_ACTIONS, &fa, "the recovery actions") &&
         config2(w, s, SERVICE_CONFIG_FAILURE_ACTIONS_FLAG, &flag, "the recovery flag") &&
         config2(w, s, SERVICE_CONFIG_REQUIRED_PRIVILEGES_INFO, &rp, "the required privileges") &&
         config2(w, s, SERVICE_CONFIG_SERVICE_SID_INFO, &sid, "the service SID type");
    CloseServiceHandle(s);
    return ok ? WP_OK : WP_ERR_IO;
}

wp_status inst_win_set_allowed_user(void *ctx)
{
    inst_win *w = ctx;
    HKEY k;
    LSTATUS rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, SVC_PARAMS_KEY, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k,
                                 NULL);
    if (rc != ERROR_SUCCESS) {
        SetLastError((DWORD)rc);
        err(w, "RegCreateKeyExW (Parameters)");
        return WP_ERR_IO;
    }
    rc = RegSetValueExW(k, SVC_ALLOWED_USER_VALUE, 0, REG_SZ, (const BYTE *)w->user_sid,
                        (DWORD)((wcslen(w->user_sid) + 1u) * sizeof(wchar_t)));
    RegCloseKey(k);
    if (rc != ERROR_SUCCESS) {
        SetLastError((DWORD)rc);
        err(w, "RegSetValueExW (AllowedUserSid)");
        return WP_ERR_IO;
    }
    return WP_OK;
}

wp_status inst_win_delete_service(void *ctx, bool *marked)
{
    inst_win *w = ctx;
    SC_HANDLE s = open_service(w, DELETE);
    BOOL ok;
    *marked = false;
    if (s == NULL) {
        if (GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) return WP_OK;
        err(w, "OpenServiceW (delete)");
        return WP_ERR_IO;
    }
    ok = DeleteService(s) || GetLastError() == ERROR_SERVICE_MARKED_FOR_DELETE;
    if (!ok) err(w, "DeleteService");
    CloseServiceHandle(s);
    if (ok && (s = open_service(w, SERVICE_QUERY_STATUS)) != NULL) {
        *marked = true; /* still there: an open console holds it until it closes */
        CloseServiceHandle(s);
    }
    return ok ? WP_OK : WP_ERR_IO;
}
