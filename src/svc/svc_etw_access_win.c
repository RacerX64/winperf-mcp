/*
 * svc_etw_access_win.c - `--etw-access show|grant|remove` (elevated terminal only; never an
 * MCP tool): the permissions of OUR OWN trace session's GUID (procev_session_guid), for the
 * service SID NT SERVICE\winperf-mcp. Owner's decision 2026-11-30 (build\p7-design.md
 * section 7, option 1, first grant only).
 *
 * Why: the service's write-restricted token was refused StartTrace (error 5, 2026-11-30).
 * Learn, EventAccessControl: the Rights are set per session GUID (WMIGUID_QUERY,
 * TRACELOG_CREATE_REALTIME, TRACELOG_ACCESS_REALTIME) or per provider GUID
 * (TRACELOG_GUID_ENABLE, TRACELOG_REGISTER_GUIDS). This file touches only our session GUID;
 * the Kernel-Process provider's own value is never read for change or written here (a grant
 * there is not approved).
 *
 * Sources (Microsoft Learn): EventAccessControl, EVENTSECURITYOPERATION (EventSecurityAddDACL
 * adds an ACE and keeps the current DACL), EventAccessQuery (with no registry entry, ETW
 * returns the default permissions), EventAccessRemove (removes the stored permissions; the
 * defaults apply again), GetSecurityDescriptorOwner / Group / Dacl, GetAce, LookupAccountSidW,
 * LookupAccountNameW, ConvertSidToStringSidW, ConvertSecurityDescriptorToStringSecurityDescriptorW.
 * Where ETW stores them (HKLM\SYSTEM\CurrentControlSet\Control\WMI\Security, a value named by
 * the GUID): Geoff Chappell's ETW security notes, checked on the owner's PC with `reg query`.
 *
 * Every change prints the descriptor before and after, with account names and rights by name.
 * `grant` first removes any earlier grant of ours (our GUID only), so the result is exactly the
 * rights named on top of the defaults: each test round grants one known set.
 */
#include "svc/svc_install_win.h"
#include "svc/svc_main.h"
#include "svc/svc_names.h" /* Phase 12a item 5 */
#include "svc/svc_win.h"

#include <sddl.h>
#include <stdio.h>
#include <string.h>

#include "core/platform.h"
#include "core/procev_win.h"

#define WMI_SECURITY_KEY L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Security"
#define SD_CAP 4096u

/* The rights `grant` may name. Nothing else can be granted through this command. */
typedef struct right_name {
    const char *name;
    DWORD bit;
} right_name;

static const right_name grantable[] = {
    {"create_realtime", TRACELOG_CREATE_REALTIME}, /* start or update a real-time session */
    {"access_realtime", TRACELOG_ACCESS_REALTIME}, /* consume events in real time */
    {"query", WMIGUID_QUERY},                      /* query information about the session */
};

/* Every right `show` names (the rest of a mask is printed as a number). */
static const right_name known[] = {
    {"WMIGUID_QUERY", WMIGUID_QUERY},
    {"WMIGUID_SET", WMIGUID_SET},
    {"WMIGUID_NOTIFICATION", WMIGUID_NOTIFICATION},
    {"WMIGUID_READ_DESCRIPTION", WMIGUID_READ_DESCRIPTION},
    {"WMIGUID_EXECUTE", WMIGUID_EXECUTE},
    {"TRACELOG_CREATE_REALTIME", TRACELOG_CREATE_REALTIME},
    {"TRACELOG_CREATE_ONDISK", TRACELOG_CREATE_ONDISK},
    {"TRACELOG_GUID_ENABLE", TRACELOG_GUID_ENABLE},
    {"TRACELOG_ACCESS_KERNEL_LOGGER", TRACELOG_ACCESS_KERNEL_LOGGER},
    {"TRACELOG_LOG_EVENT", 0x200u}, /* also named TRACELOG_CREATE_INPROC in the SDK */
    {"TRACELOG_ACCESS_REALTIME", TRACELOG_ACCESS_REALTIME},
    {"TRACELOG_REGISTER_GUIDS", TRACELOG_REGISTER_GUIDS},
    {"DELETE", DELETE},
    {"READ_CONTROL", READ_CONTROL},
    {"WRITE_DAC", WRITE_DAC},
    {"WRITE_OWNER", WRITE_OWNER},
    {"SYNCHRONIZE", SYNCHRONIZE},
};

