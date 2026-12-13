/*
 * test_cfg_edit.c - one entry added to, and taken out of, an AI client's JSON configuration
 * with nothing else changed (src/setup/cfg_json.h, cfg_edit.h; Phase 13, decision 5).
 *
 * The files here are invented: the other servers, their paths and their "secrets" are made up
 * to look like what a real file holds, and must come through every edit untouched.
 */
#include <stdio.h>
#include <string.h>

#include "setup/cfg_edit.h"
#include "support/check.h"

#define EXE "C:\\Program Files\\winperf-mcp\\winperf-mcp.exe"
/* the same path as it reads inside JSON: each backslash doubled */
#define EXE_J "C:\\\\Program Files\\\\winperf-mcp\\\\winperf-mcp.exe"
#define ENTRY "\"winperf\": {\"command\": \"" EXE_J "\", \"args\": [\"--stdio\"]}"

static cfg_work W;
static bool MORE; /* what the last removes() reported: the entry held more than this program wrote */
static char OUT[CFG_MAX_BYTES + CFG_ADD_ROOM], BACK[CFG_MAX_BYTES + CFG_ADD_ROOM];

/* Adding to `in` gives exactly `want`, and removing again gives exactly `in`. */
static void adds(const char *in, const char *want, bool want_created)
{
    size_t n = 0, m = 0;
    bool created = !want_created, more = true;
    cfg_status st = cfg_add(in, strlen(in), "winperf", EXE, &W, OUT, sizeof OUT, &n, &created);
    if (st != CFG_OK || n != strlen(want) || memcmp(OUT, want, n) != 0 || created != want_created) {
        (void)fprintf(stderr, "add to: %s\n  status %d (%s)\n  got  %.*s\n  want %s\n", in, (int)st, cfg_status_text(st),
                      (int)n, OUT, want);
        CHECK(0);
        return;
    }
    CHECK(cfg_check(OUT, n, "winperf", EXE, &W, &more) == CFG_OK && !more);
    st = cfg_remove(OUT, n, "winperf", EXE, created, &W, BACK, sizeof BACK, &m, &more);
    if (st != CFG_OK || m != strlen(in) || memcmp(BACK, in, m) != 0) {
        (void)fprintf(stderr, "remove again from: %.*s\n  status %d (%s)\n  got  %.*s\n  want %s\n", (int)n, OUT, (int)st,
                      cfg_status_text(st), (int)m, BACK, in);
        CHECK(0);
    }
}

/* `in` is refused for the reason `want`, and nothing comes back. */
static void refuses(const char *in, size_t len, cfg_status want)
{
    size_t n = 99;
    bool created = true;
    cfg_status st = cfg_add(in, len, "winperf", EXE, &W, OUT, sizeof OUT, &n, &created);
    if (st != want || n != 0 || created) {
        (void)fprintf(stderr, "refuse: %.60s\n  status %d (%s), want %d (%s); length %u\n", in, (int)st,
                      cfg_status_text(st), (int)want, cfg_status_text(want), (unsigned)n);
        CHECK(0);
    }
}
#define REFUSES(text, want) refuses(text, strlen(text), want)

