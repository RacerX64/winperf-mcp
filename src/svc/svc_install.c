/*
 * svc_install.c - the install and uninstall sequences (svc_install.h). Pure.
 * Tests: tests/test_svc_install.c (fake operations, every failure point).
 */
#include "svc/svc_install.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* One formatted line for the terminal. */
static void sayf(const inst_ops *o, const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    o->say(o->ctx, line);
}

static const char *P(const inst_ops *o, inst_path p)
{
    return o->path(o->ctx, p);
}

/* What this run changed, so a failure can undo it in reverse order. */
typedef struct undo {
    bool was_running;     /* an update stopped the service: start it again */
    bool made_program;
    bool copied_fresh;    /* the exe was copied by a new install (an update replaces one) */
    bool created_service;
    bool granted;         /* the trace-session permission was granted by this run (D20) */
    bool pev_written;     /* ProcessEvents was written by this run: put the old value back */
    bool pev_old_present;
    uint32_t pev_old;
    bool made_data, made_logs;
} undo;

static void roll_back(const inst_ops *o, const undo *u)
{
    bool marked = false;
    o->say(o->ctx, "undoing what this run changed:");
    if (u->made_logs && o->remove_dir(o->ctx, INST_LOG_DIR) == WP_OK) sayf(o, "  removed %s", P(o, INST_LOG_DIR));
    if (u->made_data && o->remove_dir(o->ctx, INST_DATA_DIR) == WP_OK) sayf(o, "  removed %s", P(o, INST_DATA_DIR));
    if (u->granted && o->etw_remove(o->ctx) == WP_OK) o->say(o->ctx, "  removed the trace-session permission");
    if (u->pev_written) {
        if (u->pev_old_present ? o->pev_write(o->ctx, u->pev_old) == WP_OK : o->pev_delete(o->ctx) == WP_OK) {
            if (u->pev_old_present) {
                sayf(o, "  put ProcessEvents back to %u", (unsigned)u->pev_old);
            } else {
                o->say(o->ctx, "  removed ProcessEvents again (it was not set)");
            }
        }
    }
    if (u->created_service && o->delete_service(o->ctx, &marked) == WP_OK) {
        sayf(o, "  deleted the service%s", marked ? " (Windows removes it once open service consoles close)" : "");
    }
    if (u->copied_fresh && o->remove_exe(o->ctx) == WP_OK) sayf(o, "  removed %s", P(o, INST_EXE));
    if (u->made_program && o->remove_dir(o->ctx, INST_PROGRAM_DIR) == WP_OK) sayf(o, "  removed %s", P(o, INST_PROGRAM_DIR));
    if (u->was_running) {
        if (o->start_service(o->ctx) == WP_OK) {
            o->say(o->ctx, "  started the service again (an update replaces the program file in place, so it may be the new one)");
        } else {
            o->say(o->ctx, "  the service could not be started again: Start-Service winperf-mcp");
        }
    }
}

/* Create `dir` if absent; refuse it if someone other than administrators can change it. */
static bool ensure_dir(const inst_ops *o, inst_path dir, bool *made)
{
    char why[200];
    inst_dir_state s = o->dir_state(o->ctx, dir, why, sizeof why);
    *made = false;
    if (s == DS_UNSAFE) {
        sayf(o, "error: %s exists, but %s. Not using it.", P(o, dir), why);
        return false;
    }
    if (s == DS_ABSENT) {
        if (o->make_dir(o->ctx, dir) != WP_OK) {
            sayf(o, "error: %s could not be created", P(o, dir));
            return false;
        }
        *made = true;
        if (o->dir_state(o->ctx, dir, why, sizeof why) != DS_OK) { /* check what was made, too */
            sayf(o, "error: %s was created, but %s", P(o, dir), why);
            return false;
        }
        sayf(o, "created %s (only administrators can change it)", P(o, dir));
    } else {
        sayf(o, "checked %s: only administrators can change it", P(o, dir));
    }
    return true;
}

