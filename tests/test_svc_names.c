/*
 * test_svc_names.c - accounts and SIDs in the service's log and the installer's output, masked
 * (Phase 12a item 5; build\p12a-batch7.md L1 and L5, approved 2026-12-06). With the fake PC name
 * FAKEPC and the invented account alice: a person's SID keeps its RID, a person's account and this
 * PC's name become '*', Windows' own accounts are left as they are, and masking twice changes
 * nothing.
 */
#include <stdio.h>
#include <string.h>

#include "support/check.h"
#include "svc/svc_names.h"

static const ev_names PC = {{"FAKEPC", "fakepc", ""}};
#define USER_SID "S-1-5-21-1111111111-2222222222-3333333333-1001"

static void expect_account(const char *domain, const char *name, const char *sid, const char *want)
{
    char out[128];
    svc_account_name(out, sizeof out, domain, name, sid, &PC);
    if (strcmp(out, want) != 0) {
        (void)fprintf(stderr, "account %s\\%s: got \"%s\", want \"%s\"\n", domain != NULL ? domain : "(null)",
                      name != NULL ? name : "(null)", out, want);
        CHECK(0);
    }
}

static void test_accounts(void)
{
    expect_account("FAKEPC", "alice", USER_SID, "*\\*");            /* this PC's account */
    expect_account("fakepc", "alice", USER_SID, "*\\*");            /* any case */
    expect_account("", "alice", USER_SID, "*\\*");
    expect_account("CONTOSO", "alice", USER_SID, "CONTOSO\\*");     /* a domain stays, as in event text */
    expect_account("NT AUTHORITY", "SYSTEM", "S-1-5-18", "NT AUTHORITY\\SYSTEM"); /* Windows' own */
    expect_account("BUILTIN", "Administrators", "S-1-5-32-544", "BUILTIN\\Administrators");
    expect_account("NT SERVICE", "winperf-mcp", "S-1-5-80-11-22-33-44-55", "NT SERVICE\\winperf-mcp");
    expect_account("NT AUTHORITY", "Authenticated Users", "S-1-5-11", "NT AUTHORITY\\Authenticated Users");
    expect_account(NULL, NULL, USER_SID, "unknown account");          /* the lookup failed */
    expect_account("FAKEPC", "", USER_SID, "unknown account");
}

static void test_sids(void)
{
    char out[128];
    svc_sid_masked(out, sizeof out, USER_SID);
    CHECK(strcmp(out, "S-1-5-21-*-1001") == 0);
    svc_sid_masked(out, sizeof out, "S-1-5-18");
    CHECK(strcmp(out, "S-1-5-18") == 0);
    svc_sid_masked(out, sizeof out, "S-1-5-32-544");
    CHECK(strcmp(out, "S-1-5-32-544") == 0);
    svc_sid_masked(out, sizeof out, "S-1-5-80-11-22-33-44-55");
    CHECK(strcmp(out, "S-1-5-80-*") == 0);
    svc_sid_masked(out, sizeof out, NULL);
    CHECK(out[0] == '\0');
    CHECK(svc_sid_is_local_or_domain(USER_SID) && !svc_sid_is_local_or_domain("S-1-5-18") &&
          !svc_sid_is_local_or_domain(NULL));
}

/* L1: the service log's line about the pipe. */
static void test_pipe_line(void)
{
    char out[512];
    svc_pipe_access_text(out, sizeof out, "S-1-5-80-11-22-33-44-55", USER_SID, 0x0012008BUL);
    CHECK(strcmp(out, "pipe: access for SYSTEM, this service (S-1-5-80-*) and S-1-5-21-*-1001 only "
                      "(user rights 0x0012008B)") == 0);
    CHECK(strstr(out, "1111111111") == NULL);
}

