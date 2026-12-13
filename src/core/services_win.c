/*
 * services_win.c - services.h on top of the service control manager (advapi32).
 * Sources: COLLECTOR_NOTES section 8 (EnumServicesStatusExW, OpenSCManagerW,
 * SERVICE_STATUS_PROCESS; read 2026-11-27).
 */
#include "core/services.h"

#include <windows.h>

#include "core/text.h"

/* The documented maximum for one call's buffer; more is read with the resume handle. */
#define ENUM_BUFFER_MAX (256u * 1024u)
#define MAX_CALLS 64 /* 64 x 256 KB is far beyond any real service list */
#define FIRST_CAPACITY 256u /* entries; a typical machine runs 150-300 services */

/* UTF-16 service name -> cleaned UTF-8 in the arena. NULL if out of memory. */
static const char *copy_name(arena *a, const wchar_t *w)
{
    char utf8[SVC_NAME_MAX_CHARS * 4u + 4u];
    char *out;
    int n = 0;
    size_t len;
    if (w != NULL) {
        n = WideCharToMultiByte(CP_UTF8, 0, w, -1, utf8, (int)sizeof utf8, NULL, NULL);
    }
    len = n > 0 ? (size_t)n - 1u : 0u; /* n counts the terminating zero */
    out = arena_alloc(a, len + 1u);
    if (out == NULL) {
        return NULL;
    }
    (void)text_clean(out, len + 1u, utf8, len, SVC_NAME_MAX_CHARS, 0u);
    return out;
}

wp_status services_read(arena *a, svc_list *out, uint32_t *win_error)
{
    SC_HANDLE scm;
    BYTE *buf;
    DWORD resume = 0;
    size_t cap_items = 0;
    int call;
    wp_status st = WP_OK;

    out->items = NULL;
    out->count = 0;
    *win_error = 0;

    /* SC_MANAGER_ENUMERATE_SERVICE is the right EnumServicesStatusExW needs (documented);
     * SC_MANAGER_CONNECT is implied by the call. Nothing else is requested. */
    scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_ENUMERATE_SERVICE);
    if (scm == NULL) {
        *win_error = GetLastError();
        return WP_ERR_IO;
    }
    /* The entry array exists before the loop, so it is never NULL where entries are
     * written (MSVC /analyze C6011 cannot see that a later grow always runs first). */
    buf = arena_alloc(a, ENUM_BUFFER_MAX);
    out->items = arena_alloc(a, FIRST_CAPACITY * sizeof out->items[0]);
    if (buf == NULL || out->items == NULL) {
        CloseServiceHandle(scm);
        out->items = NULL;
        return WP_ERR_NOMEM;
    }
    cap_items = FIRST_CAPACITY;
    for (call = 0; call < MAX_CALLS; call++) {
        DWORD needed = 0, returned = 0, i;
        BOOL ok = EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, buf,
                                        ENUM_BUFFER_MAX, &needed, &returned, &resume, NULL);
        DWORD err = ok ? ERROR_SUCCESS : GetLastError();
        const ENUM_SERVICE_STATUS_PROCESSW *e = (const ENUM_SERVICE_STATUS_PROCESSW *)buf;

        if (!ok && err != ERROR_MORE_DATA) {
            *win_error = err;
            st = WP_ERR_IO;
            break;
        }
        if (out->count + returned > cap_items) {
            size_t want = (out->count + returned) * 2u + 16u;
            svc_entry *grown = arena_realloc(a, out->items, cap_items * sizeof out->items[0],
                                             want * sizeof out->items[0]);
            if (grown == NULL) {
                st = WP_ERR_NOMEM;
                break;
            }
            out->items = grown;
            cap_items = want;
        }
        for (i = 0; i < returned; i++) {
            /* dwProcessId is nonzero for a service running in a process (documented). */
            DWORD pid = e[i].ServiceStatusProcess.dwProcessId;
            const char *name;
            if (pid == 0) {
                continue;
            }
            name = copy_name(a, e[i].lpServiceName);
            if (name == NULL) {
                st = WP_ERR_NOMEM;
                break;
            }
            out->items[out->count].pid = (uint32_t)pid;
            out->items[out->count].name = name;
            out->count++;
        }
        if (st != WP_OK || ok) {
            break; /* done, or out of memory */
        }
        /* ERROR_MORE_DATA: `resume` says where the next call continues. */
    }
    CloseServiceHandle(scm);
    if (st == WP_OK) {
        svc_list_sort(out);
    } else {
        out->count = 0;
    }
    return st;
}
