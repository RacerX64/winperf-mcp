/* test_text.c - text_clean: invisible characters, control characters, broken UTF-8, limits. */
#include <stdint.h>
#include <string.h>

#include "core/text.h"
#include "support/check.h"

/* Length of a string literal without its terminating zero (counted by the compiler). */
#define LIT(s) s, (sizeof s - 1u)

/*
 * The invisible set, written out separately from the table in text.c: the 21 ranges of
 * "General_Category=Format" in DerivedGeneralCategory-18.0.0.txt (170 code points), then
 * the four Hangul fillers. If the two copies differ, test_table_matches_reference fails.
 */
typedef struct ref_range {
    uint32_t lo, hi;
} ref_range;

static const ref_range reference[] = {
    {0x00AD, 0x00AD},   {0x0600, 0x0605},   {0x061C, 0x061C},   {0x06DD, 0x06DD},
    {0x070F, 0x070F},   {0x0890, 0x0891},   {0x08E2, 0x08E2},   {0x180E, 0x180E},
    {0x200B, 0x200F},   {0x202A, 0x202E},   {0x2060, 0x2064},   {0x2066, 0x206F},
    {0xFEFF, 0xFEFF},   {0xFFF9, 0xFFFB},   {0x110BD, 0x110BD}, {0x110CD, 0x110CD},
    {0x13430, 0x1343F}, {0x1BCA0, 0x1BCA3}, {0x1D173, 0x1D17A}, {0xE0001, 0xE0001},
    {0xE0020, 0xE007F},
    /* Hangul fillers */
    {0x115F, 0x1160},   {0x3164, 0x3164},   {0xFFA0, 0xFFA0},
};
#define REF_COUNT (sizeof reference / sizeof reference[0])

static int in_reference(uint32_t cp)
{
    size_t i;
    for (i = 0; i < REF_COUNT; i++) {
        if (cp >= reference[i].lo && cp <= reference[i].hi) {
            return 1;
        }
    }
    return 0;
}

