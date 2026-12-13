/*
 * platform_win.c - Win32 implementation of platform.h.
 *
 * Wide strings: most Win32 functions come in two flavours, e.g. CreateFileA and
 * CreateFileW. The "A" versions take text in the machine's legacy code page and can lose
 * characters; the "W" ("wide") versions take UTF-16, stored in `wchar_t` (16 bits on
 * Windows) and written as L"text". We always call the W versions, and convert to and from
 * UTF-8 (what JSON and MCP use) at the edges with MultiByteToWideChar/WideCharToMultiByte.
 */
#include "core/platform.h"

#include "core/mem.h"

#include <windows.h>
#include <psapi.h> /* GetProcessMemoryInfo */

#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <stdlib.h>
#include <string.h>

void platform_harden_dll_search(void)
{
    /* Microsoft Learn, SetDefaultDllDirectories: the process-wide default for later loads;
     * it cannot be undone. Explicit LoadLibraryEx flags (NVML's) still apply. */
    (void)SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
}

void platform_init_stdio(void)
{
    /* The C runtime opens stdin/stdout in "text mode", which rewrites "\n" as "\r\n" on
     * output and can treat Ctrl-Z (0x1A) as end of file on input. Binary mode turns both
     * off. We write via WriteFile anyway, but this protects against any stray CRT use. */
    (void)_setmode(_fileno(stdin), _O_BINARY);
    (void)_setmode(_fileno(stdout), _O_BINARY);
}

wp_status platform_read_stdin(char *buf, size_t cap, size_t *got)
{
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD want = cap > 0x40000000u ? 0x40000000u : (DWORD)cap;
    DWORD n = 0;

    *got = 0;
    if (h == NULL || h == INVALID_HANDLE_VALUE) {
        return WP_OK; /* no stdin at all: behave like end of input */
    }
    if (!ReadFile(h, buf, want, &n, NULL)) {
        DWORD err = GetLastError();
        if (err == ERROR_BROKEN_PIPE || err == ERROR_HANDLE_EOF) {
            return WP_OK; /* the client closed its end: normal shutdown */
        }
        return WP_ERR_IO;
    }
    *got = n;
    return WP_OK;
}

size_t platform_stdin_pending(void)
{
    /* PeekNamedPipe (Microsoft Learn, read 2026-11-27): works on the read end of an
     * anonymous pipe, which is what a client gives us as stdin; NULL buffer = read
     * nothing; in a single-threaded program it "always returns immediately". A console
     * or a file is not a pipe: the call fails and we report 0. */
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD avail = 0;
    if (h == NULL || h == INVALID_HANDLE_VALUE || !PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL)) {
        return 0;
    }
    return (size_t)avail;
}

static wp_status write_all(HANDLE h, const char *data, size_t len)
{
    if (h == NULL || h == INVALID_HANDLE_VALUE) {
        return WP_ERR_IO;
    }
    while (len > 0) {
        DWORD chunk = len > 0x40000000u ? 0x40000000u : (DWORD)len;
        DWORD written = 0;
        if (!WriteFile(h, data, chunk, &written, NULL) || written == 0) {
            return WP_ERR_IO;
        }
        data += written;
        len -= written;
    }
    return WP_OK;
}

wp_status platform_write_stdout(const char *data, size_t len)
{
    /* WriteFile on a pipe is unbuffered, so there is nothing to flush. */
    return write_all(GetStdHandle(STD_OUTPUT_HANDLE), data, len);
}

void platform_write_stderr(const char *data, size_t len)
{
    (void)write_all(GetStdHandle(STD_ERROR_HANDLE), data, len);
}

uint32_t platform_pid(void)
{
    return (uint32_t)GetCurrentProcessId();
}

bool platform_is_elevated(void)
{
    HANDLE token = NULL;
    TOKEN_ELEVATION elevation;
    DWORD size = 0;
    bool result = false;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    /* `sizeof x` is the size of x in bytes. Win32 functions that fill a struct are told
     * how big it is so they can never write past its end. */
    if (GetTokenInformation(token, TokenElevation, &elevation, sizeof elevation, &size)) {
        result = elevation.TokenIsElevated != 0;
    }
    CloseHandle(token);
    return result;
}

