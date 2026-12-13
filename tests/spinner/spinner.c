/*
 * spinner.c - a test load: exactly one thread, busy 100% of the time, for a fixed time.
 *
 *   spinner.exe [seconds]      default 10, at most 600
 *
 * On a machine with N logical processors this should show up as about 100
 * cpu_pct_of_one_core and about 100 / N cpu_pct_total (docs/TOOLS.md, Conventions).
 * It exits on its own, so a failed test can never leave it running for long.
 *
 * It raises itself to high priority. On a small machine (CI runners have 2 logical
 * processors) ordinary background work - antivirus scanning freshly built files, the
 * runner agent - would otherwise take part of "its" core, and the test would measure
 * contention instead of the collector. Observed in CI on 2026-11-26: 78.69% of one core
 * at normal priority. The load is still exactly one thread.
 *
 *   spinner.exe suspended-child [seconds]
 *
 * Test helper for the "suspended" flag (COLLECTOR_NOTES section 8): starts a second copy of
 * itself with CREATE_SUSPENDED, prints "child <pid>" on stdout, waits `seconds` (default
 * 10, at most 600) and then ends the child. The child never runs a single instruction of
 * its own, so all its threads are suspended for the whole time.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>

static int suspended_child(unsigned long seconds)
{
    wchar_t self[MAX_PATH];
    wchar_t cmd[MAX_PATH + 16];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD n = GetModuleFileNameW(NULL, self, MAX_PATH);

    if (n == 0 || n >= MAX_PATH) {
        return 2;
    }
    (void)_snwprintf_s(cmd, sizeof cmd / sizeof cmd[0], _TRUNCATE, L"\"%ls\" 1", self);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessW(self, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
        return 3;
    }
    (void)printf("child %lu\n", (unsigned long)pi.dwProcessId);
    (void)fflush(stdout);
    Sleep(seconds * 1000u);
    (void)TerminateProcess(pi.hProcess, 0);
    (void)WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

int main(int argc, char **argv)
{
    unsigned long seconds;
    if (argc > 1 && strcmp(argv[1], "suspended-child") == 0) {
        seconds = argc > 2 ? strtoul(argv[2], NULL, 10) : 10ul;
        return suspended_child(seconds == 0 || seconds > 600 ? 10ul : seconds);
    }
    seconds = argc > 1 ? strtoul(argv[1], NULL, 10) : 10ul;
    ULONGLONG end;
    /* `volatile` tells the compiler this variable may be watched from outside, so it must
     * really update it every time; without it the optimiser could delete the whole loop. */
    volatile unsigned long long counter = 0;

    if (seconds == 0 || seconds > 600) {
        seconds = 10;
    }
    /* Best effort: if Windows refuses, the spinner still runs at normal priority. */
    (void)SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    end = GetTickCount64() + (ULONGLONG)seconds * 1000u;
    while (GetTickCount64() < end) {
        unsigned i;
        for (i = 0; i < 1000000u; i++) {
            counter = counter + 1u;
        }
    }
    return counter == 0 ? 1 : 0;
}