static void test_add(void)
{
    /* beside other servers, in the file's own layout: two spaces, four spaces, tabs, one line */
    adds("{\n  \"mcpServers\": {\n    \"files\": {\"command\": \"npx\", \"env\": {\"API_KEY\": \"sk-made-up-123\"}}\n  }\n}\n",
         "{\n  \"mcpServers\": {\n    \"files\": {\"command\": \"npx\", \"env\": {\"API_KEY\": \"sk-made-up-123\"}},\n    "
         ENTRY "\n  }\n}\n", false);
    adds("{\n\t\"mcpServers\": {\n\t\t\"a\": {},\n\t\t\"b\": {}\n\t},\n\t\"preferences\": {\"x\": 1}\n}",
         "{\n\t\"mcpServers\": {\n\t\t\"a\": {},\n\t\t\"b\": {},\n\t\t" ENTRY "\n\t},\n\t\"preferences\": {\"x\": 1}\n}", false);
    adds("{\"mcpServers\":{\"a\":{}}}", "{\"mcpServers\":{\"a\":{}," ENTRY "}}", false);
    /* Windows line ends are kept as they are */
    adds("{\r\n  \"mcpServers\": {\r\n    \"a\": {}\r\n  }\r\n}\r\n",
         "{\r\n  \"mcpServers\": {\r\n    \"a\": {},\r\n    " ENTRY "\r\n  }\r\n}\r\n", false);
    /* an empty mcpServers: straight after its brace, the rest as it was */
    adds("{\"mcpServers\": {}}", "{\"mcpServers\": {" ENTRY "}}", false);
    adds("{\"mcpServers\": {\n  }\n}", "{\"mcpServers\": {" ENTRY "\n  }\n}", false);
    /* no mcpServers: one is added after the last member, and taken away again with the entry */
    adds("{\n  \"preferences\": {\"theme\": \"dark\"}\n}", 
         "{\n  \"preferences\": {\"theme\": \"dark\"},\n  \"mcpServers\": {" ENTRY "}\n}", true);
    adds("{}", "{\"mcpServers\": {" ENTRY "}}", true);
    adds(" { } ", " {\"mcpServers\": {" ENTRY "} } ", true);
    /* a byte-order mark stays */
    adds("\xEF\xBB\xBF{\"mcpServers\":{}}", "\xEF\xBB\xBF{\"mcpServers\":{" ENTRY "}}", false);
    /* other entries' odd but valid contents are not touched: escapes, big numbers, other alphabets,
     * a nested mcpServers that is not the top-level one. (No space before "x", so none before ours.) */
    adds("{\"mcpServers\": {\"x\": {\"n\": 1.0e+30, \"big\": 12345678901234567890, \"s\": \"\\u00e9\\ud83d\\ude00\\/\", "
         "\"k\\u0065y\": null, \"mcpServers\": [true, false]}}, \"\xD0\xB6\": -0}",
         "{\"mcpServers\": {\"x\": {\"n\": 1.0e+30, \"big\": 12345678901234567890, \"s\": \"\\u00e9\\ud83d\\ude00\\/\", "
         "\"k\\u0065y\": null, \"mcpServers\": [true, false]}," ENTRY "}, \"\xD0\xB6\": -0}", false);
}

static void test_refusals(void)
{
    REFUSES("", CFG_NOT_JSON);
    REFUSES("   \n", CFG_NOT_JSON);
    REFUSES("{\"mcpServers\": {}", CFG_NOT_JSON);                      /* cut short */
    REFUSES("{\"mcpServers\": {}} x", CFG_NOT_JSON);                   /* something after it */
    REFUSES("{\"mcpServers\": {},}", CFG_NOT_JSON);                    /* trailing comma */
    REFUSES("{\"mcpServers\": {\"a\": [1, 2,]}}", CFG_NOT_JSON);
    REFUSES("{'mcpServers': {}}", CFG_NOT_JSON);                       /* single quotes */
    REFUSES("{\"a\": 01}", CFG_NOT_JSON);
    REFUSES("{\"a\": \"line\nbreak\"}", CFG_NOT_JSON);                 /* a raw control character */
    REFUSES("{\"a\": \"\\ud83d\"}", CFG_NOT_JSON);                     /* half a pair */
    REFUSES("{\"a\": \"\\x41\"}", CFG_NOT_JSON);
    REFUSES("{\"a\": NaN}", CFG_NOT_JSON);
    REFUSES("{\"a\": \"\xC3\x28\"}", CFG_NOT_UTF8);
    REFUSES("{\"a\": \"\xED\xA0\x80\"}", CFG_NOT_UTF8);                /* a surrogate written as UTF-8 */
    REFUSES("// my servers\n{\"mcpServers\": {}}", CFG_COMMENT);
    REFUSES("{\"mcpServers\": {} /* none yet */}", CFG_COMMENT);
    REFUSES("{\"mcpServers\": {\"a\": {}, // old\n \"b\": {}}}", CFG_COMMENT);
    REFUSES("{\"a\": 1, \"a\": 2}", CFG_DUPLICATE_KEY);
    REFUSES("{\"mcpServers\": {}, \"mcpServers\": {}}", CFG_DUPLICATE_KEY);
    REFUSES("{\"mcpServers\": {\"a\": {}, \"\\u0061\": {}}}", CFG_DUPLICATE_KEY); /* the same key, spelled twice */
    REFUSES("{\"mcpServers\": {\"a\": {\"env\": {\"K\": 1, \"K\": 2}}}}", CFG_DUPLICATE_KEY); /* anywhere */
    REFUSES("[{\"mcpServers\": {}}]", CFG_TOP_NOT_OBJECT);
    REFUSES("\"mcpServers\"", CFG_TOP_NOT_OBJECT);
    REFUSES("{\"mcpServers\": []}", CFG_SERVERS_NOT_OBJECT);
    REFUSES("{\"mcpServers\": null}", CFG_SERVERS_NOT_OBJECT);
    REFUSES("{\"mcpServers\": \"none\"}", CFG_SERVERS_NOT_OBJECT);
    refuses("{\"a\": \"x\0y\"}", 11, CFG_NOT_JSON);                    /* a zero byte */
    /* an entry of our name is there already, whatever it is: never overwritten */
    REFUSES("{\"mcpServers\": {\"winperf\": {\"command\": \"D:\\\\dev\\\\winperf-mcp.exe\"}}}", CFG_EXISTS);
    REFUSES("{\"mcpServers\": {\"winperf\": 7}}", CFG_EXISTS);
    REFUSES("{\"mcpServers\": {\"winp\\u0065rf\": {}}}", CFG_EXISTS);
    {
        /* nested too deeply, and too large */
        static char deep[CFG_MAX_DEPTH + 80], big[CFG_MAX_BYTES + 2];
        size_t i;
        deep[0] = '{'; deep[1] = '"'; deep[2] = 'a'; deep[3] = '"'; deep[4] = ':';
        for (i = 5; i < 5 + CFG_MAX_DEPTH + 8; i++) deep[i] = '[';
        refuses(deep, i, CFG_TOO_DEEP);
        memset(big, ' ', sizeof big);
        big[0] = '{';
        big[sizeof big - 1] = '}';
        refuses(big, sizeof big, CFG_TOO_LARGE);
    }
}

