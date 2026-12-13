/*
 * setup_cmds_win.c - `--verify-install` and `--uninstall-user` on Windows (Phase 13, batch 2,
 * decisions 4 and 5; DESIGN.md D24). Command-line actions, never MCP tools (lint rule 13).
 *
 * --verify-install only reads: where this program is, how the service is registered, whether
 * its folder is administrators-only, whether it runs and is this build, each registration in
 * this program's record, and whether the program answers. verify.c turns the facts into lines.
 *
 * --uninstall-user removes what this program wrote in the user's account, and nothing else:
 *   1. each entry its record names, if still as written, with its backups (the D22 steps)
 *   2. its record, its own log files, and its data folders when nothing else is in them
 * It never touches an entry it did not write or a file it did not create, and lists what it
 * left. It never removes the service: that needs an administrator (--uninstall-service).
 *
 * Sources (Microsoft Learn): GetModuleFileNameW, DeleteFileW, RemoveDirectoryW (fails on a
 * folder that is not empty), FindFirstFileW, SHGetKnownFolderPath (FOLDERID_LocalAppData).
 */
#include "setup/reg_win.h"
#include "setup/setup_main.h"

#include <knownfolders.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/logfile.h"
#include "setup/verify.h"
#include "svc/svc_win.h" /* svc_dir_admin_only */

/* The working memory the registration code needs: three texts and the editor's workspace. */
static bool make_mem(arena *a, reg_mem *m)
{
    arena_init(a, 8u * 1024u * 1024u);
    m->cap = CFG_MAX_BYTES + CFG_ADD_ROOM;
    m->text = arena_alloc(a, m->cap);
    m->out = arena_alloc(a, m->cap);
    m->spare = arena_alloc(a, m->cap);
    m->work = arena_alloc(a, sizeof *m->work);
    return m->text != NULL && m->out != NULL && m->spare != NULL && m->work != NULL;
}

static bool self_path(wchar_t *self, size_t cap)
{
    DWORD n = GetModuleFileNameW(NULL, self, (DWORD)cap);
    return n > 0 && n < cap;
}

/* ---- --verify-install ------------------------------------------------------------------------ */

int verify_main(int argc, char **argv)
{
    static reg_win w;
    static reg_record record;
    static reg_win_found found;
    static wchar_t self[REG_PATH_MAX], file[REG_PATH_MAX];
    static char why[200], state[64];
    verify_facts f;
    reg_ops o;
    reg_mem m;
    arena a;
    const char *target = NULL;
    int i, code;

    (void)argv;
    if (argc != 1) {
        reg_win_say(NULL, "usage: winperf-mcp --verify-install");
        return 2;
    }
    if (!self_path(self, REG_PATH_MAX) || !make_mem(&a, &m)) {
        reg_win_say(NULL, "error: this program's own path could not be read, or there is no memory. Nothing was changed.");
        return 1;
    }
    memset(&f, 0, sizeof f);
    reg_win_find(self, &found);
    f.place = found.self_is_service ? VERIFY_AT_SERVICE : found.self_is_user ? VERIFY_AT_USER : VERIFY_ELSEWHERE;
    f.service = found.p.service_elsewhere ? VERIFY_SVC_ELSEWHERE : found.p.service ? VERIFY_SVC_HERE : VERIFY_SVC_NONE;
    f.service_registered = found.p.service_registered;
    if (f.service == VERIFY_SVC_HERE) {
        why[0] = '\0';
        f.folder_admin_only = svc_dir_admin_only(found.service_dir, why, sizeof why);
        f.folder_why = why;
    }
    f.answers = setup_server_info(&f.service_running, &f.service_same_build, state, sizeof state, &f.service_token_restricted);
    f.service_state = state;

    /* each registration, against the copy the apps should run (with none, against what was written) */
    (void)reg_target_pick(&found.p, &target);
    f.record_readable = reg_win_prepare(&w, &record);
    reg_win_ops(&o, &w);
    for (i = 0; f.record_readable && i < REG_CLIENT_COUNT; i++) {
        const reg_entry *e = &record.e[i];
        f.client[i].recorded = e->present;
        if (!e->present) continue;
        w.client = reg_client_of((reg_client_id)i);
        f.client[i].state = reg_win_wide(e->file, file, REG_PATH_MAX) && reg_win_use_path(&w, file)
                                ? reg_entry_state(&o, e, target != NULL && !found.p.service_elsewhere ? target : e->command, &m,
                                                  &f.client[i].more)
                                : REG_STATE_UNREADABLE;
    }
    code = verify_report(&f, reg_win_say, NULL);
    arena_free(&a);
    return code;
}

/* ---- --uninstall-user ------------------------------------------------------------------------ */

