/*
 * test_eventlog_privacy.c - account names and addresses masked in event message text
 * (core/eventlog_accounts.c, core/eventlog_addresses.c; Phase 12 item 3, rules A1-A4 and B1-B3,
 * and core/eventlog_marks.c, item 4: build\p12-batch7.md; since Phase 12a item 1, A5 masks the PC's
 * name in the account, "computer", parentheses, "$" and UNC places too: tests/test_eventlog_pcname.c;
 * build\p12-batch5.md and the engineering team's conditions of 2026-12-05).
 *
 * Every name and address below is invented: the PC is "FAKEPC", the people "alice" and "bob",
 * the domain "CONTOSO", the addresses from the documentation ranges (192.0.2.0/24,
 * 198.51.100.0/24, 203.0.113.0/24, 2001:db8::/32).
 */
#include <stdio.h>
#include <string.h>

#include "core/eventlog.h"
#include "fixtures/privacy_versions.h"
#include "support/check.h"

static const ev_names NAMES = {{"FAKEPC", "fakepc.example"}};

/* Mask `in` with every rule (ev_mask_message) and compare with `want`; also checks the result is
 * never longer and that masking it again changes nothing. */
static void expect_st(const char *in, const char *want, ev_mask_stats *st)
{
    char buf[1024];
    size_t n = strlen(in), m, again;
    (void)snprintf(buf, sizeof buf, "%s", in);
    m = ev_mask_message(buf, n, &NAMES, st);
    buf[m] = '\0';
    CHECK(m <= n);
    if (strcmp(buf, want) != 0) {
        (void)fprintf(stderr, "  in:   %s\n  got:  %s\n  want: %s\n", in, buf, want);
    }
    CHECK(strcmp(buf, want) == 0);
    again = ev_mask_message(buf, m, &NAMES, NULL);
    CHECK(again == m);
}

static void expect(const char *in, const char *want) { expect_st(in, want, NULL); }
static void same(const char *in) { expect(in, in); }

/* ---- A1 ---- */
static void test_pc_accounts(void)
{
    ev_mask_stats st;
    memset(&st, 0, sizeof st);
    /* Since Phase 12a, A5 then masks the name itself: "<PC>\\*" becomes "*\\*". */
    expect_st("to the user FAKEPC\\alice from address LocalHost (Using LRPC)",
              "to the user *\\* from address LocalHost (Using LRPC)", &st);
    CHECK_EQ_INT(st.pc_account, 1);
    CHECK_EQ_INT(st.pc_name[EV_PC_ACCOUNT], 1);
    expect("on behalf of user fakepc\\alice for the following reason", "on behalf of user *\\* for the following reason");
    expect("Account fakepc.example\\bob.", "Account *\\*.");                       /* the DNS name; full stop kept */
    expect("(FAKEPC\\alice)", "(*\\*)");
    expect("FAKEPC\\*", "*\\*");                                                  /* masked by A1 already: A5 still */
    same("OTHERFAKEPC\\alice");                                                    /* not this PC: a name inside a word */
    expect("\\\\FAKEPC\\share\\file.txt", "\\\\*\\share\\file.txt");                /* A5's UNC place; the share stays */
    expect("The process has initiated the restart of computer FAKEPC on behalf of",
           "The process has initiated the restart of computer * on behalf of");     /* A5's "computer" place */
    {
        char buf[64] = "FAKEPC\\alice";
        CHECK_EQ_INT(ev_mask_accounts(buf, strlen(buf), NULL, NULL), strlen("FAKEPC\\alice")); /* no names known */
    }
}

