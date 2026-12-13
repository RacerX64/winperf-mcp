/*
 * file_version_win.c - file_version.h with Win32, and startup_version_info (startup_parts.h)
 * on top of it. Moved from startup_win.c in Phase 9 (item 4), unchanged in how a file is
 * found and read; the fixed parts and three more strings are new.
 *
 * Sources (Microsoft Learn, read 2026-11-28 and 2026-12-03): GetFileVersionInfoSizeExW,
 * GetFileVersionInfoExW (FILE_VER_GET_NEUTRAL: the strings from the MUI file if there is one,
 * the fixed part from the language-neutral file), VerQueryValueW ("\\" gives the
 * VS_FIXEDFILEINFO; "\\VarFileInfo\\Translation" the language and code page pairs),
 * VS_FIXEDFILEINFO (dwSignature 0xFEEF04BD; dwFileVersionMS/LS and dwProductVersionMS/LS, two
 * 16-bit parts in each), SHGetKnownFolderPath. Learn does not say how these functions load the
 * file; the --dump versions probe and tests/versionprobe check that no code in it runs
 * (COLLECTOR_NOTES 15).
 *
 * Rights: the file is only read. No process is opened and nothing is written. Only files on a
 * local fixed drive are opened (owner, batch 4): GetDriveTypeW on the path's root decides,
 * before GetFileVersionInfoSizeExW touches the file; a UNC or device path is never opened.
 */
#include "core/file_version.h"

#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>

#include <stdio.h>
#include <string.h>

#include "core/startup_parts.h"

#define WP_FIXED_SIGNATURE 0xFEEF04BDu

_Static_assert(FV_DRIVE_UNKNOWN == DRIVE_UNKNOWN && FV_DRIVE_NO_ROOT_DIR == DRIVE_NO_ROOT_DIR &&
               FV_DRIVE_REMOVABLE == DRIVE_REMOVABLE && FV_DRIVE_FIXED == DRIVE_FIXED &&
               FV_DRIVE_REMOTE == DRIVE_REMOTE && FV_DRIVE_CDROM == DRIVE_CDROM && FV_DRIVE_RAMDISK == DRIVE_RAMDISK,
               "drive types as in file_version.h");
_Static_assert(FV_ERROR_NO_RESOURCE_SECTION == ERROR_RESOURCE_DATA_NOT_FOUND &&
               FV_ERROR_NO_VERSION_TYPE == ERROR_RESOURCE_TYPE_NOT_FOUND &&
               FV_ERROR_NO_VERSION_NAME == ERROR_RESOURCE_NAME_NOT_FOUND, "errors as in file_version.h");

/* Replace a leading %VAR% from a fixed list with its known folder, never with this process's
 * environment (DESIGN.md section 7). False if the path is not absolute after that. */
static bool resolve(const char *exe, wchar_t *out, size_t cap)
{
    static const struct { const char *var; const KNOWNFOLDERID *id; } vars[] = {
        {"%programfiles%", &FOLDERID_ProgramFiles}, {"%programfiles(x86)%", &FOLDERID_ProgramFilesX86},
        {"%programw6432%", &FOLDERID_ProgramFiles}, {"%systemroot%", &FOLDERID_Windows},
        {"%windir%", &FOLDERID_Windows},            {"%localappdata%", &FOLDERID_LocalAppData},
        {"%appdata%", &FOLDERID_RoamingAppData},    {"%userprofile%", &FOLDERID_Profile},
        {"%programdata%", &FOLDERID_ProgramData},
    };
    wchar_t rest[MAX_PATH * 2];
    size_t i;
    const char *tail = exe;
    PWSTR base = NULL;
    for (i = 0; i < sizeof vars / sizeof vars[0] && base == NULL; i++) {
        size_t n = strlen(vars[i].var);
        if (_strnicmp(exe, vars[i].var, n) == 0) {
            if (FAILED(SHGetKnownFolderPath(vars[i].id, 0, NULL, &base))) {
                return false;
            }
            tail = exe + n;
        }
    }
    if (MultiByteToWideChar(CP_UTF8, 0, tail, -1, rest, (int)(sizeof rest / sizeof rest[0])) <= 0) {
        if (base != NULL) CoTaskMemFree(base);
        return false;
    }
    (void)_snwprintf_s(out, cap, _TRUNCATE, L"%ls%ls", base != NULL ? base : L"", rest);
    if (base != NULL) CoTaskMemFree(base);
    return wcschr(out, L'%') == NULL && ((out[0] != 0 && out[1] == L':') || (out[0] == L'\\' && out[1] == L'\\'));
}

/* One StringFileInfo value, cleaned; NULL when absent (or out of memory: the caller's arena
 * then fails on its next allocation anyway). */
