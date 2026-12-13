/*
 * svc_install_win.c - `--install-service` and `--uninstall-service` on Windows: the
 * inst_ops that touch files and folders, and the entry point (svc_install.h decides the
 * order; svc_scm_win.c talks to the Service Control Manager).
 *
 * Sources (Microsoft Learn): SHGetKnownFolderPath (FOLDERID_ProgramFiles, _ProgramData),
 * GetModuleFileNameW, GetFullPathNameW, CompareStringOrdinal, GetFileAttributesW (a reparse
 * point - a junction or link - is refused: it could point anywhere), CreateDirectoryW with
 * SECURITY_ATTRIBUTES, ConvertStringSecurityDescriptorToSecurityDescriptorW, CopyFileW,
 * MoveFileExW (MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH), DeleteFileW,
 * RemoveDirectoryW, FindFirstFileW. The allowed user is worked out in svc_allowed_win.c.
 *
 * C note: every line this program prints for install and uninstall goes through inst_win_say, so
 * masking there covers them all (svc_names.h).
 */
#define _CRT_RAND_S /* rand_s, before the first CRT header */
#include "svc/svc_install_win.h"

#include <knownfolders.h>
#include <sddl.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/platform.h"
#include "core/procev_win.h" /* procev_stop_by_name */
#include "svc/svc_names.h"  /* Phase 12a item 5: names and SIDs masked in the output */
#include "svc/svc_main.h"   /* SVC_INSTALL_START, SVC_INSTALL_WAIT_ON_ERROR */
#include "svc/svc_policy.h"

/* One line for the terminal, with the event-text masks and this PC's names (Phase 12a item 5,
 * L5's net). The accounts are masked where they become text; this catches the rest (the PC's
 * name in another form, a SID in a descriptor, a profile folder in a path). */
void inst_win_say(void *ctx, const char *line)
{
    static ev_names pc;
    static bool have_pc;
    static char buf[4096];
    (void)ctx;
    if (!have_pc) {
        ev_this_pc_names(&pc);
        have_pc = true;
    }
    (void)snprintf(buf, sizeof buf, "%s", line);
    (void)svc_mask_line(buf, &pc);
    (void)platform_write_stdout(buf, strlen(buf));
    (void)platform_write_stdout("\n", 1);
}

static const char *w_path(void *ctx, inst_path p) { return ((inst_win *)ctx)->upath[p]; }

/* D20: the switch (REG_DWORD ProcessEvents under the service's Parameters key; also used by
 * --process-events, svc_pevcmd_win.c) and the trace-session permission (svc_etw_access_win.c). */
int inst_win_pev_read(void *ctx, uint32_t *value)
{
    DWORD v = 0, size = sizeof v;
    LSTATUS rc = RegGetValueW(HKEY_LOCAL_MACHINE, SVC_PARAMS_KEY, SVC_PROCESS_EVENTS_VALUE, RRF_RT_REG_DWORD, NULL, &v, &size);
    (void)ctx;
    *value = 0;
    if (rc == ERROR_FILE_NOT_FOUND) return 0;
    if (rc != ERROR_SUCCESS) return -1;
    *value = (uint32_t)v;
    return 1;
}

wp_status inst_win_pev_write(void *ctx, uint32_t value)
{
    DWORD v = (DWORD)value;
    (void)ctx;
    return RegSetKeyValueW(HKEY_LOCAL_MACHINE, SVC_PARAMS_KEY, SVC_PROCESS_EVENTS_VALUE, REG_DWORD, &v, sizeof v) ==
                   ERROR_SUCCESS
               ? WP_OK
               : WP_ERR_IO;
}

wp_status inst_win_pev_delete(void *ctx)
{
    LSTATUS rc = RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, SVC_PARAMS_KEY, SVC_PROCESS_EVENTS_VALUE);
    (void)ctx;
    return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND ? WP_OK : WP_ERR_IO;
}
static wp_status w_etw_grant(void *ctx) { (void)ctx; return svc_etw_access_grant_install(); }
static wp_status w_etw_remove(void *ctx) { (void)ctx; return svc_etw_access_remove(); }