static cfg_status removes(const char *in, bool created, const char *want)
{
    size_t n = 99;
    cfg_status st = cfg_remove(in, strlen(in), "winperf", EXE, created, &W, OUT, sizeof OUT, &n, &MORE);
    if (st == CFG_OK) {
        if (want == NULL || n != strlen(want) || memcmp(OUT, want, n) != 0) {
            (void)fprintf(stderr, "remove from: %s\n  got  %.*s\n  want %s\n", in, (int)n, OUT, want != NULL ? want : "(a refusal)");
            CHECK(0);
        }
    } else {
        CHECK(n == 0 && want == NULL);
    }
    return st;
}

static void test_remove(void)
{
    /* the client moved our entry (Antigravity sorts keys) and added a key of its own: still ours */
    CHECK(removes("{\"mcpServers\": {\"winperf\": {\"args\": [\"--stdio\"], \"command\": \"" EXE_J "\", \"disabled\": false}, "
                  "\"zeta\": {}}}", false, "{\"mcpServers\": {\"zeta\": {}}}") == CFG_OK);
    CHECK(removes("{\"mcpServers\": {\"a\": {},\n  " ENTRY ",\n  \"z\": {}}}", false, "{\"mcpServers\": {\"a\": {},\n  \"z\": {}}}") == CFG_OK);
    /* the only server: mcpServers stays, empty, unless this program added it */
    CHECK(removes("{\"mcpServers\": { " ENTRY " }, \"p\": 1}", false, "{\"mcpServers\": {  }, \"p\": 1}") == CFG_OK);
    CHECK(removes("{\"p\": 1, \"mcpServers\": {" ENTRY "}}", true, "{\"p\": 1}") == CFG_OK);
    CHECK(removes("{\"mcpServers\": {" ENTRY "}, \"p\": 1}", true, "{\"p\": 1}") == CFG_OK);
    /* this program added mcpServers, but someone has put another server in since: only ours goes */
    CHECK(removes("{\"mcpServers\": {" ENTRY ", \"new\": {}}}", true, "{\"mcpServers\": {\"new\": {}}}") == CFG_OK);
    CHECK(!MORE);
    /* D22: arguments the person added, or keys, do not make it someone else's: it goes whole,
     * and the caller is told it held more than this program wrote */
    CHECK(removes("{\"mcpServers\": {\"winperf\": {\"command\": \"" EXE_J "\", \"args\": [\"--stdio\", \"--enable-ping\"]}}}",
                  false, "{\"mcpServers\": {}}") == CFG_OK && MORE);
    CHECK(removes("{\"mcpServers\": {\"a\": {}, \"winperf\": {\"command\": \"" EXE_J "\", \"args\": [\"--stdio\"], "
                  "\"env\": {\"K\": \"made-up\"}}}}", false, "{\"mcpServers\": {\"a\": {}}}") == CFG_OK && MORE);
    CHECK(removes("{\"mcpServers\": {\"winperf\": {\"command\": \"" EXE_J "\"}}}", false, "{\"mcpServers\": {}}") == CFG_OK && MORE);
    /* the path in another spelling a client might write: still ours, and not "more" */
    CHECK(removes("{\"mcpServers\": {\"winperf\": {\"command\": \"c:/PROGRAM FILES/winperf-mcp//WinPerf-MCP.exe\", "
                  "\"args\": [\"--stdio\"]}}}", false, "{\"mcpServers\": {}}") == CFG_OK && !MORE);
    /* no longer names this program's file: another exe, a wrapper, a short name, not a string,
     * not an object. Left alone. */
    CHECK(removes("{\"mcpServers\": {\"winperf\": {\"command\": \"D:\\\\dev\\\\winperf-mcp.exe\", \"args\": [\"--stdio\"]}}}",
                  false, NULL) == CFG_CHANGED);
    CHECK(removes("{\"mcpServers\": {\"winperf\": {\"command\": \"cmd.exe\", \"args\": [\"/c\", \"" EXE_J "\", \"--stdio\"]}}}",
                  false, NULL) == CFG_CHANGED && !MORE);
    CHECK(removes("{\"mcpServers\": {\"winperf\": {\"command\": \"C:\\\\PROGRA~1\\\\winperf-mcp\\\\WINPER~1.EXE\", "
                  "\"args\": [\"--stdio\"]}}}", false, NULL) == CFG_CHANGED);
    CHECK(removes("{\"mcpServers\": {\"winperf\": {\"command\": [\"" EXE_J "\"]}}}", false, NULL) == CFG_CHANGED);
    CHECK(removes("{\"mcpServers\": {\"winperf\": {\"args\": [\"--stdio\"]}}}", false, NULL) == CFG_CHANGED);
    CHECK(removes("{\"mcpServers\": {\"winperf\": \"" EXE_J "\"}}", false, NULL) == CFG_CHANGED);
    CHECK(removes("{\"mcpServers\": {\"other\": {}}}", false, NULL) == CFG_ABSENT);
    CHECK(removes("{\"p\": 1}", true, NULL) == CFG_ABSENT);
    CHECK(removes("{\"mcpServers\": {" ENTRY ",}}", false, NULL) == CFG_NOT_JSON);
    CHECK(cfg_check("{\"mcpServers\": {" ENTRY "}}", strlen("{\"mcpServers\": {" ENTRY "}}"), "winperf", EXE, &W, NULL) == CFG_OK);
}