static int fail(const inst_ops *o, const undo *u)
{
    roll_back(o, u);
    o->say(o->ctx, "install failed. If security software blocked a step, its history says which (Norton: Security History).");
    return 1;
}

/* The switch (P1-4, P2-4): decide, write if needed, say which case it was. True when on.
 * Phase 13 (owner, 2026-12-07): a value that was never set gets the default OFF; process events
 * are something a person turns on (DESIGN.md D20). An existing value is kept, as before. */
static bool decide_pev(const inst_ops *o, inst_pev_flag flag, bool fresh, undo *u, bool *ok)
{
    uint32_t old = 0, want;
    int r = o->pev_read(o->ctx, &old);
    *ok = true;
    if (flag != INST_PEV_KEEP) {
        want = flag == INST_PEV_ON ? 1u : 0u;
        if (r == 1 && old == want) {
            sayf(o, "process events: kept ProcessEvents = %u, as --process-events %s asked", (unsigned)want,
                 want ? "on" : "off");
            return want == 1u;
        }
    } else if (r == 1) {
        sayf(o, "process events: kept the existing setting, ProcessEvents = %u (%s)", (unsigned)old, old == 1u ? "on" : "off");
        return old == 1u;
    } else if (r < 0) {
        o->say(o->ctx, "error: the existing ProcessEvents value could not be read; give --process-events on or off");
        *ok = false;
        return false;
    } else {
        want = 0u; /* the default for a value that was never set (owner, 2026-12-07; was on) */
    }
    if (o->pev_write(o->ctx, want) != WP_OK) {
        o->say(o->ctx, "error: ProcessEvents could not be written to the service's Parameters key");
        *ok = false;
        return false;
    }
    u->pev_written = true;
    u->pev_old_present = r == 1;
    u->pev_old = old;
    if (flag != INST_PEV_KEEP) {
        if (r == 1) {
            sayf(o, "process events: set ProcessEvents %u -> %u, as --process-events %s asked", (unsigned)old,
                 (unsigned)want, want ? "on" : "off");
        } else {
            sayf(o, "process events: set ProcessEvents = %u, as --process-events %s asked", (unsigned)want, want ? "on" : "off");
        }
    } else if (fresh) {
        o->say(o->ctx, "process events: off by default for a new install (ProcessEvents = 0)");
    } else {
        o->say(o->ctx, "process events: ProcessEvents was not set (a service from before process events): "
                       "applied the default, off (ProcessEvents = 0)");
    }
    return want == 1u;
}

int inst_install(const inst_ops *o, inst_pev_flag pev) { return inst_install_ex(o, pev, false); }

