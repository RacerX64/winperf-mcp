/*
 * reg_cmd_win.c - `--list-clients`, `--register-client` and `--unregister-client` on Windows:
 * where each client keeps its configuration, this program's record, and the commands
 * (setup_main.h; the steps are in reg.c, the work on the file in reg_file_win.c).
 *
 * Where the files are (docs\DISTRIBUTION_NOTES.md, Phase 13 research, section B):
 *   Claude desktop  %APPDATA%\Claude\claude_desktop_config.json            (installer from claude.ai)
 *                   %LOCALAPPDATA%\Packages\Claude_pzs8sxrjxfjjc\LocalCache\Roaming\Claude\...   (Store, earlier)
 *                   %LOCALAPPDATA%\Claude-Data\<folder>\claude_desktop_config.json      (Store, now)
 *   Antigravity     %USERPROFILE%\.gemini\config\mcp_config.json
 * Claude desktop is written to only when exactly one of its places holds a file: with two,
 * this program cannot know which one the app reads.
 *
 * Every line printed goes through reg_win_say, which masks the user folder, as everywhere else.
 *
 * Sources (Microsoft Learn): SHGetKnownFolderPath (FOLDERID_RoamingAppData, _LocalAppData,
 * _Profile), CoTaskMemFree, FindFirstFileW, GetModuleFileNameW, CreateDirectoryW, MoveFileExW.
 */
#include "setup/reg_win.h"
#include "setup/setup_main.h"

#include <knownfolders.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/eventlog.h"      /* the masks */
#include "core/platform.h"
#include "core/proc_snapshot.h"

#define MAX_PLACES 6

bool reg_win_utf8(const wchar_t *w, char *out, size_t cap)
{
    return cap <= 0x7fffffffu && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, out, (int)cap, NULL, NULL) > 0;
}

bool reg_win_wide(const char *s, wchar_t *out, size_t cap)
{
    return cap <= 0x7fffffffu && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, out, (int)cap) > 0;
}

void reg_win_say(void *ctx, const char *line)
{
    static ev_names pc;
    static bool have_pc;
    static char buf[4096];
    size_t n;
    (void)ctx;
    if (!have_pc) {
        ev_this_pc_names(&pc);
        have_pc = true;
    }
    (void)snprintf(buf, sizeof buf, "%s", line);
    n = ev_mask_text(buf, strlen(buf), &pc, NULL);
    (void)platform_write_stdout(buf, n);
    (void)platform_write_stdout("\n", 1);
}

bool reg_win_running(void *ctx)
{
    reg_win *w = ctx;
    arena a;
    proc_snapshot snap;
    bool found = false;
    size_t i;
    arena_init(&a, 64u * 1024u * 1024u);
    if (proc_snapshot_take(&a, &snap) != WP_OK) {
        arena_free(&a);
        return true; /* cannot tell: treated as running, so nothing is written */
    }
    for (i = 0; i < snap.proc_count && !found; i++) found = reg_client_is_process(w->client, snap.procs[i].name);
    arena_free(&a);
    return found;
}

/* ---- where things are ----------------------------------------------------------------------- */

/* "<known folder><tail>" in out. */
static bool under(REFKNOWNFOLDERID folder, const wchar_t *tail, wchar_t *out, size_t cap)
{
    PWSTR base = NULL;
    bool ok = SUCCEEDED(SHGetKnownFolderPath(folder, 0, NULL, &base)) &&
              _snwprintf_s(out, cap, _TRUNCATE, L"%ls%ls", base, tail) > 0;
    CoTaskMemFree(base);
    return ok;
}

static bool exists(const wchar_t *path) { return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES; }