/* ---- A2 ---- */
static void test_label_accounts(void)
{
    ev_mask_stats st;
    size_t i;
    memset(&st, 0, sizeof st);
    expect_st("User: CONTOSO\\bob", "User: CONTOSO\\*", &st);
    CHECK_EQ_INT(st.label_account, 1);
    expect("Account Name: CONTOSO\\bob was", "Account Name: CONTOSO\\* was");
    expect("user name CONTOSO\\bob", "user name CONTOSO\\*");
    expect("username=corp.contoso.com\\bob;", "username=corp.contoso.com\\*;");
    expect("Account:\tCONTOSO\\bob", "Account:\tCONTOSO\\*");
    same("Software\\Microsoft\\Windows");          /* no label: a registry path */
    same("superuser CONTOSO\\bob");                /* "user" inside a word */
    same("User: CONTOSO\\*");
    /* Each kept well-known domain, after every label. */
    for (i = 0; i < ev_well_known_domain_count; i++) {
        char text[128];
        (void)snprintf(text, sizeof text, "User: %s\\SomeAccount", ev_well_known_domains[i]);
        same(text);
        (void)snprintf(text, sizeof text, "account %s\\SomeAccount.", ev_well_known_domains[i]);
        same(text);
        (void)snprintf(text, sizeof text, "user name: %s\\Some-Account_1", ev_well_known_domains[i]);
        same(text);
    }
    CHECK_EQ_INT(ev_well_known_domain_count, 8);
    same("User: nt authority\\system");            /* case-insensitive, as Windows compares them */
}

/* ---- A3 ---- */
static void test_profiles(void)
{
    ev_mask_stats st;
    memset(&st, 0, sizeof st);
    expect_st("C:\\Users\\alice\\AppData\\Local\\Temp\\x.tmp", "C:\\Users\\*\\AppData\\Local\\Temp\\x.tmp", &st);
    CHECK_EQ_INT(st.profile, 1);
    expect("C:\\Users\\John Smith\\Desktop", "C:\\Users\\*\\Desktop");             /* a name with a space */
    expect("C:\\Users\\alice", "C:\\Users\\*");                                     /* ends the text */
    expect("C:\\Users\\alice.", "C:\\Users\\*.");                                   /* ... a sentence */
    expect("profile C:\\Users\\alice and more", "profile C:\\Users\\* and more");    /* ... a token */
    expect("'C:\\Users\\alice', 'x'", "'C:\\Users\\*', 'x'");
    expect("C:\\Users\\alice, D:\\x", "C:\\Users\\*, D:\\x");
    expect("C:\\Users\\ALICE~1\\AppData", "C:\\Users\\*\\AppData");                 /* 8.3 short form */
    expect("C:/Users/alice/Documents", "C:/Users/*/Documents");                     /* forward slashes */
    expect("c:\\users\\alice\\ntuser.dat", "c:\\users\\*\\ntuser.dat");
    expect("\\\\?\\C:\\Users\\alice\\x", "\\\\?\\C:\\Users\\*\\x");
    expect("C:\\Users\\a\\x C:\\Users\\b\\y", "C:\\Users\\*\\x C:\\Users\\*\\y");
    same("C:\\Users\\Public\\Desktop");
    same("C:\\Users\\Default\\NTUSER.DAT");
    same("C:\\Users\\Default User\\x");
    same("C:\\Users\\All Users\\Microsoft");
    same("C:\\Users\\public");
    same("C:\\Users\\");
    same("C:\\Users\\*\\x");
    same("C:\\UsersData\\alice");                                                   /* not the profile folder */
    same("C:\\Users/alice");                                                        /* mixed separators: not a path */
}

/* ---- A4 ---- */
static void test_emails(void)
{
    ev_mask_stats st;
    memset(&st, 0, sizeof st);
    expect_st("contact alice.smith@example.com.", "contact *@*.", &st);
    CHECK_EQ_INT(st.email, 1);
    expect("a@b.co", "*@*");
    expect("<bob+tag@mail.contoso.org>", "<*@*>");
    /* Must not match. */
    same("version 1.2.3@4.5.6");                        /* version@build */
    same("10.0.26100@2454.1");
    same("npm@10.2.4");
    same("icon@2x.png");                                /* a file name */
    same("Logo@1.5x.scale-200.svg");
    same("node_modules/@types/node");                   /* a package name */
    same("@microsoft/teams-js@2.19.0");
    same("OneSyncSvc@1a2b3c");                          /* a per-user service name */
    same("\\Microsoft\\Windows\\Tasks\\Update@Logon");  /* a scheduled task */
    same("Task@contoso");                               /* no dot */
    same("user@localhost");
    same("x@y.c");                                      /* a one-letter last part */
    same("x@y.c0m");                                    /* a digit in the last part */
    same("C:\\x\\alice@example.com");                   /* after a path separator: a file name */
    same("x@@y.com");
    same("foo@bar.dll");
}

