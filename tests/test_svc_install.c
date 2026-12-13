/*
 * test_svc_install.c - the install and uninstall sequences (src/svc/svc_install.h) on fake
 * operations: the order of the steps, every failure point and what it undoes, the refusals
 * before any change, and what uninstall leaves when a folder holds other files.
 */
#include <stdio.h>
#include <string.h>

#include "support/check.h"
#include "svc/svc_install.h"

/* ---- the fake system ------------------------------------------------------------------------ */

typedef struct fake_sys {
    bool elevated, from_target;
    inst_dir_state dir[INST_PATH_COUNT];
    inst_svc_state svc;
    const char *fail_at;      /* the name of one operation that fails */
    size_t other_files;       /* in the data folder, for uninstall */
    bool marked;              /* delete_service: removed once consoles close */
    int pev_present;          /* ProcessEvents (D20): 1 present, 0 absent, -1 unreadable */
    uint32_t pev_value;
    bool leftover_session;    /* a session of our exact name left by a crash */
    unsigned pending;         /* requests to delete this program's file at the next restart (D24) */
    char calls[1024];         /* every operation that changed something, in order */
    char said[8192];
} fake_sys;

static fake_sys S;

static void rec(const char *what)
{
    size_t n = strlen(S.calls);
    (void)snprintf(S.calls + n, sizeof S.calls - n, "%s%s", n > 0 ? " " : "", what);
}

static bool failing(const char *what) { return S.fail_at != NULL && strcmp(S.fail_at, what) == 0; }

static const char *const names[INST_PATH_COUNT] = {"program", "data", "logs", "exe"};

static const char *f_path(void *c, inst_path p) { (void)c; return names[p]; }
static const char *f_user(void *c) { (void)c; return "the account that ran this command (*\\*, S-1-5-21-*-1001)"; }
static const char *note_text; /* Phase 12a item 5: what f_user_note returns (NULL: no note) */
static const char *f_user_note(void *c) { (void)c; return note_text; }
static bool f_elevated(void *c) { (void)c; return S.elevated; }
static bool f_from_target(void *c) { (void)c; return S.from_target; }

static inst_dir_state f_dir_state(void *c, inst_path d, char *why, size_t cap)
{
    (void)c;
    (void)snprintf(why, cap, "%s", "Users may write to it");
    if (failing("verify") && S.dir[d] == DS_OK) return DS_UNSAFE; /* what was made is not right */
    return S.dir[d];
}