static int w_stop_session(void *ctx)
{
    unsigned long rc = 0;
    int r = procev_stop_by_name(PROCEV_NAME_SERVICE, &rc);
    if (r < 0) {
        char line[160];
        (void)snprintf(line, sizeof line, "  ControlTraceW(STOP, winperf-mcp-procevents): Windows error %lu", rc);
        inst_win_say(ctx, line);
    }
    return r;
}
static const char *w_user(void *ctx) { return ((inst_win *)ctx)->user_text; }
static const char *w_user_note(void *ctx)
{
    return ((inst_win *)ctx)->other_user
               ? "  Note: this command ran as a different account from the one signed in to Windows (an "
                 "administrator's name and password were typed at the prompt). The service accepts the "
                 "signed-in person above, whose AI apps will use it, and not the administrator's account. "
                 "To allow another account instead, run this again with --allow-user DOMAIN\\name."
               : NULL;
}
static bool w_elevated(void *ctx) { (void)ctx; return platform_is_elevated(); }

static bool same_file(const wchar_t *a, const wchar_t *b)
{
    wchar_t fa[INST_PATH_CHARS], fb[INST_PATH_CHARS];
    if (GetFullPathNameW(a, INST_PATH_CHARS, fa, NULL) == 0 || GetFullPathNameW(b, INST_PATH_CHARS, fb, NULL) == 0) return false;
    return CompareStringOrdinal(fa, -1, fb, -1, TRUE) == CSTR_EQUAL;
}

/* D24. Sources (Microsoft Learn): MoveFileExW - with MOVEFILE_DELAY_UNTIL_REBOOT and a NULL new
 * name the file is deleted at the next restart, requests run in the order made, and a folder
 * is removed then only if it is empty; "Closing and Deleting Files" - a file that cannot be
 * deleted yet can be renamed, which frees its name at once. */
static wp_status w_delete_at_restart(void *ctx, inst_path p)
{
    inst_win *w = ctx;
    return MoveFileExW(w->wpath[p], NULL, MOVEFILE_DELAY_UNTIL_REBOOT) ? WP_OK : WP_ERR_IO;
}

/* Renamed copies left by earlier uninstalls (below). Their programs have ended, so they can be
 * deleted now; one that cannot is left for the restart. Only in the program's own folder,
 * only ordinary files, only the exact name (inst_retired_name). */
static void remove_retired(inst_win *w)
{
    wchar_t pattern[INST_PATH_CHARS], one[INST_PATH_CHARS];
    WIN32_FIND_DATAW fd;
    HANDLE f;
    (void)_snwprintf_s(pattern, INST_PATH_CHARS, _TRUNCATE, L"%ls.removed-*", w->wpath[INST_EXE]);
    if ((f = FindFirstFileW(pattern, &fd)) == INVALID_HANDLE_VALUE) return;
    do {
        /* only an ordinary file of exactly our name: never a folder, never a link (a reparse
         * point), never a near-miss name the wildcard also matched */
        if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) continue;
        if (!inst_retired_name(fd.cFileName)) continue;
        (void)_snwprintf_s(one, INST_PATH_CHARS, _TRUNCATE, L"%ls\\%ls", w->wpath[INST_PROGRAM_DIR], fd.cFileName);
        (void)DeleteFileW(one);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
}

