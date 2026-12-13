/*
 * wmi_activity_win.c - wmi_read (wmi_activity.h): the Microsoft-Windows-WMI-Activity/
 * Operational channel through wevtapi, the same calls as eventlog_win.c (COLLECTOR_NOTES
 * section 5). Each event's EventID and TimeCreated come from a values render; the fields
 * under <UserData> come from the event rendered as XML (EvtRenderEventXml), because the
 * UserData element names differ per event id (Operation_StartedOperational for 5857,
 * Operation_ClientFailure for 5858; probe 2026-11-28). Readable unelevated on the owner's
 * PC: the channel's SDDL grants interactive users read access (probe, COLLECTOR_NOTES 14).
 */
#include "core/wmi_activity.h"

#include <windows.h>
#include <winevt.h>

#include <stdio.h>
#include <string.h>

#define BATCH 64u
#define XML_MAX_CHARS 16384u /* one event's XML; larger events are counted as unreadable */

static const wchar_t channel[] = L"Microsoft-Windows-WMI-Activity/Operational";

enum { V_EVENT_ID, V_TIME, V_COUNT };
static const wchar_t *const value_paths[V_COUNT] = {
    L"Event/System/EventID",
    L"Event/System/TimeCreated/@SystemTime",
};

static bool variant_uint(const EVT_VARIANT *v, uint64_t *out)
{
    switch (v->Type) {
    case EvtVarTypeUInt16: *out = v->UInt16Val; return true;
    case EvtVarTypeUInt32: *out = v->UInt32Val; return true;
    default: return false;
    }
}

/* One event: its id and time, then its XML (UTF-16 -> UTF-8) into the pure parser. */
static bool read_event(EVT_HANDLE ctx, EVT_HANDLE ev, wchar_t *wxml, char *xml, wmi_event *out)
{
    ULONGLONG values[64]; /* EVT_VARIANTs need 8-byte alignment */
    const EVT_VARIANT *v = (const EVT_VARIANT *)values;
    DWORD used = 0, props = 0;
    uint64_t id = 0;
    int n;

    if (!EvtRender(ctx, ev, EvtRenderEventValues, sizeof values, values, &used, &props) || props != V_COUNT ||
        !variant_uint(&v[V_EVENT_ID], &id) || v[V_TIME].Type != EvtVarTypeFileTime) {
        return false;
    }
    /* EvtRender's buffer size is in bytes, also for the XML text. */
    if (!EvtRender(NULL, ev, EvtRenderEventXml, XML_MAX_CHARS * sizeof(wchar_t), wxml, &used, &props)) {
        return false;
    }
    n = WideCharToMultiByte(CP_UTF8, 0, wxml, -1, xml, (int)(XML_MAX_CHARS * 3u), NULL, NULL);
    if (n <= 0) {
        return false;
    }
    wmi_event_from_xml(out, (uint32_t)(id & 0xFFFFu), v[V_TIME].FileTimeVal, xml);
    return true;
}

wp_status wmi_read(uint32_t minutes_back, wmi_summary *s, arena *a, wmi_read_result *r)
{
    wchar_t xpath[160];
    wchar_t *wxml = arena_alloc(a, XML_MAX_CHARS * sizeof(wchar_t));
    char *xml = arena_alloc(a, XML_MAX_CHARS * 3u);
    wmi_event *e = arena_alloc(a, sizeof *e);
    EVT_HANDLE ctx, results;
    FILETIME now;
    wp_status st = WP_OK;

    memset(r, 0, sizeof *r);
    memset(s, 0, sizeof *s);
    if (wxml == NULL || xml == NULL || e == NULL) {
        return WP_ERR_NOMEM;
    }
    GetSystemTimePreciseAsFileTime(&now);
    r->query_filetime = ((uint64_t)now.dwHighDateTime << 32) | now.dwLowDateTime;
    /* Only the five event ids, and only the window: built from numbers, no caller text. */
    (void)_snwprintf_s(xpath, sizeof xpath / sizeof xpath[0], _TRUNCATE,
                       L"*[System[(EventID>=5857 and EventID<=5861) and TimeCreated[timediff(@SystemTime) <= %llu]]]",
                       (unsigned long long)minutes_back * 60000ull);
    ctx = EvtCreateRenderContext(V_COUNT, (LPCWSTR *)value_paths, EvtRenderContextValues);
    if (ctx == NULL) {
        r->error = GetLastError();
        return WP_OK;
    }
    results = EvtQuery(NULL, channel, xpath, EvtQueryChannelPath | EvtQueryReverseDirection);
    if (results == NULL) {
        r->error = GetLastError(); /* e.g. 5, access denied: degraded[], not a failure */
        (void)EvtClose(ctx);
        return WP_OK;
    }
    r->ok = true;
    for (;;) {
        EVT_HANDLE batch[BATCH];
        DWORD got = 0, i;
        if (!EvtNext(results, BATCH, batch, 5000, 0, &got)) {
            DWORD err = GetLastError();
            if (err != ERROR_NO_MORE_ITEMS) {
                r->ok = false;
                r->error = err;
            }
            break;
        }
        for (i = 0; i < got; i++) {
            if (st != WP_OK || r->hit_limit) {
                /* close the rest */
            } else if (r->scanned >= WMI_MAX_EVENTS) {
                r->hit_limit = true;
            } else if (read_event(ctx, batch[i], wxml, xml, e)) {
                r->scanned++;
                st = wmi_summary_add(s, e, a);
            } else {
                r->unreadable++;
            }
            (void)EvtClose(batch[i]);
        }
        if (st != WP_OK || r->hit_limit) {
            break;
        }
    }
    (void)EvtClose(results);
    (void)EvtClose(ctx);
    wmi_summary_sort(s);
    return st;
}