static const char *version_string(arena *a, const BYTE *buf, WORD lang, WORD cp, const wchar_t *field, size_t max)
{
    wchar_t key[64];
    wchar_t *value = NULL;
    UINT len = 0;
    (void)_snwprintf_s(key, sizeof key / sizeof key[0], _TRUNCATE, L"\\StringFileInfo\\%04x%04x\\%ls", lang, cp, field);
    if (!VerQueryValueW(buf, key, (LPVOID *)&value, &len) || value == NULL || len == 0) {
        return NULL;
    }
    return startup_clean_w(a, value, max);
}

/* Fill each string still NULL from the table for (lang, cp). */
static void strings_for(arena *a, const BYTE *buf, WORD lang, WORD cp, file_version *out)
{
    if (out->description == NULL) out->description = version_string(a, buf, lang, cp, L"FileDescription", FV_NAME_MAX);
    if (out->company == NULL) out->company = version_string(a, buf, lang, cp, L"CompanyName", FV_NAME_MAX);
    if (out->product_name == NULL) out->product_name = version_string(a, buf, lang, cp, L"ProductName", FV_NAME_MAX);
    if (out->file_version == NULL) out->file_version = version_string(a, buf, lang, cp, L"FileVersion", FV_TEXT_MAX);
    if (out->product_version == NULL) {
        out->product_version = version_string(a, buf, lang, cp, L"ProductVersion", FV_TEXT_MAX);
    }
}

wp_status file_version_read(arena *a, const char *exe, file_version *out)
{
    wchar_t path[MAX_PATH * 2];
    DWORD handle = 0, size;
    BYTE *buf;
    struct { WORD lang, cp; } *tr = NULL;
    UINT trlen = 0, flen = 0;
    VS_FIXEDFILEINFO *fixed = NULL;
    wchar_t root[4];

    memset(out, 0, sizeof *out);
    if (exe == NULL || exe[0] == '\0' || !resolve(exe, path, sizeof path / sizeof path[0])) {
        return WP_OK; /* relative or unknown variable: not tried */
    }
    /* Local fixed drives only. GetDriveTypeW reads the volume's type; it does not open the
     * file, and for a UNC path it is not even called. */
    out->where = fv_classify(path, fv_drive_root(path, root) ? (uint32_t)GetDriveTypeW(root) : FV_DRIVE_UNKNOWN);
    if (out->where != FV_LOCAL_FIXED) {
        out->skipped = true;
        return WP_OK;
    }
    out->tried = true;
    size = GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL, path, &handle);
    if (size == 0) {
        out->error = (uint32_t)GetLastError();
        return WP_OK;
    }
    buf = arena_alloc(a, size);
    if (buf == NULL) {
        return WP_ERR_NOMEM;
    }
    if (!GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL, path, 0, size, buf)) {
        out->error = (uint32_t)GetLastError();
        return WP_OK;
    }
    /* The fixed part: checked by size and signature before any field is used. */
    if (VerQueryValueW(buf, L"\\", (LPVOID *)&fixed, &flen) && fixed != NULL && flen >= sizeof *fixed &&
        fixed->dwSignature == WP_FIXED_SIGNATURE) {
        out->fixed = true;
        out->file_parts[0] = HIWORD(fixed->dwFileVersionMS);
        out->file_parts[1] = LOWORD(fixed->dwFileVersionMS);
        out->file_parts[2] = HIWORD(fixed->dwFileVersionLS);
        out->file_parts[3] = LOWORD(fixed->dwFileVersionLS);
        out->product_parts[0] = HIWORD(fixed->dwProductVersionMS);
        out->product_parts[1] = LOWORD(fixed->dwProductVersionMS);
        out->product_parts[2] = HIWORD(fixed->dwProductVersionLS);
        out->product_parts[3] = LOWORD(fixed->dwProductVersionLS);
    }
    if (VerQueryValueW(buf, L"\\VarFileInfo\\Translation", (LPVOID *)&tr, &trlen) && tr != NULL && trlen >= sizeof *tr) {
        strings_for(a, buf, tr->lang, tr->cp, out);
    }
    /* Then the common US English, Unicode table for anything still missing (Phase 5 read it
     * when FileDescription was missing; now per string). */
    strings_for(a, buf, 0x0409, 0x04B0, out);
    return WP_OK;
}

void startup_version_info(arena *a, const char *exe, const char **description, const char **company, uint32_t *error)
{
    file_version v;
    *description = *company = NULL;
    *error = 0;
    if (file_version_read(a, exe, &v) != WP_OK) {
        *error = ERROR_OUTOFMEMORY;
        return;
    }
    *description = v.description;
    *company = v.company;
    *error = v.error;
}
