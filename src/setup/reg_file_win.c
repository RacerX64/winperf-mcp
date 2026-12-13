/*
 * reg_file_win.c - the steps of reg.h on a real file that belongs to another program (Phase 13,
 * decision 5; the owner's conditions of 2026-12-07).
 *
 * What this file is careful about:
 *   - Never through a link. The file and its folder must not be reparse points (symbolic
 *     links, junctions); the file is opened with FILE_FLAG_OPEN_REPARSE_POINT and asked again
 *     through the open handle, so a name swapped after the first look is still caught.
 *   - Only an ordinary file: on a disk, not a folder, not read-only, with one name (no hard
 *     links), at most CFG_MAX_BYTES.
 *   - The original is never written to. The new text goes to a temporary file in the same
 *     folder, which is given the original's owner, access rules and attributes, compared
 *     with them, read back, and only then renamed over the original (MoveFileExW with
 *     MOVEFILE_REPLACE_EXISTING: one step for the file system). If the security cannot be made
 *     the same, nothing is replaced.
 *   - The backup is a copy beside the file with the same security, compared byte for byte.
 *   - Nothing read from the file is printed: this file prints nothing at all.
 *
 * Sources (Microsoft Learn): CreateFileW, GetFileInformationByHandle, GetFileType, ReadFile,
 * WriteFile, FlushFileBuffers, GetFileAttributesW, SetFileAttributesW, CopyFileW, MoveFileExW,
 * DeleteFileW, GetSecurityInfo, GetNamedSecurityInfoW, SetNamedSecurityInfoW,
 * GetSecurityDescriptorControl, ConvertSecurityDescriptorToStringSecurityDescriptorW,
 * GetSystemTime.
 */
#include "setup/reg_win.h"

#include <aclapi.h>
#include <sddl.h>
#include <stdio.h>
#include <string.h>

#define KEPT_ATTRS (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED)
#define WHO_AND_RULES (OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION)

/* A security descriptor's owner and access rules as SDDL text in UTF-8. Frees nothing of the
 * caller's. */
static bool sddl_text(PSECURITY_DESCRIPTOR sd, char *out, size_t cap)
{
    LPWSTR text = NULL;
    bool ok;
    if (!ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SDDL_REVISION_1, WHO_AND_RULES, &text, NULL)) return false;
    ok = reg_win_utf8(text, out, cap);
    LocalFree(text);
    return ok;
}

static bool sddl_of_path(const wchar_t *path, char *out, size_t cap)
{
    PSECURITY_DESCRIPTOR sd = NULL;
    bool ok;
    if (GetNamedSecurityInfoW(path, SE_FILE_OBJECT, WHO_AND_RULES, NULL, NULL, NULL, NULL, &sd) != ERROR_SUCCESS) return false;
    ok = sddl_text(sd, out, cap);
    LocalFree(sd);
    return ok;
}

/* Is `target` protected as the original was (w->sddl)? */
static bool same_security(const reg_win *w, const wchar_t *target)
{
    static char now[4096];
    return sddl_of_path(target, now, sizeof now) && reg_sddl_same(w->sddl, now);
}

/* Gives `target`, a file this program just created beside the original, the original's owner
 * and access rules, unless it has them already (the usual case: both inherit from the folder).
 * True only when a comparison afterwards says they are the same. */
static bool make_same_security(reg_win *w, wchar_t *target)
{
    PSECURITY_DESCRIPTOR sd = NULL;
    PSID owner = NULL;
    PACL dacl = NULL;
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    if (same_security(w, target)) return true;
    if (GetNamedSecurityInfoW(w->path, SE_FILE_OBJECT, WHO_AND_RULES, &owner, NULL, &dacl, NULL, &sd) != ERROR_SUCCESS) {
        return false;
    }
    if (GetSecurityDescriptorControl(sd, &control, &revision)) {
        SECURITY_INFORMATION rules = DACL_SECURITY_INFORMATION |
                                     ((control & SE_DACL_PROTECTED) != 0 ? PROTECTED_DACL_SECURITY_INFORMATION
                                                                         : UNPROTECTED_DACL_SECURITY_INFORMATION);
        /* Either call may be refused (another account's file); the comparison below decides. */
        (void)SetNamedSecurityInfoW(target, SE_FILE_OBJECT, rules, NULL, NULL, dacl, NULL);
        (void)SetNamedSecurityInfoW(target, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, owner, NULL, NULL, NULL);
    }
    LocalFree(sd);
    return same_security(w, target);
}

/* Opens the client's file for reading after every check of reg.h step 2. On REG_FILE_OK the
 * caller closes *out. */
