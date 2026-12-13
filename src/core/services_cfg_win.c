/*
 * services_cfg_win.c - svc_cfg_read (services_cfg.h).
 *
 * Sources (Microsoft Learn, read 2026-11-28): OpenSCManagerW, EnumServicesStatusExW
 * (SC_ENUM_PROCESS_INFO; "the maximum size of this array is 256K bytes"; services the
 * caller may not query are "silently omitted"), OpenServiceW, "Service Security and Access
 * Rights" (SERVICE_QUERY_CONFIG: QueryServiceConfig and QueryServiceConfig2),
 * QueryServiceConfigW (call with no buffer for the size, ERROR_INSUFFICIENT_BUFFER),
 * QueryServiceConfig2W with SERVICE_CONFIG_DELAYED_AUTO_START_INFO and
 * SERVICE_CONFIG_TRIGGER_INFO, GetSystemWindowsDirectoryW. COLLECTOR_NOTES section 16.
 *
 * Rights: SC_MANAGER_ENUMERATE_SERVICE on the manager, SERVICE_QUERY_CONFIG on each service;
 * never a right that changes, starts or stops anything, and no second attempt after a
 * refusal (D11).
 */
#include <windows.h>
#include <winsvc.h>

#include <string.h>

#include "core/platform.h"
#include "core/services_cfg.h"
#include "core/startup_parts.h"
#include "core/text.h"

_Static_assert(SERVICE_STOPPED == 1 && SERVICE_RUNNING == 4 && SERVICE_PAUSED == 7, "svc_state_name table");
_Static_assert(SERVICE_BOOT_START == 0 && SERVICE_AUTO_START == 2 && SERVICE_DISABLED == 4, "svc_start_name table");

#define ENUM_BUFFER (256u * 1024u)

static const char *clean_w(arena *a, const wchar_t *w, size_t max_chars)
{
    const char *s = w != NULL ? startup_clean_w(a, w, max_chars) : "";
    return s;
}

static void read_config(arena *a, SC_HANDLE scm, const wchar_t *name, svc_cfg *c, startup_item *scratch)
{
    SC_HANDLE s = OpenServiceW(scm, name, SERVICE_QUERY_CONFIG);
    DWORD need = 0;
    QUERY_SERVICE_CONFIGW *cfg;

    if (s == NULL) {
        c->config_error = (uint32_t)GetLastError();
        return;
    }
    if (!QueryServiceConfigW(s, NULL, 0, &need) && GetLastError() == ERROR_INSUFFICIENT_BUFFER &&
        (cfg = arena_alloc(a, need)) != NULL && QueryServiceConfigW(s, cfg, need, &need)) {
        c->config_ok = true;
        c->start_type = cfg->dwStartType;
        if (cfg->lpBinaryPathName != NULL && startup_set_command(a, scratch, cfg->lpBinaryPathName)) {
            c->executable = scratch->executable;
            c->arguments = scratch->arguments;
            c->args_chars = scratch->args_chars;
            c->executable_raw = scratch->executable_raw;
            c->arguments_raw = scratch->arguments_raw;
        }
        c->account = svc_mask_account(clean_w(a, cfg->lpServiceStartName, 64));
    } else {
        c->config_error = (uint32_t)GetLastError();
    }
    if (c->config_ok) {
        SERVICE_DELAYED_AUTO_START_INFO d;
        DWORD got = 0;
        memset(&d, 0, sizeof d);
        if (QueryServiceConfig2W(s, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, (LPBYTE)&d, sizeof d, &got)) {
            c->delayed = d.fDelayedAutostart != FALSE;
        }
        need = 0;
        if (!QueryServiceConfig2W(s, SERVICE_CONFIG_TRIGGER_INFO, NULL, 0, &need) && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
            SERVICE_TRIGGER_INFO *t = arena_alloc(a, need);
            if (t != NULL && QueryServiceConfig2W(s, SERVICE_CONFIG_TRIGGER_INFO, (BYTE *)t, need, &need)) {
                c->trigger_count = t->cTriggers;
            }
        }
    }
    CloseServiceHandle(s);
}

wp_status svc_cfg_read(arena *a, bool with_versions, svc_cfg_list *out)
{
    SC_HANDLE scm;
    BYTE *buf = arena_alloc(a, ENUM_BUFFER);
    DWORD resume = 0;
    wchar_t windir_w[MAX_PATH];
    char windir[MAX_PATH * 3];
    startup_item scratch;
    uint64_t t0 = platform_steady_us();
    int calls;
    size_t i;

    memset(out, 0, sizeof *out);
    out->items = arena_alloc(a, SVC_CFG_MAX * sizeof out->items[0]);
    if (buf == NULL || out->items == NULL) {
        return WP_ERR_NOMEM;
    }
    windir[0] = '\0';
    if (GetSystemWindowsDirectoryW(windir_w, MAX_PATH) > 0) {
        (void)WideCharToMultiByte(CP_UTF8, 0, windir_w, -1, windir, (int)sizeof windir, NULL, NULL);
    }
    scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_ENUMERATE_SERVICE);
    if (scm == NULL) {
        out->enum_error = (uint32_t)GetLastError();
        return WP_OK;
    }
    for (calls = 0; calls < 64; calls++) {
        DWORD need = 0, count = 0, k;
        BOOL ok = EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL, buf, ENUM_BUFFER,
                                        &need, &count, &resume, NULL);
        DWORD err = ok ? ERROR_SUCCESS : GetLastError();
        const ENUM_SERVICE_STATUS_PROCESSW *e = (const ENUM_SERVICE_STATUS_PROCESSW *)buf;
        if (!ok && err != ERROR_MORE_DATA) {
            out->enum_error = (uint32_t)err;
            break;
        }
        for (k = 0; k < count; k++) {
            svc_cfg *c;
            if (out->count == SVC_CFG_MAX) {
                out->cut = true;
                break;
            }
            c = &out->items[out->count++];
            memset(c, 0, sizeof *c);
            c->name = clean_w(a, e[k].lpServiceName, 256);
            c->display_name = clean_w(a, e[k].lpDisplayName, 256);
            c->state = e[k].ServiceStatusProcess.dwCurrentState;
            c->pid = e[k].ServiceStatusProcess.dwProcessId;
            c->type = e[k].ServiceStatusProcess.dwServiceType;
            c->executable = c->arguments = c->account = "";
            if (c->name == NULL || c->display_name == NULL) {
                CloseServiceHandle(scm);
                return WP_ERR_NOMEM;
            }
            memset(&scratch, 0, sizeof scratch);
            read_config(a, scm, e[k].lpServiceName, c, &scratch);
            if (!c->config_ok) {
                out->config_refused++;
            }
            c->windows_origin = svc_under_windows(c->executable, windir);
        }
        if (ok || out->cut) {
            break; /* the last part of the list */
        }
    }
    CloseServiceHandle(scm);
    out->config_us = platform_steady_us() - t0; /* the list and the configurations together */
    if (with_versions) {
        t0 = platform_steady_us();
        for (i = 0; i < out->count; i++) {
            svc_cfg *c = &out->items[i];
            uint32_t err = 0;
            if (!c->windows_origin) { /* Windows' own files are not read */
                startup_version_info(a, c->executable, &c->description, &c->company, &err);
            }
        }
        out->version_us = platform_steady_us() - t0;
    }
    return WP_OK;
}
