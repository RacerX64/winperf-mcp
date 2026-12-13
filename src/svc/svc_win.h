/*
 * svc_win.h - names and helpers shared by the service's Windows files (Phase 6):
 * svc_main_win.c (the service), pipe_win.c (the pipe), svc_files_win.c (folder checks),
 * and the install commands (step 6). Windows-only.
 */
#ifndef WP_SVC_WIN_H
#define WP_SVC_WIN_H

#include <windows.h>

#include <stdbool.h>
#include <stddef.h>

#include "core/log.h"

#define SVC_NAME L"winperf-mcp"
#define SVC_PIPE_NAME L"\\\\.\\pipe\\winperf-mcp"
#define SVC_PARAMS_KEY L"SYSTEM\\CurrentControlSet\\Services\\winperf-mcp\\Parameters"
#define SVC_ALLOWED_USER_VALUE L"AllowedUserSid"
#define SVC_PROCESS_EVENTS_VALUE L"ProcessEvents" /* D20: REG_DWORD, 1 = on; absent, 0 or unreadable = off */
#define SVC_LOG_SUBDIR L"\\winperf-mcp\\logs" /* under %ProgramData% */
#define SVC_LOG_FILE L"\\service.log"

/*
 * True when only administrators can change `dir` or the files created in it (design 2.2):
 * its owner is SYSTEM, Administrators or TrustedInstaller, and no ACE, inherited-only ones
 * included, grants a write, delete or permission-changing right to anyone but SYSTEM,
 * Administrators, TrustedInstaller, CREATOR OWNER or the service's own SID. A missing DACL
 * (everyone may do anything) fails. On false, `why` says what failed (no account names).
 */
bool svc_dir_admin_only(const wchar_t *dir, char *why, size_t why_cap);

/* Open the service's log, %ProgramData%\winperf-mcp\logs\service.log, only if that folder
 * passes svc_dir_admin_only; otherwise no log file (the reason goes to OutputDebugString). */
void svc_open_log(wp_log *log);

/* Log what the process token holds: the privileges left (D14), whether it is
 * write-restricted, and TokenElevation (COLLECTOR_NOTES 17, items 1, 2 and 8). */
/* Returns what the hello reports (DESIGN.md D14): 1 the token is write-restricted, 2 it is not,
 * 0 the token could not be opened. */
int svc_log_token(wp_log *log);

/* Phase 7 Step 0 (svc_etw_probe_win.c): true if the SCM passed the argument "probe-etw";
 * then svc_etw_probe runs the Kernel-Process session for 10 s and logs every Win32 code. */
bool svc_etw_probe_requested(DWORD argc, const LPWSTR *argv);
void svc_etw_probe(wp_log *log);

/* svc_etw_access_win.c (D20): the service SID's permission on our own trace session's GUID.
 * Each prints the descriptor before and after. Elevated only; never an MCP tool. */
wp_status svc_etw_access_grant_install(void);     /* what --install-service grants */
wp_status svc_etw_access_remove(void);            /* WP_OK also when there is nothing to remove */
bool svc_etw_access_present(void);                /* our grant is stored (prints nothing) */

/* This service's own SID (NT SERVICE\winperf-mcp) as text in `out`. False when it cannot be
 * resolved (the service is not registered). */
bool svc_own_sid(char *out, size_t cap);

/* `w` as UTF-8 in `out` (cap bytes). False if it does not fit. */
bool svc_utf8(const wchar_t *w, char *out, size_t cap);

#endif
