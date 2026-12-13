/*
 * file_version.c - the pure parts of file_version.h: where a path lives (fv_classify), and
 * what a tool says about one read (fv_outcome_of, fv_reason). No Windows calls, so
 * test_file_version covers them on any machine, network paths included, without a network.
 *
 * C note: wchar_t is the C type for one wide character; L"..." is a wide string literal. On
 * Windows a wchar_t is one UTF-16 unit, as in every W API; the tests run the same logic on
 * Linux, where it is wider, which does not matter for the ASCII characters compared here.
 */
#include "core/file_version.h"

#include <stdio.h>

static bool is_letter(wchar_t c)
{
    return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
}

static bool is_sep(wchar_t c)
{
    return c == L'\\' || c == L'/';
}

/* "C:\..." -> the drive letter; "\\?\C:\..." too. 0 when there is none. */
static wchar_t drive_letter(const wchar_t *p)
{
    if (p == NULL) {
        return 0;
    }
    if (is_sep(p[0]) && is_sep(p[1]) && p[2] == L'?' && is_sep(p[3])) {
        p += 4; /* \\?\C:\... */
    }
    return is_letter(p[0]) && p[1] == L':' && is_sep(p[2]) ? p[0] : 0;
}

bool fv_drive_root(const wchar_t *path, wchar_t root[4])
{
    wchar_t d = drive_letter(path);
    if (d == 0) {
        return false;
    }
    root[0] = d;
    root[1] = L':';
    root[2] = L'\\';
    root[3] = 0;
    return true;
}

fv_where fv_classify(const wchar_t *path, uint32_t drive_type)
{
    if (path == NULL) {
        return FV_UNKNOWN_DRIVE;
    }
    if (drive_letter(path) == 0) {
        if (is_sep(path[0]) && is_sep(path[1])) {
            /* \\?\UNC\server\share and \\server\share are network paths; \\.\ and other \\?\
             * forms name a device or a volume, not a drive letter. */
            if (path[2] == L'?' && is_sep(path[3])) {
                const wchar_t *r = path + 4;
                return (r[0] == L'U' || r[0] == L'u') && (r[1] == L'N' || r[1] == L'n') &&
                               (r[2] == L'C' || r[2] == L'c') && is_sep(r[3])
                           ? FV_UNC
                           : FV_DEVICE_PATH;
            }
            return path[2] == L'.' && is_sep(path[3]) ? FV_DEVICE_PATH : FV_UNC;
        }
        return FV_UNKNOWN_DRIVE; /* relative: the callers never get here (resolve refuses it) */
    }
    switch (drive_type) {
    case FV_DRIVE_FIXED: return FV_LOCAL_FIXED;
    case FV_DRIVE_REMOTE: return FV_REMOTE_DRIVE;
    case FV_DRIVE_REMOVABLE: return FV_REMOVABLE;
    case FV_DRIVE_CDROM: return FV_CDROM;
    case FV_DRIVE_RAMDISK: return FV_RAMDISK;
    default: return FV_UNKNOWN_DRIVE;
    }
}

const char *fv_where_name(fv_where w)
{
    switch (w) {
    case FV_LOCAL_FIXED: return "local fixed drive";
    case FV_UNC: return "network path";
    case FV_DEVICE_PATH: return "device path";
    case FV_REMOTE_DRIVE: return "mapped network drive";
    case FV_REMOVABLE: return "removable drive";
    case FV_CDROM: return "CD/DVD drive";
    case FV_RAMDISK: return "RAM disk";
    default: return "drive of unknown type";
    }
}

fv_outcome fv_outcome_of(const file_version *v)
{
    if (v->skipped) {
        return FV_SKIPPED;
    }
    if (!v->tried) {
        return FV_NO_PATH;
    }
    if (v->error == FV_ERROR_NO_RESOURCE_SECTION || v->error == FV_ERROR_NO_VERSION_TYPE ||
        v->error == FV_ERROR_NO_VERSION_NAME) {
        return FV_NO_INFO;
    }
    return v->error != 0 ? FV_UNREADABLE : FV_READ;
}

void fv_reason(const file_version *v, char *buf, size_t cap)
{
    switch (fv_outcome_of(v)) {
    case FV_SKIPPED:
        (void)snprintf(buf, cap, "version not read: the program is not on a local fixed drive (%s), so its file was not opened",
                       fv_where_name(v->where));
        break;
    case FV_NO_PATH:
        (void)snprintf(buf, cap, "%s", "version not read: no known program path");
        break;
    case FV_UNREADABLE:
        (void)snprintf(buf, cap, "version not read: the program's file could not be read (Win32 error %u)", (unsigned)v->error);
        break;
    default:
        (void)snprintf(buf, cap, "%s", "");
        break;
    }
}
