/*
 * devdriver_win.c - devdriver.h on CM_Get_DevNode_PropertyW (Phase 10, item 6a).
 *
 * Read-only: the Net class's present device instances (CM_Get_Device_ID_ListW, as
 * speed_duplex_win.c), their properties, and the driver key's NetCfgInstanceId to match an
 * interface. No device handle is opened and nothing is written. The device instance ID itself is
 * never copied out: for some USB adapters it ends in the adapter's hardware address.
 *
 * A note on C and GUIDs: devpkey.h only *declares* the DEVPKEY_* constants, unless initguid.h
 * was included first, in which case it *defines* them (with storage). Doing that in this one
 * file gives the program exactly one copy, so no extra library is needed.
 */
#include "core/devdriver.h"

#include <windows.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>

#include <string.h>
#include <wchar.h>

#include "core/platform.h"
#include "core/text.h"

#define NET_CLASS L"{4d36e972-e325-11ce-bfc1-08002be10318}"
#define WIDE_MAX 512u

static const DEVPROPKEY *const keys[DD_PROP_COUNT] = {
    &DEVPKEY_Device_FriendlyName, &DEVPKEY_Device_DeviceDesc, &DEVPKEY_Device_DriverProvider,
    &DEVPKEY_Device_DriverVersion, &DEVPKEY_Device_DriverDate, &DEVPKEY_Device_InstallDate,
    &DEVPKEY_Device_FirstInstallDate, &DEVPKEY_Device_DriverInfPath,
};

static void outcome(dd_info *d, size_t k, CONFIGRET cr)
{
    d->outcome[k] = cr == CR_SUCCESS ? DD_READ : cr == CR_NO_SUCH_VALUE ? DD_ABSENT : DD_FAILED;
    d->error[k] = d->outcome[k] == DD_FAILED ? CM_MapCrToWin32Err(cr, ERROR_GEN_FAILURE) : 0u;
}

/* A string property, converted to UTF-8 and cleaned as untrusted text (it comes from a driver
 * package's INF): at most `max_chars` characters. */
static void text_prop(DEVINST dn, dd_info *d, size_t k, char *dst, size_t cap, size_t max_chars)
{
    wchar_t w[WIDE_MAX];
    char u[WIDE_MAX * 3u];
    ULONG size = sizeof w;
    DEVPROPTYPE t = 0;
    CONFIGRET cr = CM_Get_DevNode_PropertyW(dn, keys[k], &t, (PBYTE)w, &size, 0);
    int n;
    if (cr == CR_SUCCESS && t != DEVPROP_TYPE_STRING) cr = CR_WRONG_TYPE;
    outcome(d, k, cr);
    dst[0] = '\0';
    if (cr != CR_SUCCESS) return;
    w[WIDE_MAX - 1u] = L'\0';
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, u, (int)sizeof u, NULL, NULL);
    (void)text_clean(dst, cap, u, n > 0 ? (size_t)n - 1u : 0u, max_chars, 0u);
}

static void time_prop(DEVINST dn, dd_info *d, size_t k, uint64_t *dst)
{
    FILETIME ft;
    ULONG size = sizeof ft;
    DEVPROPTYPE t = 0;
    CONFIGRET cr = CM_Get_DevNode_PropertyW(dn, keys[k], &t, (PBYTE)&ft, &size, 0);
    if (cr == CR_SUCCESS && (t != DEVPROP_TYPE_FILETIME || size != sizeof ft)) cr = CR_WRONG_TYPE;
    outcome(d, k, cr);
    *dst = cr == CR_SUCCESS ? ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime : 0u;
}

/* The driver key's NetCfgInstanceId into d->cfg_id; the CONFIGRET of opening the key. */
static CONFIGRET cfg_id(DEVINST dn, dd_info *d)
{
    HKEY drv;
    wchar_t cfg[40];
    DWORD size = sizeof cfg;
    size_t i;
    CONFIGRET cr = CM_Open_DevNode_Key(dn, KEY_QUERY_VALUE, 0, RegDisposition_OpenExisting, &drv, CM_REGISTRY_SOFTWARE);
    if (cr != CR_SUCCESS) return cr;
    if (RegGetValueW(drv, NULL, L"NetCfgInstanceId", RRF_RT_REG_SZ, NULL, cfg, &size) == ERROR_SUCCESS) {
        for (i = 0; i + 1u < sizeof d->cfg_id && cfg[i] != L'\0'; i++) {
            d->cfg_id[i] = cfg[i] < 0x80 ? (char)cfg[i] : '?';
        }
        d->cfg_id[i] = '\0';
    }
    (void)RegCloseKey(drv);
    return CR_SUCCESS;
}

static void read_one(DEVINST dn, dd_info *d)
{
    uint64_t t0 = platform_steady_us();
    memset(d, 0, sizeof *d);
    text_prop(dn, d, DD_P_FRIENDLY, d->description, sizeof d->description, 96u);
    {
        char desc[DD_TEXT_MAX];
        text_prop(dn, d, DD_P_DESC, desc, sizeof desc, 96u);
        if (d->description[0] == '\0') memcpy(d->description, desc, sizeof desc);
    }
    text_prop(dn, d, DD_P_PROVIDER, d->provider, sizeof d->provider, 64u);
    text_prop(dn, d, DD_P_VERSION, d->version, sizeof d->version, 32u);
    time_prop(dn, d, DD_P_DATE, &d->driver_date);
    time_prop(dn, d, DD_P_INSTALL, &d->install_date);
    time_prop(dn, d, DD_P_FIRST, &d->first_install_date);
    text_prop(dn, d, DD_P_INF, d->inf, sizeof d->inf, 48u);
    (void)cfg_id(dn, d);
    d->read_us = platform_steady_us() - t0;
}