#define OP(name, body)                                                                                                  \
    static wp_status f_##name(void *c)                                                                                  \
    {                                                                                                                   \
        (void)c;                                                                                                        \
        rec(#name);                                                                                                     \
        if (failing(#name)) return WP_ERR_IO;                                                                          \
        body;                                                                                                           \
        return WP_OK;                                                                                                   \
    }

static wp_status f_make_dir(void *c, inst_path d)
{
    char what[32];
    (void)c;
    (void)snprintf(what, sizeof what, "mkdir:%s", names[d]);
    rec(what);
    if (failing(what)) return WP_ERR_IO;
    S.dir[d] = DS_OK;
    return WP_OK;
}

static wp_status f_remove_dir(void *c, inst_path d)
{
    char what[32];
    (void)c;
    (void)snprintf(what, sizeof what, "rmdir:%s", names[d]);
    rec(what);
    if (failing(what)) return WP_ERR_IO; /* not empty */
    S.dir[d] = DS_ABSENT;
    return WP_OK;
}

OP(copy_new, (void)0)
OP(commit_new, (void)0)
OP(remove_exe, (void)0)
OP(stop_service, S.svc = SS_STOPPED)
OP(start_service, S.svc = SS_RUNNING)
OP(create_service, S.svc = SS_STOPPED)
OP(update_service, (void)0)
OP(configure_service, (void)0)
OP(set_allowed_user, (void)0)
OP(etw_grant, (void)0)
OP(etw_remove, (void)0)
static int f_pev_read(void *c, uint32_t *v) { (void)c; *v = S.pev_value; return S.pev_present; }

static wp_status f_pev_write(void *c, uint32_t v)
{
    char what[32];
    (void)c;
    (void)snprintf(what, sizeof what, "pev_write:%u", (unsigned)v);
    rec(what);
    if (failing(what)) return WP_ERR_IO;
    S.pev_present = 1;
    S.pev_value = v;
    return WP_OK;
}

static int f_stop_session(void *c)
{
    (void)c;
    rec("stop_session");
    if (failing("stop_session")) return -1;
    return S.leftover_session ? 1 : 0;
}

static wp_status f_pev_delete(void *c)
{
    (void)c;
    rec("pev_delete");
    S.pev_present = 0;
    return WP_OK;
}

static void f_discard_new(void *c) { (void)c; rec("discard_new"); }
static inst_svc_state f_service_state(void *c) { (void)c; return S.svc; }

static wp_status f_delete_service(void *c, bool *marked)
{
    (void)c;
    rec("delete_service");
    if (failing("delete_service")) return WP_ERR_IO;
    *marked = S.marked;
    S.svc = SS_NONE;
    return WP_OK;
}

static wp_status f_remove_logs(void *c, size_t *others)
{
    (void)c;
    rec("remove_logs");
    *others = S.other_files;
    return WP_OK;
}

static void f_say(void *c, const char *line)
{
    size_t n = strlen(S.said);
    (void)c;
    (void)snprintf(S.said + n, sizeof S.said - n, "%s\n", line);
}

/* D24: asked for only by an uninstall run from the installed copy; taken back by an install.
 * Taking back is recorded only when there was something to take back, so the sequences of an
 * ordinary install read as before. */
static wp_status f_delete_at_restart(void *c, inst_path p)
{
    (void)c;
    rec(p == INST_EXE ? "at_restart:exe" : "at_restart:program");
    if (failing("at_restart")) return WP_ERR_IO;
    S.pending++;
    return WP_OK;
}

static wp_status f_retire_self(void *c, char *now_at, size_t cap)
{
    (void)c;
    rec("retire_self");
    (void)snprintf(now_at, cap, "exe");
    if (failing("retire_rename")) return WP_ERR_IO; /* nothing renamed */
    (void)snprintf(now_at, cap, "exe.removed-1");
    if (failing("retire_register")) return WP_ERR_IO; /* renamed, the request refused */
    S.pending++;
    return WP_OK;
}

static const inst_ops OPS = {
    NULL, f_path, f_user, f_elevated, f_from_target, f_dir_state, f_make_dir, f_remove_dir, f_copy_new, f_commit_new,
    f_discard_new, f_remove_exe, f_service_state, f_stop_service, f_start_service, f_create_service, f_update_service,
    f_configure_service, f_set_allowed_user, f_delete_service, f_remove_logs, f_say,
    f_pev_read, f_pev_write, f_pev_delete, f_etw_grant, f_etw_remove, f_stop_session, f_user_note,
    f_delete_at_restart, f_retire_self,
};

static void fresh(void)
{
    memset(&S, 0, sizeof S);
    S.elevated = true;
    S.svc = SS_NONE;
}

static bool said(const char *text) { return strstr(S.said, text) != NULL; }

/* ---- install -------------------------------------------------------------------------------- */

static void test_install_fresh(void)
{
    fresh();
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 0);
    /* Phase 13 (owner, 2026-12-07): off by default for a new install; no session, no permission,
     * and how to turn it on */
    CHECK(strcmp(S.calls, "mkdir:program copy_new commit_new create_service configure_service set_allowed_user "
                          "pev_write:0 etw_remove mkdir:data mkdir:logs") == 0);
    CHECK(said("off by default for a new install") && said("process events off") && said("--process-events on") &&
          !said("TRACELOG_CREATE_REALTIME"));
    CHECK(S.pev_present == 1 && S.pev_value == 0u);
    CHECK(said("Start-Service winperf-mcp") && said("--verify-install") && !said("restart once") &&
          strstr(S.calls, "start_service") == NULL);
    /* --start (the installer): a new install also starts the service, and says so */
    fresh();
    CHECK(inst_install_ex(&OPS, INST_PEV_KEEP, true) == 0);
    CHECK(strstr(S.calls, "start_service") != NULL && said("installed, and the service is started.") &&
          !said("Nothing is running yet") && said("--verify-install"));
    /* ... and when it does not start, that is the result: exit 1, with where to look */
    fresh();
    S.fail_at = "start_service";
    CHECK(inst_install_ex(&OPS, INST_PEV_KEEP, true) == 1 && said("installed, but the service did not start"));
    /* the install itself is left in place, registered and stopped, and the output says so */
    CHECK(said("Nothing was undone: the service is registered and stopped") && said("--uninstall-service") &&
          strstr(S.calls, "delete_service") == NULL && strstr(S.calls, "remove_exe") == NULL);
    /* Phase 12a item 5 (L5): who may connect, in words, masked; how to check; no note by default */
    CHECK(said("Allowed to connect: the account that ran this command (*\\*, S-1-5-21-*-1001) and Windows itself."));
    CHECK(said("run whoami /user in a terminal that is not elevated") && !said("Note:"));
    CHECK(!said("S-1-5-21-1-2-3-1001") && !said("PC\\owner"));
    CHECK(S.svc == SS_STOPPED); /* never started by an install */

    /* the opt-in: --process-events on at install; the permission follows the switch */
    fresh();
    CHECK(inst_install(&OPS, INST_PEV_ON) == 0);
    CHECK(strcmp(S.calls, "mkdir:program copy_new commit_new create_service configure_service set_allowed_user "
                          "pev_write:1 etw_grant mkdir:data mkdir:logs") == 0);
    CHECK(said("as --process-events on asked") && said("winperf-mcp-procevents") &&
          said("TRACELOG_CREATE_REALTIME on its session GUID only") && said("--process-events off"));

    /* the opt-out: --process-events off at install; no permission, and how to turn it on */
    fresh();
    CHECK(inst_install(&OPS, INST_PEV_OFF) == 0);
    CHECK(strcmp(S.calls, "mkdir:program copy_new commit_new create_service configure_service set_allowed_user "
                          "pev_write:0 etw_remove mkdir:data mkdir:logs") == 0);
    CHECK(said("as --process-events off asked") && said("process events off") && said("--process-events on"));
}

/* Phase 12a item 5: the note when the command ran as another account than the signed-in one,
 * printed right after the allowed user. */
static void test_install_user_note(void)
{
    const char *at, *note;
    fresh();
    note_text = "  Note: a different account";
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 0);
    at = strstr(S.said, "Allowed to connect:");
    note = strstr(S.said, "  Note: a different account");
    CHECK(at != NULL && note != NULL && note > at && strstr(note, "whoami /user") != NULL);
    note_text = NULL;
}

static void test_install_refused(void)
{
    fresh();
    S.elevated = false;
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 2 && S.calls[0] == '\0' && said("elevated"));

    fresh();
    S.svc = SS_UNKNOWN;
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 1 && S.calls[0] == '\0');

    /* a program folder someone else can change: nothing is touched */
    fresh();
    S.dir[INST_PROGRAM_DIR] = DS_UNSAFE;
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 1 && strcmp(S.calls, "") == 0 && said("Users may write to it"));
}

