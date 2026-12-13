/*
 * proc_info.h - facts about one process that need a handle to it (proc_info_win.c;
 * COLLECTOR_NOTES section 7).
 *
 * Access rule (DESIGN.md section 7): one OpenProcess with PROCESS_QUERY_LIMITED_INFORMATION,
 * never escalated. Each field records whether Windows gave it and, if not, the Win32 error,
 * so the caller can put a precise reason in degraded[].
 *
 * Thread start modules are separate and opt-in (proc_thread_modules): they need a second
 * handle with PROCESS_QUERY_INFORMATION and a handle to each thread.
 */
#ifndef WP_CORE_PROC_INFO_H
#define WP_CORE_PROC_INFO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define PI_PATH_MAX_CHARS 520u    /* image paths are cut to this many characters */
#define PI_PACKAGE_MAX_CHARS 127u /* PACKAGE_FULL_NAME_MAX_LENGTH (Identity constants) */
#define PI_MODULE_MAX_CHARS 260u

/* Thread access rights, for proc_thread_modules (checked against windows.h at compile time
 * in proc_info_win.c, so pure code need not include it). */
#define PI_THREAD_QUERY_LIMITED_INFORMATION 0x0800u
#define PI_THREAD_QUERY_INFORMATION 0x0040u

/* One field: did Windows give it, and if not, why. */
typedef struct pi_field {
    bool ok;
    uint32_t error;               /* Win32 error when !ok */
} pi_field;

/* open_error when the process was not opened at all, by policy: it belongs to another
 * user's session and the call came through the service (Phase 6, DESIGN.md D16). */
#define PI_OPEN_WITHHELD 0xFFFFFFFFu

typedef struct proc_info {
    uint32_t open_error;          /* 0: OpenProcess succeeded; else its Win32 error (then no field is ok) */
    bool same_process;            /* the handle's creation time is the expected one (see proc_info_read) */
    pi_field image;  char *image_path;          /* cleaned UTF-8; NULL unless image.ok */
    char *image_path_raw;         /* Phase 12a: the same before cleaning and the cut, for the masks of
                                   * process_detail's image_path (rule P1); NULL when not read */
    pi_field package; bool packaged; char *package_full_name; /* ok && !packaged: not a packaged app */
    pi_field priority; uint32_t priority_class; /* e.g. NORMAL_PRIORITY_CLASS 0x20 */
    pi_field affinity; uint64_t affinity_mask, system_affinity_mask;
    pi_field power; uint32_t power_version, power_control_mask, power_state_mask; /* raw */
} proc_info;

/*
 * Open `pid` (PROCESS_QUERY_LIMITED_INFORMATION only) and read every field. If
 * `expected_create_100ns` is not 0, GetProcessTimes' creation time must equal it, else
 * `same_process` is false (the pid now belongs to another process) and no field is read.
 * Returns WP_ERR_NOMEM only; Windows' refusals are recorded in the fields.
 */
wp_status proc_info_read(arena *a, uint32_t pid, uint64_t expected_create_100ns, proc_info *out);

/* Where resolving one thread's start module stopped. */
typedef enum pi_stage {
    PI_STAGE_DONE,                /* module found */
    PI_STAGE_OPEN_PROCESS,        /* OpenProcess(PROCESS_QUERY_INFORMATION) refused */
    PI_STAGE_OPEN_THREAD,
    PI_STAGE_START_ADDRESS,       /* NtQueryInformationThread(ThreadQuerySetWin32StartAddress) */
    PI_STAGE_MAPPED_FILE,         /* GetMappedFileNameW: the address is not in a mapped file */
    PI_STAGE_UNAVAILABLE          /* NtQueryInformationThread not found in ntdll */
} pi_stage;

typedef struct thread_module {
    uint32_t tid;
    pi_stage stage;
    uint32_t error;               /* Win32 error, or the NTSTATUS for PI_STAGE_START_ADDRESS */
    char *module;                 /* file name only ("ntdll.dll"), cleaned; NULL unless DONE */
} thread_module;

/*
 * Resolve each thread's start address to the file name of the module mapped there.
 * `thread_access` is the one right each thread is opened with (fixed by the caller, never
 * escalated). `out` has room for `count` entries; out[i].tid must be set by the caller.
 */
wp_status proc_thread_modules(arena *a, uint32_t pid, uint32_t thread_access, thread_module *out,
                              size_t count);

const char *pi_stage_name(pi_stage s);

/* "Normal", "High", ... for a GetPriorityClass value; NULL for an unknown value. */
const char *pi_priority_name(uint32_t priority_class);

/* Thread state and wait reason names (COLLECTOR_NOTES section 8): the documented values
 * only (states 0-7; wait reasons 0-36, from the CSwitch ETW page). NULL for any other
 * value: the caller writes "code N" rather than guess a name. */
const char *pi_thread_state_name(uint32_t state);
const char *pi_wait_reason_name(uint32_t wait_reason);

#endif
