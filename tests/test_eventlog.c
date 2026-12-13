/* test_eventlog.c - grouping, filtering, message cleaning and SID masking, with synthetic events. */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/eventlog.h"
#include "support/check.h"

static ev_record rec(ev_log log, const char *provider, uint32_t id, uint8_t level, uint64_t t)
{
    ev_record r;
    memset(&r, 0, sizeof r);
    r.log = log;
    (void)snprintf(r.provider, sizeof r.provider, "%s", provider);
    r.event_id = id;
    r.level_raw = level;
    r.time_filetime = t;
    return r;
}

static void test_severity_and_names(void)
{
    CHECK(ev_severity_of(1) == EV_CRITICAL && ev_severity_of(2) == EV_ERROR);
    CHECK(ev_severity_of(3) == EV_WARNING && ev_severity_of(4) == EV_INFO);
    CHECK(ev_severity_of(0) == EV_INFO && ev_severity_of(5) == EV_INFO && ev_severity_of(200) == EV_INFO);
    CHECK(ev_provider_name_ok("Microsoft-Windows-WHEA-Logger", 29));
    CHECK(ev_provider_name_ok("Service Control Manager", 23));
    CHECK(!ev_provider_name_ok("", 0));
    CHECK(!ev_provider_name_ok("x' or '1'='1", 12));   /* quotes: refused */
    CHECK(!ev_provider_name_ok("a]b", 3));
    CHECK(!ev_provider_name_ok("a\nb", 3));
    {
        char big[200];
        memset(big, 'a', sizeof big);
        CHECK(!ev_provider_name_ok(big, sizeof big));
    }
}

static void test_grouping(void)
{
    arena a;
    ev_grouper g;
    long gi;
    bool is_new;
    ev_record r;

    arena_init(&a, 4u << 20);
    CHECK(ev_grouper_init(&g, &a, NULL, 0) == WP_OK);
    /* newest first, as the reader delivers them */
    r = rec(EV_LOG_SYSTEM, "Disk", 153, 3, 900);
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == 0 && is_new);
    r = rec(EV_LOG_SYSTEM, "Disk", 153, 3, 800);
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == 0 && !is_new);
    r = rec(EV_LOG_APPLICATION, "Disk", 153, 3, 850);    /* same provider+id, other log */
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == 1 && is_new);
    r = rec(EV_LOG_SYSTEM, "Disk", 7, 2, 700);           /* other id */
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == 2 && is_new);
    r = rec(EV_LOG_SYSTEM, "Disk", 153, 3, 950);         /* out of order: max still right */
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == 0 && !is_new);
    r = rec(EV_LOG_SYSTEM, "Kernel-Power", 41, 1, 100);
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == 3 && is_new);

    CHECK(g.group_count == 4 && g.matched == 6);
    CHECK(g.groups[0].count == 3 && g.groups[0].first_filetime == 800 && g.groups[0].last_filetime == 950);

    ev_grouper_sort(&g);                                  /* critical first, then count */
    CHECK(g.groups[0].event_id == 41 && g.groups[0].severity == EV_CRITICAL);
    CHECK(g.groups[1].event_id == 7 && g.groups[1].severity == EV_ERROR);
    CHECK(g.groups[2].event_id == 153 && g.groups[2].count == 3);
    CHECK(g.groups[3].log == EV_LOG_APPLICATION);
    arena_free(&a);
}

static void test_provider_filter_and_limit(void)
{
    static const char *const want[] = {"microsoft-windows-whea-logger"};
    arena a;
    ev_grouper g;
    long gi;
    bool is_new;
    ev_record r;
    uint32_t i;

    arena_init(&a, 4u << 20);
    CHECK(ev_grouper_init(&g, &a, want, 1) == WP_OK);
    r = rec(EV_LOG_SYSTEM, "Microsoft-Windows-WHEA-Logger", 19, 3, 5);  /* case differs */
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == 0);
    r = rec(EV_LOG_SYSTEM, "Disk", 153, 3, 4);
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == -1 && !is_new);
    r = rec(EV_LOG_SYSTEM, "Microsoft-Windows-WHEA-Logger-Extra", 19, 3, 3); /* not a prefix match */
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == -1);
    CHECK(g.matched == 1 && g.group_count == 1);
    arena_free(&a);

    /* More distinct keys than the table holds: the extra ones are counted as dropped. */
    arena_init(&a, 4u << 20);
    CHECK(ev_grouper_init(&g, &a, NULL, 0) == WP_OK);
    for (i = 0; i < EV_MAX_GROUPS + 10u; i++) {
        r = rec(EV_LOG_SYSTEM, "P", i, 4, i);
        CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK);
    }
    CHECK(g.group_count == EV_MAX_GROUPS && g.dropped == 10);
    r = rec(EV_LOG_SYSTEM, "P", 5, 4, 1);                  /* an existing key still counts */
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && gi == 5 && !is_new);
    arena_free(&a);
}