static void test_arguments(void)
{
    size_t n = 5;
    bool created = true;
    static char longpath[CFG_COMMAND_MAX + 2];
    char small[8];
    memset(longpath, 'a', sizeof longpath - 1);
    CHECK(cfg_add("{}", 2, "win perf", EXE, &W, OUT, sizeof OUT, &n, &created) == CFG_BAD_ARG && n == 0);
    CHECK(cfg_add("{}", 2, "winperf", "", &W, OUT, sizeof OUT, &n, &created) == CFG_BAD_ARG);
    CHECK(cfg_add("{}", 2, "winperf", longpath, &W, OUT, sizeof OUT, &n, &created) == CFG_BAD_ARG);
    CHECK(cfg_add("{}", 2, "winperf", EXE, &W, small, sizeof small, &n, &created) == CFG_NO_ROOM && n == 0);
    /* a path with a quote and other alphabets in it is written so that it reads back the same */
    CHECK(cfg_add("{}", 2, "winperf", "C:\\Programme \"x\"\\\xC3\xBC\\w.exe", &W, OUT, sizeof OUT, &n, &created) == CFG_OK);
    CHECK(cfg_check(OUT, n, "winperf", "C:\\Programme \"x\"\\\xC3\xBC\\w.exe", &W, NULL) == CFG_OK);
    CHECK(cfg_check(OUT, n, "winperf", EXE, &W, NULL) == CFG_CHANGED);
}