static void say(const char *line)
{
    inst_win_say(NULL, line);
}

/* Append `s` to `buf` (of `cap` bytes, `*len` used), cutting if full. No strcat (section 9). */
static void append(char *buf, size_t cap, size_t *len, const char *s)
{
    size_t n = strlen(s);
    if (*len + 1u >= cap) {
        return;
    }
    if (n > cap - 1u - *len) {
        n = cap - 1u - *len;
    }
    memcpy(buf + *len, s, n);
    *len += n;
    buf[*len] = '\0';
}

static void rights_text(DWORD mask, char *buf, size_t cap)
{
    size_t len = 0, i;
    DWORD rest = mask;
    buf[0] = '\0';
    for (i = 0; i < sizeof known / sizeof known[0]; i++) {
        if ((mask & known[i].bit) != 0) {
            if (len > 0) append(buf, cap, &len, ", ");
            append(buf, cap, &len, known[i].name);
            rest &= ~known[i].bit;
        }
    }
    if (rest != 0) {
        char other[32];
        (void)snprintf(other, sizeof other, "%sother 0x%lx", len > 0 ? ", " : "", (unsigned long)rest);
        append(buf, cap, &len, other);
    }
}

/* "DOMAIN\name (S-1-...)", masked since Phase 12a: "*\* (S-1-5-21-*-1001)" for a person */
static void sid_text(PSID sid, char *buf, size_t cap)
{
    wchar_t name[256], domain[256];
    DWORD n = 256, d = 256;
    SID_NAME_USE use;
    LPWSTR str = NULL;
    char n8[600], s8[200], d8[256], u8[256], m8[200];
    bool looked_up = false;
    ev_names pc;
    n8[0] = s8[0] = d8[0] = u8[0] = '\0';
    if (LookupAccountSidW(NULL, sid, name, &n, domain, &d, &use)) {
        looked_up = svc_utf8(domain, d8, sizeof d8) && svc_utf8(name, u8, sizeof u8);
    }
    if (ConvertSidToStringSidW(sid, &str)) {
        (void)svc_utf8(str, s8, sizeof s8);
        LocalFree(str);
    }
    /* Phase 12a item 5 (L5): a person's or this PC's account as "*\*" and its SID's RID only;
     * Windows' own accounts as Windows names them */
    ev_this_pc_names(&pc);
    svc_account_name(n8, sizeof n8, looked_up ? d8 : NULL, looked_up ? u8 : NULL, s8, &pc);
    svc_sid_masked(m8, sizeof m8, s8);
    (void)snprintf(buf, cap, "%s (%s)", n8, m8);
}

static bool value_present(void)
{
    DWORD size = 0;
    return RegGetValueW(HKEY_LOCAL_MACHINE, WMI_SECURITY_KEY, PROCEV_SESSION_GUID_TEXT, RRF_RT_REG_BINARY, NULL, NULL,
                        &size) == ERROR_SUCCESS;
}

bool svc_etw_access_present(void)
{
    return value_present();
}