/* Write code point cp as UTF-8 into buf (at least 4 bytes); returns the byte count. */
static size_t put_utf8(char *buf, uint32_t cp)
{
    unsigned char *b = (unsigned char *)buf;
    if (cp < 0x80u) {
        b[0] = (unsigned char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        b[0] = (unsigned char)(0xC0u | (cp >> 6));
        b[1] = (unsigned char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        b[0] = (unsigned char)(0xE0u | (cp >> 12));
        b[1] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
        b[2] = (unsigned char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    b[0] = (unsigned char)(0xF0u | (cp >> 18));
    b[1] = (unsigned char)(0x80u | ((cp >> 12) & 0x3Fu));
    b[2] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
    b[3] = (unsigned char)(0x80u | (cp & 0x3Fu));
    return 4;
}

/*
 * Independent check of an output: valid UTF-8 (shortest form, no surrogates, at most
 * U+10FFFF), and no control or invisible character left. Returns the character count, or
 * -1 if the output breaks a rule.
 */
static long output_ok(const char *text)
{
    const unsigned char *s = (const unsigned char *)text;
    size_t i = 0;
    long chars = 0;
    while (s[i] != 0) {
        uint32_t cp;
        size_t n, k;
        if (s[i] < 0x80u) { cp = s[i]; n = 1; }
        else if ((s[i] & 0xE0u) == 0xC0u) { cp = s[i] & 0x1Fu; n = 2; }
        else if ((s[i] & 0xF0u) == 0xE0u) { cp = s[i] & 0x0Fu; n = 3; }
        else if ((s[i] & 0xF8u) == 0xF0u) { cp = s[i] & 0x07u; n = 4; }
        else return -1;
        for (k = 1; k < n; k++) {
            if ((s[i + k] & 0xC0u) != 0x80u) return -1;
            cp = (cp << 6) | (s[i + k] & 0x3Fu);
        }
        if ((n == 2 && cp < 0x80u) || (n == 3 && cp < 0x800u) || (n == 4 && cp < 0x10000u)) return -1;
        if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) return -1;
        if (cp < 0x20u || cp == 0x7Fu || (cp >= 0x80u && cp <= 0x9Fu)) return -1;
        if (in_reference(cp)) return -1;
        i += n;
        chars++;
    }
    return chars;
}

/* Every code point, checked against the reference copy. */
static void test_table_matches_reference(void)
{
    uint32_t cp;
    long mismatches = 0;
    long count = 0;
    for (cp = 0; cp <= 0x10FFFFu; cp++) {
        int want = in_reference(cp);
        count += want;
        if ((text_is_invisible(cp) ? 1 : 0) != want) {
            if (mismatches < 10) {
                (void)fprintf(stderr, "mismatch at U+%04lX\n", (unsigned long)cp);
            }
            mismatches++;
        }
    }
    CHECK_EQ_INT(mismatches, 0);
    CHECK_EQ_INT(count, 174); /* 170 Cf + 4 fillers */
}

/* Each invisible range at the start, middle and end of a name: always replaced by '?'. */
static void test_invisible_positions(void)
{
    size_t r;
    for (r = 0; r < REF_COUNT; r++) {
        uint32_t ends[2];
        size_t e;
        ends[0] = reference[r].lo;
        ends[1] = reference[r].hi;
        for (e = 0; e < 2; e++) {
            char in[32], out[64], c[4];
            size_t n = put_utf8(c, ends[e]);
            size_t len = 0;
            /* start */
            memcpy(in, c, n); len = n; memcpy(in + len, "ab", 2); len += 2;
            CHECK(!text_clean(out, sizeof out, in, len, SIZE_MAX, 0) && strcmp(out, "?ab") == 0);
            /* middle */
            in[0] = 'a'; memcpy(in + 1, c, n); in[1 + n] = 'b'; len = n + 2;
            CHECK(!text_clean(out, sizeof out, in, len, SIZE_MAX, 0) && strcmp(out, "a?b") == 0);
            /* end */
            memcpy(in, "ab", 2); memcpy(in + 2, c, n); len = n + 2;
            CHECK(!text_clean(out, sizeof out, in, len, SIZE_MAX, 0) && strcmp(out, "ab?") == 0);
        }
    }
}

static void test_controls(void)
{
    char in[2], out[16], c1[4];
    unsigned c;
    for (c = 0; c < 0x20u; c++) {
        in[0] = 'a'; in[1] = (char)c;
        (void)text_clean(out, sizeof out, in, 2, SIZE_MAX, TEXT_KEEP_SPACES);
        CHECK(strcmp(out, "a?") == 0);
    }
    CHECK(!text_clean(out, sizeof out, LIT("a\x7f"), SIZE_MAX, 0) && strcmp(out, "a?") == 0);
    /* C1 controls U+0080-U+009F (encoded C2 80 .. C2 9F) */
    for (c = 0x80u; c <= 0x9Fu; c++) {
        size_t n = put_utf8(c1, c);
        CHECK(!text_clean(out, sizeof out, c1, n, SIZE_MAX, 0) && strcmp(out, "?") == 0);
    }
    /* Whitespace: collapsed by default, '?' (except space) with TEXT_KEEP_SPACES. */
    CHECK(!text_clean(out, sizeof out, LIT("  a \t\r\n b  "), SIZE_MAX, 0) && strcmp(out, "a b") == 0);
    CHECK(!text_clean(out, sizeof out, LIT("C:\\A  B\t"), SIZE_MAX, TEXT_KEEP_SPACES) &&
          strcmp(out, "C:\\A  B?") == 0);
}

/* A process name made to read backwards: U+202E (RIGHT-TO-LEFT OVERRIDE) + "exe.gnp"
 * displays as "png.exe". The override must not survive. */
static void test_reversed_name(void)
{
    char out[64];
    CHECK(!text_clean(out, sizeof out, LIT("photo\xe2\x80\xae" "gnp.exe"), 128, 0));
    CHECK(strcmp(out, "photo?gnp.exe") == 0);
}

/* Tag characters (U+E0000 block) can spell ASCII that is invisible on screen but read by
 * a model: "<tag i><tag g><tag n>..." here spells "ignore". */
static void test_tag_characters(void)
{
    const char *word = "ignore";
    char in[64], out[64];
    size_t len = 0, i;
    memcpy(in, "ok", 2); len = 2;
    for (i = 0; word[i] != '\0'; i++) {
        len += put_utf8(in + len, 0xE0000u + (unsigned char)word[i]);
    }
    CHECK(!text_clean(out, sizeof out, in, len, SIZE_MAX, 0));
    CHECK(strcmp(out, "ok??????") == 0);
}

static void test_broken_utf8(void)
{
    char out[64];
    /* overlong forms of '/', NUL and U+20AC; a surrogate; above U+10FFFF; F5 and FF */
    CHECK(!text_clean(out, sizeof out, LIT("a\xc0\xaf" "b"), SIZE_MAX, 0) && strcmp(out, "a??b") == 0);
    CHECK(!text_clean(out, sizeof out, LIT("a\xe0\x80\x80" "b"), SIZE_MAX, 0) && strcmp(out, "a???b") == 0);
    CHECK(!text_clean(out, sizeof out, LIT("a\xf0\x82\x82\xac" "b"), SIZE_MAX, 0) && strcmp(out, "a????b") == 0);
    CHECK(!text_clean(out, sizeof out, LIT("a\xed\xa0\x80" "b"), SIZE_MAX, 0) && strcmp(out, "a???b") == 0);
    CHECK(!text_clean(out, sizeof out, LIT("a\xf4\x90\x80\x80" "b"), SIZE_MAX, 0) && strcmp(out, "a????b") == 0);
    CHECK(!text_clean(out, sizeof out, LIT("\xf5\xff"), SIZE_MAX, 0) && strcmp(out, "??") == 0);
    /* a start byte followed by a non-continuation: '?' and the next character is kept */
    CHECK(!text_clean(out, sizeof out, LIT("\xe2(x"), SIZE_MAX, 0) && strcmp(out, "?(x") == 0);
    /* cut off by the end of the input: the fragment is dropped */
    CHECK(!text_clean(out, sizeof out, LIT("end\xf0\x9f\x98"), SIZE_MAX, 0) && strcmp(out, "end") == 0);
    /* ordinary text survives: e acute, euro, emoji, CJK, a ZWJ-free emoji */
    CHECK(!text_clean(out, sizeof out, LIT("caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80 \xe4\xb8\xad"), SIZE_MAX, 0));
    CHECK(strcmp(out, "caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80 \xe4\xb8\xad") == 0);
}

static void test_limits(void)
{
    static char big[10000];
    static char out[1024];
    char small[8];
    size_t i;

    /* A 10 000-character name cut to 128 characters. */
    memset(big, 'x', sizeof big);
    CHECK(text_clean(out, sizeof out, big, sizeof big, 128, 0));
    CHECK(strlen(out) == 128);

    /* The byte capacity wins when it is smaller: never a partial character. */
    for (i = 0; i + 3 <= 30; i += 3) {
        memcpy(big + i, "\xe4\xb8\xad", 3); /* a 3-byte character */
    }
    CHECK(text_clean(small, sizeof small, big, 30, SIZE_MAX, 0));
    CHECK(strlen(small) == 6 && output_ok(small) == 2);

    /* max_chars counts characters, not bytes */
    CHECK(text_clean(out, sizeof out, big, 30, 4, 0));
    CHECK(strlen(out) == 12 && output_ok(out) == 4);

    /* Exactly at the limit is not a cut; trailing spaces do not count. */
    CHECK(!text_clean(out, sizeof out, LIT("abcd   "), 4, 0) && strcmp(out, "abcd") == 0);

    /* cap 1 writes only the zero byte; cap 0 writes nothing */
    CHECK(text_clean(small, 1, LIT("a"), SIZE_MAX, 0) && small[0] == '\0');
    CHECK(text_clean(small, 0, LIT("a"), SIZE_MAX, 0));
    CHECK(!text_clean(small, sizeof small, "", 0, SIZE_MAX, 0) && small[0] == '\0');
}

/* The older interface keeps its behaviour: bytes, spaces kept, controls '?'. */
static void test_sanitize_compat(void)
{
    char out[64];
    CHECK(!text_sanitize(out, sizeof out, LIT("a  b"), 64) && strcmp(out, "a  b") == 0);
    CHECK(!text_sanitize(out, sizeof out, LIT("a\xe2\x80\xae" "b"), 64) && strcmp(out, "a?b") == 0);
    CHECK(text_sanitize(out, sizeof out, LIT("abcdef"), 3) && strcmp(out, "abc") == 0);
}

/* Random bytes (fixed seed, so a failure repeats): every output passes output_ok and the
 * limits. A linear congruential generator: next = next * a + c, top bits used. */
static void test_random_bytes(void)
{
    uint32_t seed = 12345u;
    char in[64], out[48];
    int round;
    long bad = 0;
    for (round = 0; round < 200000; round++) {
        size_t len, i;
        long chars;
        seed = seed * 1103515245u + 12345u;
        len = (seed >> 16) % sizeof in;
        for (i = 0; i < len; i++) {
            seed = seed * 1103515245u + 12345u;
            in[i] = (char)(unsigned char)(seed >> 24);
        }
        (void)text_clean(out, sizeof out, in, len, 20, (round & 1) ? TEXT_KEEP_SPACES : 0u);
        chars = output_ok(out);
        if (chars < 0 || chars > 20 || strlen(out) >= sizeof out) {
            bad++;
        }
    }
    CHECK_EQ_INT(bad, 0);
}

int main(void)
{
    CHECK(strcmp(TEXT_UNICODE_VERSION, "18.0.0") == 0);
    test_table_matches_reference();
    test_invisible_positions();
    test_controls();
    test_reversed_name();
    test_tag_characters();
    test_broken_utf8();
    test_limits();
    test_sanitize_compat();
    test_random_bytes();
    return CHECK_DONE();
}