/* Length of a string literal without its terminating zero (counted by the compiler). */
#define LIT(s) s, (sizeof s - 1u)

static void test_message_clean(void)
{
    char out[EV_MESSAGE_MAX_BYTES];
    char big[2000];
    size_t i, chars;

    CHECK(!ev_message_clean(out, sizeof out, LIT("  A disk\r\n\r\n\terror  occurred. "), 300));
    CHECK(strcmp(out, "A disk error occurred.") == 0);

    /* A hostile message: an escape sequence, a NUL, a fake JSON break, DEL, and a
     * right-to-left override (U+202E) that would make the rest display reversed. */
    {
        const char hostile[] = "ok\x1b[31m\x00\"}],\"x\":1\x7f \xe2\x80\xae" "evil";
        CHECK(!ev_message_clean(out, sizeof out, hostile, sizeof hostile - 1u, 300));
        CHECK(strcmp(out, "ok?[31m?\"}],\"x\":1? ?evil") == 0);
    }
    /* Other invisible direction and width controls: U+200B, U+200F, U+2066, U+2069. */
    CHECK(!ev_message_clean(out, sizeof out, LIT("a\xe2\x80\x8b" "b\xe2\x80\x8f" "c\xe2\x81\xa6" "d\xe2\x81\xa9" "e"), 300));
    CHECK(strcmp(out, "a?b?c?d?e") == 0);
    /* Ordinary non-ASCII text is kept: e acute, the euro sign, an emoji. */
    CHECK(!ev_message_clean(out, sizeof out, LIT("caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80"), 300));
    CHECK(strcmp(out, "caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80") == 0);

    /* Broken UTF-8 becomes '?': a lone continuation byte, a cut sequence, a bad 2nd byte. */
    CHECK(!ev_message_clean(out, sizeof out, LIT("a\x80" "b\xc3" "(c"), 300));
    CHECK(strcmp(out, "a?b?(c") == 0);
    CHECK(!ev_message_clean(out, sizeof out, LIT("end\xe2\x82"), 300)); /* cut at the end */
    CHECK(strcmp(out, "end") == 0);

    /* 300 characters, counted as characters: a 2-byte character 400 times. */
    for (i = 0; i + 1 < sizeof big; i += 2) {
        /* Copied from a string literal: on MSVC `char` is signed, so writing (char)0xC3
         * is warning C4310 ("cast truncates constant value"), an error under /WX. */
        (void)memcpy(big + i, "\xc3\xa9", 2); /* é */
    }
    CHECK(ev_message_clean(out, sizeof out, big, 800, 300));
    for (i = 0, chars = 0; out[i] != '\0'; i++) {
        if (((unsigned char)out[i] & 0xC0u) != 0x80u) chars++;
    }
    CHECK(chars == 300 && strlen(out) == 600);
}

/* Mask one string the way ev_grouper_set_message does; `out` gets the result. */
static void mask(const char *in, char *out, size_t cap)
{
    size_t len = strlen(in), n;
    CHECK(len < cap);
    (void)memcpy(out, in, len);
    n = ev_mask_sids(out, len);
    CHECK(n <= len);
    out[n] = '\0';
}

static void check_masks(const char *in, const char *want)
{
    char out[256];
    mask(in, out, sizeof out);
    if (strcmp(out, want) != 0) {
        (void)fprintf(stderr, "mask \"%s\": got \"%s\", want \"%s\"\n", in, out, want);
        CHECK(0);
    }
}

/* A second copy of the allow-list (COLLECTOR_NOTES section 5), so a typo in either fails. */
static void test_sid_allow_list(void)
{
    static const char *const kept[] = {
        "S-1-0-0", "S-1-1-0", "S-1-2-0", "S-1-2-1", "S-1-3-0", "S-1-3-1", "S-1-3-2", "S-1-3-3",
        "S-1-3-4", "S-1-4", "S-1-5", "S-1-5-1", "S-1-5-2", "S-1-5-3", "S-1-5-4", "S-1-5-6",
        "S-1-5-7", "S-1-5-8", "S-1-5-9", "S-1-5-10", "S-1-5-11", "S-1-5-12", "S-1-5-13",
        "S-1-5-14", "S-1-5-15", "S-1-5-17", "S-1-5-18", "S-1-5-19", "S-1-5-20", "S-1-5-80",
        "S-1-5-80-0", "S-1-5-83-0", "S-1-5-113", "S-1-5-114", "S-1-5-64-10", "S-1-5-64-14",
        "S-1-5-64-21",
        /* builtin aliases: any S-1-5-32-<alias>, listed on the page or not */
        "S-1-5-32-544", "S-1-5-32-545", "S-1-5-32-573", "S-1-5-32-580", "S-1-5-32-999",
    };
    size_t i;
    for (i = 0; i < sizeof kept / sizeof kept[0]; i++) {
        char sentence[64];
        (void)snprintf(sentence, sizeof sentence, "by %s.", kept[i]);
        check_masks(sentence, sentence);
    }
    check_masks("s-1-5-18", "s-1-5-18"); /* lower-case 's' is still the same SID */
}

