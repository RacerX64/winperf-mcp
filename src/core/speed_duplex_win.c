/*
 * speed_duplex_win.c - speed_duplex.h on the Configuration Manager and registry calls (Phase 10,
 * item 1; owner's B1: the registry only, never the adapter's device).
 *
 * Sources (Microsoft Learn, read 2026-12-04): CM_Get_Device_ID_List_SizeW / CM_Get_Device_ID_ListW
 * with CM_GETIDLIST_FILTER_CLASS (the Net class, {4d36e972-e325-11ce-bfc1-08002be10318}) and
 * CM_GETIDLIST_FILTER_PRESENT; CM_Locate_DevNodeW; CM_Open_DevNode_Key with CM_REGISTRY_SOFTWARE
 * and RegDisposition_OpenExisting opens the device's driver (software) key for reading, which is
 * where an INF's HKR lines go; CM_MapCrToWin32Err; "Enumeration keywords" for *SpeedDuplex and its
 * Ndi\params\*SpeedDuplex\enum list. The adapter is matched to the interface by the driver key's
 * NetCfgInstanceId, the interface GUID (checked against Get-NetAdapter on the owner's PC).
 *
 * Only KEY_QUERY_VALUE and KEY_ENUMERATE_SUB_KEYS are asked for. No device handle is opened (D13
 * untouched), and no value is written. The enum list is read by its value NAMES ("0", "4",
 * "2500"), which are the keyword's values; the display texts beside them are never read.
 */
#include "core/speed_duplex.h"

#include <windows.h>
#include <cfgmgr32.h>

#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define NET_CLASS L"{4d36e972-e325-11ce-bfc1-08002be10318}"

static void fail(sd_raw *out, const char *call, DWORD error)
{
    out->state = SD_UNREADABLE;
    out->failed_call = call;
    out->error = error;
}

static DWORD cr_error(CONFIGRET cr)
{
    return CM_MapCrToWin32Err(cr, ERROR_GEN_FAILURE);
}

/* The GUID as Windows writes NetCfgInstanceId: "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}". A GUID's
 * first three parts are stored little-endian, so they are read back as whole numbers. */
