/*
 * reg_target_win.c - which copy of the program a registration names, found on this PC
 * (reg.h, reg_target_pick; batch 2, decision 2, option C; DESIGN.md D22).
 *
 * The entry written into an AI app's configuration never names the copy the command happens
 * to run from. It names the copy the apps should run: the service's file in Program Files
 * when the service is installed, otherwise the user's copy under %LOCALAPPDATA%\Programs.
 * That copy must be byte for byte the copy running the command, or nothing is registered.
 * Everything here only reads.
 *
 * Sources (Microsoft Learn): OpenSCManagerW (SC_MANAGER_CONNECT), OpenServiceW
 * (SERVICE_QUERY_CONFIG), QueryServiceConfigW (at most 8 KiB), SHGetKnownFolderPath
 * (FOLDERID_ProgramFiles, FOLDERID_LocalAppData), CompareStringOrdinal.
 */
#include "setup/reg_win.h"

#include <knownfolders.h>
#include <shlobj.h>
#include <winsvc.h> /* not in <windows.h> when WIN32_LEAN_AND_MEAN is set */
#include <stdio.h>
#include <string.h>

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

/* The two files hold the same bytes. */
static bool same_bytes(const wchar_t *a, const wchar_t *b)
{
    static char ba[65536], bb[65536];
    HANDLE ha = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE hb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    LARGE_INTEGER sa = {0}, sb = {0};
    bool same = ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE && GetFileSizeEx(ha, &sa) && GetFileSizeEx(hb, &sb) &&
                sa.QuadPart == sb.QuadPart;
    while (same) {
        DWORD ga = 0, gb = 0;
        same = ReadFile(ha, ba, sizeof ba, &ga, NULL) && ReadFile(hb, bb, sizeof bb, &gb, NULL) && ga == gb &&
               memcmp(ba, bb, ga) == 0;
        if (ga == 0) break; /* both ended */
    }
    if (ha != INVALID_HANDLE_VALUE) CloseHandle(ha);
    if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
    return same;
}

/* How the service named winperf-mcp is registered, read from the service manager as an
 * ordinary user may; nothing is changed. `expected` is this program's file in the Program
 * Files folder Windows reports; the registered command is that path, quoted, and " --service".
 * Returns 0 no such service, 1 registered as `expected`, 2 registered as something else or
 * not readable: `registered` then says what, for the message. */
static int service_registration(const wchar_t *expected, char *registered, size_t cap)
{
    static union {
        QUERY_SERVICE_CONFIGW config;
        BYTE bytes[8192]; /* the largest a service's configuration can be */
    } u;
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE svc = scm != NULL ? OpenServiceW(scm, L"winperf-mcp", SERVICE_QUERY_CONFIG) : NULL;
    DWORD need = 0, error = svc == NULL ? GetLastError() : 0;
    size_t n = wcslen(expected);
    int result;
    registered[0] = '\0';
    if (scm == NULL) {
        (void)snprintf(registered, cap, "(the service manager could not be asked: Windows error %lu)", (unsigned long)error);
        return 2;
    }
    if (svc == NULL) {
        CloseServiceHandle(scm);
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) return 0;
        (void)snprintf(registered, cap, "(its registration could not be read: Windows error %lu)", (unsigned long)error);
        return 2;
    }
    if (!QueryServiceConfigW(svc, &u.config, sizeof u, &need) || u.config.lpBinaryPathName == NULL) {
        (void)snprintf(registered, cap, "(its registration could not be read: Windows error %lu)", (unsigned long)GetLastError());
        result = 2;
    } else {
        const wchar_t *path = u.config.lpBinaryPathName;
        if (path[0] == L'"') path++;
        result = wcslen(path) >= n && CompareStringOrdinal(path, (int)n, expected, (int)n, TRUE) == CSTR_EQUAL &&
                 (path[n] == L'"' || path[n] == L' ' || path[n] == L'\0') ? 1 : 2;
        if (result == 2 && !reg_win_utf8(u.config.lpBinaryPathName, registered, cap)) {
            (void)snprintf(registered, cap, "(a path that is not valid text)");
        }
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return result;
}