static void print_aces(PACL dacl)
{
    char line[1200], who[700], rights[400];
    DWORD i;
    for (i = 0; i < dacl->AceCount; i++) {
        void *ace = NULL;
        const ACE_HEADER *h;
        if (!GetAce(dacl, i, &ace)) {
            say("  (an entry could not be read)");
            continue;
        }
        h = ace;
        if (h->AceType == ACCESS_ALLOWED_ACE_TYPE || h->AceType == ACCESS_DENIED_ACE_TYPE) {
            const ACCESS_ALLOWED_ACE *a = ace; /* the denied form has the same layout */
            sid_text((PSID)&a->SidStart, who, sizeof who);
            rights_text(a->Mask, rights, sizeof rights);
            (void)snprintf(line, sizeof line, "  %s %s: 0x%08lx = %s", h->AceType == ACCESS_ALLOWED_ACE_TYPE ? "allow" : "deny ",
                           who, (unsigned long)a->Mask, rights);
        } else {
            (void)snprintf(line, sizeof line, "  entry of type %u (not shown in detail)", (unsigned)h->AceType);
        }
        say(line);
    }
}

/* The descriptor as ETW reports it for our session GUID, in readable form. */
static void print_sd(const char *title)
{
    static BYTE buf[SD_CAP];
    ULONG size = SD_CAP;
    GUID g = procev_session_guid;
    PSID owner = NULL, group = NULL;
    PACL dacl = NULL;
    BOOL present = FALSE, def = FALSE;
    LPWSTR sddl = NULL;
    char line[1200], who[700];
    ULONG rc = EventAccessQuery(&g, (PSECURITY_DESCRIPTOR)buf, &size);

    (void)snprintf(line, sizeof line, "%s: session GUID %ls; registry value %s", title, PROCEV_SESSION_GUID_TEXT,
                   value_present() ? "present (our grant)" : "absent (ETW's default permissions apply)");
    say(line);
    if (rc != ERROR_SUCCESS) {
        (void)snprintf(line, sizeof line, "  EventAccessQuery failed: Windows error %lu", (unsigned long)rc);
        say(line);
        return;
    }
    if (GetSecurityDescriptorOwner(buf, &owner, &def) && owner != NULL) {
        sid_text(owner, who, sizeof who);
        (void)snprintf(line, sizeof line, "  owner %s", who);
        say(line);
    }
    if (GetSecurityDescriptorGroup(buf, &group, &def) && group != NULL) {
        sid_text(group, who, sizeof who);
        (void)snprintf(line, sizeof line, "  group %s", who);
        say(line);
    }
    if (!GetSecurityDescriptorDacl(buf, &present, &dacl, &def) || !present || dacl == NULL) {
        say("  no DACL (everyone has every right): unexpected, stop and report");
    } else {
        print_aces(dacl);
    }
    if (ConvertSecurityDescriptorToStringSecurityDescriptorW(
            buf, SDDL_REVISION_1, OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &sddl,
            NULL)) {
        char s8[1000];
        if (svc_utf8(sddl, s8, sizeof s8)) {
            (void)snprintf(line, sizeof line, "  SDDL %s", s8);
            say(line);
        }
        LocalFree(sddl);
    }
}

static bool service_sid(BYTE *sid, DWORD cap)
{
    wchar_t domain[256];
    DWORD size = cap, dsize = 256;
    SID_NAME_USE use;
    return LookupAccountNameW(NULL, L"NT SERVICE\\" SVC_NAME, sid, &size, domain, &dsize, &use) != FALSE;
}

wp_status svc_etw_access_grant(DWORD rights)
{
    BYTE sid[SECURITY_MAX_SID_SIZE];
    GUID g = procev_session_guid;
    char line[600], names[400];
    ULONG rc;

    if (!service_sid(sid, sizeof sid)) {
        say("error: NT SERVICE\\winperf-mcp is unknown: install the service first (--install-service). Nothing changed.");
        return WP_ERR_INVALID;
    }
    print_sd("before");
    if (value_present()) {
        rc = EventAccessRemove(&g);
        (void)snprintf(line, sizeof line, "removed our earlier grant first (EventAccessRemove %lu), so the result is exactly the rights named",
                       (unsigned long)rc);
        say(line);
        if (rc != ERROR_SUCCESS) return WP_ERR_IO;
    }
    rights_text(rights, names, sizeof names);
    rc = EventAccessControl(&g, EventSecurityAddDACL, (PSID)sid, rights, TRUE);
    (void)snprintf(line, sizeof line, "EventAccessControl(AddDACL, allow NT SERVICE\\winperf-mcp, 0x%08lx = %s): %s %lu",
                   (unsigned long)rights, names, rc == ERROR_SUCCESS ? "done," : "FAILED, Windows error", (unsigned long)rc);
    say(line);
    print_sd("after");
    return rc == ERROR_SUCCESS ? WP_OK : WP_ERR_IO;
}