wp_status devdriver_read_net(arena *a, dd_list *out)
{
    const ULONG flags = CM_GETIDLIST_FILTER_CLASS | CM_GETIDLIST_FILTER_PRESENT;
    wchar_t *ids, *id;
    ULONG len = 0;
    size_t n = 0;
    CONFIGRET cr;
    memset(out, 0, sizeof *out);
    cr = CM_Get_Device_ID_List_SizeW(&len, NET_CLASS, flags);
    if (cr != CR_SUCCESS || len == 0) {
        out->failed_call = cr != CR_SUCCESS ? "CM_Get_Device_ID_List_SizeW" : NULL;
        out->error = cr != CR_SUCCESS ? CM_MapCrToWin32Err(cr, ERROR_GEN_FAILURE) : 0u;
        return WP_OK;
    }
    ids = arena_alloc(a, (size_t)len * sizeof(wchar_t));
    if (ids == NULL) return WP_ERR_NOMEM;
    cr = CM_Get_Device_ID_ListW(NET_CLASS, ids, len, flags);
    if (cr != CR_SUCCESS) {
        out->failed_call = "CM_Get_Device_ID_ListW";
        out->error = CM_MapCrToWin32Err(cr, ERROR_GEN_FAILURE);
        return WP_OK;
    }
    for (id = ids; *id != L'\0'; id += wcslen(id) + 1) n++;
    out->items = arena_alloc(a, (n + 1u) * sizeof *out->items);
    if (out->items == NULL) return WP_ERR_NOMEM;
    for (id = ids; *id != L'\0'; id += wcslen(id) + 1) {
        DEVINST dn;
        if (CM_Locate_DevNodeW(&dn, id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) continue;
        read_one(dn, &out->items[out->count++]);
    }
    return WP_OK;
}

/* The GUID as Windows writes NetCfgInstanceId; a GUID's first three parts are stored
 * little-endian, so they are read back as whole numbers. */
static void guid_text(const uint8_t g[16], char *buf, size_t cap)
{
    unsigned long d1 = (unsigned long)g[0] | (unsigned long)g[1] << 8 | (unsigned long)g[2] << 16 |
                       (unsigned long)g[3] << 24;
    (void)_snprintf_s(buf, cap, _TRUNCATE, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", d1,
                      (unsigned)(g[4] | g[5] << 8), (unsigned)(g[6] | g[7] << 8), g[8], g[9], g[10], g[11], g[12],
                      g[13], g[14], g[15]);
}

wp_status devdriver_read_for(arena *a, const uint8_t guid[16], dd_info *out)
{
    const ULONG flags = CM_GETIDLIST_FILTER_CLASS | CM_GETIDLIST_FILTER_PRESENT;
    wchar_t *ids, *id;
    ULONG len = 0;
    char want[48];
    CONFIGRET cr;
    memset(out, 0, sizeof *out);
    out->state = DD_NO_DEVICE;
    guid_text(guid, want, sizeof want);
    cr = CM_Get_Device_ID_List_SizeW(&len, NET_CLASS, flags);
    if (cr != CR_SUCCESS) {
        out->state = DD_UNREADABLE;
        out->failed_call = "CM_Get_Device_ID_List_SizeW";
        out->list_error = CM_MapCrToWin32Err(cr, ERROR_GEN_FAILURE);
        return WP_OK;
    }
    if (len == 0) return WP_OK;
    ids = arena_alloc(a, (size_t)len * sizeof(wchar_t));
    if (ids == NULL) return WP_ERR_NOMEM;
    cr = CM_Get_Device_ID_ListW(NET_CLASS, ids, len, flags);
    if (cr != CR_SUCCESS) {
        out->state = DD_UNREADABLE;
        out->failed_call = "CM_Get_Device_ID_ListW";
        out->list_error = CM_MapCrToWin32Err(cr, ERROR_GEN_FAILURE);
        return WP_OK;
    }
    for (id = ids; *id != L'\0'; id += wcslen(id) + 1) {
        DEVINST dn;
        dd_info probe;
        if (CM_Locate_DevNodeW(&dn, id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) continue;
        memset(&probe, 0, sizeof probe);
        cr = cfg_id(dn, &probe);
        if (cr != CR_SUCCESS) {
            if (out->state == DD_NO_DEVICE) { /* kept unless the interface's device is found */
                out->state = DD_UNREADABLE;
                out->failed_call = "CM_Open_DevNode_Key";
                out->list_error = CM_MapCrToWin32Err(cr, ERROR_GEN_FAILURE);
            }
            continue;
        }
        if (_stricmp(probe.cfg_id, want) != 0) continue;
        read_one(dn, out); /* clears `out`: an earlier refusal on another device does not count */
        out->state = DD_FOUND;
        return WP_OK;
    }
    return WP_OK;
}