static reg_file open_checked(const wchar_t *path, HANDLE *out, BY_HANDLE_FILE_INFORMATION *info)
{
    wchar_t dir[REG_PATH_MAX];
    size_t n = wcslen(path), k;
    DWORD a;
    HANDLE h;
    *out = INVALID_HANDLE_VALUE;
    if (n == 0 || n >= REG_PATH_MAX) return REG_FILE_UNREADABLE;
    memcpy(dir, path, (n + 1) * sizeof(wchar_t));
    for (k = n; k > 0 && dir[k - 1] != L'\\'; k--) {
    }
    if (k < 2) return REG_FILE_UNREADABLE; /* no folder in the path */
    dir[k - 1] = L'\0';
    a = GetFileAttributesW(dir);
    if (a == INVALID_FILE_ATTRIBUTES) return REG_FILE_ABSENT;
    if ((a & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return REG_FILE_LINK;
    a = GetFileAttributesW(path);
    if (a == INVALID_FILE_ATTRIBUTES) {
        DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? REG_FILE_ABSENT : REG_FILE_UNREADABLE;
    }
    if ((a & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return REG_FILE_LINK;
    if ((a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DEVICE)) != 0) return REG_FILE_NOT_ORDINARY;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return REG_FILE_UNREADABLE;
    /* the same questions again, of the file that was actually opened */
    if (!GetFileInformationByHandle(h, info) || GetFileType(h) != FILE_TYPE_DISK) {
        CloseHandle(h);
        return REG_FILE_NOT_ORDINARY;
    }
    if ((info->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        CloseHandle(h);
        return REG_FILE_LINK;
    }
    if ((info->dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY)) != 0 || info->nNumberOfLinks != 1) {
        CloseHandle(h);
        return REG_FILE_NOT_ORDINARY;
    }
    if (info->nFileSizeHigh != 0 || info->nFileSizeLow > CFG_MAX_BYTES) {
        CloseHandle(h);
        return REG_FILE_TOO_LARGE;
    }
    *out = h;
    return REG_FILE_OK;
}

/* Exactly `len` bytes from `h` into buf. */
static bool read_exactly(HANDLE h, char *buf, size_t len)
{
    size_t done = 0;
    while (done < len) {
        DWORD got = 0;
        if (!ReadFile(h, buf + done, (DWORD)(len - done), &got, NULL) || got == 0) return false;
        done += got;
    }
    return true;
}

bool reg_win_file_equals(const wchar_t *path, const char *bytes, size_t len)
{
    static char chunk[65536];
    BY_HANDLE_FILE_INFORMATION info;
    HANDLE h;
    size_t done = 0;
    bool same = true;
    if (open_checked(path, &h, &info) != REG_FILE_OK) return false;
    if (info.nFileSizeLow != len) same = false;
    while (same && done < len) {
        size_t want = len - done < sizeof chunk ? len - done : sizeof chunk;
        same = read_exactly(h, chunk, want) && memcmp(chunk, bytes + done, want) == 0;
        done += want;
    }
    CloseHandle(h);
    return same;
}

/* ---- the operations of reg.h --------------------------------------------------------------- */

static reg_file w_read(void *ctx, char *buf, size_t cap, size_t *len)
{
    reg_win *w = ctx;
    BY_HANDLE_FILE_INFORMATION info;
    PSECURITY_DESCRIPTOR sd = NULL;
    HANDLE h;
    reg_file f = open_checked(w->path, &h, &info);
    bool ok;
    *len = 0;
    w->orig = NULL;
    w->orig_len = 0;
    w->sddl[0] = '\0';
    if (f != REG_FILE_OK) return f;
    if (info.nFileSizeLow > cap) {
        CloseHandle(h);
        return REG_FILE_TOO_LARGE;
    }
    ok = read_exactly(h, buf, info.nFileSizeLow) &&
         GetSecurityInfo(h, SE_FILE_OBJECT, WHO_AND_RULES, NULL, NULL, NULL, NULL, &sd) == ERROR_SUCCESS &&
         sddl_text(sd, w->sddl, sizeof w->sddl);
    if (sd != NULL) LocalFree(sd);
    CloseHandle(h);
    if (!ok) {
        w->sddl[0] = '\0';
        return REG_FILE_UNREADABLE;
    }
    w->attrs = info.dwFileAttributes;
    w->orig = buf;
    w->orig_len = info.nFileSizeLow;
    *len = info.nFileSizeLow;
    return REG_FILE_OK;
}

/* "<file>.winperf-backup-<UTC time>": a copy with the original's security, compared.
 *
 * The time has whole seconds, so two backups made within one second would get the same name
 * (register, then unregister straight after, as a script does). A backup is never written over
 * an existing file, so the second one takes the same name with "-2" (up to "-9") added. */
static wp_status w_backup(void *ctx, char *name, size_t cap)
{
    reg_win *w = ctx;
    wchar_t bak[REG_PATH_MAX + 48];
    SYSTEMTIME t;
    unsigned n;
    bool copied = false;
    name[0] = '\0';
    if (w->orig == NULL) return WP_ERR_INTERNAL; /* nothing was read */
    GetSystemTime(&t);
    for (n = 1; n <= 9u && !copied; n++) {
        wchar_t extra[4] = L"";
        if (n > 1u) (void)_snwprintf_s(extra, sizeof extra / sizeof extra[0], _TRUNCATE, L"-%u", n);
        if (_snwprintf_s(bak, sizeof bak / sizeof bak[0], _TRUNCATE, L"%ls.winperf-backup-%04u%02u%02uT%02u%02u%02uZ%ls",
                         w->path, (unsigned)t.wYear, (unsigned)t.wMonth, (unsigned)t.wDay, (unsigned)t.wHour,
                         (unsigned)t.wMinute, (unsigned)t.wSecond, extra) < 0) {
            return WP_ERR_TOO_BIG;
        }
        copied = CopyFileW(w->path, bak, TRUE) != 0; /* TRUE: never over an existing file */
        if (!copied && GetLastError() != ERROR_FILE_EXISTS) return WP_ERR_IO;
    }
    if (!copied) return WP_ERR_IO;
    if (!make_same_security(w, bak) || !reg_win_file_equals(bak, w->orig, w->orig_len) || !reg_win_utf8(bak, name, cap)) {
        (void)DeleteFileW(bak);
        name[0] = '\0';
        return WP_ERR_IO;
    }
    return WP_OK;
}

/* Removes a backup, but only a file whose name is this client's file plus our suffix: a name
 * from a damaged record must not delete anything else. */
static void w_drop_backup(void *ctx, const char *name)
{
    reg_win *w = ctx;
    wchar_t bak[REG_PATH_MAX + 48];
    static const wchar_t suffix[] = L".winperf-backup-";
    size_t n = wcslen(w->path), s = sizeof suffix / sizeof suffix[0] - 1;
    if (name == NULL || name[0] == '\0' || !reg_win_wide(name, bak, sizeof bak / sizeof bak[0])) return;
    if (wcslen(bak) <= n + s || CompareStringOrdinal(bak, (int)n, w->path, (int)n, TRUE) != CSTR_EQUAL ||
        CompareStringOrdinal(bak + n, (int)s, suffix, (int)s, FALSE) != CSTR_EQUAL) {
        return;
    }
    (void)DeleteFileW(bak);
}

static wp_status w_write_temp(void *ctx, const char *text, size_t len)
{
    reg_win *w = ctx;
    HANDLE h;
    size_t done = 0;
    bool ok = true;
    if (w->orig == NULL || len > CFG_MAX_BYTES + CFG_ADD_ROOM) return WP_ERR_INTERNAL;
    if (_snwprintf_s(w->temp, sizeof w->temp / sizeof w->temp[0], _TRUNCATE, L"%ls.winperf-new", w->path) < 0) {
        return WP_ERR_TOO_BIG;
    }
    h = CreateFileW(w->temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_EXISTS) {
        (void)DeleteFileW(w->temp); /* left by a run that was interrupted; the name is ours alone */
        h = CreateFileW(w->temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (h == INVALID_HANDLE_VALUE) return WP_ERR_IO;
    while (ok && done < len) {
        DWORD put = 0;
        ok = WriteFile(h, text + done, (DWORD)(len - done), &put, NULL) && put > 0;
        done += put;
    }
    ok = ok && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) return WP_ERR_IO;
    /* the original's attributes (a new file starts with "archive" only) */
    if (!SetFileAttributesW(w->temp, (w->attrs & KEPT_ATTRS) != 0 ? (w->attrs & KEPT_ATTRS) : FILE_ATTRIBUTE_NORMAL)) {
        return WP_ERR_IO;
    }
    /* the original's owner and access rules, or nothing is replaced */
    if (!make_same_security(w, w->temp)) return WP_ERR_IO;
    return reg_win_file_equals(w->temp, text, len) ? WP_OK : WP_ERR_IO;
}

static wp_status w_commit(void *ctx)
{
    reg_win *w = ctx;
    return MoveFileExW(w->temp, w->path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? WP_OK : WP_ERR_IO;
}

static void w_discard_temp(void *ctx)
{
    reg_win *w = ctx;
    if (w->temp[0] != L'\0') (void)DeleteFileW(w->temp);
}

/* After the rename: the text, the owner and access rules, and the attributes, as they should be. */
static wp_status w_verify(void *ctx, const char *text, size_t len)
{
    reg_win *w = ctx;
    DWORD a = GetFileAttributesW(w->path);
    if (a == INVALID_FILE_ATTRIBUTES || (a & KEPT_ATTRS) != (w->attrs & KEPT_ATTRS)) return WP_ERR_IO;
    if (!same_security(w, w->path)) return WP_ERR_IO;
    return reg_win_file_equals(w->path, text, len) ? WP_OK : WP_ERR_IO;
}

static const char *w_path(void *ctx) { return ((reg_win *)ctx)->path8; }

void reg_win_ops(reg_ops *o, reg_win *w)
{
    o->ctx = w;
    o->say = reg_win_say;
    o->running = reg_win_running;
    o->read = w_read;
    o->backup = w_backup;
    o->drop_backup = w_drop_backup;
    o->write_temp = w_write_temp;
    o->commit = w_commit;
    o->discard_temp = w_discard_temp;
    o->verify = w_verify;
    o->save = reg_win_save;
    o->path = w_path;
}
