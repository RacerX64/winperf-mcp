/*
 * services_cfg.h - every Win32 service with its configuration (Phase 5, `services_overview`).
 *
 *   services_cfg_win.c  the service control manager: the list with state and pid, then each
 *                       service's configuration, opened with SERVICE_QUERY_CONFIG only.
 *   services_cfg.c      pure: names, the Windows-directory test (origin), the account mask;
 *                       unit-tested.
 *
 * services.h (Phase 3) stays as it is: it answers "which services run in pid N" for the
 * process tools. Sources: COLLECTOR_NOTES section 16.
 */
#ifndef WP_CORE_SERVICES_CFG_H
#define WP_CORE_SERVICES_CFG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define SVC_CFG_MAX 2048u

typedef struct svc_cfg {
    const char *name;          /* service name, cleaned */
    const char *display_name;  /* cleaned */
    uint32_t state;            /* SERVICE_STOPPED 1 ... SERVICE_PAUSED 7 */
    uint32_t pid;              /* 0 when not running */
    uint32_t type;             /* SERVICE_WIN32_OWN_PROCESS 0x10, SHARE_PROCESS 0x20, ... */
    bool config_ok;            /* QueryServiceConfigW worked */
    uint32_t config_error;     /* Win32 error of OpenServiceW / QueryServiceConfigW */
    uint32_t start_type;       /* SERVICE_BOOT_START 0 ... SERVICE_DISABLED 4 */
    bool delayed;              /* delayed auto-start */
    uint32_t trigger_count;    /* trigger-start events (0 = none or unknown) */
    const char *executable;    /* program part of the image path, cleaned, cut at 260 */
    const char *arguments;     /* cleaned, cut at 200 (reported only with include_arguments) */
    size_t args_chars;
    /* Phase 12a item 2 (rule P1): both raw, before cleaning and the cut, for the tool to mask, clean
     * and cut; NULL when not read. `executable` stays unmasked: versions and the Windows check. */
    const char *executable_raw, *arguments_raw;
    const char *account;       /* masked: LocalSystem / LocalService / NetworkService / "user account" / "" */
    bool windows_origin;       /* the program is under the Windows directory */
    const char *description;   /* FileDescription, self-reported, or NULL */
    const char *company;       /* CompanyName, self-reported, or NULL */
} svc_cfg;

typedef struct svc_cfg_list {
    svc_cfg *items;
    size_t count;
    bool cut;
    uint32_t enum_error;       /* Win32 error of the list itself; 0 if read */
    uint32_t config_refused;   /* services whose configuration could not be read */
    uint64_t config_us, version_us; /* time for the list and configurations; for versions */
} svc_cfg_list;

/* Read every Win32 service; `with_versions` also reads each program's version resource. */
wp_status svc_cfg_read(arena *a, bool with_versions, svc_cfg_list *out);

/* ---- pure ---- */

const char *svc_state_name(uint32_t state);      /* "stopped", "running", ... */
const char *svc_start_name(uint32_t start_type, bool delayed); /* "auto", "delayed_auto", ... */

/* True if `exe` lies under `windir` ("C:\WINDOWS"), comparing without case and requiring a
 * backslash after the directory. A leading "\SystemRoot\" or "%SystemRoot%\" / "%windir%\"
 * counts as the Windows directory. */
bool svc_under_windows(const char *exe, const char *windir);

/* Account names: "LocalSystem", "NT AUTHORITY\LocalService", "NT AUTHORITY\NetworkService"
 * (any case) keep a fixed name; "NT SERVICE\..." is "service account"; anything else is
 * "user account": it names a person. */
const char *svc_mask_account(const char *account);

#endif