/* The configuration files that exist for a client. Returns how many (at most MAX_PLACES). */
static size_t places(reg_client_id id, wchar_t found[MAX_PLACES][REG_PATH_MAX])
{
    wchar_t p[REG_PATH_MAX], pattern[REG_PATH_MAX];
    size_t n = 0;
    if (id == REG_ANTIGRAVITY) {
        if (under(&FOLDERID_Profile, L"\\.gemini\\config\\mcp_config.json", p, REG_PATH_MAX) && exists(p)) {
            memcpy(found[n++], p, sizeof p);
        }
        return n;
    }
    if (under(&FOLDERID_RoamingAppData, L"\\Claude\\claude_desktop_config.json", p, REG_PATH_MAX) && exists(p)) {
        memcpy(found[n++], p, sizeof p);
    }
    if (under(&FOLDERID_LocalAppData,
              L"\\Packages\\Claude_pzs8sxrjxfjjc\\LocalCache\\Roaming\\Claude\\claude_desktop_config.json", p, REG_PATH_MAX) &&
        exists(p)) {
        memcpy(found[n++], p, sizeof p);
    }
    if (under(&FOLDERID_LocalAppData, L"\\Claude-Data\\*", pattern, REG_PATH_MAX)) {
        WIN32_FIND_DATAW d;
        HANDLE h = FindFirstFileW(pattern, &d);
        size_t base = wcslen(pattern) - 1; /* without the '*' */
        while (h != INVALID_HANDLE_VALUE) {
            if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && d.cFileName[0] != L'.' && n < MAX_PLACES &&
                _snwprintf_s(p, REG_PATH_MAX, _TRUNCATE, L"%.*ls%ls\\claude_desktop_config.json", (int)base, pattern,
                             d.cFileName) > 0 && exists(p)) {
                memcpy(found[n++], p, sizeof p);
            }
            if (!FindNextFileW(h, &d)) {
                FindClose(h);
                h = INVALID_HANDLE_VALUE;
            }
        }
    }
    return n;
}

/* ---- the record on disk --------------------------------------------------------------------- */

static bool record_paths(reg_win *w)
{
    return under(&FOLDERID_LocalAppData, L"\\winperf-mcp", w->record_dir, REG_PATH_MAX) &&
           under(&FOLDERID_LocalAppData, L"\\winperf-mcp\\registrations.json", w->record_path, REG_PATH_MAX);
}

/* Reads the record. A missing file is an empty record. False when a file is there that this
 * program would not have written: the caller stops. */
static bool record_load(reg_win *w, reg_record *r)
{
    static char text[REG_RECORD_MAX];
    HANDLE h = CreateFileW(w->record_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD got = 0, total = 0;
    bool ok = true;
    memset(r, 0, sizeof *r);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
    }
    while (ok && total < sizeof text) {
        ok = ReadFile(h, text + total, (DWORD)(sizeof text - total), &got, NULL) != 0;
        if (got == 0) break;
        total += got;
    }
    CloseHandle(h);
    return ok && total < sizeof text && reg_record_read(text, total, r);
}

bool reg_win_record_read(reg_record *r)
{
    static reg_win w;
    memset(&w, 0, sizeof w);
    return record_paths(&w) && record_load(&w, r);
}

bool reg_win_prepare(reg_win *w, reg_record *r)
{
    memset(w, 0, sizeof *w);
    w->record = r;
    return record_paths(w) && record_load(w, r);
}

bool setup_is_action(const char *arg)
{
    static const char *const actions[] = {"--list-clients", "--register-client", "--unregister-client",
                                          "--diagnostics",  "--verify-install",  "--uninstall-user"};
    size_t i;
    for (i = 0; i < sizeof actions / sizeof actions[0]; i++) {
        if (strcmp(arg, actions[i]) == 0) return true;
    }
    return false;
}

