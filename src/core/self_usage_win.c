/*
 * self_usage_win.c - self_usage.h (Phase 9 item 3). GetProcessMemoryInfo,
 * GetProcessHandleCount and Toolhelp snapshots of our own threads and modules (Microsoft
 * Learn: CreateToolhelp32Snapshot, Thread32First/Next, Module32FirstW/NextW).
 */
#include "core/self_usage.h"

#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <string.h>

bool self_usage_read(self_usage *out)
{
    PROCESS_MEMORY_COUNTERS_EX pmc;
    DWORD pid = GetCurrentProcessId(), handles = 0;
    HANDLE snap;
    bool ok = true;

    memset(out, 0, sizeof *out);
    memset(&pmc, 0, sizeof pmc);
    pmc.cb = sizeof pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof pmc)) {
        out->private_bytes = (uint64_t)pmc.PrivateUsage;
        out->working_set = (uint64_t)pmc.WorkingSetSize;
    } else {
        ok = false;
    }
    if (GetProcessHandleCount(GetCurrentProcess(), &handles)) {
        out->handles = (uint32_t)handles;
    } else {
        ok = false;
    }
    /* TH32CS_SNAPTHREAD lists every thread on the system; we count ours. */
    snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        THREADENTRY32 te;
        te.dwSize = sizeof te;
        if (Thread32First(snap, &te)) {
            do {
                if (te.th32OwnerProcessID == pid) out->threads++;
                te.dwSize = sizeof te;
            } while (Thread32Next(snap, &te));
        }
        CloseHandle(snap);
    } else {
        ok = false;
    }
    out->modules = (uint32_t)self_modules(NULL, 0);
    return ok;
}

size_t self_modules(char (*names)[SELF_MODULE_NAME_MAX], size_t max)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0); /* 0: this process */
    MODULEENTRY32W me;
    size_t n = 0;
    if (snap == INVALID_HANDLE_VALUE) return 0;
    me.dwSize = sizeof me;
    if (Module32FirstW(snap, &me)) {
        do {
            if (names != NULL && n < max) {
                if (WideCharToMultiByte(CP_UTF8, 0, me.szModule, -1, names[n], (int)SELF_MODULE_NAME_MAX, NULL, NULL) <= 0) {
                    names[n][0] = '\0';
                }
                names[n][SELF_MODULE_NAME_MAX - 1u] = '\0';
            }
            n++;
            me.dwSize = sizeof me;
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return names != NULL && n > max ? max : n;
}

void self_sleep_ms(uint32_t ms)
{
    Sleep(ms);
}
