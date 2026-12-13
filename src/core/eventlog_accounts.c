/*
 * eventlog_accounts.c - account names masked in event message text (eventlog.h, ev_mask_accounts;
 * Phase 12 item 3, A1-A4: owner and engineering team, 2026-12-05, build\p12-batch5.md, after the
 * survey of 30 days of the owner's logs, measurement M7). Pure: tests/test_eventlog_privacy.c and
 * tests/fuzz/fuzz_privacy.c. Also ev_mask_message, every mask in the agreed order.
 *
 * What the survey found, and what each rule is for:
 *   A1  "<this PC's name>\<account>": 140 in 30 days (DCOM 10016 "to the user ...", User32 1074 "on
 *       behalf of user ...", Search-ProfileNotify). The account part becomes '*'.
 *   A2  "<label> <domain>\<account>": none beyond A1 on the owner's PC; for a domain-joined PC. The
 *       well-known domains below are kept, each tested.
 *   A3  profile folders "\Users\<name>\": 405 of the owner's in 30 days, and two other local accounts'.
 *   A4  e-mail addresses: none in 30 days; a strict shape only.
 * Phase 12a item 1 (build\p12a-batch1.md, -batch2.md): A1 skips a path (ev_in_path): on a PC named
 *   OFFICE it masked "Microsoft Office\root\..." as "Microsoft Office\*\..." (195 messages in the
 *   owner's 30 days, measured M2b). A5, this PC's name in a name position, is eventlog_pcname.c,
 *   called last here.
 *
 * Each rule is one pass, in place, from the left: the result is never longer, so the write position
 * never passes the read position. Looking back means looking at what was already written.
 */
#include "core/eventlog.h"

#include <string.h>

/* Kept by A2: Windows' own account domains (Microsoft Learn, "Security identifiers" and "Service
 * accounts"). Those with a space can never be read as a domain anyway (a domain has no space); they
 * are listed so the list is the whole answer, and each is tested. */
const char *const ev_well_known_domains[] = {
    "NT AUTHORITY", "NT SERVICE", "NT VIRTUAL MACHINE", "IIS APPPOOL", "BUILTIN", "Window Manager",
    "Font Driver Host", "APPLICATION PACKAGE AUTHORITY",
};
const size_t ev_well_known_domain_count = sizeof ev_well_known_domains / sizeof ev_well_known_domains[0];

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }
static bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }
static bool is_alnum(char c) { return is_alpha(c) || is_digit(c); }
static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

/* Characters that end an account name or a profile folder's name. */
static bool is_stop(char c)
{
    return c == '\0' || c == '\\' || c == '/' || c == ',' || c == ';' || c == ':' || c == '"' || c == '\'' ||
           c == '(' || c == ')' || c == '[' || c == ']' || c == '<' || c == '>' || c == '|' || c == '{' || c == '}';
}

bool ev_is_account_stop(char c) { return is_stop(c); } /* shared with A5 (eventlog_pcname.c) */

/* Case-insensitive: do the n bytes at s (with `avail` available) equal `word`? */
static bool ieq(const char *s, size_t avail, const char *word, size_t n)
{
    size_t i;
    if (avail < n) return false;
    for (i = 0; i < n; i++) {
        if (lower(s[i]) != lower(word[i])) return false;
    }
    return true;
}

/* An account name from s[a]: to whitespace or a stop character; a sentence's full stop is not part
 * of it. */
static size_t account_end(const char *s, size_t a, size_t len)
{
    size_t i = a;
    while (i < len && !is_space(s[i]) && !is_stop(s[i])) i++;
    while (i > a && s[i - 1] == '.') i--;
    return i;
}

/* The length of a name kept in a fixed buffer (at most `cap`, no terminator needed). */
static size_t name_len(const char *p, size_t cap)
{
    size_t n = 0;
    while (n < cap && p[n] != '\0') n++;
    return n;
}