/* ---- B1 ---- */
static void test_ipv4(void)
{
    ev_mask_stats st;
    memset(&st, 0, sizeof st);
    expect_st("NtpClient: 192.0.2.10:123->203.0.113.5:123", "NtpClient: *.*.*.*:123->*.*.*.*:123", &st);
    CHECK_EQ_INT(st.ipv4, 2);
    expect("http://198.51.100.7:8080/path", "http://*.*.*.*:8080/path");
    expect("https://198.51.100.7/", "https://*.*.*.*/");
    expect("192.0.2.1 -> 192.0.2.2", "192.0.2.1 -> *.*.*.*");     /* the first has no context */
    expect("address 192.0.2.3.", "address *.*.*.*.");
    expect("IP=192.0.2.3,", "IP=*.*.*.*,");
    expect("ip: 192.0.2.3", "ip: *.*.*.*");
    expect("IPv4 Address: 192.0.2.3", "IPv4 Address: *.*.*.*");
    expect("addr=192.0.2.3", "addr=*.*.*.*");
    expect("peer 192.0.2.3", "peer *.*.*.*");
    expect("server [192.0.2.3]", "server [*.*.*.*]");
    expect("client (192.0.2.3)", "client (*.*.*.*)");
    expect("gateway 192.0.2.1", "gateway *.*.*.*");
    expect("DNS server 192.0.2.53", "DNS server *.*.*.*");
    expect("host 192.0.2.3", "host *.*.*.*");
    expect("remote 192.0.2.3", "remote *.*.*.*");
    expect("Source: 192.0.2.3", "Source: *.*.*.*");
    expect("Destination 192.0.2.3", "Destination *.*.*.*");
    expect("src=192.0.2.3 dst=192.0.2.4", "src=*.*.*.* dst=*.*.*.*");
    expect("192.0.2.0/24", "*.*.*.*/24");
    expect("255.255.255.255:67", "*.*.*.*:67");
    /* Kept: loopback and 0.0.0.0. */
    same("http://127.0.0.1:5357/");
    same("http://127.10.20.30:80/");
    expect("0.0.0.0:123->192.0.2.9", "0.0.0.0:123->*.*.*.*"); /* 0.0.0.0 kept, the peer masked */
    /* Must not match: versions and other dotted numbers without an address context. */
    same("1.2.3.4");
    same("Version 10.0.26100.2454");
    same("version 10.0.19041.1");
    same("upgraded from 1.2.3.4 to 1.2.3.5");          /* B1's accepted limit: "from", "to" */
    same("Product version: 192.168.1.1");
    same("Version=2.0.0.0, Culture=neutral");
    same("fault 10.0.22621.3880, time 0x1a2b");
    same("C:\\Program Files\\App\\1.2.3.4\\x.dll");
    same("Microsoft.Windows.Photos_2024.11050.3002.0_x64__8wekyb3d8bbwe");
    same("1.2.3.4.5");                                  /* five parts */
    same("address 1.2.3.4.5");
    same("address 1.2.3");                              /* three parts */
    same("address 10.01.2.3");                          /* a leading zero */
    same("address 1.2.3.256");                          /* a part over 255 */
    same("address 1.2.3.4a");
    same("v1.2.3.4");
    same("Zip 1.2.3.4");                                /* "ip" inside a word */
    same("OID 1.3.6.1.4.1.311");
    same("host\\1.2.3.4");                              /* a path, not a context */
}

/* ---- B2 ---- */
static void test_ipv6(void)
{
    ev_mask_stats st;
    memset(&st, 0, sizeof st);
    expect_st("2001:0db8:0000:0000:0000:ff00:0042:8329", "*", &st);
    CHECK_EQ_INT(st.ipv6, 1);
    expect("address 2001:db8::1.", "address *.");
    expect("fe80::1c2d:3e4f:5a6b:7c8d%12 up", "* up");               /* a zone */
    expect("fe80::1c2d:3e4f:5a6b:7c8d%eth0", "*");
    expect("[2001:db8::1]:443", "[*]:443");                          /* brackets and port kept */
    expect("http://[2001:db8:0:0:1::2]/", "http://[*]/");
    expect("::ffff:192.0.2.1", "*");                                 /* IPv4 inside IPv6 */
    expect("2001:db8::", "*");
    same("::1");
    same("::");
    same("[::1]:80");
    same("12:34:56");                                                /* times */
    same("10:33:35.123");
    same("2026-11-29T10:33:35Z");
    same("{01234567-89ab-cdef-0123-456789abcdef}");                  /* a GUID */
    same("00:11:22:33:44:55:66:77");                                 /* a hex dump */
    same("dead::beef");                                              /* no digit: a word */
    same("std::vector");
    same("Class::Method2");
    same("1::2::3");                                                 /* two "::" */
    same("12345::1");                                                /* a group over 4 */
    same("a1:b2:c3:d4:e5:f6:a7:b8:c9");                              /* nine groups */
}