int inst_install_ex(const inst_ops *o, inst_pev_flag pev, bool start)
{
    bool pev_on, pev_ok;
    undo u;
    inst_svc_state ss;
    memset(&u, 0, sizeof u);

    if (!o->elevated(o->ctx)) {
        o->say(o->ctx, "error: --install-service changes the system: run it from an elevated terminal (Run as administrator).");
        return 2;
    }
    ss = o->service_state(o->ctx);
    if (ss == SS_UNKNOWN) {
        o->say(o->ctx, "error: the Service Control Manager could not be asked about the service. Nothing changed.");
        return 1;
    }
    if (ss == SS_RUNNING) {
        if (o->stop_service(o->ctx) != WP_OK) {
            o->say(o->ctx, "error: the running service did not stop within 30 s. Nothing changed.");
            return 1;
        }
        u.was_running = true;
        o->say(o->ctx, "stopped the running service, for the update");
    }

    if (!ensure_dir(o, INST_PROGRAM_DIR, &u.made_program)) return fail(o, &u);
    if (o->running_from_target(o->ctx)) {
        sayf(o, "running from %s: the copy is skipped", P(o, INST_EXE));
    } else {
        if (o->copy_new(o->ctx) != WP_OK) {
            o->discard_new(o->ctx);
            sayf(o, "error: copying this program to %s.new failed, or the copy differs", P(o, INST_EXE));
            return fail(o, &u);
        }
        if (o->commit_new(o->ctx) != WP_OK) {
            o->discard_new(o->ctx);
            sayf(o, "error: %s could not be replaced", P(o, INST_EXE));
            return fail(o, &u);
        }
        u.copied_fresh = ss == SS_NONE;
        sayf(o, "copied this program to %s (compared byte for byte)", P(o, INST_EXE));
    }

    if (ss == SS_NONE) {
        if (o->create_service(o->ctx) != WP_OK) {
            o->say(o->ctx, "error: the service could not be registered");
            return fail(o, &u);
        }
        u.created_service = true;
        sayf(o, "registered the service winperf-mcp: \"%s\" --service, LocalSystem, automatic (delayed) start", P(o, INST_EXE));
    } else {
        if (o->update_service(o->ctx) != WP_OK) {
            o->say(o->ctx, "error: the service's registration could not be updated");
            return fail(o, &u);
        }
        o->say(o->ctx, "updated the service's registration");
    }
    if (o->configure_service(o->ctx) != WP_OK) {
        o->say(o->ctx, "error: the service's settings could not be set");
        return fail(o, &u);
    }
    o->say(o->ctx, "set: delayed automatic start; restart after 60 s on a crash, twice a day; privileges: "
                   "SeChangeNotifyPrivilege only; write-restricted service SID");
    if (o->set_allowed_user(o->ctx) != WP_OK) {
        o->say(o->ctx, "error: the allowed user could not be written to the service's Parameters key");
        return fail(o, &u);
    }
    /* Phase 12a item 5 (L5 and the owner's addition): who, in words; names and SIDs masked */
    sayf(o, "Allowed to connect: %s and Windows itself.", o->user(o->ctx));
    {
        const char *note = o->user_note != NULL ? o->user_note(o->ctx) : NULL;
        if (note != NULL) o->say(o->ctx, note);
    }
    o->say(o->ctx, "  To check which account that is: run whoami /user in a terminal that is not elevated; "
                   "its SID ends with the same number.");

    /* D20: the switch, then the permission on our own trace session, which follows it. With the
     * switch off, an earlier grant is removed and that removal is not undone on a later failure
     * (off means no grant). */
    pev_on = decide_pev(o, pev, ss == SS_NONE, &u, &pev_ok);
    if (!pev_ok) return fail(o, &u);
    if (pev_on) {
        if (o->etw_grant(o->ctx) != WP_OK) {
            o->say(o->ctx, "error: the service's permission on its own trace session could not be set (printed above)");
            return fail(o, &u);
        }
        u.granted = true;
        o->say(o->ctx, "process events on: the service runs its own ETW session winperf-mcp-procevents (process starts "
                       "and exits only, Microsoft-Windows-Kernel-Process); one permission granted (printed above): "
                       "NT SERVICE\\winperf-mcp may create that real-time session (TRACELOG_CREATE_REALTIME on its "
                       "session GUID only)");
        o->say(o->ctx, "  to turn it off (elevated):  winperf-mcp.exe --process-events off");
    } else {
        if (o->etw_remove(o->ctx) != WP_OK) {
            o->say(o->ctx, "error: an earlier trace-session permission could not be removed (printed above)");
            return fail(o, &u);
        }
        o->say(o->ctx, "process events off: no trace session, no trace-session permission");
        o->say(o->ctx, "  to turn it on (elevated):  winperf-mcp.exe --process-events on");
    }

    if (!ensure_dir(o, INST_DATA_DIR, &u.made_data) || !ensure_dir(o, INST_LOG_DIR, &u.made_logs)) return fail(o, &u);

    if (u.was_running) {
        if (o->start_service(o->ctx) != WP_OK) {
            o->say(o->ctx, "the service is updated but did not start: see `sc.exe query winperf-mcp` and its log");
            return 1;
        }
        o->say(o->ctx, "started the service again");
        o->say(o->ctx, "updated.");
        return 0;
    }
    if (start) {
        if (o->start_service(o->ctx) != WP_OK) {
            o->say(o->ctx, "installed, but the service did not start. Nothing was undone: the service is registered and "
                           "stopped. See `sc.exe query winperf-mcp` and its log; start it with Start-Service winperf-mcp, or "
                           "remove it with --uninstall-service.");
            return 1;
        }
        o->say(o->ctx, "installed, and the service is started.");
    } else {
        o->say(o->ctx, "installed. Nothing is running yet. To start it now:  Start-Service winperf-mcp");
    }
    o->say(o->ctx, "To check the install, and that the service's restrictions are in force:  winperf-mcp.exe --verify-install");
    return 0;
}

