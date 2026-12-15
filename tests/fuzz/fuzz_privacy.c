/*
 * fuzz_privacy.c - the fuzz target for the account and address masks (ev_mask_message:
 * src/core/eventlog_accounts.c and eventlog_addresses.c; Phase 12 item 3): event message text
 * written by other software, masked in place before anything else sees it.
 *
 * The input is the text, copied into a heap block of exactly its length (under AddressSanitizer
 * a read or write past it stops the run). It aborts when a rule breaks:
 *   - the result is never longer than the input (the answer's worst-case size holds);
 *   - masking the result again changes nothing (the masks are idempotent);
 *   - masking the same bytes twice gives the same answer;
 *   - with no PC names known, the result is still never longer;
 *   - valid UTF-8 stays valid (Phase 12 item 4: a direction mark is removed whole or not at all);
 *   - nothing is left in a name position after masking (Phase 12a item 1, rule A5: ev_count_pc_names),
 *     for the three forms of the name and for a one-character name, the shortest a PC can have;
 *   - the same for ev_mask_text (Phase 12a item 2, rule P1: paths and command lines; direction marks
 *     kept there): never longer, idempotent, UTF-8 kept valid, nothing left in a name position;
 *   - the log and terminal paths (Phase 12a item 5): args_echo (a logged input or client name:
 *     mask, clean, cut at 64 bytes, mask) and svc_mask_line (an installer line) are idempotent and
 *     leave nothing in a name position;
 *   - the two log lines as written (0.14.1: args_describe, and at debug args_describe_lists): the
 *     finished line leaves nothing in a name position and is unchanged by masking it again.
 * Seeds: the shapes of the owner's survey (with invented names and documentation addresses) and
 * the unit tests.
 */
#include <stdlib.h>
#include <string.h>

#include "core/eventlog.h"
#include "fuzz/fuzz_target.h"
#include "svc/svc_names.h" /* Phase 12a item 5 */
#include "tools/args.h"    /* Phase 12a item 5: args_echo */

static const ev_names NAMES = {{"FAKEPC", "fakepc.example", "fakepc.example.lan"}};
static const ev_names ONE = {{"X", "x", ""}}; /* Phase 12a: '*' replaces a name no longer than itself */
#define ARGS_ECHO_TEST 64u /* args.c's ARGS_ECHO_MAX: the log line's cut */

/* Is p[0..n) well-formed UTF-8? Lead bytes and continuation counts only (enough to see a character
 * cut in two). */
static int valid_utf8(const char *p, size_t n)
{
    const unsigned char *u = (const unsigned char *)p;
    size_t i = 0, k, more;
    while (i < n) {
        if (u[i] < 0x80u) more = 0;
        else if (u[i] >= 0xC2u && u[i] <= 0xDFu) more = 1;
        else if (u[i] >= 0xE0u && u[i] <= 0xEFu) more = 2;
        else if (u[i] >= 0xF0u && u[i] <= 0xF4u) more = 3;
        else return 0;
        for (k = 1; k <= more; k++) {
            if (i + k >= n || (u[i + k] & 0xC0u) != 0x80u) return 0;
        }
        i += more + 1u;
    }
    return 1;
}

/* Is `text` unchanged when it is masked once more? The copy is compared by length, never read as
 * a string: ev_mask_text returns the new length and writes no ending zero (MSVC's /analyze, C6054). */
