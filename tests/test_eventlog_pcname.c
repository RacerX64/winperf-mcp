/*
 * test_eventlog_pcname.c - rule A5, this PC's name masked in event message text, and A1's path guard
 * (core/eventlog_pcname.c, core/eventlog_accounts.c; Phase 12a item 1: build\p12a-batch1.md and
 * -batch2.md, the owner's and the engineering team's conditions of 2026-12-06).
 *
 * What is tested:
 *   - each of the five name positions, each form (NetBIOS, DNS host, fully qualified) and any case;
 *   - what must not be masked: the name inside a longer word, as part of a hyphenated or dotted name,
 *     in a path, standing anywhere else, and the words of survey M2 (product and component names, for
 *     a PC named OFFICE, DESKTOP, GAMING, HOME, SERVER, WINDOWS or LAPTOP);
 *   - A1's path guard: "Microsoft Office\root\..." on a PC named OFFICE (195 messages in M2b);
 *   - the order: A5 after A1 and A2, and why (masked first, the account would show);
 *   - the lookalikes of the owner's PC, disguised (fixtures/pcname_lookalikes.h);
 *   - never longer, idempotent, and ev_count_pc_names.
 * Every name is invented: the PCs "FAKEPC" (DNS host "FakePc", fully qualified "fakepc.example.lan")
 * and "X", the people "alice" and "bob".
 */
#include <stdio.h>
#include <string.h>

#include "core/eventlog.h"
#include "fixtures/pcname_lookalikes.h"
#include "support/check.h"

static const ev_names NAMES = {{"FAKEPC", "FakePc", "fakepc.example.lan"}};

/* Mask `in` with every rule and compare with `want`; never longer, and masking again changes nothing.
 * `names` is passed in, so a test can pretend the PC has another name. */
static void expect_n(const ev_names *names, const char *in, const char *want, ev_mask_stats *st)
{
    char buf[1024];
    size_t n = strlen(in), m, again;
    (void)snprintf(buf, sizeof buf, "%s", in);
    m = ev_mask_message(buf, n, names, st);
    buf[m] = '\0';
    CHECK(m <= n);
    if (strcmp(buf, want) != 0) (void)fprintf(stderr, "  in:   %s\n  got:  %s\n  want: %s\n", in, buf, want);
    CHECK(strcmp(buf, want) == 0);
    again = ev_mask_message(buf, m, names, NULL);
    CHECK(again == m);
    CHECK_EQ_INT(ev_count_pc_names(buf, m, names), 0); /* nothing left in a name position */
}

static void expect(const char *in, const char *want) { expect_n(&NAMES, in, want, NULL); }
static void same_n(const ev_names *names, const char *in) { expect_n(names, in, in, NULL); }
static void same(const char *in) { same_n(&NAMES, in); }

/* ---- the five places, as survey M1 found them (shapes from the owner's 30 days) ---- */
static void test_places(void)
{
    ev_mask_stats st;
    memset(&st, 0, sizeof st);
    expect_n(&NAMES, "permission for the COM Server application to the user FAKEPC\\alice SID (S-1-5-18) from",
             "permission for the COM Server application to the user *\\* SID (S-1-5-18) from", &st); /* DCOM 10016 */
    CHECK_EQ_INT(st.pc_account, 1);
    CHECK_EQ_INT(st.pc_name[EV_PC_ACCOUNT], 1);
    memset(&st, 0, sizeof st);
    expect_n(&NAMES, "C:\\WINDOWS\\servicing\\TrustedInstaller.exe (FAKEPC) has initiated the restart of computer "
             "FAKEPC on behalf of user FAKEPC\\alice for the following reason: Other",
             "C:\\WINDOWS\\servicing\\TrustedInstaller.exe (*) has initiated the restart of computer "
             "* on behalf of user *\\* for the following reason: Other", &st);                     /* User32 1074 */
    CHECK_EQ_INT(st.pc_name[EV_PC_PARENS], 1);
    CHECK_EQ_INT(st.pc_name[EV_PC_COMPUTER], 1);
    CHECK_EQ_INT(st.pc_name[EV_PC_ACCOUNT], 1);
    expect("The attempt by user FAKEPC\\alice to restart/shutdown computer FAKEPC failed",
           "The attempt by user *\\* to restart/shutdown computer * failed");                       /* User32 1073 */
    memset(&st, 0, sizeof st);
    expect_n(&NAMES, "Certificate enrollment for WORKGROUP\\FAKEPC$ via https://x", "Certificate enrollment for WORKGROUP\\*$ via https://x",
             &st);                                                                                  /* CertEnroll 87 */
    CHECK_EQ_INT(st.pc_name[EV_PC_DOLLAR], 1);
    expect("FAKEPC$", "*$");
    memset(&st, 0, sizeof st);
    expect_n(&NAMES, "opened \\\\FAKEPC\\share\\x.txt and \\\\fakepc", "opened \\\\*\\share\\x.txt and \\\\*", &st); /* UNC */
    CHECK_EQ_INT(st.pc_name[EV_PC_UNC], 2);
    expect("(\\\\FAKEPC)", "(\\\\*)");
}

