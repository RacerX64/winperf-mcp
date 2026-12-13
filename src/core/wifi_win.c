/*
 * wifi_win.c - wifi.h with wlanapi.dll (Phase 9, item 2; COLLECTOR_NOTES 30).
 * Sources (Microsoft Learn, read 2026-12-03/04): WlanOpenHandle, WlanEnumInterfaces,
 * WlanQueryInterface, WlanFreeMemory, WlanCloseHandle, WLAN_REALTIME_CONNECTION_QUALITY (and
 * _LINK_INFO; pre-release), "Changes to API behavior for Wi-Fi access and location"; and the
 * SDK's wlanapi.h (10.0.26100.0) for the layouts and the opcode values. The SDK header is not
 * included: the few types read are declared below and their sizes checked, as for NVML.
 *
 * wlanapi.dll is loaded from the system directory only (D19), at run time, so a Windows
 * without it (a server without the Wireless LAN feature) reports it missing. It is unloaded
 * at the end of each read.
 */
#include "core/wifi.h"

#include <windows.h>

#include <stddef.h>
#include <string.h>

#include "core/platform.h"
#include "core/text.h"

/* WLAN_INTERFACE_INFO and WLAN_INTERFACE_INFO_LIST (x64): a GUID, a 256-character description
 * (WLAN_MAX_NAME_LENGTH, L2_PROFILE_MAX_NAME_LENGTH), the state (a 4-byte enum); the list
 * starts with two DWORDs. */
typedef struct wp_wlan_iface_info {
    GUID guid;
    WCHAR description[256];
    DWORD state;
} wp_wlan_iface_info;

typedef struct wp_wlan_iface_list {
    DWORD count;
    DWORD index;
    wp_wlan_iface_info items[1]; /* `count` of them; C note: a one-element array at the end of
                                    a struct is the old way to say "and more follow" */
} wp_wlan_iface_list;

_Static_assert(sizeof(wp_wlan_iface_info) == 532, "WLAN_INTERFACE_INFO: 16 + 256 x 2 + 4");
_Static_assert(offsetof(wp_wlan_iface_list, items) == 8, "WLAN_INTERFACE_INFO_LIST: two DWORDs first");
_Static_assert(WIFI_RT_LINK_BYTES == 4 + 4 + 4 + 4 + 4 + 126 * 2, "WLAN_REALTIME_CONNECTION_QUALITY_LINK_INFO");
_Static_assert(WIFI_RT_HEADER_BYTES == 6 * 4, "WLAN_REALTIME_CONNECTION_QUALITY before linksInfo");
_Static_assert(WIFI_RADIO_PHY_BYTES == 3 * sizeof(DWORD), "WLAN_PHY_RADIO_STATE: index and two 4-byte enums");

typedef DWORD(WINAPI *fn_open)(DWORD, PVOID, PDWORD, PHANDLE);
typedef DWORD(WINAPI *fn_close)(HANDLE, PVOID);
typedef DWORD(WINAPI *fn_enum)(HANDLE, PVOID, wp_wlan_iface_list **);
typedef DWORD(WINAPI *fn_query)(HANDLE, const GUID *, DWORD, PVOID, PDWORD, PVOID *, PDWORD);
typedef VOID(WINAPI *fn_free)(PVOID);

typedef struct wlan_fns {
    fn_open open;
    fn_close close;
    fn_enum enumerate;
    fn_query query;
    fn_free free_memory;
} wlan_fns;

static FARPROC find(HMODULE m, const char *name, const char **missing)
{
    FARPROC p = GetProcAddress(m, name);
    if (p == NULL && *missing == NULL) {
        *missing = name; /* a string literal: still valid after FreeLibrary */
    }
    return p;
}

/* System32 only, as nvml_win.c: never a bare "wlanapi.dll". */
static HMODULE load_wlanapi(wifi_list *out)
{
    wchar_t path[MAX_PATH + 16];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    HMODULE m;
    if (n == 0 || n >= MAX_PATH) {
        out->load_error = n == 0 ? GetLastError() : ERROR_INSUFFICIENT_BUFFER;
        return NULL;
    }
    memcpy(path + n, L"\\wlanapi.dll", sizeof L"\\wlanapi.dll");
    if (WideCharToMultiByte(CP_UTF8, 0, path, -1, out->dll_path, (int)sizeof out->dll_path, NULL, NULL) <= 0) {
        out->dll_path[0] = '\0';
    }
    m = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    out->load_error = m == NULL ? GetLastError() : 0;
    return m;
}

static void clean_description(const WCHAR *w, char *dst, size_t cap)
{
    WCHAR copy[257];
    char raw[257 * 3 + 1];
    int n;
    memcpy(copy, w, 256 * sizeof(WCHAR));
    copy[256] = 0; /* the driver's text is not trusted to end */
    n = WideCharToMultiByte(CP_UTF8, 0, copy, -1, raw, (int)sizeof raw, NULL, NULL);
    if (n <= 0) {
        raw[0] = '\0';
        n = 1;
    }
    (void)text_clean(dst, cap, raw, (size_t)n - 1u, WIFI_TEXT_MAX - 1u, 0u);
}