/* ---- B3 ---- */
static void test_mac(void)
{
    ev_mask_stats st;
    memset(&st, 0, sizeof st);
    expect_st("00:1A:2B:3C:4D:5E", "*", &st);
    CHECK_EQ_INT(st.mac, 1);
    expect("MAC 00-1a-2b-3c-4d-5e.", "MAC *.");
    expect("(00:1A:2B:3C:4D:5E)", "(*)");
    same("00:1A-2B:3C:4D:5E");                                       /* mixed separators */
    same("00-1A-2B-3C-4D-5E-6F");                                    /* seven groups */
    same("00:1A:2B:3C:4D:5E:6F");
    same("100:1A:2B:3C:4D:5E");
    same("00 1A 2B 3C 4D 5E");                                       /* a hex dump */
    same("01234567-89ab-cdef");                                      /* GUID parts */
    same("x00-1A-2B-3C-4D-5E");
}

/* ---- the must-not-match fixture: every non-address dotted value of the owner's 30 days, in each
 * context it was seen in and in every address context B1 knows: none may change ---- */
/* `context` with each "%s" replaced by `value` (a plain copy: no format string built at run time). */
static size_t fill(char *out, size_t cap, const char *context, const char *value)
{
    size_t w = 0, vl = strlen(value);
    while (*context != '\0' && w + 1u < cap) {
        if (context[0] == '%' && context[1] == 's' && w + vl + 1u < cap) {
            memcpy(out + w, value, vl);
            w += vl;
            context += 2;
        } else {
            out[w++] = *context++;
        }
    }
    out[w] = '\0';
    return w;
}

static void test_versions_fixture(void)
{
    static const char *const contexts[] = {
        "%s", "Version %s", "version: %s", "Version=%s, Culture=neutral", "v%s", "(%s)", "\\App\\%s\\x.dll",
        "Package_%s_x64__8wekyb3d8bbwe", "upgraded from %s to %s", "address %s", "IP=%s", "host %s",
        "server [%s]", "%s:80", "%s/24", "http://%s:8080/", "-> %s", "src=%s dst=%s",
    };
    size_t i, k, n = sizeof privacy_versions / sizeof privacy_versions[0];
    int changed = 0;
    for (i = 0; i < n; i++) {
        for (k = 0; k < sizeof contexts / sizeof contexts[0]; k++) {
            char text[256], buf[256];
            size_t len, m;
            len = fill(text, sizeof text, contexts[k], privacy_versions[i]);
            memcpy(buf, text, len + 1u);
            m = ev_mask_message(buf, len, &NAMES, NULL);
            if (m != len || memcmp(buf, text, len) != 0) {
                changed++;
                buf[m] = '\0';
                (void)fprintf(stderr, "  changed: %s -> %s\n", text, buf);
            }
        }
    }
    CHECK_EQ_INT(n, 108);
    CHECK_EQ_INT(changed, 0);
}

/* ---- found by the fuzz target: masks meeting each other, masked twice ---- */
static void stable(const char *in)
{
    char buf[256];
    size_t n = strlen(in), m, again;
    (void)snprintf(buf, sizeof buf, "%s", in);
    m = ev_mask_message(buf, n, &NAMES, NULL);
    CHECK(m <= n);
    again = ev_mask_message(buf, m, &NAMES, NULL);
    CHECK(again == m);
}