/* ---- each form and any case; the fully qualified name whole ---- */
static void test_forms(void)
{
    ev_mask_stats st;
    memset(&st, 0, sizeof st);
    expect_n(&NAMES, "restart of computer fakepc.example.lan. on behalf of", "restart of computer *. on behalf of", &st);
    CHECK_EQ_INT(st.pc_name_form[2], 1);                     /* whole, not "*.example.lan" */
    expect("\\\\FAKEPC.EXAMPLE.LAN\\share", "\\\\*\\share");
    expect("(FakePc) (fakepc) (FaKePc)", "(*) (*) (*)");
    expect("computer   fakepc, then", "computer   *, then");
    expect("Computer FAKEPC", "Computer *");
    {
        static const ev_names one = {{"X", "x", ""}};    /* a one-character name: never longer */
        expect_n(&one, "computer X on behalf of user X\\alice (X) X$", "computer * on behalf of user *\\* (*) *$", NULL);
        same_n(&one, "X-ray Xbox (Xa) computer Xy C:\\X\\y");
    }
    same_n(NULL, "computer FAKEPC (FAKEPC) FAKEPC\\alice");    /* no names known: nothing */
}

/* ---- what must not be masked ---- */
static void test_not_masked(void)
{
    same("FAKEPCs MyFAKEPC (FAKEPC2) FAKEPC_x");                  /* inside a longer word */
    same("restart of computer FAKEPC-backup or computer FAKEPC.exe or computerFAKEPC");
    same("The FAKEPC is fine, FAKEPC. Name: FAKEPC");             /* standing anywhere else: accepted limit */
    same("C:\\Data\\FAKEPC\\x and C:/Data/FAKEPC/x");             /* a path component */
    same("\\\\?\\C:\\FAKEPC\\x and \\\\\\FAKEPC\\x");             /* not a UNC host */
    same("\\\\FAKEPCx\\share (FAKEPC ) ( FAKEPC)");
    same("WORKGROUP\\*$");                                         /* already masked */
    /* Found by fuzz_privacy: an address masked after A5 ends the word in '*'; '*' is part of a word. */
    expect("computer FAKEPC-b::1c2d:3e4f:5a6b:7c8d%12 ok", "computer FAKEPC-* ok");
    same("computer FAKEPC-* x*FAKEPC$ *computer FAKEPC (*FAKEPC)");
    /* Found by fuzz_privacy: an account that an address mask turns into '*' after A5 ran. */
    expect("to the user FAKEPC\\::ffff:192.0.2.1 x", "to the user *\\* x");
    expect("user fakepc\\::1c2d:3e4f:5a6b:7c8d%12 ::1", "user *\\* ::1");
    same("FAKEPC\\ alone, and FAKEPC\\");                     /* nothing after the backslash */
}

/* ---- A1's path guard, and survey M2's words for a PC named after one ---- */
static void test_path_guard_and_m2(void)
{
    static const ev_names office = {{"OFFICE", "Office", ""}};
    static const char *const names[] = {"OFFICE", "DESKTOP", "GAMING", "HOME", "SERVER", "WINDOWS", "LAPTOP"};
    static const char *const shapes[] = {                         /* M2 and M2b's contexts, digits as found */
        "Process C:\\Program Files\\Microsoft Office\\root\\Office16\\EXCEL.EXE is delaying system shutdown",
        "Application 'C:\\Program Files\\Microsoft Office\\root\\vfs\\ProgramFilesCommonX64\\Microsoft Shared\\x.exe' (pid 1)",
        "Ending a Windows Installer transaction: c:\\program files\\microsoft office\\root\\integration\\c2rint.16.msi. Client",
        "Title=Office 16 Product: Office 16 -- Installation completed",
        "Windows SDK Desktop Tools-x86_en-us.msi C:\\Program Files (x86)\\Common Files\\Adobe\\Adobe Desktop Common\\x.exe",
        "until the Claude desktop app starts it again",
        "Realtek Gaming 2.5GbE Family Controller #2 has a Hardware error",
        "The COM Server application with CLSID {01234567-89AB-CDEF-0123-456789ABCDEF} The server {01234567} did not",
        "Windows Update Successful: Windows successfully installed. Started: Windows has started",
        "\\Device\\HarddiskVolume3\\Windows\\System32\\svchost.exe \\\\?\\C:\\WINDOWS\\Minidump\\x.dmp C:\\WINDOWS\\system32\\x",
        "Application popup: Windows - Application Error : The instruction at",
        "Microsoft-Windows-Kernel Windows.Storage.dll Home.exe the Home folder",
    };
    size_t i, k;
    /* The defect: today's A1 masked a path component on a PC named OFFICE ("Office\*\Office16"). */
    for (k = 0; k < 3u; k++) same_n(&office, shapes[k]);
    /* A real account on such a PC is still masked. */
    expect_n(&office, "on behalf of user OFFICE\\alice for", "on behalf of user *\\* for", NULL);
    expect_n(&office, "Microsoft Office\\alice", "Microsoft *\\*", NULL); /* no path before it: an account */
    /* Every pretend name, in upper and capitalised form, leaves every shape alone. */
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        ev_names nm;
        size_t n = strlen(names[i]), j;
        memset(&nm, 0, sizeof nm);
        memcpy(nm.name[0], names[i], n);
        for (j = 0; j < n; j++) nm.name[1][j] = j == 0 ? names[i][j] : (char)(names[i][j] | 0x20);
        for (k = 0; k < sizeof shapes / sizeof shapes[0]; k++) same_n(&nm, shapes[k]);
    }
}