/* One query through the allowed list, announced first. */
static DWORD query(const wlan_fns *f, HANDLE h, const GUID *g, uint32_t opcode, const char *name, const char *adapter,
                   wifi_before_fn before, void *ctx, DWORD *size, void **data)
{
    *size = 0;
    *data = NULL;
    if (!wifi_opcode_allowed(opcode)) {
        return ERROR_ACCESS_DENIED; /* never reached: no caller asks for another opcode */
    }
    if (before != NULL) {
        before(ctx, name, adapter);
    }
    return f->query(h, g, opcode, NULL, size, data, NULL);
}

static void read_iface(const wlan_fns *f, HANDLE h, const wp_wlan_iface_info *info, wifi_iface *w,
                       wifi_before_fn before, void *ctx)
{
    DWORD size;
    void *data;
    DWORD rc;
    uint64_t t0;

    memset(w, 0, sizeof *w);
    memcpy(w->guid, &info->guid, sizeof w->guid);
    clean_description(info->description, w->description, sizeof w->description);
    w->state = info->state;

    t0 = platform_steady_us();
    rc = query(f, h, &info->guid, WIFI_OPCODE_RADIO_STATE, "WlanQueryInterface(radio_state)", w->description, before, ctx,
               &size, &data);
    w->radio_us = platform_steady_us() - t0;
    w->radio.error = rc;
    if (rc == ERROR_SUCCESS && data != NULL) {
        wifi_parse_radio(data, size, &w->radio);
    }
    if (data != NULL) f->free_memory(data);

    t0 = platform_steady_us();
    rc = query(f, h, &info->guid, WIFI_OPCODE_REALTIME_QUALITY, "WlanQueryInterface(realtime_connection_quality)",
               w->description, before, ctx, &size, &data);
    w->rt_us = platform_steady_us() - t0;
    w->rt.error = rc;
    if (rc == ERROR_SUCCESS && data != NULL) {
        wifi_parse_realtime(data, size, &w->rt);
    }
    if (data != NULL) f->free_memory(data);

    t0 = platform_steady_us();
    rc = query(f, h, &info->guid, WIFI_OPCODE_RSSI, "WlanQueryInterface(rssi)", w->description, before, ctx, &size, &data);
    w->rssi_us = platform_steady_us() - t0;
    w->rssi_error = rc;
    if (rc == ERROR_SUCCESS && data != NULL && size >= sizeof(LONG)) {
        LONG v;
        memcpy(&v, data, sizeof v);
        w->rssi = (int32_t)v;
        w->rssi_ok = true;
    }
    if (data != NULL) f->free_memory(data);

    t0 = platform_steady_us();
    rc = query(f, h, &info->guid, WIFI_OPCODE_CHANNEL_NUMBER, "WlanQueryInterface(channel_number)", w->description, before,
               ctx, &size, &data);
    w->channel_us = platform_steady_us() - t0;
    w->channel_error = rc;
    if (rc == ERROR_SUCCESS && data != NULL && size >= sizeof(ULONG)) {
        ULONG v;
        memcpy(&v, data, sizeof v);
        w->channel = (uint32_t)v;
        w->channel_ok = true;
    }
    if (data != NULL) f->free_memory(data);
}

wp_status wifi_read(wifi_list *out, wifi_before_fn before, void *ctx)
{
    HMODULE m;
    wlan_fns f;
    HANDLE h = NULL;
    DWORD negotiated = 0, rc;
    wp_wlan_iface_list *list = NULL;
    size_t i;

    memset(out, 0, sizeof *out);
    if (before != NULL) {
        before(ctx, "LoadLibraryExW(wlanapi.dll, System32 only)", NULL);
    }
    if ((m = load_wlanapi(out)) == NULL) {
        return WP_OK;
    }
    out->dll_loaded = true;
    f.open = (fn_open)(uintptr_t)find(m, "WlanOpenHandle", &out->missing);
    f.close = (fn_close)(uintptr_t)find(m, "WlanCloseHandle", &out->missing);
    f.enumerate = (fn_enum)(uintptr_t)find(m, "WlanEnumInterfaces", &out->missing);
    f.query = (fn_query)(uintptr_t)find(m, "WlanQueryInterface", &out->missing);
    f.free_memory = (fn_free)(uintptr_t)find(m, "WlanFreeMemory", &out->missing);
    if (out->missing != NULL) {
        FreeLibrary(m);
        return WP_OK;
    }
    if (before != NULL) before(ctx, "WlanOpenHandle(client version 2)", NULL);
    rc = f.open(2, NULL, &negotiated, &h);
    out->open_error = rc;
    out->negotiated_version = negotiated;
    if (rc == ERROR_SUCCESS) {
        if (before != NULL) before(ctx, "WlanEnumInterfaces", NULL);
        rc = f.enumerate(h, NULL, &list);
        out->enum_error = rc;
        if (rc == ERROR_SUCCESS && list != NULL) {
            for (i = 0; i < list->count; i++) {
                if (out->count == WIFI_MAX_IFACES) {
                    out->cut = true;
                    break;
                }
                read_iface(&f, h, &list->items[i], &out->ifaces[out->count++], before, ctx);
            }
        }
        if (list != NULL) f.free_memory(list);
        if (before != NULL) before(ctx, "WlanCloseHandle", NULL);
        (void)f.close(h, NULL);
    }
    FreeLibrary(m);
    return WP_OK;
}