/* How many entries a folder holds (not counting "." and ".."); 0 when it is not there. */
static unsigned entries_in(const wchar_t *dir)
{
    wchar_t pattern[REG_PATH_MAX];
    WIN32_FIND_DATAW d;
    HANDLE h;
    unsigned n = 0;
    if (_snwprintf_s(pattern, REG_PATH_MAX, _TRUNCATE, L"%ls\\*", dir) < 0) return 0;
    h = FindFirstFileW(pattern, &d);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (wcscmp(d.cFileName, L".") != 0 && wcscmp(d.cFileName, L"..") != 0) n++;
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return n;
}

/* Deletes one file this program created. True when it is gone afterwards (or was never there). */
static bool remove_file(const wchar_t *path, const char *what, unsigned *left)
{
    char line[160];
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return true;
    if (DeleteFileW(path)) {
        (void)snprintf(line, sizeof line, "removed %s", what);
        reg_win_say(NULL, line);
        return true;
    }
    (void)snprintf(line, sizeof line, "LEFT: %s could not be removed (Windows error %lu)", what, (unsigned long)GetLastError());
    reg_win_say(NULL, line);
    (*left)++;
    return false;
}

/* Removes a folder this program made, only when it is empty. True when it is gone afterwards
 * (or was never there). Two different things can keep it, and they are said differently
 * (Phase 14, build\p14-batch4.md; before, both were "LEFT:"):
 *   - it holds something this program did not create: that is not ours to remove, so the
 *     folder is kept on purpose, "KEPT:", counted in *kept, and is not a failure;
 *   - it is empty and Windows refuses to remove it: a failure, "LEFT:", counted in *left.
 * `own_inside` is how many of this program's own things are still in it because their own
 * removal failed just before (each has its own LEFT: line already). They are not counted as
 * someone else's, and a folder that holds nothing but them gets no line of its own.
 *
 * C note: `left` and `kept` are pointers to the caller's counters, so this function can add to
 * them; `*left` is the number itself. */
static bool remove_dir(const wchar_t *dir, const char *what, unsigned own_inside, unsigned *left, unsigned *kept)
{
    char line[200];
    unsigned n;
    if (GetFileAttributesW(dir) == INVALID_FILE_ATTRIBUTES) return true;
    n = entries_in(dir);
    if (n == 0) {
        if (RemoveDirectoryW(dir)) {
            (void)snprintf(line, sizeof line, "removed %s", what);
            reg_win_say(NULL, line);
            return true;
        }
        (void)snprintf(line, sizeof line, "LEFT: %s could not be removed (Windows error %lu)", what, (unsigned long)GetLastError());
        reg_win_say(NULL, line);
        (*left)++;
        return false;
    }
    if (n > own_inside) {
        (void)snprintf(line, sizeof line, "KEPT: %s, which holds %u item(s) this program did not create", what, n - own_inside);
        reg_win_say(NULL, line);
        (*kept)++;
    }
    return false;
}