/* Each failure point undoes, in reverse order, exactly what this run made. */
static void test_install_rollback(void)
{
    static const struct { const char *fail; const char *calls; } cases[] = {
        {"mkdir:program", "mkdir:program"},
        {"copy_new", "mkdir:program copy_new discard_new rmdir:program"},
        {"commit_new", "mkdir:program copy_new commit_new discard_new rmdir:program"},
        {"create_service", "mkdir:program copy_new commit_new create_service remove_exe rmdir:program"},
        {"configure_service", "mkdir:program copy_new commit_new create_service configure_service delete_service "
                              "remove_exe rmdir:program"},
        {"set_allowed_user", "mkdir:program copy_new commit_new create_service configure_service set_allowed_user "
                             "delete_service remove_exe rmdir:program"},
        {"pev_write:1", "mkdir:program copy_new commit_new create_service configure_service set_allowed_user pev_write:1 "
                        "delete_service remove_exe rmdir:program"},
        {"etw_grant", "mkdir:program copy_new commit_new create_service configure_service set_allowed_user pev_write:1 "
                      "etw_grant pev_delete delete_service remove_exe rmdir:program"},
        {"mkdir:data", "mkdir:program copy_new commit_new create_service configure_service set_allowed_user pev_write:1 "
                       "etw_grant mkdir:data etw_remove pev_delete delete_service remove_exe rmdir:program"},
        {"mkdir:logs", "mkdir:program copy_new commit_new create_service configure_service set_allowed_user pev_write:1 "
                       "etw_grant mkdir:data mkdir:logs rmdir:data etw_remove pev_delete delete_service remove_exe "
                       "rmdir:program"},
    };
    size_t i;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        fresh();
        S.fail_at = cases[i].fail;
        CHECK(inst_install(&OPS, INST_PEV_ON) == 1); /* on: the longest path (the grant and its undo) */
        if (strcmp(S.calls, cases[i].calls) != 0) {
            (void)fprintf(stderr, "  failing at %s:\n    got  %s\n    want %s\n", cases[i].fail, S.calls, cases[i].calls);
            CHECK(false);
        }
        CHECK(said("Security History"));
    }
    /* D20: a later failure removes the grant and the new value; with the switch off, a failed
     * removal of an earlier grant undoes the value too */
    fresh();
    S.fail_at = "mkdir:data";
    CHECK(inst_install(&OPS, INST_PEV_ON) == 1);
    CHECK(said("removed the trace-session permission") && said("removed ProcessEvents again"));
    /* the default (off) undoes its new value too, and has no grant to remove */
    fresh();
    S.fail_at = "mkdir:data";
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 1);
    CHECK(strcmp(S.calls, "mkdir:program copy_new commit_new create_service configure_service set_allowed_user pev_write:0 "
                          "etw_remove mkdir:data pev_delete delete_service remove_exe rmdir:program") == 0);
    CHECK(said("removed ProcessEvents again") && !said("removed the trace-session permission"));
    fresh();
    S.fail_at = "etw_remove";
    CHECK(inst_install(&OPS, INST_PEV_OFF) == 1);
    CHECK(strcmp(S.calls, "mkdir:program copy_new commit_new create_service configure_service set_allowed_user pev_write:0 "
                          "etw_remove pev_delete delete_service remove_exe rmdir:program") == 0);

    /* a folder made but not right is undone too */
    fresh();
    S.fail_at = "verify";
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 1 && strcmp(S.calls, "mkdir:program rmdir:program") == 0);
}