static void test_sid_shapes(void)
{
    /* S-1-5-21 account SIDs: the RID stays, mid-sentence and at the very end */
    check_masks("User S-1-5-21-3623811015-3361044348-30300820-1013 logged on.", "User S-1-5-21-*-1013 logged on.");
    check_masks("logged on as S-1-5-21-1-2-3-500", "logged on as S-1-5-21-*-500");
    check_masks("key S-1-5-21-1-2-3-1001_Classes", "key S-1-5-21-*-1001_Classes");
    check_masks("(s-1-5-21-11-22-33-1001)", "(S-1-5-21-*-1001)");
    check_masks("S-1-5-21-1-2-3-1001, S-1-5-21-4-5-6-1002.", "S-1-5-21-*-1001, S-1-5-21-*-1002.");
    check_masks("S-1-5-21-1-2-3-x", "S-1-5-21-*-x"); /* a domain SID and a dash */
    check_masks("domain S-1-5-21-1-2-3.", "domain S-1-5-21-*.");
    check_masks("S-1-5-21-1-2-3-12345678901", "S-1-5-21-*"); /* an 11-digit RID is no RID */
    check_masks("S-1-5-21-1-2", "S-1-5-21-*");              /* too short for the RID shape */
    check_masks("S-1-5-21-1-2-3-4-5", "S-1-5-21-*");        /* too long for it */
    /* Entra ID (Azure AD) accounts */
    check_masks("user S-1-12-1-1234567890-1234567890-1234567890-1234567890 signed in",
                "user S-1-12-1-* signed in");
    /* anything else long, including shapes not seen yet */
    check_masks("NT SERVICE S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464 owns it",
                "NT SERVICE S-1-5-80-* owns it");
    check_masks("session S-1-5-5-0-123456", "session S-1-5-5-*");
    check_masks("cap S-1-15-3-1024-1065365936-1281604716-3511738428", "cap S-1-15-3-*");
    check_masks("S-1-99-7-8-9", "S-1-99-7-*");
    check_masks("S-1-0x000000000012-1-2-3-4", "S-1-0x000000000012-1-*"); /* hex authority */
    /* glued to other text: still masked (default-deny) */
    check_masks("userS-1-12-1-1-2-3-4abc", "userS-1-12-1-*abc");
    check_masks("XS-1-5-21-1-2-3-4", "XS-1-5-21-*-4");
    /* one or two sub-authorities, not on the list: kept */
    check_masks("S-1-5-90-0 and S-1-16-12288", "S-1-5-90-0 and S-1-16-12288");
    /* not SIDs */
    check_masks("S-2-5-21-1-2-3-4", "S-2-5-21-1-2-3-4"); /* revision 2 */
    check_masks("S-12-5-21-1-2-3-4", "S-12-5-21-1-2-3-4");
    check_masks("S-1-x-1-2-3", "S-1-x-1-2-3");
    check_masks("S-1-", "S-1-");
    check_masks("S-1", "S-1");
    check_masks("", "");
}

/* Through the grouper: masked before the 300-character cut, so a SID near the cut never
 * shows its sub-authorities, whatever its shape. */
static void sid_near_cut(const char *sid, size_t at, const char *must_not_show)
{
    char text[400];
    arena a;
    ev_grouper g;
    ev_record r = rec(EV_LOG_SYSTEM, "P", 1, 2, 10);
    long gi;
    bool is_new;

    memset(text, 'a', sizeof text);
    text[at - 1u] = ' ';
    (void)memcpy(text + at, sid, strlen(sid));
    arena_init(&a, 4u << 20);
    CHECK(ev_grouper_init(&g, &a, NULL, 0) == WP_OK);
    CHECK(ev_grouper_add(&g, &r, &gi, &is_new) == WP_OK && is_new);
    CHECK(ev_grouper_set_message(&g, 0, text, sizeof text) == WP_OK);
    CHECK(g.groups[0].message_truncated);
    if (strstr(g.groups[0].message, must_not_show) != NULL) {
        (void)fprintf(stderr, "sid near the cut: \"%s\" shows %s\n", sid, must_not_show);
        CHECK(0);
    }
    arena_free(&a);
}