/* A name already masked: it starts with '*', which Windows allows in no account or folder name,
 * so masking twice changes nothing ("C:\Users\*" stays, and so does "C:\Users\*x" where a mask
 * met other text). */
static bool masked_already(const char *p, size_t n) { return n > 0u && p[0] == '*'; }

/* Write `n` bytes of s from r (already read) at w, then '*'. w <= r, so memmove. */
static size_t keep_then_star(char *s, size_t w, size_t r, size_t n)
{
    memmove(s + w, s + r, n);
    s[w + n] = '*';
    return w + n + 1u;
}

/* ---- A3: profile folders ------------------------------------------------------------------ */

static bool kept_folder(const char *p, size_t n)
{
    static const char *const kept[] = {"Public", "Default", "Default User", "All Users"};
    size_t i;
    for (i = 0; i < sizeof kept / sizeof kept[0]; i++) {
        if (strlen(kept[i]) == n && ieq(p, n, kept[i], n)) return true;
    }
    return false;
}

/* A folder name from s[start]: to the next separator when one comes within 64 characters with no
 * colon, quote, mask ('*') or other stop before it and at most three spaces ("John Smith");
 * otherwise to the first whitespace or stop character (a path that ends the text or the token). */
static size_t profile_name_end(const char *s, size_t start, size_t len, char sep)
{
    size_t i, spaces = 0;
    for (i = start; i < len && i - start <= 64u; i++) {
        if (s[i] == sep) {
            if (i > start && spaces <= 3u && !is_space(s[i - 1])) return i;
            break;
        }
        if (is_stop(s[i]) || s[i] == '\t' || s[i] == '\r' || s[i] == '\n' || s[i] == '*') break; /* '*': a mask */
        if (s[i] == ' ') spaces++;
    }
    for (i = start; i < len && !is_space(s[i]) && !is_stop(s[i]); i++) {}
    while (i > start && (s[i - 1] == '.' || s[i - 1] == ',')) i--;
    return i;
}

static size_t mask_profiles(char *s, size_t len, ev_mask_stats *st)
{
    size_t r = 0, w = 0;
    while (r < len) {
        if ((s[r] == '\\' || s[r] == '/') && r + 7u <= len && ieq(s + r + 1, len - r - 1, "users", 5) &&
            s[r + 6] == s[r]) {
            size_t name = r + 7u, end = profile_name_end(s, name, len, s[r]);
            if (end > name && !kept_folder(s + name, end - name) && !masked_already(s + name, end - name)) {
                w = keep_then_star(s, w, r, 7u);
                r = end;
                if (st != NULL) st->profile++;
                continue;
            }
        }
        s[w++] = s[r++];
    }
    return w;
}

/* ---- A1: <this PC's name>\<account> -------------------------------------------------------- */

static bool name_boundary_before(const char *s, size_t w)
{
    char c;
    if (w == 0) return true;
    c = s[w - 1];
    return !(is_alnum(c) || c == '_' || c == '.' || c == '-' || c == '\\' || c == '/' || c == ':');
}

static size_t mask_pc_accounts(char *s, size_t len, const ev_names *names, ev_mask_stats *st)
{
    size_t r = 0, w = 0, k;
    if (names == NULL) return len;
    while (r < len) {
        bool done = false;
        for (k = 0; k < EV_NAME_COUNT && !done; k++) {
            size_t n = name_len(names->name[k], EV_NAME_MAX);
            if (n == 0u || r + n >= len || s[r + n] != '\\' || !ieq(s + r, len - r, names->name[k], n) ||
                !name_boundary_before(s, w)) {
                continue;
            }
            {
                size_t a = r + n + 1u, end = account_end(s, a, len), raw = a;
                /* The path guard (Phase 12a): the account's own end, before account_end drops a
                 * sentence's full stop, says whether a path goes on ("root\Office16"). */
                while (raw < len && !is_space(s[raw]) && !is_stop(s[raw])) raw++;
                if (ev_in_path(s, w, raw < len ? s[raw] : '\0')) continue;
                if (end > a && !masked_already(s + a, end - a)) {
                    w = keep_then_star(s, w, r, n + 1u);
                    r = end;
                    if (st != NULL) st->pc_account++;
                    done = true;
                }
            }
        }
        if (!done) s[w++] = s[r++];
    }
    return w;
}

