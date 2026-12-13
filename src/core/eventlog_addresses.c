/*
 * eventlog_addresses.c - network and hardware addresses masked in event message text (eventlog.h,
 * ev_mask_addresses; Phase 12 item 3, B1-B3: owner and engineering team, 2026-12-05,
 * build\p12-batch5.md, after the survey of 30 days of the owner's logs, measurement M7). Pure:
 * tests/test_eventlog_privacy.c and tests/fuzz/fuzz_privacy.c.
 *
 * The standing rule: addresses are never reported. What the survey found:
 *   B1  IPv4 in an address context: 104 in 30 days (NTP peers "<a>:123-><b>:123", loopback URL
 *       reservations). Every valid dotted quad *without* an address context was a version (147 WER
 *       problem signatures, 176 labelled versions, 12 package folders), so the context decides:
 *         a URL host ("scheme://a.b.c.d"), an address followed by ":<port>" or "/<prefix>", one after
 *         "->", or one after an address word: address, addr, ip, ipv4, peer, server, client, gateway,
 *         dns, host, remote, source, destination, src, dst (then up to three of " \t:=[(").
 *       Not "from" or "to": they precede versions too ("upgraded from 1.2.3.4 to 1.2.3.5"), so an
 *       address after them with no port is not masked (an accepted limit, DESIGN section 7).
 *       Loopback (127.0.0.0/8) and 0.0.0.0 are kept: they identify nothing.
 *   B2  IPv6: none in 30 days. Masked when it has "::" or eight groups, a digit, hex groups of 1-4,
 *       at most one "::"; never ::1 or ::, a clock time, or eight two-digit groups (a hex dump).
 *   B3  hardware addresses: none in 30 days. Six groups of two hex digits, one separator (':' or
 *       '-'), not inside a longer run (a hex dump, a GUID).
 * Host names are not masked (accepted limit B4).
 *
 * Each rule is one pass, in place, from the left, as in eventlog_accounts.c: never longer.
 */
#include "core/eventlog.h"

