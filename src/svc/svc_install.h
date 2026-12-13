/*
 * svc_install.h - `--install-service` and `--uninstall-service` (design section 2): the
 * order of the steps, what each failure undoes, and what uninstall may remove. Pure: every
 * change to the system goes through inst_ops, which svc_install_win.c implements and
 * tests/test_svc_install.c fakes, so every path (each rollback included) is tested.
 *
 * Install, from an elevated terminal (never an MCP tool):
 *   1. if the service runs (an update): stop it
 *   2. the program folder: create it (inheriting Program Files' access list), or check that
 *      only administrators can change it
 *   3. copy this exe to <program>\winperf-mcp.exe.new, compare it byte for byte, move it over
 *      winperf-mcp.exe (skipped when this exe already runs from there)
 *   4. register the service (or update it), then its settings, then the allowed user, then the
 *      process-event switch (D20, owner 2026-12-02, P1-4 and P2-4): an explicit
 *      `--process-events on|off` wins; without it an existing value is kept; with no value the
 *      default (on) is applied; each case is said. The session permission follows the switch.
 *   5. the data and log folders, with a protected access list (after 4: the list names the
 *      service's own SID, which exists only once the service is registered)
 *   6. an update of a running service: start it again
 * A failure undoes, in reverse order, what this run created. The service is never started
 * by a new install: the person does that.
 *
 * Uninstall: stop, delete the service, stop a process-event session left by a crash (by its
 * exact name, winperf-mcp-procevents, D20), then only the files this program creates.
 */
#ifndef WP_SVC_INSTALL_H
#define WP_SVC_INSTALL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/status.h"

typedef enum inst_path {
    INST_PROGRAM_DIR = 0, /* %ProgramFiles%\winperf-mcp */
    INST_DATA_DIR,        /* %ProgramData%\winperf-mcp */
    INST_LOG_DIR,         /* %ProgramData%\winperf-mcp\logs */
    INST_EXE,             /* %ProgramFiles%\winperf-mcp\winperf-mcp.exe */
    INST_PATH_COUNT
} inst_path;

typedef enum inst_dir_state { DS_ABSENT = 0, DS_OK, DS_UNSAFE } inst_dir_state;
typedef enum inst_svc_state { SS_NONE = 0, SS_STOPPED, SS_RUNNING, SS_UNKNOWN } inst_svc_state;

typedef struct inst_ops {
    void *ctx;
    const char *(*path)(void *ctx, inst_path p);     /* UTF-8, for messages */
    /* Who the allowed user is, in words, masked (Phase 12a item 5, L5): "the account that ran this
     * command (*\*, S-1-5-21-*-1001)" or "the account named with --allow-user (...)" */
    const char *(*user)(void *ctx);
    bool (*elevated)(void *ctx);
    bool (*running_from_target)(void *ctx);          /* this exe is INST_EXE */
    /* DS_UNSAFE: someone other than administrators can change it; `why` says how */
    inst_dir_state (*dir_state)(void *ctx, inst_path dir, char *why, size_t why_cap);
    wp_status (*make_dir)(void *ctx, inst_path dir);
    wp_status (*remove_dir)(void *ctx, inst_path dir); /* WP_OK if absent; WP_ERR_IO if not empty */
    wp_status (*copy_new)(void *ctx);                /* this exe -> INST_EXE.new, then compared */
    wp_status (*commit_new)(void *ctx);              /* INST_EXE.new -> INST_EXE */
    void (*discard_new)(void *ctx);
    wp_status (*remove_exe)(void *ctx);              /* WP_OK if absent */
    inst_svc_state (*service_state)(void *ctx);
    wp_status (*stop_service)(void *ctx);            /* waits until stopped (30 s at most) */
    wp_status (*start_service)(void *ctx);
    wp_status (*create_service)(void *ctx);
    wp_status (*update_service)(void *ctx);
    wp_status (*configure_service)(void *ctx);       /* delayed start, recovery, privileges, SID type */
    wp_status (*set_allowed_user)(void *ctx);
    wp_status (*delete_service)(void *ctx, bool *marked); /* *marked: removed once consoles close */
    /* delete service.log and service.log.1; *others counts other files left in the folder */
    wp_status (*remove_logs)(void *ctx, size_t *others);
    void (*say)(void *ctx, const char *line);        /* one line for the terminal */
    /* Phase 7 (D20): the switch, and the service's permission on its own trace session. */
    int (*pev_read)(void *ctx, uint32_t *value);     /* ProcessEvents: 1 present, 0 absent, -1 unreadable */
    wp_status (*pev_write)(void *ctx, uint32_t value);
    wp_status (*pev_delete)(void *ctx);              /* back to absent (undo of a new value) */
    wp_status (*etw_grant)(void *ctx);               /* grant, printing the descriptor before and after */
    wp_status (*etw_remove)(void *ctx);              /* remove our grant; WP_OK if there is none */
    int (*stop_session)(void *ctx);                  /* winperf-mcp-procevents by exact name: 1 stopped,
                                                      * 0 none running, -1 Windows refused */
    /* Phase 12a item 5: NULL, or a note printed after the allowed user: the command ran as another
     * account than the one signed in to Windows (an administrator's password typed at the prompt).
     * Since Phase 13 the signed-in person is the one allowed, and the note says so. */
    const char *(*user_note)(void *ctx);
    /* Phase 13 (DESIGN D24): when --uninstall-service runs from the installed
     * copy, Windows is asked to delete INST_PROGRAM_DIR at its next restart (after the
     * renamed file below; Windows removes a folder then only if it is empty). */
    wp_status (*delete_at_restart)(void *ctx, inst_path p);
    /* The running, installed copy gives up its name: it renames its own file to a unique name
     * in the same folder (Windows lets a running program's file be renamed, not deleted) and
     * asks Windows to delete that renamed file at its next restart. A later install then
     * writes a new INST_EXE and the restart deletes only the old one, so the list of such
     * requests is never read or edited by this program. `now_at` is always filled with where
     * the file is now, for messages. WP_OK: renamed and registered. */
    wp_status (*retire_self)(void *ctx, char *now_at, size_t cap);
} inst_ops;

/* `--process-events` given with --install-service (P2-4). */
typedef enum inst_pev_flag { INST_PEV_KEEP = 0, INST_PEV_ON, INST_PEV_OFF } inst_pev_flag;

/* Exit codes: 0 done, 1 failed (what this run created was undone), 2 refused before any
 * change (not elevated, or uninstall run from the installed copy). */
int inst_install(const inst_ops *o, inst_pev_flag pev);
/* `start`: a new install also starts the service (the installer; --start). An update starts
 * it again in any case, as before. */
int inst_install_ex(const inst_ops *o, inst_pev_flag pev, bool start);
int inst_uninstall(const inst_ops *o);

/* True only for the name --uninstall-service gives its own renamed file (D24): exactly
 * "winperf-mcp.exe.removed-" followed by eight hex digits and nothing else. Letter case is
 * ignored, as Windows file names ignore it. C note: wchar_t is a "wide" character, the 16-bit
 * unit Windows uses for file names; L"..." writes a string of them. */
bool inst_retired_name(const wchar_t *name);

#endif