static wp_status w_retire_self(void *ctx, char *now_at, size_t cap)
{
    inst_win *w = ctx;
    wchar_t to[INST_PATH_CHARS] = L"";
    char why[160];
    unsigned r = 0;
    DWORD e = 0;
    bool moved = false;
    int i;
    remove_retired(w);
    (void)snprintf(now_at, cap, "%s", w->upath[INST_EXE]);
    for (i = 0; i < 8 && !moved; i++) { /* a unique name: the random part only has to differ from an older copy's */
        if (rand_s(&r) != 0) r = (unsigned)(GetTickCount64() & 0xFFFFFFFFu) + (unsigned)i;
        (void)_snwprintf_s(to, INST_PATH_CHARS, _TRUNCATE, L"%ls.removed-%08x", w->wpath[INST_EXE], r);
        moved = MoveFileExW(w->wpath[INST_EXE], to, 0) != 0;
        e = moved ? 0 : GetLastError();
        if (!moved && e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS) break;
    }
    if (!moved) {
        (void)snprintf(why, sizeof why, "could not rename this program's own file (Windows error %lu)", (unsigned long)e);
        inst_win_say(ctx, why);
        return WP_ERR_IO;
    }
    (void)snprintf(now_at, cap, "%s.removed-%08x", w->upath[INST_EXE], r);
    if (!MoveFileExW(to, NULL, MOVEFILE_DELAY_UNTIL_REBOOT)) {
        (void)snprintf(why, sizeof why, "renamed this program's own file, but the request to delete it at restart failed (Windows error %lu)",
                       (unsigned long)GetLastError());
        inst_win_say(ctx, why);
        return WP_ERR_IO;
    }
    return WP_OK;
}

static bool w_from_target(void *ctx)
{
    inst_win *w = ctx;
    return same_file(w->self, w->wpath[INST_EXE]);
}

static inst_dir_state w_dir_state(void *ctx, inst_path d, char *why, size_t cap)
{
    inst_win *w = ctx;
    DWORD a = GetFileAttributesW(w->wpath[d]);
    if (a == INVALID_FILE_ATTRIBUTES) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return DS_ABSENT;
        (void)snprintf(why, cap, "it cannot be read (error %lu)", (unsigned long)e);
        return DS_UNSAFE;
    }
    if ((a & FILE_ATTRIBUTE_DIRECTORY) == 0 || (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        (void)snprintf(why, cap, "%s", "it is not a plain folder (a file, a junction or a link)");
        return DS_UNSAFE;
    }
    return svc_dir_admin_only(w->wpath[d], why, cap) ? DS_OK : DS_UNSAFE;
}

/* The data folder gets a protected access list (svc_data_dir_sddl); the program folder
 * inherits Program Files', and the logs folder the data folder's. */
static wp_status w_make_dir(void *ctx, inst_path d)
{
    inst_win *w = ctx;
    SECURITY_ATTRIBUTES sa;
    PSECURITY_DESCRIPTOR sd = NULL;
    char sddl[400], user8[200];
    wchar_t wsddl[400];
    BOOL ok;
    if (d != INST_DATA_DIR) {
        ok = CreateDirectoryW(w->wpath[d], NULL);
    } else {
        if (!svc_utf8(w->user_sid, user8, sizeof user8) || !svc_data_dir_sddl(sddl, sizeof sddl, w->service_sid, user8) ||
            MultiByteToWideChar(CP_UTF8, 0, sddl, -1, wsddl, (int)(sizeof wsddl / sizeof wsddl[0])) <= 0 ||
            !ConvertStringSecurityDescriptorToSecurityDescriptorW(wsddl, SDDL_REVISION_1, &sd, NULL)) {
            inst_win_say(w, "  the data folder's access list could not be built (is the service registered?)");
            return WP_ERR_INVALID;
        }
        sa.nLength = sizeof sa;
        sa.lpSecurityDescriptor = sd;
        sa.bInheritHandle = FALSE;
        ok = CreateDirectoryW(w->wpath[d], &sa);
        LocalFree(sd);
    }
    return ok ? WP_OK : WP_ERR_IO;
}

static wp_status w_remove_dir(void *ctx, inst_path d)
{
    inst_win *w = ctx;
    DWORD e;
    if (RemoveDirectoryW(w->wpath[d])) return WP_OK;
    e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? WP_OK : WP_ERR_IO;
}

