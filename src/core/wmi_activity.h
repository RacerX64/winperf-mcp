/*
 * wmi_activity.h - who is behind WmiPrvSE's CPU, from the Microsoft-Windows-WMI-Activity/
 * Operational event log (Phase 5, `wmi_activity`).
 *
 *   wmi_activity_win.c  reads the channel (wevtapi), each event as XML.
 *   wmi_activity.c      pure: pulls the fields out of an event's XML, masks query text and
 *                       user names, and groups events by host and by client; unit-tested.
 *
 * The log gives a partial answer (Phase 5 design, owner-approved 2026-11-28): event 5857
 * says which provider DLL each WmiPrvSE process loaded (ProcessID = the WmiPrvSE pid);
 * 5858 is a client's failed call (ClientProcessId, Operation, ResultCode); 5859-5861 are
 * event subscriptions. Successful calls are only in the Trace channel, which is off by
 * default and which this server never turns on (D7). Fields: COLLECTOR_NOTES section 14.
 */
#ifndef WP_CORE_WMI_ACTIVITY_H
#define WP_CORE_WMI_ACTIVITY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define WMI_TEXT_MAX 200u      /* characters kept of an operation or a provider path */
#define WMI_NAME_MAX 96u       /* characters kept of a provider name or result code */
#define WMI_MAX_HOSTS 32u
#define WMI_MAX_PROVIDERS 16u  /* per host */
#define WMI_MAX_CLIENTS 64u

/* One event, as read. Strings are cleaned UTF-8 (core/text.h), "" when absent. */
typedef struct wmi_event {
    uint32_t id;               /* 5857 ... 5861 */
    uint64_t filetime;         /* TimeCreated */
    uint32_t pid;              /* 5857: ProcessID (the WmiPrvSE host); 5858: ClientProcessId;
                                * 5859-5861: the subscriber's process id if the event has one */
    bool pid_known;
    char provider[WMI_NAME_MAX * 4 + 1];   /* 5857: ProviderName */
    char path[WMI_TEXT_MAX * 4 + 1];       /* 5857: ProviderPath (only its file name is kept) */
    char operation[WMI_TEXT_MAX * 4 + 1];  /* 5858: Operation, literals masked */
    char operation_raw[WMI_TEXT_MAX * 4 + 1]; /* the same before cleaning and the cut (whole
                                            * characters), for the tool's masks (Phase 12a, P1) */
    char result_code[WMI_NAME_MAX * 4 + 1];/* 5858: ResultCode, e.g. 0x80041032 */
    char user[32];                         /* 5858: User, masked (wmi_mask_user) */
} wmi_event;

/*
 * Copy the text of the first element named `tag` inside the event's <UserData> into `dst`
 * (`cap` bytes), with XML entities decoded and the text cleaned, at most `max_chars`
 * characters. False when there is no such element. `xml` is UTF-8 and zero-terminated.
 */
bool wmi_xml_field(const char *xml, const char *tag, char *dst, size_t cap, size_t max_chars);

/* Copy `src` into `dst` (`cap` bytes, always terminated) with the inside of every '...'
 * and "..." string literal replaced by "...": a WQL query can carry a file path, a name
 * or a key. An unclosed quote masks the rest of the text. */
void wmi_mask_literals(const char *src, char *dst, size_t cap);

/* "SYSTEM", "LOCAL SERVICE", "NETWORK SERVICE" for those accounts (any domain prefix),
 * "user account" for anything else: a user name is personal. "" stays "". */
const char *wmi_mask_user(const char *user);

/* Fill `e` from one event's XML and its System values. */
void wmi_event_from_xml(wmi_event *e, uint32_t id, uint64_t filetime, const char *xml);

/* Grouping. */
typedef struct wmi_host {
    uint32_t pid;
    uint32_t loads;                 /* 5857 events for this pid */
    uint64_t newest_filetime;
    size_t provider_count;
    const char *providers[WMI_MAX_PROVIDERS]; /* "Name (file.dll)", from the arena */
    bool providers_cut;
} wmi_host;

typedef struct wmi_client {
    uint32_t pid;
    uint32_t failures;              /* 5858 */
    uint32_t subscriptions;         /* 5859-5861 */
    uint64_t first_filetime, newest_filetime;
    const char *newest_result;      /* from the arena */
    const char *sample_operation;   /* the newest one, literals masked, cleaned */
    const char *sample_operation_raw; /* the same before cleaning: shown only through the masks
                                       * (core/privacy_text.h; Phase 12a item 2) */
    const char *user;
} wmi_client;

typedef struct wmi_summary {
    wmi_host hosts[WMI_MAX_HOSTS];
    size_t host_count;
    wmi_client clients[WMI_MAX_CLIENTS];
    size_t client_count;
    uint32_t by_id[5];              /* counts of 5857 ... 5861 */
    uint32_t without_pid;           /* events whose pid could not be read */
    bool hosts_cut, clients_cut;    /* a table filled up */
} wmi_summary;

/* Add one event. Strings are copied into `a`. */
wp_status wmi_summary_add(wmi_summary *s, const wmi_event *e, arena *a);

/* Sort: hosts by newest load, clients by failures + subscriptions, then newest. */
void wmi_summary_sort(wmi_summary *s);

/* Reading the channel (wmi_activity_win.c). */
typedef struct wmi_read_result {
    bool ok;
    uint32_t error;           /* Win32 error when the channel could not be queried */
    uint32_t scanned, unreadable;
    bool hit_limit;
    uint64_t query_filetime;  /* when the query ran (the window's end) */
} wmi_read_result;

#define WMI_MAX_EVENTS 20000u

wp_status wmi_read(uint32_t minutes_back, wmi_summary *s, arena *a, wmi_read_result *r);

#endif