static void test_fuzz_finds(void)
{
    stable("C:\\Users\\Defaul::8080/x");                         /* a profile, then IPv6 next to it */
    stable("peer: 192.0.2.10:123->203.0.113.50::123");             /* IPv4, then "::123" */
    stable("12:34::92.0.2.133:35.123");
    stable("C:\\Users\\Jo443 fe80::1c2d:3e4f:5a\\6b:7c8d%12");    /* "* *\\" after IPv6 */
    stable("33:44:55::\\Users\\Default User-5e 00:11:22:33:44:55::\\Users\\Default User\\x");
    stable("C:\\Users\\::ffff:192\xbb" "0.2.1");
    expect("C:\\Users\\*x", "C:\\Users\\*x");                     /* starts with a mask: left */
}

/* ---- item 4: direction marks (U+200E, U+200F, U+061C) dropped at word edges ---- */
#define LRM "\xE2\x80\x8E"
#define RLM "\xE2\x80\x8F"
#define ALM "\xD8\x9C"

/* Masked, then cleaned as the tool cleans a message: what a client reads. */
static void expect_clean(const char *in, const char *want)
{
    char buf[256], out[256];
    size_t n = strlen(in), m;
    memcpy(buf, in, n + 1u);
    m = ev_mask_message(buf, n, &NAMES, NULL);
    (void)ev_message_clean(out, sizeof out, buf, m, SIZE_MAX);
    if (strcmp(out, want) != 0) (void)fprintf(stderr, "  clean got: %s\n  want:      %s\n", out, want);
    CHECK(strcmp(out, want) == 0);
}

static void test_marks(void)
{
    ev_mask_stats st;
    memset(&st, 0, sizeof st);
    /* The owner's three date shapes (M9). */
    expect_st("changed to " LRM "2026" LRM "-" LRM "11" LRM "-" LRM "29T10:33:35.500Z.",
              "changed to 2026-11-29T10:33:35.500Z.", &st);
    CHECK_EQ_INT(st.marks_dropped, 5);
    CHECK_EQ_INT(st.marks_kept, 0);
    expect("at " LRM "11/" LRM "29/" LRM "2026 " LRM "10:33:35 AM", "at 11/29/2026 10:33:35 AM");
    expect("on " LRM "Saturday, " LRM "November " LRM "29, " LRM "2026", "on Saturday, November 29, 2026");
    expect_clean("The system time has changed to " LRM "2026" LRM "-" LRM "11" LRM "-" LRM "29T10:33:35.5Z",
                 "The system time has changed to 2026-11-29T10:33:35.5Z");
    /* Inside a word: kept, and shown as '?'. */
    memset(&st, 0, sizeof st);
    expect_st("sv" LRM "chost.exe", "sv" LRM "chost.exe", &st);
    CHECK_EQ_INT(st.marks_kept, 1);
    CHECK_EQ_INT(st.marks_dropped, 0);
    expect_clean("sv" LRM "chost.exe", "sv?chost.exe");
    expect_clean("9" LRM "a", "9?a");                          /* a digit and a letter */
    expect_clean("a" RLM "1", "a?1");
    expect_clean("a" ALM "b", "a?b");
    /* Two marks in a row: judged together. */
    expect_clean("a" LRM RLM "b", "a??b");
    expect("x " LRM RLM "y", "x y");
    expect("x" LRM ALM " y", "x y");
    expect("x" LRM LRM LRM, "x");
    /* Alone, at the start, at the end. */
    expect(LRM, "");
    expect(RLM, "");
    expect(ALM, "");
    expect(LRM RLM ALM, "");
    expect(LRM "abc" LRM, "abc");
    expect("(" RLM "x" RLM ")", "(x)");
    /* Next to a non-ASCII character: counted as part of a word, so a mark between it and a letter
     * stays; one before a space goes. */
    expect_clean("\xC3\xA9" LRM "x", "\xC3\xA9?x");
    expect("\xC3\xA9" LRM " x", "\xC3\xA9 x");
    /* Before an address and an account name: the masks still apply. */
    expect("address" LRM " 192.0.2.1", "address *.*.*.*");
    expect("address " LRM "192.0.2.1", "address *.*.*.*");
    expect(LRM "192.0.2.1" LRM ":80", "*.*.*.*:80");
    expect("[" LRM "2001:db8::1]:443", "[*]:443");
    expect("user " LRM "FAKEPC\\alice", "user *\\*");
    expect("FAKEPC" LRM "\\alice", "*\\*");
    expect("C:\\Users\\" LRM "alice\\x", "C:\\Users\\*\\x");
    /* A date never becomes an address once its marks are gone. */
    expect(LRM "10:33:35" LRM, "10:33:35");
    expect(LRM "12:34:56:78:9a:bc" LRM, "*");                 /* a real MAC shape still is */
    /* Every other invisible character keeps its '?', at a word edge too (F2). */
    expect_clean("x \xE2\x80\xAE" "y", "x ?y");               /* U+202E RIGHT-TO-LEFT OVERRIDE */
    expect_clean("x \xE2\x80\xAA" "y", "x ?y");               /* U+202A LEFT-TO-RIGHT EMBEDDING */
    expect_clean("x \xE2\x81\xA6" "y", "x ?y");               /* U+2066 LEFT-TO-RIGHT ISOLATE */
    expect_clean("x \xE2\x81\xA9" "y", "x ?y");               /* U+2069 POP DIRECTIONAL ISOLATE */
    expect_clean("x \xE2\x80\x8B" "y", "x ?y");               /* U+200B ZERO WIDTH SPACE */
    expect_clean("x \xE2\x80\x8D" "y", "x ?y");               /* U+200D ZERO WIDTH JOINER */
    expect_clean("x \xE2\x81\xA0" "y", "x ?y");               /* U+2060 WORD JOINER */
    expect_clean("x \xEF\xBB\xBF" "y", "x ?y");               /* U+FEFF */
    expect_clean("x \xC2\xAD" "y", "x ?y");                   /* U+00AD SOFT HYPHEN */
    expect_clean("x \xF3\xA0\x81\x81" "y", "x ?y");           /* U+E0041 TAG LATIN CAPITAL LETTER A */
    expect_clean("x \x01" "y", "x ?y");                       /* a control character */
    /* Invalid UTF-8 next to a mark: the bad byte counts as part of a word, and stays a '?'. */
    expect_clean("\xFF" LRM "a", "??a");
    expect_clean("\xFF" LRM " a", "? a");
    /* Found by fuzz_privacy: a kept mark next to what a mask then replaced (masking twice changes
     * nothing, because '*' counts as part of a word). */
    stable("http://1 27\xE2\x80\x8E" "2.0.2.29/2026");
    stable("a\xE2\x80\x8E" "bob@example.com");
    /* A mark cut off at the end is not a mark: left for text_clean, which drops the fragment. */
    expect("x \xE2\x80", "x \xE2\x80");
}

