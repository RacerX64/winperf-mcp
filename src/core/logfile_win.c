/*
 * logfile_win.c - the front-end's own log file on Windows (logfile.h has the rules).
 *
 * Sources (Microsoft Learn): CreateFileW (FILE_APPEND_DATA: writes go to the end of the file;
 * FILE_FLAG_OPEN_REPARSE_POINT: a link is opened itself, not followed), GetFileInformationByHandle,
 * GetFileSizeEx, MoveFileExW (MOVEFILE_REPLACE_EXISTING), CreateMutexW, WaitForSingleObject,
 * OpenProcessToken and GetTokenInformation (TokenUser), ConvertSidToStringSidW,
 * ConvertStringSecurityDescriptorToSecurityDescriptorW, SHGetKnownFolderPath
 * (FOLDERID_LocalAppData), CreateDirectoryW.
 */
#include "core/logfile.h"

#include "core/log.h"

#include <windows.h>

#include <knownfolders.h>
#include <sddl.h>
#include <shlobj.h>
#include <stdbool.h>
#include <string.h>

#define DEFAULT_DIR L"\\winperf-mcp"
#define DEFAULT_LOGS L"\\winperf-mcp\\logs"
#define DEFAULT_FILE L"\\winperf-mcp\\logs\\frontend.log"
#define DEFAULT_LOCK L"Local\\winperf-mcp-frontend-log"

int logfile_default_path(wchar_t *out, size_t cap_chars)
{
    PWSTR base = NULL;
    int ok = SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &base)) &&
             _snwprintf_s(out, cap_chars, _TRUNCATE, L"%ls%ls", base, DEFAULT_FILE) > 0;
    CoTaskMemFree(base);
    return ok;
}

/* A security descriptor that allows this process's account and nobody else: "D:P(A;<flags>;FA;;;<SID>)".
 * P: protected, so nothing is inherited from the folder above. Returns NULL on failure; free
 * with LocalFree. `inherit`: the rule also applies to what is created inside (for a folder). */
static PSECURITY_DESCRIPTOR user_only(bool inherit)
{
    union {
        TOKEN_USER user;
        BYTE bytes[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    } u;
    HANDLE token = NULL;
    DWORD size = 0;
    LPWSTR sid = NULL;
    wchar_t sddl[256];
    PSECURITY_DESCRIPTOR sd = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return NULL;
    if (GetTokenInformation(token, TokenUser, &u, sizeof u, &size) && ConvertSidToStringSidW(u.user.User.Sid, &sid) &&
        _snwprintf_s(sddl, sizeof sddl / sizeof sddl[0], _TRUNCATE, L"D:P(A;%ls;FA;;;%ls)", inherit ? L"OICI" : L"", sid) > 0) {
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, NULL)) sd = NULL;
    }
    if (sid != NULL) LocalFree(sid);
    CloseHandle(token);
    return sd;
}

/* Opens the file for appending, creating it if needed. Never through a link, and only an
 * ordinary file. INVALID_HANDLE_VALUE on failure (GetLastError says why). */
