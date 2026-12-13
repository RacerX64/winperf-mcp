/* services_cfg.c - the pure part of services_cfg.h. */
#include "core/services_cfg.h"

#include <ctype.h>
#include <string.h>

const char *svc_state_name(uint32_t state)
{
    /* SERVICE_STATUS dwCurrentState values 1-7 (winsvc.h; checked in services_cfg_win.c) */
    static const char *const names[] = {"unknown", "stopped", "start_pending", "stop_pending", "running",
                                        "continue_pending", "pause_pending", "paused"};
    return state < sizeof names / sizeof names[0] ? names[state] : "unknown";
}

const char *svc_start_name(uint32_t start_type, bool delayed)
{
    switch (start_type) {
    case 0: return "boot";
    case 1: return "system";
    case 2: return delayed ? "delayed_auto" : "auto";
    case 3: return "manual";
    case 4: return "disabled";
    default: return "unknown";
    }
}

static bool prefix_nocase(const char *s, const char *p)
{
    while (*p != '\0') {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*p)) {
            return false;
        }
        s++;
        p++;
    }
    return true;
}

bool svc_under_windows(const char *exe, const char *windir)
{
    size_t n = strlen(windir);
    if (prefix_nocase(exe, "\\SystemRoot\\") || prefix_nocase(exe, "%SystemRoot%\\") || prefix_nocase(exe, "%windir%\\")) {
        return true;
    }
    if (n == 0 || !prefix_nocase(exe, windir)) {
        return false;
    }
    return exe[n] == '\\'; /* "C:\WINDOWS\..." yes, "C:\WINDOWSOLD\..." no */
}

const char *svc_mask_account(const char *account)
{
    static const struct { const char *in, *out; } known[] = {
        {"LocalSystem", "LocalSystem"},
        {"NT AUTHORITY\\LocalService", "LocalService"},
        {"NT AUTHORITY\\NetworkService", "NetworkService"},
        {"NT AUTHORITY\\LOCAL SERVICE", "LocalService"},
        {"NT AUTHORITY\\NETWORK SERVICE", "NetworkService"},
    };
    size_t i;
    if (account == NULL || account[0] == '\0') {
        return "";
    }
    for (i = 0; i < sizeof known / sizeof known[0]; i++) {
        if (strlen(account) == strlen(known[i].in) && prefix_nocase(account, known[i].in)) {
            return known[i].out;
        }
    }
    if (prefix_nocase(account, "NT SERVICE\\")) {
        return "service account"; /* a virtual account named after its service, not a person */
    }
    return "user account";
}
