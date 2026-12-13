/*
 * test_hist_name.c - history's `name` input (core/hist_name.h; owner, 2026-12-03): valid names
 * and their stored, cut form; every refusal (D12: a tool error, never a clamp); the A-Z case
 * folding and nothing more.
 */
#include <string.h>

#include "core/hist_name.h"
#include "support/check.h"

static bool parse(const char *s, char out[HIST_NAME_MAX], bool *cut, const char **why)
{
    return hist_name_parse(s, strlen(s), out, cut, why);
}

static void test_valid(void)
{
    char out[HIST_NAME_MAX];
    bool cut = true;
    const char *why = NULL;
    CHECK(parse("spinner.exe", out, &cut, &why) && strcmp(out, "spinner.exe") == 0 && !cut);
    CHECK(parse("Spinner.EXE", out, &cut, &why) && strcmp(out, "Spinner.EXE") == 0); /* kept as given */
    CHECK(parse("my app (x86).exe", out, &cut, &why)); /* spaces and brackets are file-name characters */
    CHECK(parse("caf\xC3\xA9.exe", out, &cut, &why) && strcmp(out, "caf\xC3\xA9.exe") == 0); /* UTF-8 */
    CHECK(parse("a", out, &cut, &why));
}

static void test_cut_to_stored_form(void)
{
    char out[HIST_NAME_MAX], in[300];
    bool cut = false;
    const char *why = NULL;
    /* 60 ASCII bytes: stored as the first 47 */
    memset(in, 'n', 56);
    memcpy(in + 56, ".exe", 5);
    CHECK(parse(in, out, &cut, &why) && cut && strlen(out) == 47u && memcmp(out, in, 47) == 0);
    /* exactly 47: not cut */
    in[47] = '\0';
    CHECK(parse(in, out, &cut, &why) && !cut && strlen(out) == 47u);
    /* a 2-byte character across byte 47: cut before it, never through it */
    memset(in, 'n', 46);
    memcpy(in + 46, "\xC3\xA9tail.exe", 11);
    CHECK(parse(in, out, &cut, &why) && cut && strlen(out) == 46u);
    /* 255 characters is the most; 256 is refused */
    memset(in, 'n', 255);
    in[255] = '\0';
    CHECK(parse(in, out, &cut, &why) && cut);
    in[255] = 'n';
    in[256] = '\0';
    CHECK(!parse(in, out, &cut, &why) && strstr(why, "255") != NULL && out[0] == '\0');
}

static void test_refused(void)
{
    char out[HIST_NAME_MAX];
    bool cut;
    const char *why = NULL;
    static const char *const bad[] = {"*.exe", "spin?er.exe", "C:\\x\\spinner.exe", "dir/spinner.exe", "a:b",
                                      "a\"b", "a<b", "a>b", "a|b", "tab\there", "nl\n", "del\x7F", "c1\xC2\x85",
                                      "spinner.exe ", "spinner.", "\xC3", "\xC3\x28", "\xE0\x80\xAF", "\xED\xA0\x80",
                                      "\xF4\x90\x80\x80", "\xC0\xAF"};
    size_t i;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        why = NULL;
        CHECK(!parse(bad[i], out, &cut, &why) && why != NULL && out[0] == '\0');
    }
    CHECK(!hist_name_parse("", 0, out, &cut, &why) && strcmp(why, "empty") == 0);
    CHECK(!hist_name_parse("a\0b", 3, out, &cut, &why)); /* a zero byte inside */
    CHECK(!parse("*.exe", out, &cut, &why) && strstr(why, "wildcard") != NULL);
}

static void test_equal(void)
{
    CHECK(hist_name_equal("spinner.exe", "SPINNER.EXE"));
    CHECK(hist_name_equal("Spinner.Exe", "spinner.exe"));
    CHECK(!hist_name_equal("spinner.exe", "spinner.ex"));
    CHECK(!hist_name_equal("spinner.exe", "spinner.exe2"));
    CHECK(!hist_name_equal("spinner.exe", "spinner2.exe"));
    CHECK(hist_name_equal("caf\xC3\xA9.exe", "CAF\xC3\xA9.EXE"));   /* A-Z folded, the rest exact */
    CHECK(!hist_name_equal("caf\xC3\xA9.exe", "caf\xC3\x89.exe")); /* e-acute vs E-acute: not folded */
    CHECK(hist_name_equal("", ""));
}

int main(void)
{
    test_valid();
    test_cut_to_stored_form();
    test_refused();
    test_equal();
    return CHECK_DONE();
}
