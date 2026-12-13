/*
 * volumes_win.c - volumes_read (volumes.h). Sources (Microsoft Learn, read 2026-11-27):
 * GetLogicalDriveStringsW, GetDriveTypeW, GetVolumeInformationW, GetDiskFreeSpaceExW,
 * SetThreadErrorMode. COLLECTOR_NOTES section 9.
 */
#include <string.h>
#include <windows.h>

#include "core/text.h"
#include "core/volumes.h"

/* Wide -> cleaned UTF-8 in the arena (core/text.h rules). */
static char *to_utf8(arena *a, const wchar_t *w, size_t max_chars)
{
    char raw[(MAX_PATH + 1) * 3 + 1];
    char *out;
    size_t cap = max_chars * 4u + 1u;
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, raw, (int)sizeof raw, NULL, NULL) <= 0) {
        raw[0] = '\0';
    }
    out = arena_alloc(a, cap);
    if (out != NULL) {
        (void)text_clean(out, cap, raw, strlen(raw), max_chars, TEXT_KEEP_SPACES);
    }
    return out;
}

static wp_status read_one(arena *a, const wchar_t *root, volume_info *v)
{
    wchar_t label[MAX_PATH + 1];
    wchar_t fs[MAX_PATH + 1];
    ULARGE_INTEGER to_caller, total, total_free;

    /* "C:\" is ASCII by construction (a drive letter, a colon, a backslash). */
    v->root[0] = (char)root[0];
    v->root[1] = ':';
    v->root[2] = '\\';
    v->root[3] = '\0';
    label[0] = L'\0';
    fs[0] = L'\0';
    if (GetVolumeInformationW(root, label, MAX_PATH + 1, NULL, NULL, NULL, fs, MAX_PATH + 1)) {
        label[MAX_PATH] = L'\0';
        fs[MAX_PATH] = L'\0';
        v->label = to_utf8(a, label, VOL_LABEL_MAX_CHARS);
        v->file_system = to_utf8(a, fs, VOL_FS_MAX_CHARS);
        if (v->label == NULL || v->file_system == NULL) {
            return WP_ERR_NOMEM;
        }
        v->info_ok = true;
    } else {
        v->info_error = GetLastError();
    }
    /* "Free bytes available to the user associated with the calling thread": with
     * quotas this can be less than the disk's free space, and it is what "disk full"
     * means for the user. */
    if (GetDiskFreeSpaceExW(root, &to_caller, &total, &total_free)) {
        v->space_ok = true;
        v->total_bytes = total.QuadPart;
        v->free_bytes = to_caller.QuadPart;
    } else {
        v->space_error = GetLastError();
    }
    return WP_OK;
}

wp_status volumes_read(arena *a, volume_list *out)
{
    wchar_t drives[VOL_MAX * 4u + 2u]; /* "C:\<NUL>" per letter, then one more NUL */
    DWORD n, old_mode = 0;
    BOOL mode_set;
    const wchar_t *p;
    wp_status st = WP_OK;

    memset(out, 0, sizeof *out);
    n = GetLogicalDriveStringsW((DWORD)(sizeof drives / sizeof drives[0]), drives);
    if (n == 0 || n >= sizeof drives / sizeof drives[0]) {
        /* 0: failed. Larger: "the buffer size required", impossible with 26 letters. */
        out->list_error = n == 0 ? GetLastError() : ERROR_INSUFFICIENT_BUFFER;
        return WP_OK;
    }
    drives[n] = L'\0';
    drives[n + 1u] = L'\0';
    /* No "insert a disk" message box from this thread, whatever the process mode is;
     * the previous mode is restored afterwards. */
    mode_set = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &old_mode);
    for (p = drives; *p != L'\0' && out->count < VOL_MAX && st == WP_OK; p += wcslen(p) + 1u) {
        if (wcslen(p) != 3u || GetDriveTypeW(p) != DRIVE_FIXED) {
            continue;
        }
        st = read_one(a, p, &out->items[out->count++]);
    }
    if (mode_set) {
        (void)SetThreadErrorMode(old_mode, NULL);
    }
    return st;
}