static int same_after_masking(const char *text)
{
    static char again[256];
    size_t n = strlen(text), m;
    if (n >= sizeof again) return 0;
    memcpy(again, text, n);
    m = ev_mask_text(again, n, &NAMES, NULL);
    return m == n && memcmp(again, text, n) == 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char *a, *b;
    size_t na, nb, nc;
    if (size == 0) return 0;
    a = malloc(size);
    b = malloc(size);
    if (a == NULL || b == NULL) {
        free(a);
        free(b);
        return 0;
    }
    memcpy(a, data, size);
    memcpy(b, data, size);
    na = ev_mask_message(a, size, &NAMES, NULL);
    nb = ev_mask_message(b, size, &NAMES, NULL);
    if (na > size || na != nb || memcmp(a, b, na) != 0) abort();
    nc = ev_mask_message(b, nb, &NAMES, NULL);
    if (nc != na || memcmp(a, b, na) != 0) abort();
    if (valid_utf8((const char *)data, size) && !valid_utf8(a, na)) abort();
    if (ev_count_pc_names(a, na, &NAMES) != 0u) abort();
    memcpy(b, data, size);
    if (ev_mask_message(b, size, NULL, NULL) > size) abort();
    memcpy(b, data, size);
    nb = ev_mask_message(b, size, &ONE, NULL);
    if (nb > size || ev_count_pc_names(b, nb, &ONE) != 0u) abort();
    memcpy(a, b, nb);
    if (ev_mask_message(a, nb, &ONE, NULL) != nb || memcmp(a, b, nb) != 0) abort();
    /* Phase 12a, P1: the text masks */
    memcpy(a, data, size);
    na = ev_mask_text(a, size, &NAMES, NULL);
    if (na > size || ev_count_pc_names(a, na, &NAMES) != 0u) abort();
    if (valid_utf8((const char *)data, size) && !valid_utf8(a, na)) abort();
    memcpy(b, a, na);
    if (ev_mask_text(b, na, &NAMES, NULL) != na || memcmp(a, b, na) != 0) abort();
    free(a);
    free(b);
    {
        /* Phase 12a item 5: the log path (a logged input or client name) and the installer's lines */
        static char e1[ARGS_ECHO_TEST + 1], e2[ARGS_ECHO_TEST + 1], line[ARGS_MASK_MAX + 1], again[ARGS_MASK_MAX + 1];
        size_t n = size < ARGS_MASK_MAX ? size : ARGS_MASK_MAX;
        args_echo(e1, sizeof e1, (const char *)data, size, ARGS_ECHO_TEST, &NAMES);
        args_echo(e2, sizeof e2, e1, strlen(e1), ARGS_ECHO_TEST, &NAMES);
        if (strcmp(e1, e2) != 0 || ev_count_pc_names(e1, strlen(e1), &NAMES) != 0u) abort();
        memcpy(line, data, n);
        line[n] = '\0'; /* a terminal line ends at its first NUL */
        (void)svc_mask_line(line, &NAMES);
        memcpy(again, line, strlen(line) + 1u);
        (void)svc_mask_line(again, &NAMES);
        if (strcmp(line, again) != 0 || ev_count_pc_names(line, strlen(line), &NAMES) != 0u) abort();
    }
    {
        /* 0.14.1: the same text as a value and as an item of a list, in the two log lines as they
         * are written (args_describe and, at debug, args_describe_lists). Checked on the finished
         * line, not on the piece: the closing quote after "FAKEPC\\" makes a name position that
         * the piece alone does not have. Nothing is left in a name position, and masking the line
         * again changes nothing. */
        static char line[256], lists[256];
        yyjson_mut_doc *md = yyjson_mut_doc_new(NULL);
        yyjson_mut_val *root = yyjson_mut_obj(md), *list = yyjson_mut_arr(md);
        yyjson_doc *d = NULL;
        if (md != NULL && root != NULL && list != NULL &&
            yyjson_mut_obj_add_strncpy(md, root, "s", (const char *)data, size) &&
            yyjson_mut_arr_add_strncpy(md, list, (const char *)data, size) &&
            yyjson_mut_obj_add_val(md, root, "x", list)) {
            d = yyjson_mut_val_imut_copy(root, NULL);
        }
        if (d != NULL) {
            args_describe(yyjson_doc_get_root(d), line, sizeof line, &NAMES);
            args_describe_lists(yyjson_doc_get_root(d), lists, sizeof lists, &NAMES);
            if (ev_count_pc_names(line, strlen(line), &NAMES) != 0u) abort();
            if (ev_count_pc_names(lists, strlen(lists), &NAMES) != 0u) abort();
            if (!same_after_masking(line) || !same_after_masking(lists)) abort();
            if (strncmp(line, " s=\"", 4) != 0 || strncmp(lists, " x=[\"", 5) != 0) abort(); /* both were written */
        }
        yyjson_doc_free(d);
        yyjson_mut_doc_free(md);
    }
    return 0;
}