/* ---- order, and the other masks together ---- */
static void test_order(void)
{
    char buf[256];
    size_t n;
    (void)snprintf(buf, sizeof buf, "%s",
                   "user FAKEPC\\alice SID (S-1-5-21-111111111-222222222-333333333-1001) "
                   "profile C:\\Users\\alice\\x from address 192.0.2.4:135");
    n = ev_mask_message(buf, strlen(buf), &NAMES, NULL);
    buf[n] = '\0';
    CHECK(strcmp(buf, "user *\\* SID (S-1-5-21-*-1001) profile C:\\Users\\*\\x from address *.*.*.*:135") == 0);
    if (strcmp(buf, "user *\\* SID (S-1-5-21-*-1001) profile C:\\Users\\*\\x from address *.*.*.*:135") != 0) {
        (void)fprintf(stderr, "  got: %s\n", buf);
    }
    /* No names known: A1 skipped, the rest still applied. */
    (void)snprintf(buf, sizeof buf, "%s", "FAKEPC\\alice C:\\Users\\alice");
    n = ev_mask_message(buf, strlen(buf), NULL, NULL);
    buf[n] = '\0';
    CHECK(strcmp(buf, "FAKEPC\\alice C:\\Users\\*") == 0);
    /* Empty text. */
    CHECK_EQ_INT(ev_mask_message(buf, 0, &NAMES, NULL), 0);
}

int main(void)
{
    test_pc_accounts();
    test_label_accounts();
    test_profiles();
    test_emails();
    test_ipv4();
    test_ipv6();
    test_mac();
    test_versions_fixture();
    test_fuzz_finds();
    test_marks();
    test_order();
    return CHECK_DONE();
}