static HANDLE open_append(const logfile *f, DWORD access, DWORD how)
{
    SECURITY_ATTRIBUTES sa;
    BY_HANDLE_FILE_INFORMATION info;
    HANDLE h;
    sa.nLength = sizeof sa;
    sa.lpSecurityDescriptor = f->security;
    sa.bInheritHandle = FALSE;
    h = CreateFileW(f->path, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    f->security != NULL ? &sa : NULL, how, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    if (GetFileType(h) != FILE_TYPE_DISK || !GetFileInformationByHandle(h, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0) {
        CloseHandle(h);
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

wp_status logfile_open(logfile *f, const wchar_t *path, uint64_t cap, const wchar_t *lock_name, int only_user,
                       uint32_t *win_error)
{
    HANDLE h;
    memset(f, 0, sizeof *f);
    *win_error = 0;
    if (_snwprintf_s(f->path, LOGFILE_PATH_CHARS, _TRUNCATE, L"%ls", path) <= 0 ||
        _snwprintf_s(f->older, LOGFILE_PATH_CHARS + 2, _TRUNCATE, L"%ls.1", path) <= 0) {
        *win_error = ERROR_FILENAME_EXCED_RANGE;
        return WP_ERR_TOO_BIG;
    }
    f->cap = cap;
    if (only_user) {
        f->security = user_only(false);
        if (f->security == NULL) {
            *win_error = GetLastError();
            return WP_ERR_IO;
        }
    }
    h = open_append(f, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, OPEN_ALWAYS);
    if (h == INVALID_HANDLE_VALUE) {
        *win_error = GetLastError();
        logfile_close(f);
        return WP_ERR_IO;
    }
    CloseHandle(h);
    f->lock = CreateMutexW(NULL, FALSE, lock_name);
    if (f->lock == NULL) {
        *win_error = GetLastError();
        logfile_close(f);
        return WP_ERR_IO;
    }
    return WP_OK;
}

/* Makes one folder for the user only, unless it is there already. A folder that is a link is
 * refused. */
static bool make_dir(const wchar_t *dir, uint32_t *win_error)
{
    SECURITY_ATTRIBUTES sa;
    DWORD attrs;
    sa.nLength = sizeof sa;
    sa.lpSecurityDescriptor = user_only(true);
    sa.bInheritHandle = FALSE;
    if (sa.lpSecurityDescriptor == NULL || (!CreateDirectoryW(dir, &sa) && GetLastError() != ERROR_ALREADY_EXISTS)) {
        *win_error = GetLastError();
        if (sa.lpSecurityDescriptor != NULL) LocalFree(sa.lpSecurityDescriptor);
        return false;
    }
    LocalFree(sa.lpSecurityDescriptor);
    attrs = GetFileAttributesW(dir);
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        *win_error = ERROR_ACCESS_DENIED;
        return false;
    }
    return true;
}

wp_status logfile_open_default(logfile *f, uint32_t *win_error)
{
    wchar_t dir[LOGFILE_PATH_CHARS], logs[LOGFILE_PATH_CHARS], path[LOGFILE_PATH_CHARS];
    PWSTR base = NULL;
    bool ok;
    memset(f, 0, sizeof *f);
    *win_error = 0;
    ok = SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &base)) &&
         _snwprintf_s(dir, LOGFILE_PATH_CHARS, _TRUNCATE, L"%ls%ls", base, DEFAULT_DIR) > 0 &&
         _snwprintf_s(logs, LOGFILE_PATH_CHARS, _TRUNCATE, L"%ls%ls", base, DEFAULT_LOGS) > 0 &&
         _snwprintf_s(path, LOGFILE_PATH_CHARS, _TRUNCATE, L"%ls%ls", base, DEFAULT_FILE) > 0;
    CoTaskMemFree(base);
    if (!ok) {
        *win_error = ERROR_PATH_NOT_FOUND;
        return WP_ERR_IO;
    }
    if (!make_dir(dir, win_error) || !make_dir(logs, win_error)) return WP_ERR_IO;
    return logfile_open(f, path, LOGFILE_CAP_BYTES, DEFAULT_LOCK, 1, win_error);
}

int logfile_attach_default(logfile *f, struct wp_log *log)
{
    uint32_t why = 0;
    if (logfile_open_default(f, &why) != WP_OK) {
        log_msg(log, LOG_WARN, "no log file of its own: it could not be opened under %%LOCALAPPDATA%% (Windows error %u); "
                               "logging to the app only", (unsigned)why);
        return 0;
    }
    log->sink = logfile_write;
    log->sink_ctx = f;
    return 1;
}

void logfile_say_where(struct wp_log *log)
{
    log_msg(log, LOG_INFO, "also logging to %%LOCALAPPDATA%%\\winperf-mcp\\logs\\frontend.log (which tools were called, "
                           "never an answer; at most 512 KiB; this account only; --no-log-file turns it off)");
}

void logfile_write(void *ctx, const char *line, size_t len)
{
    logfile *f = ctx;
    LARGE_INTEGER size;
    HANDLE h;
    DWORD put = 0, waited, error = 0;
    uint64_t *reason; /* the count this line adds to if it is dropped (C note: a pointer to one
                       * member of f->why, so the last lines can count without knowing which) */
    bool written = false;
    if (f == NULL || f->lock == NULL || len == 0 || len > f->cap) return;
    waited = WaitForSingleObject(f->lock, LOGFILE_LOCK_WAIT_MS);
    /* WAIT_ABANDONED: a front-end ended while holding the lock; the lock is ours now, and the
     * file is at worst one line short. */
    if (waited != WAIT_OBJECT_0 && waited != WAIT_ABANDONED) {
        if (waited == WAIT_TIMEOUT) {
            f->why.lock_timeout++;
            f->why.last_error = 0;
        } else {
            f->why.last_error = GetLastError();
            f->why.lock_failed++;
        }
        f->dropped++;
        return;
    }
    reason = &f->why.open;
    h = open_append(f, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, OPEN_ALWAYS);
    /* open_append never returns NULL, but the compiler's analyzer cannot see that (C6387), so
     * both "no handle" values are tested here and made one */
    if (h == NULL || h == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        h = INVALID_HANDLE_VALUE;
    }
    size.QuadPart = 0;
    if (h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &size) && (uint64_t)size.QuadPart + len > f->cap) {
        /* full: this file becomes the older one, and a new one is started */
        CloseHandle(h);
        if (MoveFileExW(f->path, f->older, MOVEFILE_REPLACE_EXISTING)) {
            reason = &f->why.open_after_rename;
            h = open_append(f, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, OPEN_ALWAYS);
        } else {
            /* the rename was refused (another program has one of the files open): empty this one */
            f->why.rename_refused++;
            reason = &f->why.empty;
            h = open_append(f, GENERIC_WRITE, TRUNCATE_EXISTING);
        }
        if (h == NULL || h == INVALID_HANDLE_VALUE) {
            error = GetLastError();
            h = INVALID_HANDLE_VALUE;
        }
    }
    if (h != INVALID_HANDLE_VALUE) {
        written = WriteFile(h, line, (DWORD)len, &put, NULL) && put == (DWORD)len;
        if (!written) {
            error = GetLastError(); /* read before CloseHandle, which may change it */
            reason = &f->why.write;
        }
        CloseHandle(h);
    }
    if (!written) {
        f->dropped++;
        (*reason)++;
        f->why.last_error = error;
    }
    (void)ReleaseMutex(f->lock);
}

void logfile_close(logfile *f)
{
    if (f->lock != NULL) CloseHandle(f->lock);
    if (f->security != NULL) LocalFree(f->security);
    f->lock = NULL;
    f->security = NULL;
}