/* What --install-service grants when process events are on: the measured minimum
 * (COLLECTOR_NOTES 19, round 1, 2026-11-30 14:53 UTC). With this right alone the service's
 * token passed StartTrace, EnableTraceEx2, OpenTrace, ProcessTrace, QUERY and STOP. The other
 * session rights are already SYSTEM's in the default DACL, and only write-type rights are
 * checked against a write-restricted token's restricting SIDs (the service SID among them). */
#define INSTALL_RIGHTS TRACELOG_CREATE_REALTIME

wp_status svc_etw_access_grant_install(void)
{
    return svc_etw_access_grant(INSTALL_RIGHTS);
}

wp_status svc_etw_access_remove(void)
{
    GUID g = procev_session_guid;
    char line[200];
    ULONG rc;
    print_sd("before");
    if (!value_present()) {
        say("no grant of ours is stored: nothing to remove");
        return WP_OK;
    }
    rc = EventAccessRemove(&g); /* our session GUID only: never the provider's value */
    (void)snprintf(line, sizeof line, "EventAccessRemove(our session GUID): %s %lu", rc == ERROR_SUCCESS ? "done," : "FAILED, Windows error",
                   (unsigned long)rc);
    say(line);
    print_sd("after");
    return rc == ERROR_SUCCESS ? WP_OK : WP_ERR_IO;
}

/* Equal text, compared by length first (lint rule 5: no strcmp-style compare in src/svc). */
static bool same(const char *a, const char *b)
{
    size_t n = strlen(b);
    return strlen(a) == n && memcmp(a, b, n) == 0;
}

static bool right_bit(const char *name, DWORD *bit)
{
    size_t i;
    for (i = 0; i < sizeof grantable / sizeof grantable[0]; i++) {
        if (same(name, grantable[i].name)) {
            *bit = grantable[i].bit;
            return true;
        }
    }
    return false;
}

int svc_etw_access_main(int argc, char **argv)
{
    static const char usage[] =
        "usage (elevated terminal): --etw-access show\n"
        "                           --etw-access grant RIGHT [RIGHT ...]   rights: create_realtime access_realtime query\n"
        "                           --etw-access remove\n";
    DWORD rights = 0;
    int i;
    if (argc < 1) {
        platform_write_stderr(usage, sizeof usage - 1u);
        return 2;
    }
    if (!platform_is_elevated()) {
        say("error: --etw-access reads and changes ETW permissions: run it from an elevated terminal (Run as administrator).");
        return 2;
    }
    if (same(argv[0], "show") && argc == 1) {
        print_sd("now");
        return 0;
    }
    if (same(argv[0], "remove") && argc == 1) {
        return svc_etw_access_remove() == WP_OK ? 0 : 1;
    }
    if (same(argv[0], "grant") && argc >= 2) {
        for (i = 1; i < argc; i++) {
            DWORD bit;
            if (!right_bit(argv[i], &bit)) {
                platform_write_stderr(usage, sizeof usage - 1u);
                return 2;
            }
            rights |= bit;
        }
        return svc_etw_access_grant(rights) == WP_OK ? 0 : 1;
    }
    platform_write_stderr(usage, sizeof usage - 1u);
    return 2;
}