static void test_install_existing_folders_and_update(void)
{
    /* folders already there and safe: checked, not made, not removed on a failure */
    fresh();
    S.dir[INST_PROGRAM_DIR] = DS_OK;
    S.dir[INST_DATA_DIR] = DS_OK;
    S.dir[INST_LOG_DIR] = DS_OK;
    S.fail_at = "set_allowed_user";
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 1);
    CHECK(strcmp(S.calls, "copy_new commit_new create_service configure_service set_allowed_user delete_service remove_exe") == 0);

    /* an update of a running service: stopped first, updated (not created), started again; its
     * existing ProcessEvents (0 here) is kept */
    fresh();
    S.svc = SS_RUNNING;
    S.pev_present = 1;
    S.pev_value = 0;
    S.dir[INST_PROGRAM_DIR] = DS_OK;
    S.dir[INST_DATA_DIR] = DS_OK;
    S.dir[INST_LOG_DIR] = DS_OK;
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 0);
    CHECK(strcmp(S.calls, "stop_service copy_new commit_new update_service configure_service set_allowed_user etw_remove "
                          "start_service") == 0);
    CHECK(S.svc == SS_RUNNING && said("updated.") && said("kept the existing setting, ProcessEvents = 0 (off)"));

    /* a failed update keeps the service (never deleted) and starts it again */
    fresh();
    S.svc = SS_RUNNING;
    S.dir[INST_PROGRAM_DIR] = DS_OK;
    S.fail_at = "copy_new";
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 1);
    CHECK(strcmp(S.calls, "stop_service copy_new discard_new start_service") == 0);

    /* a service that will not stop: nothing changes */
    fresh();
    S.svc = SS_RUNNING;
    S.fail_at = "stop_service";
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 1 && strcmp(S.calls, "stop_service") == 0);

    /* run from the installed folder (the Norton fallback): no copy */
    fresh();
    S.from_target = true;
    S.dir[INST_PROGRAM_DIR] = DS_OK;
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 0);
    CHECK(strcmp(S.calls, "create_service configure_service set_allowed_user pev_write:0 etw_remove mkdir:data mkdir:logs") ==
          0);
    CHECK(said("copy is skipped"));
}

/* P1-4 and P2-4 on an update: an explicit flag wins and says so; no flag keeps the value; no
 * value gets the default and says so; an unreadable value stops the install; a failure later
 * puts the old value back. */
static void update(int present, uint32_t value)
{
    fresh();
    S.svc = SS_RUNNING;
    S.dir[INST_PROGRAM_DIR] = DS_OK;
    S.dir[INST_DATA_DIR] = DS_OK;
    S.dir[INST_LOG_DIR] = DS_OK;
    S.pev_present = present;
    S.pev_value = value;
}