static const char *const seeds[] = {
    "The application-specific permission settings do not grant Local Activation permission for the COM "
    "Server application with CLSID {C2F03A33-21F5-47FA-B4BB-156362A2F239} to the user FAKEPC\\alice SID "
    "(S-1-5-21-111111111-222222222-333333333-1001) from address LocalHost (Using LRPC)",
    "The process C:\\Windows\\System32\\RuntimeBroker.exe (FAKEPC) has initiated the restart of computer "
    "FAKEPC on behalf of user fakepc\\alice for the following reason: Other (Unplanned)",
    "Profile notification of event Create for component {B31118B2} failed, C:\\Users\\John Smith\\AppData",
    "C:/Users/ALICE~1/AppData C:\\Users\\Public\\Desktop C:\\Users\\Default User\\x C:\\Users\\alice",
    "User: CONTOSO\\bob Account Name: NT AUTHORITY\\SYSTEM username=corp.contoso.com\\bob",
    "contact alice.smith@example.com icon@2x.png npm@10.2.4 @types/node OneSyncSvc@1a2b3c",
    "NtpClient was unable to set a manual peer: 192.0.2.10:123->203.0.113.5:123 0.0.0.0:123",
    "http://127.0.0.1:5357/ https://198.51.100.7:8080/x address 192.0.2.3. src=192.0.2.3 dst=192.0.2.4",
    "Version 10.0.26100.2454 upgraded from 1.2.3.4 to 1.2.3.5 OID 1.3.6.1.4.1.311 1.2.3.256",
    "[2001:db8::1]:443 fe80::1c2d:3e4f:5a6b:7c8d%12 ::1 :: ::ffff:192.0.2.1 12:34:56 10:33:35.123",
    "00:1A:2B:3C:4D:5E 00-1a-2b-3c-4d-5e 00:11:22:33:44:55:66:77 {01234567-89ab-cdef-0123-456789abcdef}",
    /* item 4: the owner's date shapes (M9), a mark inside a word, before an address and an account */
    "changed to \xE2\x80\x8E" "2026\xE2\x80\x8E-\xE2\x80\x8E" "11\xE2\x80\x8E-\xE2\x80\x8E" "29T10:33:35 at "
    "\xE2\x80\x8E" "11/\xE2\x80\x8E" "29/\xE2\x80\x8E" "2026 sv\xE2\x80\x8F" "chost a\xD8\x9C" "b",
    "address\xE2\x80\x8E 192.0.2.1 user \xE2\x80\x8E" "FAKEPC\\alice \xC3\xA9\xE2\x80\x8E" "x \xE2\x80\xAE" "y \xE2\x80",
    /* Phase 12a item 1 (A5): the owner's four places (M1), UNC, the forms, and A1's path guard (M2b) */
    "C:\\WINDOWS\\servicing\\TrustedInstaller.exe (FAKEPC) has initiated the restart of computer FAKEPC on "
    "behalf of user FAKEPC\\alice for the following reason: Other",
    "Certificate enrollment for WORKGROUP\\FAKEPC$ via https://x \\\\fakepc.example.lan\\share \\\\X\\y (X) X$",
    "Process C:\\Program Files\\Microsoft FAKEPC\\root\\Office16\\EXCEL.EXE computer fakepc.example. (FaKePc)",
    "FAKEPCs (FAKEPC2) computer FAKEPC-backup \\\\?\\C:\\FAKEPC\\x \\\\\\FAKEPC\\x WORKGROUP\\*$ *\\*",
    /* Phase 12a item 2 (P1): survey M6's shapes, with invented names */
    "\"\\\\?\\C:\\Users\\alice\\AppData\\Local\\Discord\\app-1.0.9213\\x.exe\" \"tools\" --pid 4242",
    "crashpad.exe --database=C:\\Users\\alice\\AppData\\x --metrics-dir=C:/Users/ALICE~1/y \\OneDrive Startup "
    "Task-S-1-5-21-111111111-222222222-333333333-1001",
    "runas /user:FAKEPC\\bob --account=fakepc\\alice D:FAKEPC\\x git@example.com:octo/r.git --proxy=192.0.2.7:8080",
    "Start IWbemServices::ExecQuery - \\\\FAKEPC\\root\\cimv2 : select * from x where a='...' \xE2\x80\x8E",
};

const size_t fuzz_seed_count = sizeof seeds / sizeof seeds[0];

size_t fuzz_seed(size_t i, const unsigned char **out)
{
    const char *s = seeds[i % fuzz_seed_count];
    *out = (const unsigned char *)s;
    return strlen(s);
}
