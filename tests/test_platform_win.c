/*
 * test_platform_win.c - the parts of platform_win.c that can be checked without a human:
 * converting the wide command line to UTF-8 (review fix 2).
 *
 * L"..." is a wide string literal (UTF-16 on Windows). \x041F and friends are written as
 * escapes so this file stays plain ASCII whatever editor opens it.
 */
#include <string.h>
#include <wchar.h>

#include "core/arena.h"
#include "core/platform.h"
#include "support/check.h"

static void test_utf8_argv(void)
{
    /* "D:\журнал\日志-😀.log": Cyrillic, CJK, and an emoji that needs a surrogate pair. */
    wchar_t path[] = L"D:\\\x0436\x0443\x0440\x043D\x0430\x043B\\\x65E5\x5FD7-\xD83D\xDE00.log";
    wchar_t opt[] = L"--log-file";
    wchar_t *wargv[] = {opt, path, NULL};
    const char expect[] = "D:\\\xD0\xB6\xD1\x83\xD1\x80\xD0\xBD\xD0\xB0\xD0\xBB\\"
                          "\xE6\x97\xA5\xE5\xBF\x97-\xF0\x9F\x98\x80.log";
    arena a;
    char **argv = NULL;

    arena_init(&a, 64u * 1024u);
    CHECK(platform_utf8_argv(2, wargv, &a, &argv) == WP_OK);
    CHECK(argv != NULL && strcmp(argv[0], "--log-file") == 0);
    CHECK(argv != NULL && strcmp(argv[1], expect) == 0);
    CHECK(argv != NULL && argv[2] == NULL);
    arena_free(&a);
}

static void test_broken_utf16_is_refused(void)
{
    /* A high surrogate with no low surrogate after it is not text; converting it would
     * silently turn the path into a different one, so it must be an error. */
    wchar_t bad[] = L"C:\\x\xD800y.log";
    wchar_t *wargv[] = {bad, NULL};
    arena a;
    char **argv = NULL;

    arena_init(&a, 64u * 1024u);
    CHECK(platform_utf8_argv(1, wargv, &a, &argv) == WP_ERR_INVALID);
    CHECK(argv == NULL);
    arena_free(&a);
}

static void test_empty_and_tiny_arena(void)
{
    wchar_t empty[] = L"";
    wchar_t *wargv[] = {empty, NULL};
    arena a;
    char **argv = NULL;

    arena_init(&a, 64u * 1024u);
    CHECK(platform_utf8_argv(1, wargv, &a, &argv) == WP_OK);
    CHECK(argv != NULL && argv[0][0] == '\0');
    arena_free(&a);

    arena_init(&a, 8u); /* too small for anything */
    CHECK(platform_utf8_argv(1, wargv, &a, &argv) == WP_ERR_NOMEM);
    arena_free(&a);
}

int main(void)
{
    test_utf8_argv();
    test_broken_utf16_is_refused();
    test_empty_and_tiny_arena();
    return CHECK_DONE();
}