/* Byte for byte: the copy is what this exe is. */
static bool same_bytes(const wchar_t *a, const wchar_t *b)
{
    static BYTE ba[65536], bb[65536];
    HANDLE fa = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE fb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    bool same = fa != INVALID_HANDLE_VALUE && fb != INVALID_HANDLE_VALUE;
    while (same) {
        DWORD na = 0, nb = 0;
        if (!ReadFile(fa, ba, sizeof ba, &na, NULL) || !ReadFile(fb, bb, sizeof bb, &nb, NULL) || na != nb ||
            memcmp(ba, bb, na) != 0) {
            same = false;
        } else if (na == 0) {
            break; /* both ended together */
        }
    }
    if (fa != INVALID_HANDLE_VALUE) CloseHandle(fa);
    if (fb != INVALID_HANDLE_VALUE) CloseHandle(fb);
    return same;
}

static wp_status w_copy_new(void *ctx)
{
    inst_win *w = ctx;
    if (!CopyFileW(w->self, w->exe_new, FALSE)) {
        inst_win_say(w, "  CopyFileW failed");
        return WP_ERR_IO;
    }
    return same_bytes(w->self, w->exe_new) ? WP_OK : WP_ERR_IO;
}

static wp_status w_commit_new(void *ctx)
{
    inst_win *w = ctx;
    return MoveFileExW(w->exe_new, w->wpath[INST_EXE], MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? WP_OK : WP_ERR_IO;
}

static void w_discard_new(void *ctx)
{
    (void)DeleteFileW(((inst_win *)ctx)->exe_new);
}

static wp_status w_remove_exe(void *ctx)
{
    inst_win *w = ctx;
    DWORD e;
    (void)DeleteFileW(w->exe_new); /* a leftover from a failed copy */
    remove_retired(w);             /* and renamed copies an earlier uninstall left for a restart (D24) */
    if (DeleteFileW(w->wpath[INST_EXE])) return WP_OK;
    e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? WP_OK : WP_ERR_IO;
}

/* Files in `dir` other than `keep` (a subfolder name, or NULL). */
static size_t others_in(const wchar_t *dir, const wchar_t *keep)
{
    wchar_t pattern[INST_PATH_CHARS];
    WIN32_FIND_DATAW fd;
    HANDLE f;
    size_t n = 0;
    (void)_snwprintf_s(pattern, INST_PATH_CHARS, _TRUNCATE, L"%ls\\*", dir);
    if ((f = FindFirstFileW(pattern, &fd)) == INVALID_HANDLE_VALUE) return 0;
    do {
        const wchar_t *nm = fd.cFileName;
        bool dot = nm[0] == L'.' && (nm[1] == 0 || (nm[1] == L'.' && nm[2] == 0));
        bool kept = keep != NULL && CompareStringOrdinal(nm, -1, keep, -1, TRUE) == CSTR_EQUAL;
        if (!dot && !kept) n++;
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    return n;
}

static wp_status w_remove_logs(void *ctx, size_t *others)
{
    inst_win *w = ctx;
    wchar_t p[INST_PATH_CHARS];
    (void)_snwprintf_s(p, INST_PATH_CHARS, _TRUNCATE, L"%ls%ls", w->wpath[INST_LOG_DIR], SVC_LOG_FILE);
    (void)DeleteFileW(p);
    (void)_snwprintf_s(p, INST_PATH_CHARS, _TRUNCATE, L"%ls%ls.1", w->wpath[INST_LOG_DIR], SVC_LOG_FILE);
    (void)DeleteFileW(p);
    *others = others_in(w->wpath[INST_LOG_DIR], NULL) + others_in(w->wpath[INST_DATA_DIR], L"logs");
    return WP_OK;
}

/* ---- setting up ----------------------------------------------------------------------------- */

static bool known(REFKNOWNFOLDERID id, wchar_t *out, const wchar_t *tail)
{
    PWSTR base = NULL;
    bool ok = SUCCEEDED(SHGetKnownFolderPath(id, 0, NULL, &base));
    if (ok) (void)_snwprintf_s(out, INST_PATH_CHARS, _TRUNCATE, L"%ls%ls", base, tail);
    if (base != NULL) CoTaskMemFree(base);
    return ok;
}

static bool paths(inst_win *w)
{
    size_t i;
    DWORD n = GetModuleFileNameW(NULL, w->self, INST_PATH_CHARS);
    if (n == 0 || n >= INST_PATH_CHARS || !known(&FOLDERID_ProgramFiles, w->wpath[INST_PROGRAM_DIR], L"\\winperf-mcp") ||
        !known(&FOLDERID_ProgramData, w->wpath[INST_DATA_DIR], L"\\winperf-mcp") ||
        !known(&FOLDERID_ProgramData, w->wpath[INST_LOG_DIR], SVC_LOG_SUBDIR)) {
        return false;
    }
    (void)_snwprintf_s(w->wpath[INST_EXE], INST_PATH_CHARS, _TRUNCATE, L"%ls\\winperf-mcp.exe", w->wpath[INST_PROGRAM_DIR]);
    (void)_snwprintf_s(w->exe_new, INST_PATH_CHARS, _TRUNCATE, L"%ls.new", w->wpath[INST_EXE]);
    for (i = 0; i < INST_PATH_COUNT; i++) {
        if (!svc_utf8(w->wpath[i], w->upath[i], sizeof w->upath[i])) return false;
    }
    return true;
}

static int run(bool uninstall, const char *allow_user, int process_events, unsigned flags)
{
    static inst_win w; /* about 20 KiB of paths: kept off the stack */
    inst_ops o;
    int code;
    memset(&w, 0, sizeof w);
    if (!paths(&w)) {
        inst_win_say(&w, "error: the program and data folders could not be found");
        return 1;
    }
    if (!uninstall && !inst_win_allowed_user(&w, allow_user)) {
        inst_win_say(&w, "error: the allowed user could not be determined");
        return 1;
    }
    w.scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT | SC_MANAGER_CREATE_SERVICE); /* NULL unelevated: refused below */
    o.ctx = &w;
    o.path = w_path;
    o.user = w_user;
    o.user_note = w_user_note;
    o.elevated = w_elevated;
    o.running_from_target = w_from_target;
    o.dir_state = w_dir_state;
    o.make_dir = w_make_dir;
    o.remove_dir = w_remove_dir;
    o.copy_new = w_copy_new;
    o.commit_new = w_commit_new;
    o.discard_new = w_discard_new;
    o.remove_exe = w_remove_exe;
    o.delete_at_restart = w_delete_at_restart;
    o.retire_self = w_retire_self;
    o.service_state = inst_win_service_state;
    o.stop_service = inst_win_stop_service;
    o.start_service = inst_win_start_service;
    o.create_service = inst_win_create_service;
    o.update_service = inst_win_update_service;
    o.configure_service = inst_win_configure_service;
    o.set_allowed_user = inst_win_set_allowed_user;
    o.delete_service = inst_win_delete_service;
    o.remove_logs = w_remove_logs;
    o.say = inst_win_say;
    o.pev_read = inst_win_pev_read;
    o.pev_write = inst_win_pev_write;
    o.pev_delete = inst_win_pev_delete;
    o.etw_grant = w_etw_grant;
    o.etw_remove = w_etw_remove;
    o.stop_session = w_stop_session;
    code = uninstall ? inst_uninstall(&o)
                     : inst_install_ex(&o, process_events > 0 ? INST_PEV_ON : process_events == 0 ? INST_PEV_OFF : INST_PEV_KEEP,
                                       (flags & SVC_INSTALL_START) != 0);
    if (w.scm != NULL) CloseServiceHandle(w.scm);
    return code;
}

int svc_install_main(bool uninstall, const char *allow_user, int process_events, unsigned flags)
{
    int code = run(uninstall, allow_user, process_events, flags);
    /* For the installer's own console window: on a failure it stays so the reason can be read.
     * Only when a person can press Enter (the input is a console's keyboard: GetConsoleMode
     * succeeds only then); with a pipe, a file or no console (CI, a silent install) it never waits. */
    DWORD mode = 0;
    if (code != 0 && (flags & SVC_INSTALL_WAIT_ON_ERROR) != 0 && GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode)) {
        inst_win_say(NULL, "This step did not finish (see above). Press Enter to close this window.");
        for (;;) {
            int ch = getchar();
            if (ch == '\n' || ch == EOF) break;
        }
    }
    return code;
}