static void guid_text(const uint8_t g[16], wchar_t *buf, size_t cap)
{
    unsigned long d1 = (unsigned long)g[0] | (unsigned long)g[1] << 8 | (unsigned long)g[2] << 16 |
                       (unsigned long)g[3] << 24;
    unsigned d2 = (unsigned)(g[4] | g[5] << 8), d3 = (unsigned)(g[6] | g[7] << 8);
    (void)_snwprintf_s(buf, cap, _TRUNCATE, L"{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", d1, d2, d3,
                       g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
}

/* A REG_SZ value as narrow text, digits expected; false when absent or not a string. */
static bool read_sz(HKEY k, const wchar_t *sub, const wchar_t *name, wchar_t *buf, DWORD cap_bytes, LSTATUS *err)
{
    DWORD size = cap_bytes;
    *err = RegGetValueW(k, sub, name, RRF_RT_REG_SZ, NULL, buf, &size); /* always NUL-terminated */
    return *err == ERROR_SUCCESS;
}

static void narrow(char *dst, size_t cap, const wchar_t *src)
{
    size_t i;
    for (i = 0; i + 1 < cap && src[i] != L'\0'; i++) {
        dst[i] = src[i] < 0x80 ? (char)src[i] : '?'; /* digits only matter; anything else is not one */
    }
    dst[i] = '\0';
    if (src[i] != L'\0') dst[0] = '?'; /* too long to be a value in the table: never decoded */
}

/* The offered list: the value names under Ndi\params\*SpeedDuplex\enum. */
static void read_offered(HKEY drv, sd_raw *out)
{
    HKEY e;
    DWORD i;
    if (RegOpenKeyExW(drv, L"Ndi\\params\\*SpeedDuplex\\enum", 0, KEY_QUERY_VALUE, &e) != ERROR_SUCCESS) {
        return; /* a keyword with no list: nothing offered to decode */
    }
    for (i = 0;; i++) {
        wchar_t name[16];
        DWORD len = (DWORD)(sizeof name / sizeof name[0]);
        LSTATUS r = RegEnumValueW(e, i, name, &len, NULL, NULL, NULL, NULL);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (out->offered_count >= SD_MAX_OFFERED) {
            out->offered_more++;
        } else if (r == ERROR_SUCCESS) {
            narrow(out->offered[out->offered_count++], sizeof out->offered[0], name);
        } else { /* ERROR_MORE_DATA: a name over 15 characters, not a value in the table */
            out->offered[out->offered_count][0] = '?';
            out->offered[out->offered_count++][1] = '\0';
        }
        if (i > 1000u) break; /* a bound on a list written by a driver's installer */
    }
    (void)RegCloseKey(e);
}

wp_status speed_duplex_read(arena *a, const uint8_t guid[16], sd_raw *out)
{
    wchar_t want[40], *ids = NULL, *id;
    ULONG len = 0;
    CONFIGRET cr;
    const ULONG flags = CM_GETIDLIST_FILTER_CLASS | CM_GETIDLIST_FILTER_PRESENT;

    memset(out, 0, sizeof *out);
    out->state = SD_NO_DEVICE;
    guid_text(guid, want, sizeof want / sizeof want[0]);
    cr = CM_Get_Device_ID_List_SizeW(&len, NET_CLASS, flags);
    if (cr != CR_SUCCESS) {
        fail(out, "CM_Get_Device_ID_List_SizeW", cr_error(cr));
        return WP_OK;
    }
    ids = len > 0 ? arena_alloc(a, (size_t)len * sizeof(wchar_t)) : NULL; /* freed with the call's arena */
    if (ids == NULL) return len > 0 ? WP_ERR_NOMEM : WP_OK;
    cr = CM_Get_Device_ID_ListW(NET_CLASS, ids, len, flags);
    if (cr != CR_SUCCESS) {
        fail(out, "CM_Get_Device_ID_ListW", cr_error(cr));
        return WP_OK;
    }
    /* The list is several strings back to back, each ending in NUL, the whole ending in a second NUL. */
    for (id = ids; *id != L'\0'; id += wcslen(id) + 1) {
        DEVINST dn;
        HKEY drv;
        wchar_t cfg[40], val[16];
        LSTATUS err;
        if (CM_Locate_DevNodeW(&dn, id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) continue;
        cr = CM_Open_DevNode_Key(dn, KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS, 0, RegDisposition_OpenExisting, &drv,
                                 CM_REGISTRY_SOFTWARE);
        if (cr != CR_SUCCESS) {
            if (out->state == SD_NO_DEVICE) fail(out, "CM_Open_DevNode_Key", cr_error(cr)); /* kept unless found */
            continue;
        }
        if (!read_sz(drv, NULL, L"NetCfgInstanceId", cfg, sizeof cfg, &err) || _wcsicmp(cfg, want) != 0) {
            (void)RegCloseKey(drv);
            continue;
        }
        memset(out, 0, sizeof *out); /* found: an earlier refusal on another adapter does not count */
        out->state = SD_READ;
        if (read_sz(drv, NULL, L"*SpeedDuplex", val, sizeof val, &err)) {
            out->has_setting = true;
            narrow(out->setting, sizeof out->setting, val);
        } else if (err == ERROR_MORE_DATA) {
            out->has_setting = true;
            (void)snprintf(out->setting, sizeof out->setting, "?");
        }
        {
            HKEY p;
            if (RegOpenKeyExW(drv, L"Ndi\\params\\*SpeedDuplex", 0, KEY_QUERY_VALUE, &p) == ERROR_SUCCESS) {
                out->has_keyword = true;
                (void)RegCloseKey(p);
                read_offered(drv, out);
            } else if (out->has_setting) {
                out->has_keyword = true; /* a value with no list: the setting alone */
            }
        }
        (void)RegCloseKey(drv);
        break;
    }
    return WP_OK;
}