/* D22: which spellings name the same file, as far as text can tell */
static void test_same_path(void)
{
    CHECK(cfg_same_path(EXE, EXE));
    CHECK(cfg_same_path(EXE, "c:\\program files\\WINPERF-MCP\\winperf-mcp.EXE"));       /* other case */
    CHECK(cfg_same_path(EXE, "C:/Program Files/winperf-mcp/winperf-mcp.exe"));             /* forward slashes */
    CHECK(cfg_same_path(EXE, "C:\\\\Program Files\\winperf-mcp\\\\\\winperf-mcp.exe")); /* doubled separators */
    CHECK(cfg_same_path(EXE, "C:\\Program Files\\winperf-mcp\\winperf-mcp.exe "));      /* a trailing space: Windows drops it */
    CHECK(cfg_same_path(EXE, "C:\\Program Files\\winperf-mcp\\winperf-mcp.exe."));
    CHECK(!cfg_same_path(EXE, "C:\\PROGRA~1\\winperf-mcp\\WINPER~1.EXE"));              /* a short (8.3) name: text cannot tell */
    CHECK(!cfg_same_path(EXE, "cmd.exe"));                                                 /* a wrapper */
    CHECK(!cfg_same_path(EXE, "cmd.exe /c " EXE));                                         /* a program in front */
    CHECK(!cfg_same_path(EXE, "\"" EXE "\""));                                             /* quotes are not part of a path */
    CHECK(!cfg_same_path(EXE, " " EXE));
    CHECK(!cfg_same_path(EXE, "C:\\Program Files\\winperf-mcp\\winperf-mcp.exe --stdio"));
    CHECK(!cfg_same_path(EXE, "C:\\Program Files\\winperf-mcp\\winperf-mcp2.exe"));
    CHECK(!cfg_same_path(EXE, "D:\\Program Files\\winperf-mcp\\winperf-mcp.exe"));
    CHECK(!cfg_same_path(EXE, "\\\\?\\C:\\Program Files\\winperf-mcp\\winperf-mcp.exe"));
    CHECK(!cfg_same_path(EXE, "%ProgramFiles%\\winperf-mcp\\winperf-mcp.exe"));
    CHECK(!cfg_same_path(EXE, "") && !cfg_same_path("", "") && !cfg_same_path(EXE, NULL));
    /* a network path keeps its two leading separators; one is another path */
    CHECK(cfg_same_path("\\\\srv\\share\\w.exe", "//SRV/share//w.exe") && !cfg_same_path("\\\\srv\\share\\w.exe", "\\srv\\share\\w.exe"));
    /* letters outside A to Z compare exactly: u-umlaut small (C3 BC) and capital (C3 9C) differ */
    CHECK(cfg_same_path("C:\\Users\\j\xC3\xBCrgen\\w.exe", "c:/users/J\xC3\xBCrgen/W.EXE"));
    CHECK(!cfg_same_path("C:\\Users\\j\xC3\xBCrgen\\w.exe", "C:\\Users\\j\xC3\x9Crgen\\w.exe"));
}

#define USER_EXE "C:\\Users\\alice\\AppData\\Local\\Programs\\winperf-mcp\\winperf-mcp.exe"
#define USER_EXE_J "C:\\\\Users\\\\alice\\\\AppData\\\\Local\\\\Programs\\\\winperf-mcp\\\\winperf-mcp.exe"

/* Moving `in` from USER_EXE to EXE gives exactly `want` (NULL: refused with `st`, nothing back). */
static cfg_status moves(const char *in, const char *want)
{
    size_t n = 99;
    cfg_status st = cfg_set_command(in, strlen(in), "winperf", USER_EXE, EXE, &W, OUT, sizeof OUT, &n);
    if (want == NULL ? n != 0 : (st != CFG_OK || n != strlen(want) || memcmp(OUT, want, n) != 0)) {
        (void)fprintf(stderr, "move in: %s\n  status %d (%s)\n  got  %.*s\n", in, (int)st, cfg_status_text(st), (int)n, OUT);
        CHECK(0);
    }
    return st;
}

