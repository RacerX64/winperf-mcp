/* desktop_win.c - desktop.h with user32 (GetForegroundWindow, GetWindowThreadProcessId). */
#include "core/desktop.h"

#include <windows.h>

uint32_t desktop_foreground_pid(void)
{
    HWND w = GetForegroundWindow();
    DWORD pid = 0; /* left unchanged by a failed call (documented), so 0 means "none" */
    if (w == NULL) {
        return 0;
    }
    if (GetWindowThreadProcessId(w, &pid) == 0) {
        return 0;
    }
    return (uint32_t)pid;
}
