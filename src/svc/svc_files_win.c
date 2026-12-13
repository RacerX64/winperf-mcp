/*
 * svc_files_win.c - is a folder writable by administrators only? The service's log in its
 * folder, and what the service's token holds (svc_win.h).
 *
 * Sources (Microsoft Learn): GetNamedSecurityInfoW, GetAce, ACCESS_ALLOWED_ACE,
 * CreateWellKnownSid, SHGetKnownFolderPath, GetTokenInformation, IsTokenRestricted,
 * LookupPrivilegeNameW, LookupAccountNameW ("NT SERVICE\<name>" gives the service SID,
 * SERVICE_SID_INFO remarks), "File Security and Access Rights".
 *
 * C note: a security descriptor's DACL is a list of ACEs ("access control entries"), each
 * saying "allow (or deny) these rights to this SID". The loop below reads every ACE and
 * fails on any "allow" of a write right to someone not in the trusted list.
 */
#include "svc/svc_win.h"

#include <aclapi.h>
#include <knownfolders.h>
#include <limits.h>
#include <sddl.h>
#include <shlobj.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* Rights that let someone change the folder, its files, or who may change them. */
#define WRITE_RIGHTS (FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES | FILE_DELETE_CHILD | \
                      DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL)

#define TRUSTED_INSTALLER L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464"

/* SIDs need 4-byte alignment, so they are kept in DWORD arrays (SECURITY_MAX_SID_SIZE is 68). */
#define SID_DWORDS ((SECURITY_MAX_SID_SIZE + sizeof(DWORD) - 1u) / sizeof(DWORD))

typedef struct trusted {
    DWORD sid[5][SID_DWORDS];
    bool have[5];
} trusted;

static void trusted_init(trusted *t)
{
    static const WELL_KNOWN_SID_TYPE kinds[3] = {WinLocalSystemSid, WinBuiltinAdministratorsSid, WinCreatorOwnerSid};
    PSID ti = NULL;
    DWORD size, i;
    memset(t, 0, sizeof *t);
    for (i = 0; i < 3; i++) {
        size = SECURITY_MAX_SID_SIZE;
        t->have[i] = CreateWellKnownSid(kinds[i], NULL, t->sid[i], &size) != FALSE;
    }
    if (ConvertStringSidToSidW(TRUSTED_INSTALLER, &ti) && GetLengthSid(ti) <= SECURITY_MAX_SID_SIZE) {
        t->have[3] = CopySid(SECURITY_MAX_SID_SIZE, t->sid[3], ti) != FALSE;
    }
    if (ti != NULL) LocalFree(ti);
    {
        /* the service's own SID: present only once the service is installed */
        wchar_t domain[64];
        DWORD dsize = sizeof domain / sizeof domain[0];
        SID_NAME_USE use;
        size = SECURITY_MAX_SID_SIZE;
        t->have[4] = LookupAccountNameW(NULL, L"NT SERVICE\\" SVC_NAME, t->sid[4], &size, domain, &dsize, &use) != FALSE;
    }
}

static bool is_trusted(const trusted *t, PSID sid, bool owner_only)
{
    size_t i;
    for (i = 0; i < 5; i++) {
        if (owner_only && i >= 2 && i != 3) continue; /* an owner must be SYSTEM, Administrators or TrustedInstaller */
        if (t->have[i] && EqualSid(sid, (PSID)t->sid[i])) return true;
    }
    return false;
}

bool svc_dir_admin_only(const wchar_t *dir, char *why, size_t why_cap)
{
    PSID owner = NULL;
    PACL dacl = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    trusted t;
    DWORD rc, i;
    bool ok = true;

    (void)snprintf(why, why_cap, "%s", "");
    rc = GetNamedSecurityInfoW(dir, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, NULL,
                               &dacl, NULL, &sd);
    if (rc != ERROR_SUCCESS) {
        (void)snprintf(why, why_cap, "its security could not be read (error %lu)", (unsigned long)rc);
        return false;
    }
    trusted_init(&t);
    if (owner == NULL || !is_trusted(&t, owner, true)) {
        (void)snprintf(why, why_cap, "%s", "it is not owned by SYSTEM, Administrators or TrustedInstaller");
        ok = false;
    } else if (dacl == NULL) {
        (void)snprintf(why, why_cap, "%s", "it has no access list (anyone may change it)");
        ok = false;
    }
    for (i = 0; ok && dacl != NULL && i < dacl->AceCount; i++) {
        ACE_HEADER *h = NULL;
        if (!GetAce(dacl, i, (LPVOID *)&h) || h == NULL) {
            (void)snprintf(why, why_cap, "access entry %lu could not be read", (unsigned long)i);
            ok = false;
        } else if (h->AceType == ACCESS_DENIED_ACE_TYPE) {
            /* a deny takes rights away: never a problem here */
        } else if (h->AceType != ACCESS_ALLOWED_ACE_TYPE) {
            (void)snprintf(why, why_cap, "access entry %lu is of a kind this check does not read (type %u)", (unsigned long)i,
                           (unsigned)h->AceType);
            ok = false; /* object or callback ACEs: refuse rather than guess */
        } else {
            ACCESS_ALLOWED_ACE *a = (ACCESS_ALLOWED_ACE *)h;
            if ((a->Mask & WRITE_RIGHTS) != 0 && !is_trusted(&t, (PSID)&a->SidStart, false)) {
                (void)snprintf(why, why_cap, "access entry %lu lets a non-administrator change it (rights 0x%08lX)",
                               (unsigned long)i, (unsigned long)a->Mask);
                ok = false;
            }
        }
    }
    LocalFree(sd);
    return ok;
}