/* L5's net: lines as the installer prints them. */
static void test_lines(void)
{
    static const struct { const char *in, *want; } cases[] = {
        {"allowed user: FAKEPC\\alice (" USER_SID ")", "allowed user: *\\* (S-1-5-21-*-1001)"},
        {"  owner FAKEPC\\alice (" USER_SID ")", "  owner *\\* (S-1-5-21-*-1001)"},
        {"copied C:\\Users\\alice\\Downloads\\winperf-mcp.exe", "copied C:\\Users\\*\\Downloads\\winperf-mcp.exe"},
        {"contact alice@example.com", "contact *@*"},
        {"  O:BAG:SYD:(A;;0x20;;;" USER_SID ")", "  O:BAG:SYD:(A;;0x20;;;S-1-5-21-*-1001)"},
        /* Windows' own accounts and ordinary lines, as they are */
        {"  allow NT SERVICE\\winperf-mcp (S-1-5-80-*): 0x00000020 = TRACELOG_CREATE_REALTIME",
         "  allow NT SERVICE\\winperf-mcp (S-1-5-80-*): 0x00000020 = TRACELOG_CREATE_REALTIME"},
        {"  allow NT AUTHORITY\\SYSTEM (S-1-5-18): 0x00001800", "  allow NT AUTHORITY\\SYSTEM (S-1-5-18): 0x00001800"},
        {"  allow BUILTIN\\Administrators (S-1-5-32-544): 0x00001800",
         "  allow BUILTIN\\Administrators (S-1-5-32-544): 0x00001800"},
        {"registered the service winperf-mcp: \"C:\\Program Files\\winperf-mcp\\winperf-mcp.exe\" --service, "
         "LocalSystem, automatic (delayed) start",
         "registered the service winperf-mcp: \"C:\\Program Files\\winperf-mcp\\winperf-mcp.exe\" --service, "
         "LocalSystem, automatic (delayed) start"},
        {"Allowed to connect: the account that ran this command (*\\*, S-1-5-21-*-1001) and Windows itself.",
         "Allowed to connect: the account that ran this command (*\\*, S-1-5-21-*-1001) and Windows itself."},
        /* Phase 13, decision 4: the new sentences pass the masks unchanged */
        {"Allowed to connect: the person signed in to this Windows session (*\\*, S-1-5-21-*-1001) and Windows itself.",
         "Allowed to connect: the person signed in to this Windows session (*\\*, S-1-5-21-*-1001) and Windows itself."},
        {"Allowed to connect: the account that ran this command (nobody is signed in to its session) (*\\*, "
         "S-1-5-21-*-1001) and Windows itself.",
         "Allowed to connect: the account that ran this command (nobody is signed in to its session) (*\\*, "
         "S-1-5-21-*-1001) and Windows itself."},
    };
    size_t i;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char line[512], again[512];
        (void)snprintf(line, sizeof line, "%s", cases[i].in);
        (void)svc_mask_line(line, &PC);
        if (strcmp(line, cases[i].want) != 0) {
            (void)fprintf(stderr, "line %u: got \"%s\"\n", (unsigned)i, line);
            CHECK(0);
        }
        (void)snprintf(again, sizeof again, "%s", line);
        (void)svc_mask_line(again, &PC);
        CHECK(strcmp(again, line) == 0); /* idempotent */
    }
}

/* Phase 13, decision 4 (owner, 2026-12-07): who --install-service allows. A name given with
 * --allow-user wins; otherwise the person signed in to the command's session, whoever the
 * command runs as; only with nobody signed in, the command's own account. */
static void test_allowed_pick(void)
{
    CHECK(svc_allowed_pick(true, true) == SVC_ALLOWED_NAMED);    /* --allow-user still works */
    CHECK(svc_allowed_pick(true, false) == SVC_ALLOWED_NAMED);
    CHECK(svc_allowed_pick(false, true) == SVC_ALLOWED_SIGNED_IN); /* also when the command runs as someone else */
    CHECK(svc_allowed_pick(false, false) == SVC_ALLOWED_COMMAND);  /* no interactive session: as before */
    CHECK(strstr(svc_allowed_words(SVC_ALLOWED_NAMED), "--allow-user") != NULL);
    CHECK(strstr(svc_allowed_words(SVC_ALLOWED_SIGNED_IN), "signed in to this Windows session") != NULL);
    CHECK(strstr(svc_allowed_words(SVC_ALLOWED_COMMAND), "nobody is signed in") != NULL);
}

int main(void)
{
    test_allowed_pick();
    test_accounts();
    test_sids();
    test_pipe_line();
    test_lines();
    return CHECK_DONE();
}