/* D22, moving an entry: only the command's text changes */
static void test_set_command(void)
{
    /* as written */
    CHECK(moves("{\"mcpServers\": {\"winperf\": {\"command\": \"" USER_EXE_J "\", \"args\": [\"--stdio\"]}}}",
                "{\"mcpServers\": {" ENTRY "}}") == CFG_OK);
    /* the person's arguments, a client's key, another layout and other servers with made-up secrets: all stay */
    CHECK(moves("\xEF\xBB\xBF{\n\t\"theme\": \"dark\",\n\t\"mcpServers\": {\n\t\t\"files\": {\"command\": \"npx\", \"env\": {\"API_KEY\": \"sk-made-up-123\"}},\n"
                "\t\t\"winperf\": {\n\t\t\t\"disabled\": false,\n\t\t\t\"args\" : [ \"--stdio\", \"--enable-ping\", \"--ping-public\", \"example.com\" ],\n"
                "\t\t\t\"env\": {\"command\": \"not this one\", \"x\": [\"}\", \"\\\"\", {\"command\": 1}]},\n"
                "\t\t\t\"command\"\t:  \"c:/users/ALICE/AppData/Local/Programs/winperf-mcp/winperf-mcp.exe\"\n\t\t},\n\t\t\"zeta\": {\"command\": \"" USER_EXE_J "\"}\n\t}\n}\n",
                "\xEF\xBB\xBF{\n\t\"theme\": \"dark\",\n\t\"mcpServers\": {\n\t\t\"files\": {\"command\": \"npx\", \"env\": {\"API_KEY\": \"sk-made-up-123\"}},\n"
                "\t\t\"winperf\": {\n\t\t\t\"disabled\": false,\n\t\t\t\"args\" : [ \"--stdio\", \"--enable-ping\", \"--ping-public\", \"example.com\" ],\n"
                "\t\t\t\"env\": {\"command\": \"not this one\", \"x\": [\"}\", \"\\\"\", {\"command\": 1}]},\n"
                "\t\t\t\"command\"\t:  \"" EXE_J "\"\n\t\t},\n\t\t\"zeta\": {\"command\": \"" USER_EXE_J "\"}\n\t}\n}\n") == CFG_OK);
    /* a command written with an escape for a letter: decoded it is ours, and it is replaced */
    CHECK(moves("{\"mcpServers\": {\"winperf\": {\"command\": \"C:\\u005cUsers/alice/AppData/Local/Programs/winperf-mcp/winperf-mcp.ex\\u0065\"}}}",
                "{\"mcpServers\": {\"winperf\": {\"command\": \"" EXE_J "\"}}}") == CFG_OK);
    /* not ours any more, absent, not an object, a broken file: nothing comes back */
    CHECK(moves("{\"mcpServers\": {\"winperf\": {\"command\": \"cmd.exe\", \"args\": [\"" USER_EXE_J "\"]}}}", NULL) == CFG_CHANGED);
    CHECK(moves("{\"mcpServers\": {" ENTRY "}}", NULL) == CFG_CHANGED); /* already names the other copy */
    CHECK(moves("{\"mcpServers\": {\"other\": {}}}", NULL) == CFG_ABSENT);
    CHECK(moves("{\"mcpServers\": {\"winperf\": \"" USER_EXE_J "\"}}", NULL) == CFG_CHANGED);
    CHECK(moves("{\"mcpServers\": {\"winperf\": {\"command\": \"" USER_EXE_J "\",}}}", NULL) == CFG_NOT_JSON);
    /* the key itself written with an escape: this code does not find it, so it touches nothing */
    CHECK(moves("{\"mcpServers\": {\"winperf\": {\"comm\\u0061nd\": \"" USER_EXE_J "\"}}}", NULL) == CFG_CHECK_FAILED);
    {
        size_t n = 99;
        const char *in = "{\"mcpServers\": {\"winperf\": {\"command\": \"" USER_EXE_J "\"}}}";
        CHECK(cfg_set_command(in, strlen(in), "winperf", USER_EXE, EXE, &W, OUT, strlen(in) - 30, &n) == CFG_NO_ROOM && n == 0);
        CHECK(cfg_set_command(in, strlen(in), "winperf", USER_EXE, "", &W, OUT, sizeof OUT, &n) == CFG_BAD_ARG && n == 0);
    }
}

int main(void)
{
    test_same_path();
    test_set_command();
    test_add();
    test_refusals();
    test_remove();
    test_arguments();
    return CHECK_DONE();
}
