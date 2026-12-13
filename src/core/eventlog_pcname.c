/*
 * eventlog_pcname.c - this PC's name masked in event message text (eventlog.h, ev_mask_pc_names;
 * rule A5, Phase 12a item 1: owner and engineering team, 2026-12-06, build\p12a-batch1.md and
 * -batch2.md, after surveys M1, M2 and M2b of 30 days of the owner's logs). Pure: tests/
 * test_eventlog_pcname.c and tests/fuzz/fuzz_privacy.c.
 *
 * A5: this PC's name, in any of its forms (NetBIOS, DNS host, fully qualified) and any case, becomes
 * '*' where it stands in a name position, and only there:
 *   account   <PC>\<account>  (not inside a path: ev_in_path)   "to the user *\*"
 *   computer  after the word "computer"                         "restart of computer * on behalf of"
 *   parens    "(<PC>)"                                          "TrustedInstaller.exe (*) has"
 *   dollar    "<PC>$", the machine account                      "WORKGROUP\*$"
 *   unc       "\\<PC>\", a path on this PC reached by name     "\\*\share"
 * What the survey found (M1): 179 places in 30 days, all in the first four (145, 12, 11, 11).
 * Why positions only (M2, M2b): pretending the PC was named OFFICE, DESKTOP, GAMING, HOME, SERVER,
 * WINDOWS or LAPTOP, a whole-word rule anywhere hid product names ("Microsoft Office", "Windows
 * Update", "COM Server", "Realtek Gaming") in up to 8 504 places; these positions hid 0, and kept 179
 * of the 179 real places. Accepted limit: the name standing anywhere else is not masked.
 *
 * Like the other masks: one pass, in place, from the left; the result is never longer (a name is at
 * least one character and '*' is one), so the write position never passes the read position. The
 * text before the read position is what was already written: looking back means looking at s[0..w).
 * Idempotent: the name is gone after one pass, and '*' starts no form of it.
 */
#include "core/eventlog.h"

const char *const ev_pc_place_names[EV_PC_PLACES] = {"account", "computer", "parens", "dollar", "unc"};

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }
static bool is_alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static bool is_sep(char c) { return c == '\\' || c == '/'; }
/* A character of a word. '*' counts: a mask stands for text that was there, so "<PC>-*" is still a
 * longer word. Without it, an address masked after A5 ("<PC>-b::1c2d..." -> "<PC>-*") would put the name
 * in a position on a second pass, and masking twice would change the text (found by fuzz_privacy). */
static bool is_word(char c) { return is_alnum(c) || c == '_' || c == '*'; }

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

/* The length of a name kept in a fixed buffer (at most EV_NAME_MAX, no terminator needed). */
static size_t name_len(const char *p)
{
    size_t n = 0;
    while (n < EV_NAME_MAX && p[n] != '\0') n++;
    return n;
}

/* What was written, s[0..w), ends with an option's label: two letters or more, then ':' or '='
 * ("/user:", "--account=", "user="). A drive letter ("C:") is one letter, so it is not one. Phase 12a
 * item 2: command lines name an account this way ("runas /user:<PC>\alice"). */
static bool after_option_label(const char *s, size_t w)
{
    size_t k;
    if (w < 3u || (s[w - 1] != ':' && s[w - 1] != '=')) return false;
    k = w - 1u;
    while (k > 0 && ((s[k - 1] >= 'a' && s[k - 1] <= 'z') || (s[k - 1] >= 'A' && s[k - 1] <= 'Z'))) k--;
    return w - 1u - k >= 2u;
}

bool ev_in_path(const char *s, size_t w, char after)
{
    size_t k = w;
    if (is_sep(after)) return true;                  /* "Office\root\Office16": the path goes on */
    if (after_option_label(s, w)) return false;      /* "/user:<PC>\alice": an option's value */
    while (k > 0 && !is_space(s[k - 1])) {           /* the run glued to the name: "'C:\x\" */
        if (is_sep(s[k - 1])) return true;
        k--;
    }
    while (k > 0 && is_space(s[k - 1])) k--;
    while (k > 0 && !is_space(s[k - 1])) {           /* the word before: "Files\Microsoft Office" */
        if (is_sep(s[k - 1])) return true;
        k--;
    }
    return false;
}

/* A name ends a word at s[i]: the end of the text, or not a word character, and not '-' or '.' before
 * one ("computer <PC>-backup" and "computer <PC>.exe" are other words). */
static bool word_ends(const char *s, size_t i, size_t len)
{
    if (i >= len) return true;
    if (is_word(s[i])) return false;
    return !((s[i] == '-' || s[i] == '.') && i + 1u < len && is_word(s[i + 1]));
}