/* ---- the order, and its reason (the engineering team's condition) ---- */
static void test_order_reason(void)
{
    char buf[256];
    size_t n;
    static const char *const text = "on behalf of user FAKEPC\\alice for; User: FakePc\\bob logged";
    /* As built: A5 runs last, and no account shows. */
    (void)snprintf(buf, sizeof buf, "%s", text);
    n = ev_mask_message(buf, strlen(buf), &NAMES, NULL);
    buf[n] = '\0';
    CHECK(strcmp(buf, "on behalf of user *\\* for; User: *\\* logged") == 0);
    CHECK(strstr(buf, "alice") == NULL && strstr(buf, "bob") == NULL);
    /* The reason: had the name been masked first, A1 would not see this PC and A2 would not take '*'
     * for a domain, so the account names would show. If this ever stops leaking, the order no longer
     * matters, and this test says so. */
    (void)snprintf(buf, sizeof buf, "%s", text);
    n = ev_mask_pc_names(buf, strlen(buf), &NAMES, NULL);
    n = ev_mask_accounts(buf, n, &NAMES, NULL);
    buf[n] = '\0';
    CHECK(strstr(buf, "alice") != NULL && strstr(buf, "bob") != NULL);
}

/* ---- the owner's lookalikes, disguised ---- */
static void test_lookalikes(void)
{
    static const ev_names fx = {{PCNAME_FIXTURE, PCNAME_FIXTURE, ""}};
    size_t i;
    CHECK(PCNAME_LOOKALIKE_COUNT > 0u);
    for (i = 0; i < PCNAME_LOOKALIKE_COUNT; i++) {
        char buf[2048];
        size_t n = strlen(pcname_lookalikes[i]), m;
        ev_mask_stats st;
        CHECK(n < sizeof buf);
        if (n >= sizeof buf) continue;
        memcpy(buf, pcname_lookalikes[i], n + 1u);
        memset(&st, 0, sizeof st);
        m = ev_mask_message(buf, n, &fx, &st);
        CHECK_EQ_INT(st.pc_name[0] + st.pc_name[1] + st.pc_name[2] + st.pc_name[3] + st.pc_name[4], 0);
        CHECK_EQ_INT(st.pc_account, 0);
        CHECK_EQ_INT(ev_count_pc_names(pcname_lookalikes[i], n, &fx), 0);
        (void)m;
    }
}

/* ---- counting without changing ---- */
static void test_count(void)
{
    static const char *const text = "user FAKEPC\\alice (FAKEPC) computer fakepc WORKGROUP\\FAKEPC$ \\\\FAKEPC\\s FAKEPCs";
    char buf[256];
    size_t n;
    CHECK_EQ_INT(ev_count_pc_names(text, strlen(text), &NAMES), 5);
    CHECK_EQ_INT(ev_count_pc_names(text, strlen(text), NULL), 0);
    (void)snprintf(buf, sizeof buf, "%s", text);
    n = ev_mask_message(buf, strlen(buf), &NAMES, NULL);
    CHECK_EQ_INT(ev_count_pc_names(buf, n, &NAMES), 0);
}

int main(void)
{
    test_places();
    test_forms();
    test_not_masked();
    test_path_guard_and_m2();
    test_order_reason();
    test_lookalikes();
    test_count();
    return CHECK_DONE();
}