static void test_install_pev_switch(void)
{
    update(0, 0); /* a service from before process events */
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 0);
    CHECK(strcmp(S.calls, "stop_service copy_new commit_new update_service configure_service set_allowed_user pev_write:0 "
                          "etw_remove start_service") == 0);
    CHECK(said("a service from before process events") && said("applied the default, off"));

    update(1, 1); /* on already: kept, permission (re)granted */
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 0 && strstr(S.calls, "pev_write") == NULL && strstr(S.calls, "etw_grant") != NULL);
    CHECK(said("kept the existing setting, ProcessEvents = 1 (on)"));

    update(1, 0); /* the flag wins */
    CHECK(inst_install(&OPS, INST_PEV_ON) == 0 && strstr(S.calls, "pev_write:1 etw_grant") != NULL);
    CHECK(said("set ProcessEvents 0 -> 1, as --process-events on asked") && S.pev_value == 1u);

    update(1, 1); /* the flag asks for what is there: said, not written */
    CHECK(inst_install(&OPS, INST_PEV_ON) == 0 && strstr(S.calls, "pev_write") == NULL);
    CHECK(said("kept ProcessEvents = 1, as --process-events on asked"));

    update(1, 1);
    CHECK(inst_install(&OPS, INST_PEV_OFF) == 0 && strstr(S.calls, "pev_write:0 etw_remove") != NULL && S.pev_value == 0u);

    update(-1, 0); /* unreadable, no flag: the install stops and the service runs again */
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 1 && strstr(S.calls, "pev_write") == NULL);
    CHECK(strcmp(S.calls, "stop_service copy_new commit_new update_service configure_service set_allowed_user start_service") == 0);
    CHECK(said("could not be read; give --process-events on or off"));

    update(-1, 0); /* unreadable with a flag: written */
    CHECK(inst_install(&OPS, INST_PEV_OFF) == 0 && strstr(S.calls, "pev_write:0") != NULL);

    update(1, 0); /* a failure after the value changed puts the old one back */
    S.fail_at = "etw_grant";
    CHECK(inst_install(&OPS, INST_PEV_ON) == 1);
    CHECK(strcmp(S.calls, "stop_service copy_new commit_new update_service configure_service set_allowed_user pev_write:1 "
                          "etw_grant pev_write:0 start_service") == 0);
    CHECK(said("put ProcessEvents back to 0") && S.pev_value == 0u);
}

/* ---- uninstall ------------------------------------------------------------------------------ */