static void test_message_sid_at_cut(void)
{
    /* straddling the cut: starts 10 characters before it */
    sid_near_cut("S-1-5-21-3623811015-3361044348-30300820-1013", 290, "3623811015");
    sid_near_cut("S-1-12-1-1234567890-2234567890-3234567890-4234567890", 290, "1234567890");
    /* at the end of what is kept: the masked form fits exactly ("S-1-12-1-*" is 10) */
    sid_near_cut("S-1-12-1-1234567890-2234567890-3234567890-4234567890", 290, "-1234");
    /* starting right at the cut: nothing of it is shown at all */
    sid_near_cut("S-1-5-21-3623811015-3361044348-30300820-1013", 299, "362");
}

/* Phase 10 item 6b (owner's B1): one group's messages under max_rows and the size budget. */
/* Device instance IDs (owner's decision and tests, 2026-12-04): mask `in` and compare. */
static bool masked_is(const char *in, const char *want)
{
    char buf[1200];
    size_t n = strlen(in);
    if (n >= sizeof buf) return false;
    memcpy(buf, in, n + 1u);
    n = ev_mask_instance_ids(buf, n);
    buf[n] = '\0';
    if (strcmp(buf, want) != 0) {
        (void)fprintf(stderr, "masked \"%s\"\n   got \"%s\"\n  want \"%s\"\n", in, buf, want);
        return false;
    }
    return true;
}