wp_status reg_win_save(void *ctx)
{
    static char text[REG_RECORD_MAX];
    reg_win *w = ctx;
    wchar_t temp[REG_PATH_MAX + 8];
    size_t n, done = 0;
    HANDLE h;
    bool ok = true, any = false;
    int i;
    for (i = 0; i < REG_CLIENT_COUNT; i++) any = any || w->record->e[i].present;
    if (!any) { /* nothing registered: no record is left behind */
        if (!DeleteFileW(w->record_path) && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND) {
            return WP_ERR_IO;
        }
        return WP_OK;
    }
    n = reg_record_write(w->record, text, sizeof text);
    if (n == 0 || _snwprintf_s(temp, sizeof temp / sizeof temp[0], _TRUNCATE, L"%ls.new", w->record_path) < 0) {
        return WP_ERR_TOO_BIG;
    }
    if (!CreateDirectoryW(w->record_dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return WP_ERR_IO;
    h = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return WP_ERR_IO;
    while (ok && done < n) {
        DWORD put = 0;
        ok = WriteFile(h, text + done, (DWORD)(n - done), &put, NULL) && put > 0;
        done += put;
    }
    ok = ok && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok || !MoveFileExW(temp, w->record_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        (void)DeleteFileW(temp);
        return WP_ERR_IO;
    }
    return WP_OK;
}

/* ---- the commands --------------------------------------------------------------------------- */

static int usage(void)
{
    reg_win_say(NULL, "usage: winperf-mcp --list-clients | --register-client NAME | --unregister-client NAME");
    reg_win_say(NULL, "  NAME: claude-desktop or antigravity");
    return 2;
}

/* Sets w->path (and its UTF-8 form) for the operations. */
bool reg_win_use_path(reg_win *w, const wchar_t *path)
{
    return _snwprintf_s(w->path, REG_PATH_MAX, _TRUNCATE, L"%ls", path) > 0 && reg_win_utf8(w->path, w->path8, sizeof w->path8) &&
           strlen(w->path8) < REG_PATH_MAX;
}

int setup_main(int argc, char **argv)
{
    static reg_win w;
    static reg_record record;
    static wchar_t found[MAX_PLACES][REG_PATH_MAX], self[REG_PATH_MAX];
    static char self8[REG_PATH_MAX * 3], target8[REG_PATH_MAX * 3];
    const wchar_t *forced = NULL; /* debug builds: --client-file */
    wchar_t forced_buf[REG_PATH_MAX];
    reg_client_id id = REG_CLIENT_COUNT;
    reg_ops o;
    reg_mem m;
    arena a;
    size_t n, k;
    bool list, add;
    int code = REG_FAILED, i;

    if (argc < 1) return usage();
    if (strcmp(argv[0], "--diagnostics") == 0) return diag_main(argc, argv);          /* diag_win.c */
    if (strcmp(argv[0], "--verify-install") == 0) return verify_main(argc, argv);     /* setup_cmds_win.c */
    if (strcmp(argv[0], "--uninstall-user") == 0) return uninstall_user_main(argc, argv);
    list = strcmp(argv[0], "--list-clients") == 0;
    add = strcmp(argv[0], "--register-client") == 0;
    if (!list && !add && strcmp(argv[0], "--unregister-client") != 0) return usage();
    i = 1;
    if (!list) {
        if (argc < 2) return usage();
        id = reg_client_named(argv[1]);
        if (id == REG_CLIENT_COUNT) return usage();
        i = 2;
    }
#ifdef WP_TEST_HOOKS
    /* Debug builds only, for the tests: the client's file is this one. A release build edits
     * only the places listed at the top of this file. */
    if (i + 1 < argc && strcmp(argv[i], "--client-file") == 0) {
        if (!reg_win_wide(argv[i + 1], forced_buf, REG_PATH_MAX)) return usage();
        forced = forced_buf;
        i += 2;
    }
#else
    (void)forced_buf;
#endif
    if (i != argc) return usage();

    memset(&w, 0, sizeof w);
    w.record = &record;
    n = GetModuleFileNameW(NULL, self, REG_PATH_MAX);
    if (n == 0 || n >= REG_PATH_MAX || !reg_win_utf8(self, self8, sizeof self8) || strlen(self8) > CFG_COMMAND_MAX) {
        reg_win_say(NULL, "error: this program's own path could not be read, or is too long");
        return REG_FAILED;
    }
    if (!record_paths(&w) || !record_load(&w, &record)) {
        reg_win_say(NULL, "error: this program's record of registrations (registrations.json in its folder under "
                          "%LOCALAPPDATA%) could not be read as its own. Nothing was changed.");
        return REG_FAILED;
    }
    /* working memory: two texts and the editor's workspace */
    arena_init(&a, 8u * 1024u * 1024u);
    m.cap = CFG_MAX_BYTES + CFG_ADD_ROOM;
    m.text = arena_alloc(&a, m.cap);
    m.out = arena_alloc(&a, m.cap);
    m.work = arena_alloc(&a, sizeof *m.work);
    m.spare = arena_alloc(&a, m.cap);
    if (m.text == NULL || m.out == NULL || m.work == NULL || m.spare == NULL) {
        arena_free(&a);
        reg_win_say(NULL, "error: out of memory");
        return REG_FAILED;
    }
    reg_win_ops(&o, &w);

    if (list) {
        bool have_target = reg_win_target(self, target8, sizeof target8, true) == REG_TARGET_OK;
        code = REG_DONE;
        for (i = 0; i < REG_CLIENT_COUNT; i++) {
            const reg_client *c = reg_client_of((reg_client_id)i);
            char line[200];
            w.client = c;
            n = places((reg_client_id)i, found);
            if (forced != NULL) { /* debug builds, for the installer's tests: the planted file stands for each client's */
                (void)wcsncpy_s(found[0], REG_PATH_MAX, forced, _TRUNCATE);
                n = 1;
            }
            if (n == 0) {
                (void)snprintf(line, sizeof line, "%-15s no configuration file found (is the app installed, and was it opened once?)",
                               c->name);
                reg_win_say(NULL, line);
            }
            if (n > 1) {
                (void)snprintf(line, sizeof line, "%-15s %u configuration files found; this program writes only when there is one:",
                               c->name, (unsigned)n);
                reg_win_say(NULL, line);
            }
            for (k = 0; k < n; k++) {
                /* against the installed copy; with none, against what the record says was written */
                if (reg_win_use_path(&w, found[k])) {
                    reg_describe(&o, c, &record.e[i],
                                 have_target ? target8 : record.e[i].present ? record.e[i].command : self8, &m);
                }
            }
        }
    } else {
        const reg_client *c = reg_client_of(id);
        reg_entry *e = &record.e[id];
        bool have = false;
        w.client = c;
        /* D22: the entry names the installed copy, never the copy this command runs from */
        if (add && (reg_win_target(self, target8, sizeof target8, false) != REG_TARGET_OK || strlen(target8) > CFG_COMMAND_MAX)) {
            code = REG_REFUSED;
        } else if (forced != NULL) {
            have = reg_win_use_path(&w, forced);
        } else if (!add && e->present) {
            have = reg_win_wide(e->file, found[0], REG_PATH_MAX) && reg_win_use_path(&w, found[0]); /* the file edited */
        } else if (add) {
            char line[240];
            n = places(id, found);
            if (n == 1) {
                have = reg_win_use_path(&w, found[0]);
            } else {
                (void)snprintf(line, sizeof line, n == 0 ? "%s: no configuration file was found (is the app installed, and was it "
                                                         "opened once?). Nothing was changed."
                                                       : "%s: more than one configuration file was found, and this program cannot "
                                                         "know which one the app reads (--list-clients shows them). Nothing was changed.",
                               c->shown);
                reg_win_say(NULL, line);
                reg_say_steps(&o, c, target8);
                code = REG_REFUSED;
            }
        } else {
            have = true; /* no record: reg_unregister says so and touches nothing */
        }
        if (have) {
            code = add ? reg_register(&o, c, e, target8, &m) : reg_unregister(&o, c, e, &m);
        } else if (code != REG_REFUSED) {
            reg_win_say(NULL, "error: the client's file path could not be used");
        }
    }
    arena_free(&a);
    return code;
}