bool svc_utf8(const wchar_t *w, char *out, size_t cap)
{
    int n;
    if (cap == 0 || cap > INT_MAX) return false;
    n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, out, (int)cap, NULL, NULL);
    if (n <= 0) {
        out[0] = '\0';
        return false;
    }
    return true;
}

/* The service's own log, only in a folder only administrators can change (design section 10). */
void svc_open_log(wp_log *log)
{
    PWSTR pd = NULL;
    wchar_t dir[MAX_PATH], file[MAX_PATH];
    char why[160], path8[MAX_PATH * 3];
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_ProgramData, 0, NULL, &pd))) return;
    (void)_snwprintf_s(dir, MAX_PATH, _TRUNCATE, L"%ls%ls", pd, SVC_LOG_SUBDIR);
    CoTaskMemFree(pd);
    if (!svc_dir_admin_only(dir, why, sizeof why)) {
        char line[256];
        (void)snprintf(line, sizeof line, "winperf-mcp service: no log file: the log folder is refused (%s)\n", why);
        OutputDebugStringA(line); /* the only place left to say it */
        return;
    }
    (void)_snwprintf_s(file, MAX_PATH, _TRUNCATE, L"%ls%ls", dir, SVC_LOG_FILE);
    if (svc_utf8(file, path8, sizeof path8)) (void)log_open_file(log, path8);
}

/* What the token holds, for the start log: the privileges left (D14), write-restricted or
 * not, and TokenElevation (COLLECTOR_NOTES 17, items 1, 2 and 8). */
int svc_log_token(wp_log *log)
{
    HANDLE t;
    union { TOKEN_PRIVILEGES v; BYTE b[2048]; } buf; /* aligned for the struct (see pipe_win.c) */
    DWORD size = 0, i, count;
    TOKEN_ELEVATION el;
    char names[512];
    size_t used = 0;
    int restricted;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return 0;
    names[0] = '\0';
    if (GetTokenInformation(t, TokenPrivileges, &buf, sizeof buf, &size) && size >= offsetof(TOKEN_PRIVILEGES, Privileges)) {
        const LUID_AND_ATTRIBUTES *p = (const LUID_AND_ATTRIBUTES *)(buf.b + offsetof(TOKEN_PRIVILEGES, Privileges));
        count = buf.v.PrivilegeCount;
        for (i = 0; i < count && offsetof(TOKEN_PRIVILEGES, Privileges) + (i + 1u) * sizeof *p <= size; i++) {
            wchar_t nm[64];
            char n8[128];
            DWORD nl = sizeof nm / sizeof nm[0];
            LUID luid = p[i].Luid;
            if (LookupPrivilegeNameW(NULL, &luid, nm, &nl) && svc_utf8(nm, n8, sizeof n8)) {
                int k = snprintf(names + used, sizeof names - used, "%s%s", used > 0 ? ", " : "", n8);
                if (k > 0 && (size_t)k < sizeof names - used) used += (size_t)k;
            }
        }
        log_msg(log, LOG_INFO, "token: %lu privilege(s): %s", (unsigned long)count, names);
    }
    size = sizeof el;
    if (GetTokenInformation(t, TokenElevation, &el, sizeof el, &size)) {
        log_msg(log, LOG_INFO, "token: TokenIsElevated %lu", (unsigned long)el.TokenIsElevated);
    }
    restricted = IsTokenRestricted(t) ? 1 : 2;
    log_msg(log, LOG_INFO, "token: write-restricted %s", restricted == 1 ? "yes" : "no");
    CloseHandle(t);
    return restricted;
}

bool svc_own_sid(char *out, size_t cap)
{
    union { SID v; BYTE b[SECURITY_MAX_SID_SIZE]; } sid;
    wchar_t domain[64];
    DWORD size = sizeof sid, dsize = sizeof domain / sizeof domain[0];
    SID_NAME_USE use;
    LPWSTR text = NULL;
    bool ok = false;
    if (cap == 0) return false;
    out[0] = '\0';
    if (LookupAccountNameW(NULL, L"NT SERVICE\\" SVC_NAME, &sid, &size, domain, &dsize, &use) &&
        ConvertSidToStringSidW(&sid, &text)) {
        ok = svc_utf8(text, out, cap);
    }
    if (text != NULL) LocalFree(text);
    return ok;
}
