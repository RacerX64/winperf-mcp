/*
 * test_file_version_win.c - file_version_read on the real OS (Phase 9, item 4):
 *  - a DLL whose DllMain leaves a marker file (tests/versionprobe/marker_dll.c, path given as
 *    argv[1]): reading its version must not run its code (no marker), and it has no version
 *    resource (tried, error 1813, nothing filled). LoadLibraryW afterwards is the positive
 *    control: the marker must then appear, or the first check proved nothing;
 *  - kernel32.dll through %SystemRoot%: the fixed part and the strings are read, and the
 *    numeric major version equals the text's (the embedded manifest; owner, decision A);
 *  - a relative path and an unknown %VAR% are not tried.
 */
#include <windows.h>

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/arena.h"
#include "core/file_version.h"
#include "support/check.h"

#define WIN32_RESOURCE_TYPE_NOT_FOUND 1813u

static void marker_path(wchar_t *out, size_t cap)
{
    wchar_t dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    CHECK(n > 0 && n < MAX_PATH);
    (void)swprintf_s(out, cap, L"%lswinperf-versionprobe-%lu.marker", dir, (unsigned long)GetCurrentProcessId());
}

static bool marker_exists(const wchar_t *marker)
{
    return GetFileAttributesW(marker) != INVALID_FILE_ATTRIBUTES;
}

static void test_never_runs_code(const char *dll_utf8)
{
    arena a;
    file_version v;
    wchar_t marker[MAX_PATH + 64], dll_w[MAX_PATH * 2];
    HMODULE m;

    marker_path(marker, sizeof marker / sizeof marker[0]);
    (void)DeleteFileW(marker);
    CHECK(!marker_exists(marker));
    arena_init(&a, 1u << 20);
    CHECK(file_version_read(&a, dll_utf8, &v) == WP_OK);
    CHECK(v.tried);
    CHECK_EQ_INT(v.error, WIN32_RESOURCE_TYPE_NOT_FOUND); /* no version resource */
    CHECK(!v.fixed && v.file_version == NULL && v.product_name == NULL);
    CHECK(!marker_exists(marker)); /* the DLL was not run */
    arena_free(&a);

    /* Positive control: loading it as code runs DllMain and leaves the marker. */
    CHECK(MultiByteToWideChar(CP_UTF8, 0, dll_utf8, -1, dll_w, (int)(sizeof dll_w / sizeof dll_w[0])) > 0);
    m = LoadLibraryW(dll_w);
    CHECK(m != NULL);
    CHECK(marker_exists(marker));
    if (m != NULL) {
        FreeLibrary(m);
    }
    (void)DeleteFileW(marker);
}

static void test_system_file(void)
{
    arena a;
    file_version v;
    arena_init(&a, 1u << 20);
    CHECK(file_version_read(&a, "%SystemRoot%\\System32\\kernel32.dll", &v) == WP_OK);
    CHECK(v.tried && v.error == 0 && v.fixed);
    /* The manifest's test (owner, decision A): without it Windows gives this program 6.2 for
     * its own files. The numeric major must equal the version text's, 10 on Windows 10/11. */
    CHECK(v.file_version != NULL);
    if (v.file_version != NULL) {
        CHECK_EQ_INT(v.file_parts[0], atoi(v.file_version));
    }
    CHECK(v.file_parts[0] >= 10);
    CHECK(v.file_version != NULL && v.product_version != NULL && v.product_name != NULL && v.company != NULL);
    (void)fprintf(stderr, "kernel32.dll: parts %u.%u.%u.%u, FileVersion \"%s\", ProductVersion \"%s\", ProductName \"%s\"\n",
                  v.file_parts[0], v.file_parts[1], v.file_parts[2], v.file_parts[3],
                  v.file_version != NULL ? v.file_version : "(null)", v.product_version != NULL ? v.product_version : "(null)",
                  v.product_name != NULL ? v.product_name : "(null)");
    arena_free(&a);
}

static void test_not_tried(void)
{
    arena a;
    file_version v;
    arena_init(&a, 1u << 20);
    CHECK(file_version_read(&a, "notepad.exe", &v) == WP_OK && !v.tried && v.error == 0);
    CHECK(file_version_read(&a, "%NOSUCHVAR%\\x.exe", &v) == WP_OK && !v.tried);
    CHECK(file_version_read(&a, "", &v) == WP_OK && !v.tried);
    CHECK(file_version_read(&a, NULL, &v) == WP_OK && !v.tried);
    arena_free(&a);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    if (argc == 2) {
        test_never_runs_code(argv[1]);
    }
    test_system_file();
    test_not_tried();
    return CHECK_DONE();
}
