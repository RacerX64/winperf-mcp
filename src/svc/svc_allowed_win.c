/*
 * svc_allowed_win.c - whose account `--install-service` allows on the pipe (DESIGN.md D15;
 * Phase 13, decision 4, owner 2026-12-07). The rule is svc_allowed_pick (svc_names.h, tested in
 * tests/test_svc_names.c); this file asks Windows the two questions the rule needs and turns
 * the answer into a SID.
 *
 * The questions, and only these:
 *   1. Who is signed in to the session this command runs in?  ProcessIdToSessionId, then
 *      WTSQuerySessionInformationW (WTSUserName, WTSDomainName). Microsoft Learn: reading
 *      another user's session needs the Query Information permission on the session; no
 *      privilege is named. Not WTSQueryUserToken: that one needs SeTcbPrivilege, which this
 *      program never has or asks for.
 *   2. Which account does this command run as?  OpenProcessToken / GetTokenInformation
 *      (TokenUser), as before.
 * Nothing about the user is taken from the command line (except the name after --allow-user,
 * which is the owner's explicit choice) or from an environment variable.
 *
 * A name becomes a SID with LookupAccountNameW, as --allow-user's always has. On a PC joined to
 * a domain Windows may ask the domain controller for it; on a home PC it is answered locally.
 *
 * Also: CopySid, EqualSid, ConvertSidToStringSidW, LookupAccountSidW, WTSFreeMemory.
 */
#include "svc/svc_install_win.h"

#include <sddl.h>
#include <stdio.h>
#include <string.h>
#include <wtsapi32.h>

#include "svc/svc_names.h"
#include "svc/svc_policy.h"

/* Room for any SID. C note: a union, so the bytes are aligned as a SID must be and can be
 * passed where Windows wants a PSID. */
typedef union sid_buf {
    SID v;
    BYTE b[SECURITY_MAX_SID_SIZE];
} sid_buf;

/* The account this command runs as (after elevation: the account whose password was typed). */
static bool token_user_sid(sid_buf *out)
{
    union { TOKEN_USER v; BYTE b[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]; } tu;
    DWORD size = (DWORD)sizeof tu;
    HANDLE t = NULL;
    bool ok = false;
    memset(&tu, 0, sizeof tu);
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    if (GetTokenInformation(t, TokenUser, &tu, size, &size) && tu.v.User.Sid != NULL) {
        ok = CopySid((DWORD)sizeof out->b, &out->v, tu.v.User.Sid) != 0;
    }
    CloseHandle(t);
    return ok;
}

/* "DOMAIN\name" of the person signed in to the session this command runs in. False when
 * nobody is (session 0: a service, a build runner; some remote shells) or Windows does not
 * say. For a local or Microsoft account, DOMAIN is this PC's name. */
static bool session_user_name(wchar_t *out, size_t cap)
{
    DWORD session = 0, bytes = 0;
    LPWSTR user = NULL, dom = NULL;
    bool ok = false;
    out[0] = L'\0';
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return false;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session, WTSUserName, &user, &bytes) &&
        WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session, WTSDomainName, &dom, &bytes) &&
        user != NULL && dom != NULL && user[0] != L'\0' && dom[0] != L'\0') {
        ok = _snwprintf_s(out, cap, _TRUNCATE, L"%ls\\%ls", dom, user) > 0; /* -1: it did not fit */
    }
    if (user != NULL) WTSFreeMemory(user);
    if (dom != NULL) WTSFreeMemory(dom);
    if (!ok) out[0] = L'\0';
    return ok;
}

/* The SID of a user account named DOMAIN\name. False for a group, a computer or an unknown name. */
static bool account_sid(const wchar_t *name, sid_buf *out)
{
    wchar_t domain[256];
    DWORD size = (DWORD)sizeof out->b, dsize = 256;
    SID_NAME_USE use = SidTypeUnknown;
    return LookupAccountNameW(NULL, name, &out->v, &size, domain, &dsize, &use) && use == SidTypeUser;
}

bool inst_win_allowed_user(inst_win *w, const char *name8)
{
    sid_buf token, chosen;
    wchar_t wname[256], account[256], domain[256];
    DWORD asize = 256, dsize = 256;
    SID_NAME_USE use = SidTypeUnknown;
    LPWSTR text = NULL;
    char sid8[200], acc8[256], dom8[256], who[300], masked[200];
    ev_names pc;
    svc_allowed_source source;
    bool have_token, looked_up;

    memset(&token, 0, sizeof token);
    memset(&chosen, 0, sizeof chosen);
    wname[0] = L'\0';
    have_token = token_user_sid(&token);

    if (name8 != NULL) {
        source = svc_allowed_pick(true, false);
        if (MultiByteToWideChar(CP_UTF8, 0, name8, -1, wname, 256) <= 0 || !account_sid(wname, &chosen)) {
            inst_win_say(w, "error: --allow-user must name a user account (DOMAIN\\name)");
            return false;
        }
    } else {
        source = svc_allowed_pick(false, session_user_name(wname, 256));
        if (source == SVC_ALLOWED_SIGNED_IN) {
            /* Never a guess: if the session's user cannot be turned into an account, stop. */
            if (!account_sid(wname, &chosen)) {
                inst_win_say(w, "error: Windows names a person as signed in to this session, but that account could "
                                "not be found. Nothing was changed. Name the account to allow with --allow-user "
                                "DOMAIN\\name.");
                return false;
            }
        } else {
            if (!have_token) return false;
            chosen = token;
        }
    }

    if (!ConvertSidToStringSidW(&chosen.v, &text)) return false;
    (void)_snwprintf_s(w->user_sid, sizeof w->user_sid / sizeof w->user_sid[0], _TRUNCATE, L"%ls", text);
    LocalFree(text);
    if (!svc_utf8(w->user_sid, sid8, sizeof sid8) || !svc_plain_sid(sid8)) return false;

    /* Phase 12a item 5 (L5): who, in words; the account and this PC's name '*', the SID's RID only */
    looked_up = LookupAccountSidW(NULL, &chosen.v, account, &asize, domain, &dsize, &use) &&
                svc_utf8(account, acc8, sizeof acc8) && svc_utf8(domain, dom8, sizeof dom8);
    ev_this_pc_names(&pc);
    svc_account_name(who, sizeof who, looked_up ? dom8 : NULL, looked_up ? acc8 : NULL, sid8, &pc);
    svc_sid_masked(masked, sizeof masked, sid8);
    (void)snprintf(w->user_text, sizeof w->user_text, "%s (%s, %s)", svc_allowed_words(source), who, masked);
    /* The over-the-shoulder case: the command runs as one account, the session is another's. */
    w->other_user = source == SVC_ALLOWED_SIGNED_IN && have_token && !EqualSid(&token.v, &chosen.v);
    return true;
}
