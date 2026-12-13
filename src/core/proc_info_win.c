/*
 * proc_info_win.c - proc_info.h with Win32. Sources (Microsoft Learn, read 2026-11-27):
 * QueryFullProcessImageNameW, GetPackageFullName, GetPriorityClass, GetProcessAffinityMask,
 * GetProcessInformation(ProcessPowerThrottling), GetProcessTimes, GetMappedFileNameW,
 * NtQueryInformationThread. COLLECTOR_NOTES section 7 has the access rights each needs.
 */
#include "core/proc_info.h"

#include <windows.h>
#include <appmodel.h>
#include <psapi.h>

#include <string.h>

#include "core/text.h"

/* ThreadQuerySetWin32StartAddress: documented on the NtQueryInformationThread page, which
 * gives no number. 9 is its value in the kernel's public symbols; the --dump access probe
 * checks it against the server's own threads (COLLECTOR_NOTES section 7). */
#define WP_THREAD_QUERY_SET_WIN32_START_ADDRESS 9

_Static_assert(PI_THREAD_QUERY_LIMITED_INFORMATION == THREAD_QUERY_LIMITED_INFORMATION, "thread right");
_Static_assert(PI_THREAD_QUERY_INFORMATION == THREAD_QUERY_INFORMATION, "thread right");
_Static_assert(NORMAL_PRIORITY_CLASS == 0x20 && IDLE_PRIORITY_CLASS == 0x40 && HIGH_PRIORITY_CLASS == 0x80 &&
               REALTIME_PRIORITY_CLASS == 0x100 && BELOW_NORMAL_PRIORITY_CLASS == 0x4000 &&
               ABOVE_NORMAL_PRIORITY_CLASS == 0x8000, "priority classes as in proc_info.c");

/* UTF-16 -> cleaned UTF-8 in the arena (paths keep their spaces). NULL if out of memory. With
 * `raw_out`, the UTF-8 before cleaning and the cut too (Phase 12a, for the masks of image_path). */
static char *to_utf8(arena *a, const wchar_t *w, size_t max_chars, unsigned flags, char **raw_out)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *raw, *out;
    size_t len, cap;
    if (n <= 0) {
        n = 1;
    }
    raw = arena_alloc(a, (size_t)n);
    if (raw == NULL) {
        return NULL;
    }
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, raw, n, NULL, NULL) <= 0) {
        raw[0] = '\0';
    }
    len = strlen(raw);
    if (raw_out != NULL) *raw_out = raw;
    cap = max_chars * 4u + 1u;
    out = arena_alloc(a, cap);
    if (out == NULL) {
        return NULL;
    }
    (void)text_clean(out, cap, raw, len, max_chars, flags);
    return out;
}

static uint64_t ft_u64(FILETIME f)
{
    return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

static wp_status read_image(arena *a, HANDLE h, proc_info *out)
{
    wchar_t small[MAX_PATH * 2];
    DWORD size = (DWORD)(sizeof small / sizeof small[0]); /* in characters (documented) */
    wchar_t *buf = small;
    if (!QueryFullProcessImageNameW(h, 0, buf, &size)) {
        DWORD err = GetLastError();
        if (err != ERROR_INSUFFICIENT_BUFFER) {
            out->image.error = err;
            return WP_OK;
        }
        size = 32768u; /* the longest Win32 path */
        buf = arena_alloc(a, size * sizeof buf[0]);
        if (buf == NULL) {
            return WP_ERR_NOMEM;
        }
        if (!QueryFullProcessImageNameW(h, 0, buf, &size)) {
            out->image.error = GetLastError();
            return WP_OK;
        }
    }
    out->image_path = to_utf8(a, buf, PI_PATH_MAX_CHARS, TEXT_KEEP_SPACES, &out->image_path_raw);
    if (out->image_path == NULL) {
        return WP_ERR_NOMEM;
    }
    out->image.ok = true;
    return WP_OK;
}

static wp_status read_package(arena *a, HANDLE h, proc_info *out)
{
    wchar_t name[PI_PACKAGE_MAX_CHARS + 1u];
    UINT32 len = (UINT32)(sizeof name / sizeof name[0]); /* characters, including the zero */
    LONG rc = GetPackageFullName(h, &len, name);
    if (rc == APPMODEL_ERROR_NO_PACKAGE) {
        out->package.ok = true;   /* "The process has no package identity": a normal answer */
        out->packaged = false;
        return WP_OK;
    }
    if (rc != ERROR_SUCCESS) {
        out->package.error = (uint32_t)rc;
        return WP_OK;
    }
    out->package_full_name = to_utf8(a, name, PI_PACKAGE_MAX_CHARS, 0u, NULL);
    if (out->package_full_name == NULL) {
        return WP_ERR_NOMEM;
    }
    out->package.ok = true;
    out->packaged = true;
    return WP_OK;
}

wp_status proc_info_read(arena *a, uint32_t pid, uint64_t expected_create_100ns, proc_info *out)
{
    HANDLE h;
    FILETIME created, exited, kernel, user;
    DWORD_PTR mask = 0, sys_mask = 0;
    PROCESS_POWER_THROTTLING_STATE power;
    DWORD prio;
    wp_status st;

    memset(out, 0, sizeof *out);
    memset(&created, 0, sizeof created);
    /* The one right requested by default (DESIGN.md section 7). */
    h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h == NULL) {
        out->open_error = GetLastError();
        if (out->open_error == 0) {
            out->open_error = ERROR_ACCESS_DENIED;
        }
        return WP_OK;
    }
    /* Same process? A pid can be reused between the snapshot and this call. */
    out->same_process = true;
    if (expected_create_100ns != 0) {
        out->same_process = GetProcessTimes(h, &created, &exited, &kernel, &user) &&
                            ft_u64(created) == expected_create_100ns;
        if (!out->same_process) {
            CloseHandle(h);
            return WP_OK;
        }
    }
    if ((st = read_image(a, h, out)) != WP_OK || (st = read_package(a, h, out)) != WP_OK) {
        CloseHandle(h);
        return st;
    }
    prio = GetPriorityClass(h); /* 0 on failure (documented) */
    if (prio != 0) {
        out->priority.ok = true;
        out->priority_class = prio;
    } else {
        out->priority.error = GetLastError();
    }
    if (GetProcessAffinityMask(h, &mask, &sys_mask)) {
        out->affinity.ok = true;
        out->affinity_mask = (uint64_t)mask;
        out->system_affinity_mask = (uint64_t)sys_mask;
    } else {
        out->affinity.error = GetLastError();
    }
    memset(&power, 0, sizeof power);
    power.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    if (GetProcessInformation(h, ProcessPowerThrottling, &power, sizeof power)) {
        out->power.ok = true;
        out->power_version = power.Version;
        out->power_control_mask = power.ControlMask;
        out->power_state_mask = power.StateMask;
    } else {
        out->power.error = GetLastError();
    }
    CloseHandle(h);
    return WP_OK;
}