static void test_uninstall(void)
{
    fresh();
    S.svc = SS_RUNNING;
    CHECK(inst_uninstall(&OPS) == 0);
    CHECK(strcmp(S.calls, "stop_service delete_service stop_session etw_remove remove_exe rmdir:program remove_logs rmdir:logs rmdir:data") == 0);
    CHECK(said("Nothing is left.") && said("sc.exe query winperf-mcp") && said("Test-Path \"program\""));
    CHECK(said("WMI\\Security /v f7188795-0df9-4ee9-912e-66a0c80fc2ad")); /* D20, on the checklist */
    CHECK(said("no ETW session winperf-mcp-procevents is running") && said("logman query -ets | findstr winperf-mcp"));

    fresh(); /* D20: a session left by a crash is stopped by its exact name */
    S.svc = SS_STOPPED;
    S.leftover_session = true;
    CHECK(inst_uninstall(&OPS) == 0 && said("stopped a leftover ETW session winperf-mcp-procevents"));
    fresh(); /* ... and one that will not stop is named, with the command, and the rest still cleaned */
    S.svc = SS_STOPPED;
    S.fail_at = "stop_session";
    CHECK(inst_uninstall(&OPS) == 0 && said("logman stop winperf-mcp-procevents -ets") && said("left in place") &&
          strstr(S.calls, "remove_exe") != NULL);

    fresh();
    S.elevated = false;
    CHECK(inst_uninstall(&OPS) == 2 && S.calls[0] == '\0');

    /* D24: run from the installed copy, which cannot delete its own file. Everything else goes
     * at once; the file is renamed, and the renamed file and then the folder are asked to go at
     * the next restart. The command says so in plain words. Exit 0. */
    fresh();
    S.from_target = true;
    S.svc = SS_RUNNING;
    CHECK(inst_uninstall(&OPS) == 0);
    CHECK(strstr(S.calls, "stop_service delete_service") != NULL && strstr(S.calls, "etw_remove") != NULL);
    CHECK(strstr(S.calls, "retire_self at_restart:program") != NULL && strstr(S.calls, "at_restart:exe") == NULL);
    CHECK(strstr(S.calls, "remove_exe") == NULL && strstr(S.calls, "rmdir:program") == NULL); /* not tried: it would fail */
    CHECK(strstr(S.calls, "rmdir:data") != NULL);                                          /* the data folder goes now */
    CHECK(S.pending == 2);
    CHECK(said("One file remains until Windows next restarts:") && said("    exe.removed-1") &&
          said("a running program cannot delete its own") && said("It has been renamed") && said("Only administrators can") &&
          said("may tell other installers that a restart is pending") &&
          said("Installing the service again before restarting is safe"));
    CHECK(said("uninstalled. One file is left until Windows next restarts") && !said("Nothing is left") && !said("LEFT:") &&
          said("True until the restart and False after it"));
    /* installing again before a restart is an ordinary install: it reads and edits no list */
    S.calls[0] = '\0';
    S.said[0] = '\0';
    S.svc = SS_NONE;
    CHECK(inst_install(&OPS, INST_PEV_KEEP) == 0);
    CHECK(S.pending == 2 && strstr(S.calls, "at_restart") == NULL && strstr(S.calls, "retire") == NULL && !said("took back"));
    /* the file could not be renamed: it is left for good under its own name. Exit 1, the code
     * --uninstall-user gives for LEFT; the folder is then not asked for either */
    fresh();
    S.from_target = true;
    S.svc = SS_STOPPED;
    S.fail_at = "retire_rename";
    CHECK(inst_uninstall(&OPS) == 1 && said("LEFT: exe is left in place") && S.pending == 0);
    CHECK(strstr(S.calls, "at_restart:program") == NULL && said("with the files above left in place") && !said("True until the restart"));
    CHECK(strstr(S.calls, "delete_service") != NULL && strstr(S.calls, "rmdir:data") != NULL); /* the rest still went */
    /* renamed, but Windows refused the request: left for good under the new name. Exit 1 */
    fresh();
    S.from_target = true;
    S.svc = SS_STOPPED;
    S.fail_at = "retire_register";
    CHECK(inst_uninstall(&OPS) == 1 && said("LEFT: exe.removed-1 is left in place") && S.pending == 0);
    /* the file's request accepted, the folder's refused: the empty folder stays. Exit 1 */
    fresh();
    S.from_target = true;
    S.svc = SS_STOPPED;
    S.fail_at = "at_restart";
    CHECK(inst_uninstall(&OPS) == 1 && said("One file remains until Windows next restarts:") &&
          said("LEFT: Windows could not be asked to delete the folder program") && S.pending == 1);
}

/* D24: the one name a later uninstall may delete as a leftover of an earlier one */
static void test_retired_name(void)
{
    CHECK(inst_retired_name(L"winperf-mcp.exe.removed-0a1b2c3d"));
    CHECK(inst_retired_name(L"WinPerf-MCP.EXE.Removed-0A1B2C3D")); /* Windows names ignore case */
    CHECK(!inst_retired_name(L"winperf-mcp.exe.removed-0a1b2c3"));   /* seven digits */
    CHECK(!inst_retired_name(L"winperf-mcp.exe.removed-0a1b2c3d4")); /* nine */
    CHECK(!inst_retired_name(L"winperf-mcp.exe.removed-0a1b2c3g"));  /* not hex */
    CHECK(!inst_retired_name(L"winperf-mcp.exe.removed-0a1b2c3d.txt"));
    CHECK(!inst_retired_name(L"winperf-mcp.exe.removed-"));
    CHECK(!inst_retired_name(L"winperf-mcp.exe"));
    CHECK(!inst_retired_name(L"xwinperf-mcp.exe.removed-0a1b2c3d"));
    CHECK(!inst_retired_name(L""));
}

int main(void)
{
    test_retired_name();
    test_install_fresh();
    test_install_user_note();
    test_install_refused();
    test_install_rollback();
    test_install_existing_folders_and_update();
    test_install_pev_switch();
    test_uninstall();
    return CHECK_DONE();
}
