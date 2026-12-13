/*
 * startup.h - programs that start with Windows or at logon (Phase 5, `startup_items`).
 *
 *   startup_win.c  reads the Run / RunOnce keys, StartupApproved, the Startup folders and
 *                  the packaged apps' startup tasks; reads each program's version resource.
 *   tasks_win.c    reads scheduled tasks with a logon or boot trigger (Task Scheduler COM).
 *   startup.c      pure: splits a command into program and arguments, decodes the
 *                  StartupApproved value, names sources; unit-tested.
 *
 * Nothing is changed and nothing is run. Sources and the observed formats:
 * COLLECTOR_NOTES section 15.
 */
#ifndef WP_CORE_STARTUP_H
#define WP_CORE_STARTUP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define STARTUP_MAX_ITEMS 256u
#define STARTUP_NAME_MAX 128u   /* characters */
#define STARTUP_EXE_MAX 260u    /* characters of the program path (DESIGN.md section 7) */
#define STARTUP_ARGS_MAX 200u   /* characters of the arguments, only with include_arguments */

typedef enum startup_source {
    SRC_RUN_USER, SRC_RUNONCE_USER, SRC_RUN_MACHINE, SRC_RUNONCE_MACHINE, SRC_RUN_MACHINE_32,
    SRC_RUNONCE_MACHINE_32, SRC_FOLDER_USER, SRC_FOLDER_COMMON, SRC_PACKAGED, SRC_TASK, SRC_COUNT
} startup_source;

extern const char *const startup_source_names[SRC_COUNT]; /* "run_user", ... "task" */

/* Whether a command read from Windows names a program (Phase 6, Step 0). An entry whose
 * command names none starts nothing; startup_items reports its executable as null with a
 * degraded[] note instead of "". Seen on the owner's PC: EPSDNMON, a Run value holding only
 * "" (FINDINGS.md section 2). */
typedef enum startup_command_problem {
    CMD_OK = 0,          /* a program was found (or no command was read: packaged entries) */
    CMD_EMPTY,           /* the command is empty or only spaces */
    CMD_NO_PROGRAM,      /* the program part is empty: "" or "" --args */
    CMD_UNCLOSED_QUOTE   /* a quoted program whose closing quote is missing */
} startup_command_problem;

/* What decides whether an item is on. */
typedef enum startup_state { ST_UNKNOWN = 0, ST_ENABLED, ST_DISABLED } startup_state;

typedef struct startup_item {
    startup_source source;
    const char *name;          /* the value, file, task or package name; cleaned */
    const char *executable;    /* the program, cleaned, cut at STARTUP_EXE_MAX; may be "" */
    const char *arguments;     /* cleaned, cut at STARTUP_ARGS_MAX; "" if none */
    size_t args_chars;         /* length of the arguments before any cut */
    startup_command_problem command_problem; /* CMD_OK unless the command names no program */
    startup_state state;
    int approved_byte;         /* StartupApproved's first byte, -1 when there is no entry */
    uint64_t changed_filetime; /* StartupApproved's time of the last change, 0 if none */
    int packaged_state;        /* packaged tasks: the State value, -1 otherwise */
    int show_notification;     /* packaged tasks: ShowNotification, -1 when absent or n/a */
    const char *display_name;  /* FileDescription from the program's version resource, or NULL */
    const char *company;       /* CompanyName, self-reported, or NULL */
    uint32_t version_error;    /* why there is no version text (Win32 error), 0 if read or not tried */
    /* tasks only */
    const char *task_path;     /* "\Folder\Name" */
    bool task_logon, task_boot;
    /* Phase 12a item 2 (rule P1): the same texts raw, UTF-8, before cleaning and the cut, for the
     * tool to mask, clean and cut (core/privacy_text.h). NULL when not read; the tool then masks the
     * cleaned text. The cleaned fields above stay unmasked: versions, running_count and Task
     * Manager's name are read from them. */
    const char *name_raw, *executable_raw, *arguments_raw, *task_path_raw;
    int task_state;            /* TASK_STATE: 1 disabled, 2 queued, 3 ready, 4 running; -1 n/a */
} startup_item;

typedef struct startup_list {
    startup_item *items;
    size_t count;
    bool cut;                  /* more than STARTUP_MAX_ITEMS */
    /* per-source read status: 0 read (or absent), else the Win32 / HRESULT error */
    uint32_t source_error[SRC_COUNT];
    uint32_t tasks_unreadable; /* tasks whose definition was refused */
    uint64_t tasks_us;         /* time spent on scheduled tasks */
    uint64_t versions_us;      /* time spent on version resources */
} startup_list;

/* Read everything; tasks only if `include_tasks`. Never fails as a whole except for
 * memory: a source that cannot be read records its error. */
wp_status startup_read(arena *a, bool include_tasks, startup_list *out);

/* ---- pure ---- */

/*
 * Split a command line into the program and its arguments, without running or expanding
 * anything: a quoted program ("C:\x y\a.exe" --flag) ends at the closing quote; otherwise
 * the program ends after the first ".exe", ".com", ".bat", ".cmd" or ".lnk" that is
 * followed by a space or the end (case-insensitive), or else at the first space.
 * Results are offsets into `cmd`: the program is [*exe_start, *exe_start + *exe_len), the
 * arguments start at *args_start (spaces skipped) and run to the end.
 */
void startup_split_command(const char *cmd, size_t *exe_start, size_t *exe_len, size_t *args_start);

/*
 * Whether `cmd` names a program, by the same reading as startup_split_command: CMD_EMPTY for
 * "" or spaces, CMD_UNCLOSED_QUOTE for a leading quote with no closing one, CMD_NO_PROGRAM
 * when the program part is empty or only spaces (as in the two-character command ""),
 * otherwise CMD_OK. Nothing is run or expanded.
 */
startup_command_problem startup_check_command(const char *cmd);

/*
 * Decode a StartupApproved value. Undocumented by Microsoft; observed on the owner's PC
 * (probe 2026-11-28): 12 bytes, the first byte 02 or 06 for enabled entries, 03 for
 * entries disabled in Task Manager, with a FILETIME in bytes 4-11 of when it was
 * disabled. Rule: an odd first byte is disabled. Returns false for any other length.
 */
bool startup_decode_approved(const uint8_t *v, size_t len, startup_state *state, int *first_byte, uint64_t *when);

/* Packaged startup tasks: the State value follows the numbers of the documented WinRT
 * enumeration StartupTaskState (0 Disabled, 1 DisabledByUser, 2 Enabled, 3 DisabledByPolicy,
 * 4 EnabledByPolicy); the registry storage itself is undocumented. Observed on the owner's
 * PC (2026-11-28, 13 tasks against Task Manager): a task with State 2 and a
 * ShowNotification value of 1 is shown Disabled. Rule: enabled when State is 2 or 4 and
 * ShowNotification is not 1 (`show_notification` -1 when the value is absent). This rule
 * was fitted to those 13 entries, not tested on others (COLLECTOR_NOTES 15). */
startup_state startup_packaged_state(int state, int show_notification);

#endif
