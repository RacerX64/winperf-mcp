/*
 * svc_scm_query_win.c - is a service registered, and what is its state (0.14.1; svc_proxy_win.h).
 *
 * Its own small file so that the test (tests/test_svc_scm_win.c) can run the real read without
 * the pipe's code. Nothing here knows about the proxy's decisions: svc_proxy.c has those.
 */
#include "svc/svc_proxy_win.h"

#include <winsvc.h> /* not in <windows.h> when WIN32_LEAN_AND_MEAN is set */
#include <string.h>

/*
 * 0.14.1: one question to Windows' service manager about one service, by name: is it registered,
 * and what is its state. Sources (Microsoft Learn): OpenSCManagerW (SC_MANAGER_CONNECT),
 * OpenServiceW (SERVICE_QUERY_STATUS; ERROR_SERVICE_DOES_NOT_EXIST), QueryServiceStatusEx
 * (SC_STATUS_PROCESS_INFO, SERVICE_STATUS_PROCESS.dwCurrentState), CloseServiceHandle.
 * Read-only and as an ordinary user: the least right on the manager, the status right on the
 * service. Its configuration, path and account are not read, and nothing is changed.
 */
proxy_scm svc_proxy_win_scm(const wchar_t *name)
{
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE svc;
    SERVICE_STATUS_PROCESS sp;
    DWORD need = 0, error;
    proxy_scm result = PROXY_SCM_REGISTERED;
    if (scm == NULL) {
        return PROXY_SCM_UNKNOWN;
    }
    svc = OpenServiceW(scm, name, SERVICE_QUERY_STATUS);
    if (svc == NULL) {
        error = GetLastError(); /* read before the next call can replace it */
        CloseServiceHandle(scm);
        return error == ERROR_SERVICE_DOES_NOT_EXIST ? PROXY_SCM_NOT_REGISTERED : PROXY_SCM_UNKNOWN;
    }
    memset(&sp, 0, sizeof sp);
    if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, (LPBYTE)&sp, sizeof sp, &need)) {
        switch (sp.dwCurrentState) {
        case SERVICE_STOPPED:          result = PROXY_SCM_STOPPED; break;
        case SERVICE_START_PENDING:    result = PROXY_SCM_START_PENDING; break;
        case SERVICE_RUNNING:          result = PROXY_SCM_RUNNING; break;
        case SERVICE_STOP_PENDING:     result = PROXY_SCM_STOP_PENDING; break;
        case SERVICE_PAUSED:
        case SERVICE_PAUSE_PENDING:
        case SERVICE_CONTINUE_PENDING: result = PROXY_SCM_PAUSED; break;
        default:                       result = PROXY_SCM_REGISTERED; break; /* a state Windows adds later */
        }
    } /* else: it is registered (it was opened); its state was not read */
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return result;
}