int uninstall_user_main(int argc, char **argv)
{
    static reg_win w;
    static reg_record record;
    static reg_win_found found;
    static wchar_t self[REG_PATH_MAX], file[REG_PATH_MAX], log[REG_PATH_MAX], older[REG_PATH_MAX + 2], logs[REG_PATH_MAX],
        data[REG_PATH_MAX], rec[REG_PATH_MAX];
    PWSTR base = NULL;
    reg_ops o;
    reg_mem m;
    arena a;
    /* left: what should have gone and could not be removed (LEFT:, and the exit code 1).
     * kept: what was left on purpose because it is not this program's (KEPT:): an entry the
     * person pointed elsewhere, a folder that holds someone else's files. Not a failure. */
    unsigned left = 0, kept = 0;
    char line[200];
    int i;

    (void)argv;
    if (argc != 1) {
        reg_win_say(NULL, "usage: winperf-mcp --uninstall-user");
        return 2;
    }
    if (!self_path(self, REG_PATH_MAX) || !make_mem(&a, &m)) {
        reg_win_say(NULL, "error: this program's own path could not be read, or there is no memory. Nothing was changed.");
        return 1;
    }
    reg_win_say(NULL, "Removing what this program wrote in your account. It touches only entries it wrote and files it "
                      "created, and lists what it keeps on purpose (KEPT) and what it could not remove (LEFT). Close the AI "
                      "apps first: a running app rewrites its own file.");
    if (!reg_win_prepare(&w, &record)) {
        reg_win_say(NULL, "LEFT: this program's record of registrations (registrations.json under %LOCALAPPDATA%\\winperf-mcp) "
                          "could not be read as its own, so no AI app's file was touched.");
        left++;
    } else {
        reg_win_ops(&o, &w);
        /* the record goes by itself when its last registration is forgotten (reg_win_save, inside
         * reg_unregister), so whether there was one is noted before that */
        bool had_record = GetFileAttributesW(w.record_path) != INVALID_FILE_ATTRIBUTES;
        /* 1: each entry the record names (reg_unregister prints each step and why it left one) */
        for (i = 0; i < REG_CLIENT_COUNT; i++) {
            reg_entry *e = &record.e[i];
            const reg_client *c = reg_client_of((reg_client_id)i);
            bool changed, more = false;
            if (!e->present) continue;
            w.client = c;
            /* D22: an entry whose command no longer names this program's copy is the person's
             * now: reg_unregister leaves it and forgets it; it is counted apart, as kept.
             * Options added to an entry that still starts this program do not make it theirs. */
            changed = reg_win_wide(e->file, file, REG_PATH_MAX) && reg_win_use_path(&w, file) &&
                      reg_entry_state(&o, e, e->command, &m, &more) == REG_STATE_CHANGED;
            if (!reg_win_wide(e->file, file, REG_PATH_MAX) || !reg_win_use_path(&w, file) ||
                reg_unregister(&o, c, e, &m) != REG_DONE || e->present) {
                /* what to do about it is not said here: the installer's uninstaller shows this
                 * line when the program is about to be removed, so "run this again" would be
                 * advice nobody could follow. The summary line says it, for a command line. */
                (void)snprintf(line, sizeof line, "LEFT: the entry in %s could not be removed (the reason is above)", c->shown);
                reg_win_say(NULL, line);
                left++;
            } else if (changed) {
                (void)snprintf(line, sizeof line, "KEPT: the entry in %s no longer starts this program (its command was "
                                                  "changed), so it is yours; remove it in the app if you no longer want it", c->shown);
                reg_win_say(NULL, line);
                kept++;
            }
        }
        /* 2: the record goes when no registration is left in it (reg_win_save removes the file) */
        {
            if (reg_win_save(&w) != WP_OK) {
                reg_win_say(NULL, "LEFT: this program's record could not be removed");
                left++;
            } else if (had_record && GetFileAttributesW(w.record_path) == INVALID_FILE_ATTRIBUTES) {
                reg_win_say(NULL, "removed its record of registrations (registrations.json)");
            }
        }
    }
    /* the log files this program created, then its folders if nothing else is in them */
    if (logfile_default_path(log, REG_PATH_MAX) && _snwprintf_s(older, REG_PATH_MAX + 2, _TRUNCATE, L"%ls.1", log) > 0 &&
        SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &base)) &&
        _snwprintf_s(logs, REG_PATH_MAX, _TRUNCATE, L"%ls\\winperf-mcp\\logs", base) > 0 &&
        _snwprintf_s(data, REG_PATH_MAX, _TRUNCATE, L"%ls\\winperf-mcp", base) > 0) {
        /* what of this program's own is still inside each folder, so that it is not taken for
         * someone else's: a log that could not be removed, the log folder, the record */
        unsigned own_logs = 0, own_data = 0;
        if (!remove_file(log, "its log (frontend.log)", &left)) own_logs++;
        if (!remove_file(older, "its older log (frontend.log.1)", &left)) own_logs++;
        if (!remove_dir(logs, "its log folder (%LOCALAPPDATA%\\winperf-mcp\\logs)", own_logs, &left, &kept)) own_data++;
        if (_snwprintf_s(rec, REG_PATH_MAX, _TRUNCATE, L"%ls\\registrations.json", data) > 0 &&
            GetFileAttributesW(rec) != INVALID_FILE_ATTRIBUTES) {
            own_data++;
        }
        (void)remove_dir(data, "its data folder (%LOCALAPPDATA%\\winperf-mcp)", own_data, &left, &kept);
    }
    CoTaskMemFree(base);

    /* 3: what is not this command's to remove */
    reg_win_find(self, &found);
    if (found.p.service || found.p.service_elsewhere) {
        reg_win_say(NULL, "Not removed here: the background service. It needs an administrator: --uninstall-service, from an "
                          "elevated terminal.");
    }
    if (found.p.user) {
        reg_win_say(NULL, "Not removed here: the program itself, in %LOCALAPPDATA%\\Programs\\winperf-mcp (a running program "
                          "cannot delete itself; the installer's uninstall removes it, or delete the folder).");
    }
    if (kept > 0) {
        (void)snprintf(line, sizeof line, "%u thing(s) were kept on purpose; each is listed above with KEPT.", kept);
        reg_win_say(NULL, line);
    }
    if (left == 0) {
        reg_win_say(NULL, "Done: nothing of this program is left in your account's settings and data.");
    } else {
        (void)snprintf(line, sizeof line, "%u thing(s) could not be removed; each is listed above with LEFT. When the reason "
                                          "is solved, run --uninstall-user again.", left);
        reg_win_say(NULL, line);
    }
    arena_free(&a);
    return left == 0 ? 0 : 1;
}