void platform_utc_now_iso(char *buf, size_t cap)
{
    FILETIME ft;
    SYSTEMTIME st;

    GetSystemTimePreciseAsFileTime(&ft);
    if (!FileTimeToSystemTime(&ft, &st)) {
        (void)snprintf(buf, cap, "1970-01-01T00:00:00.000Z");
        return;
    }
    (void)snprintf(buf, cap, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                   (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
                   (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
                   (unsigned)st.wMilliseconds);
}

static uint64_t filetime_u64(const FILETIME *ft)
{
    return ((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
}

uint64_t platform_process_cpu_us(void)
{
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return 0;
    }
    /* FILETIME counts in 100-nanosecond units; divide by 10 for microseconds. */
    return (filetime_u64(&kernel) + filetime_u64(&user)) / 10u;
}

uint64_t platform_process_private_bytes(void)
{
    PROCESS_MEMORY_COUNTERS_EX pmc;
    memset(&pmc, 0, sizeof pmc);
    pmc.cb = sizeof pmc;
    /* The function's parameter is the base struct's pointer; the _EX struct begins with the
     * same fields, and `cb` tells Windows which of the two it was given. */
    if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof pmc)) {
        return 0;
    }
    return (uint64_t)pmc.PrivateUsage;
}

uint64_t platform_steady_us(void)
{
    LARGE_INTEGER now, freq;
    if (!QueryPerformanceCounter(&now) || !QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
        return 0;
    }
    /* seconds * 1e6 + the remainder, so the multiplication cannot overflow */
    return (uint64_t)(now.QuadPart / freq.QuadPart) * 1000000u +
           (uint64_t)(now.QuadPart % freq.QuadPart) * 1000000u / (uint64_t)freq.QuadPart;
}

/* UTF-8 -> a new UTF-16 string (wp_mem_calloc: free with wp_mem_free), with room for `extra`
 * more wchar_t. NULL on error. */
static wchar_t *utf8_to_wide(const char *s, size_t extra)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    wchar_t *w;
    if (n <= 0) {
        return NULL;
    }
    w = wp_mem_calloc((size_t)n + extra, sizeof(wchar_t));
    if (w == NULL) {
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) != n) {
        wp_mem_free(w);
        return NULL;
    }
    return w;
}

wp_status platform_utf8_argv(int argc, wchar_t **wargv, arena *a, char ***out)
{
    char **argv;
    int i;

    *out = NULL;
    if (argc < 0) {
        return WP_ERR_INVALID;
    }
    /* One extra slot: like the real argv, the array ends with a NULL pointer. */
    argv = arena_alloc(a, ((size_t)argc + 1u) * sizeof argv[0]);
    if (argv == NULL) {
        return WP_ERR_NOMEM;
    }
    for (i = 0; i < argc; i++) {
        /* First call: how many bytes are needed (including the terminating zero, because
         * we pass -1 as the length). WC_ERR_INVALID_CHARS makes broken UTF-16 an error
         * instead of a silent replacement character. */
        int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wargv[i], -1, NULL, 0, NULL, NULL);
        if (n <= 0) {
            return WP_ERR_INVALID;
        }
        argv[i] = arena_alloc(a, (size_t)n);
        if (argv[i] == NULL) {
            return WP_ERR_NOMEM;
        }
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wargv[i], -1, argv[i], n, NULL, NULL) != n) {
            return WP_ERR_INVALID;
        }
    }
    argv[argc] = NULL;
    *out = argv;
    return WP_OK;
}

FILE *platform_open_log(const char *utf8_path, uint64_t rotate_bytes)
{
    wchar_t *path = utf8_to_wide(utf8_path, 0);
    wchar_t *old = utf8_to_wide(utf8_path, 2); /* room to append L".1" */
    WIN32_FILE_ATTRIBUTE_DATA info;
    FILE *f = NULL;

    if (path != NULL && old != NULL) {
        if (GetFileAttributesExW(path, GetFileExInfoStandard, &info)) {
            uint64_t size = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
            if (size > rotate_bytes) {
                size_t len = wcslen(old);
                old[len] = L'.';
                old[len + 1] = L'1';
                old[len + 2] = L'\0';
                (void)MoveFileExW(path, old, MOVEFILE_REPLACE_EXISTING);
            }
        }
        /* _SH_DENYNO lets you open or tail the log while the server is running. */
        f = _wfsopen(path, L"ab", _SH_DENYNO);
    }
    wp_mem_free(path);
    wp_mem_free(old);
    return f;
}