/* ---- thread start modules (opt-in) ------------------------------------------------------ */

typedef LONG(NTAPI *query_thread_fn)(HANDLE, ULONG, PVOID, ULONG, PULONG);

static query_thread_fn query_thread_function(void)
{
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    FARPROC p = ntdll != NULL ? GetProcAddress(ntdll, "NtQueryInformationThread") : NULL;
    /* "This function has no associated import library" (documented): looked up at run time.
     * The cast goes through an integer, as in proc_snapshot_win.c. */
    return (query_thread_fn)(uintptr_t)p;
}

/* "\Device\HarddiskVolume3\Windows\System32\ntdll.dll" -> "ntdll.dll" */
static const wchar_t *file_part(const wchar_t *path)
{
    const wchar_t *last = path;
    for (; *path != L'\0'; path++) {
        if (*path == L'\\' || *path == L'/') {
            last = path + 1;
        }
    }
    return last;
}

wp_status proc_thread_modules(arena *a, uint32_t pid, uint32_t thread_access, thread_module *out,
                              size_t count)
{
    query_thread_fn query = query_thread_function();
    HANDLE process;
    DWORD open_error;
    size_t i;

    for (i = 0; i < count; i++) {
        out[i].stage = PI_STAGE_UNAVAILABLE;
        out[i].error = 0;
        out[i].module = NULL;
    }
    if (query == NULL) {
        return WP_OK;
    }
    /* The opt-in right, only for this (GetMappedFileNameW needs it; documented). */
    process = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    open_error = process == NULL ? GetLastError() : 0;
    for (i = 0; i < count; i++) {
        HANDLE t;
        PVOID start = NULL;
        LONG ns;
        wchar_t mapped[MAX_PATH * 2];
        DWORD n;

        if (process == NULL) {
            out[i].stage = PI_STAGE_OPEN_PROCESS;
            out[i].error = open_error;
            continue;
        }
        t = OpenThread(thread_access, FALSE, out[i].tid);
        if (t == NULL) {
            out[i].stage = PI_STAGE_OPEN_THREAD;
            out[i].error = GetLastError();
            continue;
        }
        ns = query(t, WP_THREAD_QUERY_SET_WIN32_START_ADDRESS, &start, (ULONG)sizeof start, NULL);
        CloseHandle(t);
        if (ns < 0) { /* !NT_SUCCESS */
            out[i].stage = PI_STAGE_START_ADDRESS;
            out[i].error = (uint32_t)ns;
            continue;
        }
        n = GetMappedFileNameW(process, start, mapped, (DWORD)(sizeof mapped / sizeof mapped[0]));
        if (n == 0) {
            out[i].stage = PI_STAGE_MAPPED_FILE;
            out[i].error = GetLastError();
            continue;
        }
        out[i].module = to_utf8(a, file_part(mapped), PI_MODULE_MAX_CHARS, 0u, NULL);
        if (out[i].module == NULL) {
            CloseHandle(process);
            return WP_ERR_NOMEM;
        }
        out[i].stage = PI_STAGE_DONE;
    }
    if (process != NULL) {
        CloseHandle(process);
    }
    return WP_OK;
}