/* ---- A2: an account after a label ------------------------------------------------------------ */

/* A word at s[at] that is a folder's name: right after '\\', or after a '/' that itself follows text
 * ("C:/x/User Data/..."). A '/' after a space, a quote or the start is an option's ("runas /user:"). */
static bool folder_word(const char *s, size_t at)
{
    char c, before;
    if (at == 0) return false;
    c = s[at - 1];
    if (c == '\\') return true;
    if (c != '/') return false;
    before = at >= 2u ? s[at - 2] : ' ';
    return !(is_space(before) || before == '"' || before == '\'');
}

/* Does s[0..k) end with one of `words` (whole word), not a folder's name? (Phase 12a item 2: in Chrome's
 * "...\User Data\Crashpad", A2 read the folder "User Data" as a label and masked "Crashpad".) */
static bool ends_with_word(const char *s, size_t k, const char *const *words, size_t count)
{
    size_t i;
    for (i = 0; i < count; i++) {
        size_t n = strlen(words[i]);
        if (k >= n && ieq(s + k - n, n, words[i], n) && (k == n || !is_alpha(s[k - n - 1])) && !folder_word(s, k - n)) {
            return true;
        }
    }
    return false;
}

/* Does what was written, s[0..w), end with an account label and at least one separator? */
static bool label_before(const char *s, size_t w)
{
    static const char *const labels[] = {"username", "user", "account"};
    static const char *const owners[] = {"user", "account"};
    size_t k = w, seps = 0;
    while (k > 0 && (s[k - 1] == ' ' || s[k - 1] == '\t' || s[k - 1] == ':' || s[k - 1] == '=') && seps < 4u) {
        k--;
        seps++;
    }
    if (seps == 0u) return false;
    if (ends_with_word(s, k, labels, 3)) return true;
    /* "user name", "account name" */
    return k >= 5u && ieq(s + k - 4, 4, "name", 4) && s[k - 5] == ' ' && ends_with_word(s, k - 5, owners, 2);
}

static bool well_known_at(const char *s, size_t r, size_t len)
{
    size_t i;
    for (i = 0; i < ev_well_known_domain_count; i++) {
        size_t n = strlen(ev_well_known_domains[i]);
        if (r + n < len && s[r + n] == '\\' && ieq(s + r, len - r, ev_well_known_domains[i], n)) return true;
    }
    return false;
}

static size_t mask_label_accounts(char *s, size_t len, ev_mask_stats *st)
{
    size_t r = 0, w = 0;
    while (r < len) {
        if (is_alnum(s[r]) && label_before(s, w) && !well_known_at(s, r, len)) {
            size_t d = r;
            while (d < len && d - r < 64u && (is_alnum(s[d]) || s[d] == '.' || s[d] == '_' || s[d] == '-')) d++;
            if (d > r && d < len && s[d] == '\\') {
                size_t a = d + 1u, end = account_end(s, a, len);
                if (end > a && !masked_already(s + a, end - a)) {
                    w = keep_then_star(s, w, r, d + 1u - r);
                    r = end;
                    if (st != NULL) st->label_account++;
                    continue;
                }
            }
        }
        s[w++] = s[r++];
    }
    return w;
}

/* ---- A4: e-mail addresses, a strict shape ------------------------------------------------------ */

static bool is_local_char(char c)
{
    return is_alnum(c) || c == '.' || c == '_' || c == '%' || c == '+' || c == '-';
}

