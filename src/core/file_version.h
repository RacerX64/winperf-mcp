/*
 * file_version.h - a program's version resource (Phase 9, item 4; file_version_win.c):
 * the binary VS_FIXEDFILEINFO (four 16-bit parts each for the file and the product version)
 * and the StringFileInfo texts (FileVersion, ProductVersion, ProductName, FileDescription,
 * CompanyName). Everything here is self-reported by the file's maker.
 *
 * Moved out of startup_win.c, where it read FileDescription and CompanyName for
 * startup_items and services_overview since Phase 5 (startup_version_info is now a wrapper).
 *
 * Only files on a local fixed drive are opened (owner, batch 4, 2026-12-03): a UNC path, a
 * mapped network drive, removable media, a CD/DVD or a RAM disk is skipped before any file is
 * touched (fv_classify, pure; the drive type comes from GetDriveTypeW). This holds for every
 * reader of version resources, company and description included.
 */
#ifndef WP_CORE_FILE_VERSION_H
#define WP_CORE_FILE_VERSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

/* Where a resolved path lives; only FV_LOCAL_FIXED is read. */
typedef enum fv_where {
    FV_LOCAL_FIXED = 0,       /* a drive letter whose type is DRIVE_FIXED */
    FV_UNC,                   /* \\server\share\... or \\?\UNC\... */
    FV_DEVICE_PATH,           /* \\.\... or another \\?\ form that names no drive letter */
    FV_REMOTE_DRIVE,          /* a mapped network drive (DRIVE_REMOTE) */
    FV_REMOVABLE,             /* DRIVE_REMOVABLE */
    FV_CDROM,                 /* DRIVE_CDROM */
    FV_RAMDISK,               /* DRIVE_RAMDISK */
    FV_UNKNOWN_DRIVE          /* DRIVE_UNKNOWN, DRIVE_NO_ROOT_DIR, or anything else */
} fv_where;

/* GetDriveTypeW's values (checked against winbase.h in file_version_win.c). */
#define FV_DRIVE_UNKNOWN 0u
#define FV_DRIVE_NO_ROOT_DIR 1u
#define FV_DRIVE_REMOVABLE 2u
#define FV_DRIVE_FIXED 3u
#define FV_DRIVE_REMOTE 4u
#define FV_DRIVE_CDROM 5u
#define FV_DRIVE_RAMDISK 6u

/* Windows errors that mean "this file has no version information" (a complete answer). */
#define FV_ERROR_NO_RESOURCE_SECTION 1812u /* ERROR_RESOURCE_DATA_NOT_FOUND */
#define FV_ERROR_NO_VERSION_TYPE 1813u     /* ERROR_RESOURCE_TYPE_NOT_FOUND */
#define FV_ERROR_NO_VERSION_NAME 1814u     /* ERROR_RESOURCE_NAME_NOT_FOUND */

#define FV_TEXT_MAX 64u    /* characters of FileVersion / ProductVersion text */
#define FV_NAME_MAX 128u   /* characters of ProductName, FileDescription, CompanyName */

typedef struct file_version {
    bool tried;               /* the file was opened (false: no usable path, or skipped) */
    bool skipped;             /* a usable path, not on a local fixed drive: never opened */
    fv_where where;           /* why it was skipped (FV_LOCAL_FIXED when tried) */
    uint32_t error;           /* the Win32 error of the read; 0 when the resource was read */
    bool fixed;               /* VS_FIXEDFILEINFO present, with its signature 0xFEEF04BD */
    uint16_t file_parts[4];   /* major, minor, build, revision (fixed only) */
    uint16_t product_parts[4];
    /* StringFileInfo, cleaned UTF-8; NULL when absent */
    const char *file_version, *product_version, *product_name, *description, *company;
} file_version;

/*
 * Read the version resource of `exe` (UTF-8; a leading %ProgramFiles% and the like is
 * replaced by its known folder, never read from the environment). Returns WP_ERR_NOMEM only;
 * every other outcome is recorded in `out`.
 */
wp_status file_version_read(arena *a, const char *exe, file_version *out);

/* ---- pure (file_version.c) ---- */

/* The drive root of `path` ("C:\" for "C:\x", and for "\\?\C:\x"), in `root` (room for 4
 * wide characters); false when the path names no drive letter. */
bool fv_drive_root(const wchar_t *path, wchar_t root[4]);

/* Where `path` lives, given GetDriveTypeW of its root (ignored when it has none). */
fv_where fv_classify(const wchar_t *path, uint32_t drive_type);

/* "network path", "mapped network drive", ...: the end of the skip reason. */
const char *fv_where_name(fv_where w);

/* What a tool reports for one read. */
typedef enum fv_outcome {
    FV_READ,          /* the fields as read (any of them may still be null) */
    FV_NO_INFO,       /* the file has no version information: nulls, no degraded[] entry */
    FV_NO_PATH,       /* no known program path: nulls, a degraded[] entry */
    FV_SKIPPED,       /* not on a local fixed drive: nulls, a degraded[] entry */
    FV_UNREADABLE     /* opened, refused or failed: nulls, a degraded[] entry with the error */
} fv_outcome;

fv_outcome fv_outcome_of(const file_version *v);

/* The degraded[] reason for FV_NO_PATH, FV_SKIPPED or FV_UNREADABLE (never names the field). */
void fv_reason(const file_version *v, char *buf, size_t cap);

#endif
