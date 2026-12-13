/*
 * marker_dll.c - a DLL that announces it was loaded as code (Phase 9, item 4). When Windows
 * runs its DllMain for DLL_PROCESS_ATTACH, it creates the file
 * %TEMP%\winperf-versionprobe-<pid>.marker. It has no version resource on purpose, so it is
 * also "a file with no version resource". test_file_version_win reads its version with
 * file_version_read and checks that no marker appears (the file was opened as data, its code
 * never ran), then loads it with LoadLibraryW as the positive control (the marker appears).
 *
 * C note: a DLL's DllMain is the function Windows calls when it loads the DLL as code; it is
 * not called for files mapped only as data or as an image resource.
 */
#include <windows.h>

#include <stdio.h>

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)instance;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        wchar_t dir[MAX_PATH], path[MAX_PATH + 64];
        DWORD n = GetTempPathW(MAX_PATH, dir);
        if (n > 0 && n < MAX_PATH) {
            HANDLE h;
            (void)swprintf_s(path, sizeof path / sizeof path[0], L"%lswinperf-versionprobe-%lu.marker", dir,
                             (unsigned long)GetCurrentProcessId());
            h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                CloseHandle(h);
            }
        }
    }
    return TRUE;
}