static bool same_path(const wchar_t *a, const wchar_t *b) { return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL; }

void reg_win_find(const wchar_t *self, reg_win_found *f)
{
    int svc;
    memset(f, 0, sizeof *f);
    if (under(&FOLDERID_ProgramFiles, L"\\winperf-mcp", f->service_dir, REG_PATH_MAX) &&
        under(&FOLDERID_ProgramFiles, L"\\winperf-mcp\\winperf-mcp.exe", f->service_exe, REG_PATH_MAX) &&
        reg_win_utf8(f->service_exe, f->service8, sizeof f->service8)) {
        f->p.service_path = f->service8;
        svc = service_registration(f->service_exe, f->registered8, sizeof f->registered8);
        if (svc == 1 && !exists(f->service_exe)) {
            svc = 2;
            (void)snprintf(f->registered8, sizeof f->registered8, "%s (that file is missing)", f->service8);
        }
        f->p.service = svc == 1;
        f->p.service_elsewhere = svc == 2;
        f->p.service_registered = f->registered8;
        f->p.service_same = f->p.service && same_bytes(f->service_exe, self);
        f->self_is_service = same_path(self, f->service_exe);
    }
    if (under(&FOLDERID_LocalAppData, L"\\Programs\\winperf-mcp\\winperf-mcp.exe", f->user_exe, REG_PATH_MAX) &&
        reg_win_utf8(f->user_exe, f->user8, sizeof f->user8)) {
        f->p.user_path = f->user8;
        f->p.user = exists(f->user_exe);
        f->p.user_same = f->p.user && same_bytes(f->user_exe, self);
        f->self_is_user = same_path(self, f->user_exe);
    }
}

/* Works out the copy the AI apps should run. `self`: this exe. On REG_TARGET_OK `out` is the
 * path to write; otherwise the reason has been printed (unless `quiet`). */
reg_target reg_win_target(const wchar_t *self, char *out, size_t cap, bool quiet)
{
    static reg_win_found f;
    const char *chosen = NULL;
    reg_target t;
    char line[REG_PATH_MAX * 3 + 64];
    out[0] = '\0';
    reg_win_find(self, &f);
    t = reg_target_pick(&f.p, &chosen);
    if (quiet && t != REG_TARGET_OK) return t;
    if (t == REG_TARGET_SERVICE_ELSEWHERE) {
        reg_win_say(NULL, "Nothing was changed: a service named winperf-mcp is registered on this PC, but not as this "
                          "program's copy in the Program Files folder. This program did not install it there, so it does "
                          "not know which copy an AI app should start. The service is registered as");
        (void)snprintf(line, sizeof line, "    %s", chosen);
        reg_win_say(NULL, line);
        reg_win_say(NULL, "  An administrator can remove it (sc.exe delete winperf-mcp) and install this program's service again.");
        return t;
    }
    if (t == REG_TARGET_NOT_INSTALLED) {
        reg_win_say(NULL, "Nothing was changed: this program is not installed, so there is no copy for an AI app to start. "
                          "It registers the service's copy in the Program Files folder when the service is installed, and "
                          "otherwise the copy in %LOCALAPPDATA%\\Programs\\winperf-mcp. A copy anywhere else is never registered.");
        return t;
    }
    if (t == REG_TARGET_DIFFERS) {
        reg_win_say(NULL, "Nothing was changed: the installed copy is not the same build as the copy running this command "
                          "(an upgrade that did not finish, or a newer build beside an older install). The installed copy is");
        (void)snprintf(line, sizeof line, "    %s", chosen);
        reg_win_say(NULL, line);
        reg_win_say(NULL, "  Install this build first, or run the command from the installed copy.");
        return t;
    }
    if (strlen(chosen) >= cap) return REG_TARGET_NOT_INSTALLED;
    (void)snprintf(out, cap, "%s", chosen);
    return t;
}