static void test_instance_ids(void)
{
    /* PCI (the survey's UserPnp 20003 shape), at the end of a sentence */
    CHECK(masked_is("for Device Instance ID PCI\\VEN_10DE&DEV_2803&SUBSYS_51731462&REV_A1\\4&22A14BB8&0&0008 with",
                    "for Device Instance ID PCI\\VEN_10DE&DEV_2803&SUBSYS_51731462&REV_A1\\* with"));
    CHECK(masked_is("Device HDAUDIO\\FUNC_01&VEN_10EC&DEV_0897\\4&1a&0&0001.", "Device HDAUDIO\\FUNC_01&VEN_10EC&DEV_0897\\*."));
    CHECK(masked_is("PCI\\VEN_10EC&DEV_8125\\01000000684CE00000", "PCI\\VEN_10EC&DEV_8125\\*")); /* end of the text */
    /* USB with a serial (a network adapter's hardware address), and in lower case */
    CHECK(masked_is("Device USB\\VID_0BDA&PID_8153\\00E04C680001 was configured.",
                    "Device USB\\VID_0BDA&PID_8153\\* was configured."));
    CHECK(masked_is("device usb\\vid_0bda&pid_8153\\00e04c680001 configured", "device usb\\vid_0bda&pid_8153\\* configured"));
    /* USBSTOR: the drive's serial */
    CHECK(masked_is("USBSTOR\\Disk&Ven_SanDisk&Prod_Ultra&Rev_1.00\\4C530001230814115184&0 started",
                    "USBSTOR\\Disk&Ven_SanDisk&Prod_Ultra&Rev_1.00\\* started"));
    /* Bluetooth LE and classic: the address in the device part too; a GUID in braces stays */
    CHECK(masked_is("BTHLE\\Dev_aabbccddeeff\\8&2a4c5d6e&0&aabbccddeeff", "BTHLE\\Dev_*\\*"));
    CHECK(masked_is("BTHENUM\\Dev_AABBCCDDEEFF\\7&1&0&BluetoothDevice_AABBCCDDEEFF", "BTHENUM\\Dev_*\\*"));
    CHECK(masked_is("BTHENUM\\{0000110b-0000-1000-8000-00805f9b34fb}_VID&0002004c_PID&2006\\7&abc&0&AABBCCDDEEFF_C00000000",
                    "BTHENUM\\{0000110b-0000-1000-8000-00805f9b34fb}_VID&0002004c_PID&2006\\*"));
    CHECK(masked_is("BTHLE\\Dev_aabbccddeeff00\\x", "BTHLE\\Dev_aabbccddeeff00\\*")); /* 14 hex: not standalone 12 */
    /* what may come before an ID: start, whitespace (tab, line break), ( " ' = [ < : and \Enum\ */
    CHECK(masked_is("a\tUSB\\V\\S1", "a\tUSB\\V\\*"));
    CHECK(masked_is("a\r\nUSB\\V\\S1", "a\r\nUSB\\V\\*"));
    CHECK(masked_is("(USB\\V\\S1)", "(USB\\V\\*)"));
    CHECK(masked_is("\"USB\\V\\S1\"", "\"USB\\V\\*\""));
    CHECK(masked_is("'USB\\V\\S1'", "'USB\\V\\*'"));
    CHECK(masked_is("id=USB\\V\\S1", "id=USB\\V\\*"));
    CHECK(masked_is("[USB\\V\\S1]", "[USB\\V\\*]"));
    CHECK(masked_is("<USB\\V\\S1>", "<USB\\V\\*>"));
    CHECK(masked_is("ID:USB\\V\\S1", "ID:USB\\V\\*"));
    CHECK(masked_is("ID: USB\\V\\S1", "ID: USB\\V\\*"));
    CHECK(masked_is("HKLM\\SYSTEM\\CurrentControlSet\\Enum\\USB\\VID_0BDA&PID_8153\\00E04C680001\\Device Parameters",
                    "HKLM\\SYSTEM\\CurrentControlSet\\Enum\\USB\\VID_0BDA&PID_8153\\*\\Device Parameters"));
    CHECK(masked_is("SWD\\MMDEVAPI\\{0.0.0.00000000}.{a1b2c3d4-0000-1111-2222-333344445555}",
                    "SWD\\MMDEVAPI\\*"));
    CHECK(masked_is("ROOT\\LEGACY_X\\0000 and ROOT\\SYSTEM\\0001", "ROOT\\LEGACY_X\\* and ROOT\\SYSTEM\\*"));
    /* left untouched: paths, registry keys, UNC, WMI namespaces, URLs, GUID paths, words */
    {
        static const char *const keep[] = {
            "C:\\Windows\\System32\\drivers\\x.sys",
            "C:\\USB\\VID_1\\S1",                     /* after a drive's backslash */
            "\\Device\\HarddiskVolume3\\Windows\\x",
            "\\??\\C:\\Users\\a\\NTUSER.DAT",
            "\\REGISTRY\\MACHINE\\SYSTEM",
            "HKLM\\SOFTWARE\\Microsoft\\Windows",
            "HKEY_USERS\\S-1-5-21-*-1001\\Software",
            "\\\\server\\share\\dir",
            "\\\\USB\\share\\dir",                    /* a UNC host named like an enumerator */
            "root\\cimv2\\Win32_Processor",
            "namespace root\\cimv2\\mdm",
            "https://example.com/USB/a/b",
            "C:\\Program Files\\{12345678-90AB-CDEF-1234-567890ABCDEF}\\setup.exe",
            "XPCI\\a\\b",                             /* a longer word: not the enumerator */
            "PCI\\VEN_10DE",                          /* two parts only */
            "PCI\\\\x",                               /* an empty device part */
            "PCI\\a\\ x",                             /* an empty instance part */
            "PCI\\a\\.",                              /* only a full stop */
            "USB\\a b\\c",                            /* a space in the device part */
        };
        size_t i;
        for (i = 0; i < sizeof keep / sizeof keep[0]; i++) CHECK(masked_is(keep[i], keep[i]));
    }
    /* cut by the 1 000-character limit: masked before the cut, so no part of the serial shows */
    {
        static char msg[1200];
        static const char id[] = "USB\\VID_0BDA&PID_8153\\00E04C680001";
        char out[EV_MSG_MAX_BYTES];
        size_t n, k;
        memset(msg, 'a', 974u);
        msg[974] = ' ';
        memcpy(msg + 975, id, sizeof id - 1u); /* unmasked, the serial would start at character 997 */
        memset(msg + 975 + sizeof id - 1u, ' ', 1u);
        memset(msg + 976 + sizeof id - 1u, 'b', 60u);
        msg[1036 + sizeof id - 1u] = '\0';
        n = ev_mask_sids(msg, strlen(msg)); /* the order the cleaning stage uses */
        n = ev_mask_instance_ids(msg, n);
        CHECK(ev_message_clean(out, sizeof out, msg, n, EV_MSG_MAX_CHARS)); /* cut */
        CHECK(strstr(out, "00E") == NULL && strstr(out, "PID_8153\\* b") != NULL);
        k = strlen(out);
        CHECK(k == EV_MSG_MAX_CHARS);
    }
}

int main(void)
{
    test_severity_and_names();
    test_instance_ids();
    test_grouping();
    test_provider_filter_and_limit();
    test_message_clean();
    test_sid_allow_list();
    test_sid_shapes();
    test_message_sid_at_cut();
    return CHECK_DONE();
}