/* What was written, s[0..w), ends with the word "computer" and at least one space. */
static bool after_computer(const char *s, size_t w)
{
    size_t k = w;
    while (k > 0 && is_space(s[k - 1])) k--;
    if (k == w || k < 8u || !ieq(s + k - 8u, 8u, "computer", 8u)) return false;
    return k == 8u || !is_word(s[k - 9u]);
}

/* A1's guard: the name does not continue a word, a dotted name or a path; or it follows an option's
 * label ("/user:", "--account="; Phase 12a item 2). */
static bool account_boundary(const char *s, size_t w)
{
    char c;
    if (w == 0) return true;
    if (after_option_label(s, w)) return true;
    c = s[w - 1];
    return !(is_word(c) || c == '.' || c == '-' || is_sep(c) || c == ':');
}

/* Is the name of n bytes at s[r] in a name position? s[0..w) is the text before it (written). */
static ev_pc_place place_of(const char *s, size_t w, size_t r, size_t n, size_t len)
{
    size_t e = r + n;
    char next = e < len ? s[e] : '\0', before = w > 0 ? s[w - 1] : '\0';
    if (next == '\\' && account_boundary(s, w)) {
        /* Something after the backslash, not a space or the end: an account, even one that starts with
         * a character that ends account names. Not "a non-empty account": a later mask turns
         * "<PC>\::1" into "<PC>\*", and the place must not change between passes (fuzz_privacy). The
         * address masks never write a space, '\\' or '/', so neither this nor the path guard moves. */
        size_t a = e + 1u, raw = a;
        while (raw < len && !is_space(s[raw]) && !ev_is_account_stop(s[raw])) raw++;
        if (a < len && !is_space(s[a]) && !ev_in_path(s, w, raw < len ? s[raw] : '\0')) return EV_PC_ACCOUNT;
    }
    if (next == '$' && !(is_word(before) || before == '.' || before == '-')) return EV_PC_DOLLAR;
    if (before == '(' && next == ')') return EV_PC_PARENS;
    if (w >= 2u && before == '\\' && s[w - 2] == '\\' && (w == 2u || s[w - 3] != '\\') &&
        (e >= len || next == '\\' || is_space(next) || next == ',' || next == ';' || next == ')' || next == '"' ||
         next == '\'')) {
        return EV_PC_UNC;
    }
    if (after_computer(s, w) && word_ends(s, e, len)) return EV_PC_COMPUTER;
    return EV_PC_PLACES;
}

/* The longest form of this PC's name at s[r] in a name position: its index in names->name, or
 * EV_NAME_COUNT; *n_out its length, *place_out where it stands. The fully qualified name is tried
 * first, so "computer pc.example.lan" is masked whole, not as "computer *.example.lan". */
static size_t form_at(const char *s, size_t w, size_t r, size_t len, const ev_names *names, size_t *n_out,
                      ev_pc_place *place_out)
{
    size_t k;
    for (k = EV_NAME_COUNT; k-- > 0;) {
        size_t n = name_len(names->name[k]);
        ev_pc_place p;
        if (n == 0u || !ieq(s + r, len - r, names->name[k], n)) continue;
        p = place_of(s, w, r, n, len);
        if (p == EV_PC_PLACES) continue;
        *n_out = n;
        *place_out = p;
        return k;
    }
    return EV_NAME_COUNT;
}

size_t ev_mask_pc_names(char *s, size_t len, const ev_names *names, ev_mask_stats *st)
{
    size_t r = 0, w = 0;
    if (names == NULL) return len;
    while (r < len) {
        size_t n = 0;
        ev_pc_place p = EV_PC_PLACES;
        size_t form = form_at(s, w, r, len, names, &n, &p);
        if (form < EV_NAME_COUNT) {
            s[w++] = '*';
            r += n;
            if (st != NULL) {
                st->pc_name[p]++;
                st->pc_name_form[form]++;
            }
            continue;
        }
        s[w++] = s[r++];
    }
    return w;
}

size_t ev_count_pc_names(const char *s, size_t len, const ev_names *names)
{
    size_t r = 0, found = 0;
    if (names == NULL) return 0;
    while (r < len) {
        size_t n = 0;
        ev_pc_place p = EV_PC_PLACES;
        /* Nothing is written, so the text before r is the text as it stands: w = r. */
        if (form_at(s, r, r, len, names, &n, &p) < EV_NAME_COUNT) {
            found++;
            r += n;
            continue;
        }
        r++;
    }
    return found;
}