int inst_uninstall(const inst_ops *o)
{
    inst_svc_state ss;
    size_t others = 0;
    bool marked = false, kept = false, at_restart = false;
    bool left = false; /* a file that stays for good: exit 1, as --uninstall-user does for LEFT */
    bool self; /* this is the installed copy: it cannot delete its own file while it runs */

    if (!o->elevated(o->ctx)) {
        o->say(o->ctx, "error: --uninstall-service changes the system: run it from an elevated terminal (Run as administrator).");
        return 2;
    }
    self = o->running_from_target(o->ctx);
    ss = o->service_state(o->ctx);
    if (ss == SS_UNKNOWN) {
        o->say(o->ctx, "error: the Service Control Manager could not be asked about the service. Nothing changed.");
        return 1;
    }
    if (ss == SS_RUNNING) {
        if (o->stop_service(o->ctx) != WP_OK) {
            o->say(o->ctx, "error: the service did not stop within 30 s. Nothing removed.");
            return 1;
        }
        o->say(o->ctx, "stopped the service");
    }
    if (ss == SS_NONE) {
        o->say(o->ctx, "the service is not registered");
    } else if (o->delete_service(o->ctx, &marked) != WP_OK) {
        o->say(o->ctx, "error: the service could not be deleted. Files were left in place.");
        return 1;
    } else {
        o->say(o->ctx, marked ? "deleted the service; Windows removes it once open service consoles (services.msc) close"
                              : "deleted the service");
    }

    /* D20: the service stops its session when it stops; one left by a crash outlives it and
     * holds kernel buffers until stopped. Only our own exact name is touched. */
    switch (o->stop_session(o->ctx)) {
    case 1:
        o->say(o->ctx, "stopped a leftover ETW session winperf-mcp-procevents (left by a crash?), by its exact name");
        break;
    case 0:
        o->say(o->ctx, "no ETW session winperf-mcp-procevents is running");
        break;
    default:
        o->say(o->ctx, "could not stop the ETW session winperf-mcp-procevents (printed above); "
                       "stop it with: logman stop winperf-mcp-procevents -ets");
        kept = true;
        break;
    }
    if (o->etw_remove(o->ctx) == WP_OK) { /* D20; WP_OK also when there was none */
        o->say(o->ctx, "removed the trace-session permission, if there was one (printed above)");
    } else {
        o->say(o->ctx, "could not remove the trace-session permission (printed above)");
        kept = true;
    }
    if (self) {
        /* D24: the one file that cannot go now is renamed, and the renamed file and then the
         * folder are asked to go at the restart. Nothing reads or edits Windows' list. */
        char at[1024];
        if (o->retire_self(o->ctx, at, sizeof at) == WP_OK) {
            at_restart = true;
            o->say(o->ctx, "One file remains until Windows next restarts:");
            sayf(o, "    %s", at);
            o->say(o->ctx, "  This is the program that is running this command, and a running program cannot delete its own "
                           "file. It has been renamed, and Windows has been asked to delete it when it next starts.");
            o->say(o->ctx, "  Until then it starts nothing and nothing starts it: the service is gone. Only administrators can "
                           "change the file or its folder.");
            o->say(o->ctx, "  Because of that request, Windows may tell other installers that a restart is pending.");
            o->say(o->ctx, "  Installing the service again before restarting is safe: the new program gets the usual name, and "
                           "the restart deletes only the renamed file.");
            if (o->delete_at_restart(o->ctx, INST_PROGRAM_DIR) != WP_OK) {
                sayf(o, "LEFT: Windows could not be asked to delete the folder %s at its next restart. It will be empty "
                        "then: delete it yourself, as administrator.", P(o, INST_PROGRAM_DIR));
                left = true;
            }
        } else {
            sayf(o, "LEFT: %s is left in place: Windows could not be asked to delete it at its next restart (printed "
                    "above). Delete it and the folder %s yourself, as administrator, after this command ends.",
                 at, P(o, INST_PROGRAM_DIR));
            left = true;
        }
    } else if (o->remove_exe(o->ctx) == WP_OK) {
        sayf(o, "removed %s", P(o, INST_EXE));
    } else {
        sayf(o, "could not remove %s", P(o, INST_EXE));
        kept = true;
    }
    if (!self) { /* run from the installed copy, the folder goes with the file, at the restart */
        if (o->remove_dir(o->ctx, INST_PROGRAM_DIR) == WP_OK) {
            sayf(o, "removed %s", P(o, INST_PROGRAM_DIR));
        } else {
            sayf(o, "kept %s: it holds files this program did not create", P(o, INST_PROGRAM_DIR));
            kept = true;
        }
    }
    if (o->remove_logs(o->ctx, &others) != WP_OK || others > 0 || o->remove_dir(o->ctx, INST_LOG_DIR) != WP_OK ||
        o->remove_dir(o->ctx, INST_DATA_DIR) != WP_OK) {
        sayf(o, "kept %s: %zu file(s) this program did not create", P(o, INST_DATA_DIR), others);
        kept = true;
    } else {
        sayf(o, "removed %s and its logs", P(o, INST_DATA_DIR));
    }

    o->say(o->ctx, kept || left ? "uninstalled, with the files above left in place."
                        : at_restart ? "uninstalled. One file is left until Windows next restarts (above); everything else is gone."
                                     : "uninstalled. Nothing is left.");
    o->say(o->ctx, at_restart && !left ? "To check for yourself (expected: error 1060, then True until the restart and False after it, "
                                "then False twice, then \"unable to find\"):"
                              : "To check for yourself (expected: error 1060, then False three times, then \"unable to find\"):");
    o->say(o->ctx, "  sc.exe query winperf-mcp");
    sayf(o, "  Test-Path \"%s\"", P(o, INST_PROGRAM_DIR));
    sayf(o, "  Test-Path \"%s\"", P(o, INST_DATA_DIR));
    o->say(o->ctx, "  Test-Path HKLM:\\SYSTEM\\CurrentControlSet\\Services\\winperf-mcp");
    o->say(o->ctx, "  reg query HKLM\\SYSTEM\\CurrentControlSet\\Control\\WMI\\Security /v f7188795-0df9-4ee9-912e-66a0c80fc2ad");
    o->say(o->ctx, "  logman query -ets | findstr winperf-mcp      (expected: nothing)");
    return left ? 1 : 0;
}

bool inst_retired_name(const wchar_t *name)
{
    static const wchar_t prefix[] = L"winperf-mcp.exe.removed-";
    size_t i, n = sizeof prefix / sizeof prefix[0] - 1;
    for (i = 0; i < n; i++) {
        wchar_t ch = name[i];
        if (ch >= L'A' && ch <= L'Z') ch = (wchar_t)(ch - L'A' + L'a');
        if (ch != prefix[i]) return false;
    }
    for (i = n; i < n + 8; i++) {
        wchar_t ch = name[i];
        if (!((ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F'))) return false;
    }
    return name[n + 8] == L'\0';
}