/* A last label that is a file extension, not a top-level domain: "icon@2x.png" stays. */
static bool is_file_extension(const char *p, size_t n)
{
    static const char *const ext[] = {"png", "jpg", "jpeg", "gif", "bmp", "ico", "svg", "webp", "dll", "exe",
                                      "sys", "inf", "cat", "ini", "xml", "json", "txt", "log", "dat", "db",
                                      "mui", "cab", "msi", "msp", "zip", "etl", "evtx", "tmp", "bin", "cfg",
                                      "config", "manifest", "pdb", "lnk", "task", "service", "job", "ps1"};
    size_t i;
    for (i = 0; i < sizeof ext / sizeof ext[0]; i++) {
        if (strlen(ext[i]) == n && ieq(p, n, ext[i], n)) return true;
    }
    return false;
}

/* local@label.label...: the local part 1-64 of [A-Za-z0-9._%+-] not starting with '.', not right
 * after a path separator or another local-part character; at least one dot after '@'; the last label
 * 2-24 letters and not a file extension; nothing word-like right after. Returns the end, or 0. */
static size_t email_end(const char *s, size_t r, size_t len, size_t w)
{
    size_t i = r, j, label, dots = 0;
    if (s[r] == '.' || !is_local_char(s[r])) return 0;
    if (w > 0 && (is_local_char(s[w - 1]) || s[w - 1] == '\\' || s[w - 1] == '/' || s[w - 1] == '@')) return 0;
    while (i < len && i - r <= 64u && is_local_char(s[i])) i++;
    if (i >= len || s[i] != '@' || i == r) return 0;
    j = i + 1u;
    label = j;
    for (;;) {
        size_t ls = j;
        while (j < len && (is_alnum(s[j]) || s[j] == '-')) j++;
        if (j == ls || j - ls > 63u) return 0;
        label = ls;
        if (j + 1u < len && s[j] == '.' && is_alnum(s[j + 1])) {
            dots++;
            j++;
            continue;
        }
        break;
    }
    if (dots == 0u || j - label < 2u || j - label > 24u || is_file_extension(s + label, j - label)) return 0;
    for (i = label; i < j; i++) {
        if (!is_alpha(s[i])) return 0;
    }
    if (j < len && (is_alnum(s[j]) || s[j] == '_' || s[j] == '@' || s[j] == '-')) return 0;
    return j;
}

static size_t mask_emails(char *s, size_t len, ev_mask_stats *st)
{
    size_t r = 0, w = 0;
    while (r < len) {
        size_t end = email_end(s, r, len, w);
        if (end > r) {
            s[w++] = '*';
            s[w++] = '@';
            s[w++] = '*';
            r = end;
            if (st != NULL) st->email++;
            continue;
        }
        s[w++] = s[r++];
    }
    return w;
}

/* ---- all of them --------------------------------------------------------------------------- */

size_t ev_mask_accounts(char *s, size_t len, const ev_names *names, ev_mask_stats *st)
{
    len = mask_profiles(s, len, st);
    len = mask_pc_accounts(s, len, names, st);
    len = mask_label_accounts(s, len, st);
    len = mask_emails(s, len, st);
    /* A5 last (Phase 12a item 1): A1 and A2 recognise an account by the name before its backslash.
     * With the name already '*', A1 would not see this PC and A2 would not take '*' for a domain,
     * and the account would show (test_eventlog_pcname, test_order_reason). */
    return ev_mask_pc_names(s, len, names, st);
}

size_t ev_mask_message(char *s, size_t len, const ev_names *names, ev_mask_stats *st)
{
    len = ev_drop_direction_marks(s, len, st); /* first: the masks see the text as the reader will */
    len = ev_mask_sids(s, len);
    len = ev_mask_instance_ids(s, len);
    len = ev_mask_accounts(s, len, names, st);
    return ev_mask_addresses(s, len, st);
}

size_t ev_mask_text(char *s, size_t len, const ev_names *names, ev_mask_stats *st)
{
    len = ev_mask_sids(s, len); /* as ev_mask_message, without ev_drop_direction_marks */
    len = ev_mask_instance_ids(s, len);
    len = ev_mask_accounts(s, len, names, st);
    return ev_mask_addresses(s, len, st);
}