#include <string.h>

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }
static bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }
static bool is_alnum(char c) { return is_alpha(c) || is_digit(c); }
static bool is_hex(char c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

/* '*' is what a mask leaves. An address is never read as starting or ending right next to one, so
 * "*.*.*.*::123" (a mask followed by junk) is not taken for IPv6 on a second pass: masking twice
 * changes nothing (the fuzz target checks it). */
static bool is_mask(char c) { return c == '*'; }

/* ---- B3: hardware addresses ------------------------------------------------------------------ */

static size_t mac_end(const char *s, size_t r, size_t len, size_t w)
{
    size_t g;
    char sep;
    if (r + 17u > len) return 0;
    if (w > 0 && (is_alnum(s[w - 1]) || s[w - 1] == ':' || s[w - 1] == '-' || s[w - 1] == '.' || is_mask(s[w - 1]))) return 0;
    sep = s[r + 2];
    if (sep != ':' && sep != '-') return 0;
    for (g = 0; g < 6u; g++) {
        if (!is_hex(s[r + 3u * g]) || !is_hex(s[r + 3u * g + 1u])) return 0;
        if (g < 5u && s[r + 3u * g + 2u] != sep) return 0;
    }
    if (r + 17u < len && (is_alnum(s[r + 17u]) || s[r + 17u] == ':' || s[r + 17u] == '-' || s[r + 17u] == '_' ||
                           is_mask(s[r + 17u]))) {
        return 0;
    }
    return r + 17u;
}

/* ---- B2: IPv6 ---------------------------------------------------------------------------------- */

/* A dotted quad exactly filling s[a..b): IPv4 inside IPv6 ("::ffff:192.0.2.1"). */
static bool is_quad(const char *s, size_t a, size_t b)
{
    size_t parts = 0, i = a;
    while (i < b) {
        size_t st = i, v = 0;
        while (i < b && is_digit(s[i]) && i - st < 3u) v = v * 10u + (size_t)(s[i++] - '0');
        if (i == st || v > 255u || (i - st > 1u && s[st] == '0')) return false;
        parts++;
        if (i < b && s[i] != '.') return false;
        if (i < b) i++;
    }
    return parts == 4u && s[b - 1] != '.';
}

static bool valid_ipv6(const char *s, size_t a, size_t b)
{
    size_t i, colons = 0, dcolons = 0, groups = 0, two_digit = 0, last = a;
    bool digit = false;
    if (b - a == 2u && s[a] == ':' && s[a + 1] == ':') return false;                   /* :: */
    if (b - a == 3u && s[a] == ':' && s[a + 1] == ':' && s[a + 2] == '1') return false; /* ::1 */
    for (i = a; i < b; i++) {
        if (s[i] == ':') {
            colons++;
            if (i + 1u < b && s[i + 1] == ':') {
                dcolons++;
                if (i + 2u < b && s[i + 2] == ':') return false;
            }
        }
        if (is_digit(s[i])) digit = true;
    }
    if (!digit || dcolons > 1u || (s[a] == ':' && (b - a < 2u || s[a + 1] != ':')) ||
        (s[b - 1] == ':' && (b - a < 2u || s[b - 2] != ':'))) {
        return false;
    }
    for (i = a; i <= b; i++) { /* each group 1-4 hex; only the last may be a dotted quad */
        if (i == b || s[i] == ':') {
            size_t n = i - last, k;
            if (n > 0u) {
                bool quad = false;
                for (k = last; k < i; k++) {
                    if (s[k] == '.') quad = true;
                }
                if (quad ? (i != b || !is_quad(s, last, i)) : n > 4u) return false;
                for (k = last; !quad && k < i; k++) {
                    if (!is_hex(s[k])) return false;
                }
                groups += quad ? 2u : 1u;
                if (!quad && n == 2u) two_digit++;
            }
            last = i + 1u;
        }
    }
    if (groups > 8u) return false;
    if (dcolons == 0u) {
        if (groups != 8u) return false;
        if (two_digit == groups) return false; /* eight two-digit groups: a hex dump, not an address */
    }
    return true;
}

static size_t ipv6_end(const char *s, size_t r, size_t len, size_t w)
{
    size_t e = r, z;
    if (!is_hex(s[r]) && s[r] != ':') return 0;
    if (w > 0 && (is_alnum(s[w - 1]) || s[w - 1] == ':' || s[w - 1] == '.' || s[w - 1] == '_' || s[w - 1] == '%' ||
                  is_mask(s[w - 1]))) {
        return 0;
    }
    while (e < len && e - r < 64u && (is_hex(s[e]) || s[e] == ':' || s[e] == '.')) e++;
    while (e > r && s[e - 1] == '.') e--;                 /* a sentence's full stop */
    if (e - r < 3u || !valid_ipv6(s, r, e)) return 0;
    z = e;
    if (z + 1u < len && s[z] == '%' && is_alnum(s[z + 1])) { /* a zone: "%12", "%eth0" */
        z++;
        while (z < len && z - e < 32u && (is_alnum(s[z]) || s[z] == '_')) z++;
    }
    if (z < len && (is_alnum(s[z]) || s[z] == '_' || is_mask(s[z]))) return 0;
    return z;
}

/* ---- B1: IPv4 in an address context ----------------------------------------------------------- */

static bool word_before(const char *s, size_t w)
{
    static const char *const words[] = {"address", "addr", "ip", "ipv4", "peer", "server", "client", "gateway",
                                        "dns", "host", "remote", "source", "destination", "src", "dst"};
    size_t k = w, gap = 0, i;
    while (k > 0 && gap < 3u && (s[k - 1] == ' ' || s[k - 1] == '\t' || s[k - 1] == ':' || s[k - 1] == '=' ||
                                 s[k - 1] == '[' || s[k - 1] == '(')) {
        k--;
        gap++;
    }
    for (i = 0; i < sizeof words / sizeof words[0]; i++) {
        size_t n = strlen(words[i]), j;
        bool same = k >= n;
        for (j = 0; same && j < n; j++) same = lower(s[k - n + j]) == words[i][j];
        if (same && (k == n || !is_alpha(s[k - n - 1]))) return true;
    }
    return false;
}

static bool arrow_before(const char *s, size_t w)
{
    size_t k = w;
    while (k > 0 && s[k - 1] == ' ') k--;
    return k >= 2u && s[k - 2] == '-' && s[k - 1] == '>';
}

/* A valid dotted quad from s[r]: returns its end, and its first octet and whether all are zero. */
static size_t quad_end(const char *s, size_t r, size_t len, size_t w, size_t *first, bool *zero)
{
    size_t i = r, part;
    *zero = true;
    if (w > 0 && (is_alnum(s[w - 1]) || s[w - 1] == '.' || s[w - 1] == '_' || s[w - 1] == '-' || is_mask(s[w - 1]))) return 0;
    for (part = 0; part < 4u; part++) {
        size_t st = i, v = 0;
        while (i < len && is_digit(s[i]) && i - st < 3u) v = v * 10u + (size_t)(s[i++] - '0');
        if (i == st || v > 255u || (i - st > 1u && s[st] == '0') || (i < len && is_digit(s[i]))) return 0;
        if (part == 0u) *first = v;
        if (v != 0u) *zero = false;
        if (part < 3u) {
            if (i >= len || s[i] != '.') return 0;
            i++;
        }
    }
    if (i < len && (is_alnum(s[i]) || s[i] == '_' || is_mask(s[i]) || (s[i] == '.' && i + 1u < len && is_digit(s[i + 1])))) {
        return 0;
    }
    return i;
}

static bool address_context(const char *s, size_t w, size_t e, size_t len)
{
    if (w >= 3u && s[w - 3] == ':' && s[w - 2] == '/' && s[w - 1] == '/') return true;          /* a URL host */
    if (e + 1u < len && (s[e] == ':' || s[e] == '/') && is_digit(s[e + 1])) return true;      /* :port, /prefix */
    return arrow_before(s, w) || word_before(s, w);
}

/* ---- the passes ---------------------------------------------------------------------------------- */

typedef enum { ADDR_MAC, ADDR_IPV6, ADDR_IPV4 } addr_kind;

static size_t mask_pass(char *s, size_t len, addr_kind kind, ev_mask_stats *st)
{
    size_t r = 0, w = 0;
    while (r < len) {
        size_t end = 0, first = 0;
        bool zero = false;
        if (kind == ADDR_MAC && is_hex(s[r])) {
            end = mac_end(s, r, len, w);
        } else if (kind == ADDR_IPV6 && (is_hex(s[r]) || s[r] == ':')) {
            end = ipv6_end(s, r, len, w);
        } else if (kind == ADDR_IPV4 && is_digit(s[r])) {
            end = quad_end(s, r, len, w, &first, &zero);
            if (end > r && (first == 127u || zero || !address_context(s, w, end, len))) end = 0; /* kept */
        }
        if (end > r) {
            if (kind == ADDR_IPV4) {
                memcpy(s + w, "*.*.*.*", 7); /* an address is at least 7 characters: never longer */
                w += 7u;
                if (st != NULL) st->ipv4++;
            } else {
                s[w++] = '*';
                if (st != NULL) {
                    if (kind == ADDR_MAC) st->mac++;
                    else st->ipv6++;
                }
            }
            r = end;
            continue;
        }
        s[w++] = s[r++];
    }
    return w;
}

size_t ev_mask_addresses(char *s, size_t len, ev_mask_stats *st)
{
    len = mask_pass(s, len, ADDR_MAC, st);
    len = mask_pass(s, len, ADDR_IPV6, st);
    return mask_pass(s, len, ADDR_IPV4, st);
}
