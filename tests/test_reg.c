/*
 * test_reg.c - registering with an AI client and undoing it, on a fake file system
 * (src/setup/reg.h, reg_record.h; Phase 13, decision 5 and the owner's conditions of
 * 2026-12-07): the order of the steps, a failure injected at each one, every refusal, and that
 * nothing read from the client's file reaches a message or the record.
 *
 * The client's file here is invented and holds a made-up secret, SECRET, which must never
 * appear in anything this program says or stores.
 */
#include <stdio.h>
#include <string.h>

#include "setup/reg.h"
#include "support/check.h"

#define EXE "C:\\Program Files\\winperf-mcp\\winperf-mcp.exe"
#define EXE_J "C:\\\\Program Files\\\\winperf-mcp\\\\winperf-mcp.exe"
#define CFG_PATH "C:\\Users\\alice\\.gemini\\config\\mcp_config.json"
/* the same program at the other install place (the service was added, or removed) */
#define EXE2 "C:\\Users\\alice\\AppData\\Local\\Programs\\winperf-mcp\\winperf-mcp.exe"
#define EXE2_J "C:\\\\Users\\\\alice\\\\AppData\\\\Local\\\\Programs\\\\winperf-mcp\\\\winperf-mcp.exe"
#define SECRET "sk-made-up-SECRET-123"
#define ORIGINAL "{\n  \"mcpServers\": {\n    \"files\": {\"command\": \"npx\", \"env\": {\"API_KEY\": \"" SECRET "\"}}\n  }\n}\n"
#define WITH_OURS "{\n  \"mcpServers\": {\n    \"files\": {\"command\": \"npx\", \"env\": {\"API_KEY\": \"" SECRET "\"}},\n    " \
                  "\"winperf\": {\"command\": \"" EXE_J "\", \"args\": [\"--stdio\"]}\n  }\n}\n"

/* ---- the fake system ------------------------------------------------------------------------ */

typedef struct fake {
    char file[4096];      /* the client's file */
    size_t file_len;
    reg_file kind;        /* what reading it finds */
    bool running;         /* the client's program is running */
    int running_after;    /* >= 0: it starts running after that many "running" questions */
    const char *fail_at;  /* the step that fails, or NULL */
    char temp[4096];      /* the temporary file */
    size_t temp_len;
    bool temp_exists;
    int backups;          /* backup files that exist now */
    int backups_made;
    int saves;
    char calls[600];      /* the steps, in order */
    char said[12000];     /* every line printed */
} fake;

static fake S;
static reg_record R; /* the record the code under test updates */
static cfg_work W;
static char TEXT[CFG_MAX_BYTES + CFG_ADD_ROOM], OUT[CFG_MAX_BYTES + CFG_ADD_ROOM];
static char SPARE[CFG_MAX_BYTES + CFG_ADD_ROOM];
static const reg_mem MEM = {TEXT, OUT, sizeof TEXT, &W, SPARE};
static bool MORE; /* what the last reg_entry_state reported: options added since (D22) */

static void called(const char *step)
{
    size_t n = strlen(S.calls);
    (void)snprintf(S.calls + n, sizeof S.calls - n, "%s%s", n > 0 ? " " : "", step);
}

static bool failing(const char *step) { return S.fail_at != NULL && strcmp(S.fail_at, step) == 0; }

static void f_say(void *c, const char *line)
{
    size_t n = strlen(S.said);
    (void)c;
    (void)snprintf(S.said + n, sizeof S.said - n, "%s\n", line);
}

static bool f_running(void *c)
{
    (void)c;
    called("running");
    if (S.running_after == 0) S.running = true;
    if (S.running_after >= 0) S.running_after--;
    return S.running;
}

/* Where the last read put the file's bytes. The real backup (reg_file_win.c) compares its copy
 * with those bytes, so they must still be the file's when the backup is made. */
static const char *read_buf;

static reg_file f_read(void *c, char *buf, size_t cap, size_t *len)
{
    (void)c;
    called("read");
    *len = 0;
    if (S.kind != REG_FILE_OK) return S.kind;
    if (S.file_len > cap) return REG_FILE_TOO_LARGE;
    memcpy(buf, S.file, S.file_len);
    *len = S.file_len;
    read_buf = buf;
    return REG_FILE_OK;
}

static wp_status f_backup(void *c, char *name, size_t cap)
{
    (void)c;
    called("backup");
    if (failing("backup")) return WP_ERR_IO;
    if (read_buf == NULL || memcmp(read_buf, S.file, S.file_len) != 0) return WP_ERR_IO; /* as the real one */
    S.backups++;
    S.backups_made++;
    (void)snprintf(name, cap, CFG_PATH ".winperf-backup-%d", S.backups_made);
    return WP_OK;
}

static void f_drop_backup(void *c, const char *name)
{
    (void)c;
    (void)name;
    called("drop_backup");
    S.backups--;
}

static wp_status f_write_temp(void *c, const char *text, size_t len)
{
    (void)c;
    called("write_temp");
    S.temp_exists = true; /* a failed write can leave a file behind: discard must remove it */
    if (failing("write_temp")) return WP_ERR_IO;
    memcpy(S.temp, text, len);
    S.temp_len = len;
    return WP_OK;
}

static wp_status f_commit(void *c)
{
    (void)c;
    called("commit");
    if (failing("commit")) return WP_ERR_IO;
    memcpy(S.file, S.temp, S.temp_len);
    S.file_len = S.temp_len;
    S.temp_exists = false;
    return WP_OK;
}

static void f_discard(void *c)
{
    (void)c;
    called("discard_temp");
    S.temp_exists = false;
}

static wp_status f_verify(void *c, const char *text, size_t len)
{
    (void)c;
    called("verify");
    if (failing("verify")) return WP_ERR_IO;
    return len == S.file_len && memcmp(text, S.file, len) == 0 ? WP_OK : WP_ERR_IO;
}

static wp_status f_save(void *c)
{
    (void)c;
    called("save");
    S.saves++;
    return failing("save") || (failing("save2") && S.saves == 2) ? WP_ERR_IO : WP_OK;
}

static const char *f_path(void *c)
{
    (void)c;
    return CFG_PATH;
}

static const reg_ops OPS = {NULL,     f_say,     f_running,    f_read,   f_backup, f_drop_backup,
                            f_write_temp, f_commit, f_discard, f_verify, f_save,   f_path};

static void fresh(const char *file)
{
    memset(&S, 0, sizeof S);
    S.running_after = -1;
    S.file_len = strlen(file);
    memcpy(S.file, file, S.file_len);
}

static bool file_is(const char *want) { return S.file_len == strlen(want) && memcmp(S.file, want, S.file_len) == 0; }
static bool said(const char *text) { return strstr(S.said, text) != NULL; }

/* Nothing from the client's file in what was printed or what the record would store. */
static void check_no_secret(void)
{
    static char rec[REG_RECORD_MAX];
    size_t n = reg_record_write(&R, rec, sizeof rec - 1);
    rec[n] = '\0';
    CHECK(strstr(S.said, "SECRET") == NULL && strstr(S.said, "npx") == NULL && strstr(S.said, "API_KEY") == NULL);
    CHECK(strstr(rec, "SECRET") == NULL && strstr(rec, "npx") == NULL);
}

#define ANTI reg_client_of(REG_ANTIGRAVITY)
#define ENTRY (&R.e[REG_ANTIGRAVITY])

/* ---- register ------------------------------------------------------------------------------- */

static void test_register(void)
{
    memset(&R, 0, sizeof R);
    fresh(ORIGINAL);
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_DONE);
    /* the order: not running, read, the record, the backup, the temporary file, not running still,
     * the rename, the read back, the record with the backup's name */
    CHECK(strcmp(S.calls, "running read save backup write_temp running commit verify save") == 0);
    CHECK(file_is(WITH_OURS) && !S.temp_exists && S.backups == 1);
    CHECK(ENTRY->present && !ENTRY->created_servers && strcmp(ENTRY->file, CFG_PATH) == 0 &&
          strcmp(ENTRY->command, EXE) == 0 && strstr(ENTRY->backup, ".winperf-backup-") != NULL);
    /* said before it was done: the file, the backup, the undo; and afterwards the way to check */
    CHECK(said("will add one entry, winperf, to") && said(CFG_PATH) && said("A backup is made beside it first") &&
          said("The entry will start this copy of the program:") && said(EXE) && said("--unregister-client antigravity") &&
          said("registered. Start the app again") && said("--list-clients"));
    check_no_secret();

    /* again: already there and recorded, so nothing is touched */
    S.calls[0] = '\0';
    S.said[0] = '\0';
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_DONE);
    CHECK(strcmp(S.calls, "running read") == 0 && said("already registered by this program") && file_is(WITH_OURS));

    /* a file with no mcpServers: one is added, and the record remembers that */
    memset(&R, 0, sizeof R);
    fresh("{\"theme\": \"dark\"}");
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_DONE && ENTRY->created_servers);
}

/* D22: an empty file is an empty configuration (a freshly installed Antigravity has 0 bytes). */
static void test_empty_file(void)
{
    static const char *const empties[] = {"", " ", "\r\n", " \t\r\n \n"};
    static const char *const not_empty[] = {"x", "{", "null", "\xEF\xBB\xBF", "[]", "// nothing yet\n"};
    size_t i;
    for (i = 0; i < sizeof empties / sizeof empties[0]; i++) {
        memset(&R, 0, sizeof R);
        fresh(empties[i]);
        /* --list-clients says it can be registered */
        reg_describe(&OPS, ANTI, ENTRY, EXE, &MEM);
        CHECK(said("not registered"));
        S.calls[0] = '\0';
        S.said[0] = '\0';
        CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_DONE);
        CHECK(strcmp(S.calls, "running read save backup write_temp running commit verify save") == 0);
        CHECK(ENTRY->present && ENTRY->created_servers && S.backups == 1 && said("registered. Start the app again"));
        CHECK(strstr(S.file, "\"winperf\"") != NULL && strstr(S.file, EXE_J) != NULL && S.file[0] == '{');
        CHECK(reg_entry_state(&OPS, ENTRY, EXE, &MEM, &MORE) == REG_STATE_OK && !MORE);
        /* removed again: an empty configuration, exactly {} - not zero bytes, and not the white space */
        S.calls[0] = '\0';
        S.said[0] = '\0';
        CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE);
        CHECK(file_is("{}") && !ENTRY->present && S.backups == 0 && !S.temp_exists);
        /* and that file can be registered into and emptied again */
        CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_DONE);
        CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE && file_is("{}"));
    }
    /* anything else that is not a JSON object is refused as before, and not touched */
    for (i = 0; i < sizeof not_empty / sizeof not_empty[0]; i++) {
        memset(&R, 0, sizeof R);
        fresh(not_empty[i]);
        CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_REFUSED);
        CHECK(file_is(not_empty[i]) && !ENTRY->present && S.backups == 0 && strstr(S.calls, "write_temp") == NULL);
    }
    /* an empty file while the app is running: refused like any other */
    memset(&R, 0, sizeof R);
    fresh("");
    S.running = true;
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_REFUSED && S.file_len == 0);
}

/* A failure at each step: the original is untouched, no temporary file is left, the backup
 * made by this run is removed, and the record is as it was. */
static void test_register_failures(void)
{
    static const struct { const char *fail; const char *calls; int code; } cases[] = {
        {"save", "running read save", REG_FAILED},
        {"backup", "running read save backup save", REG_FAILED},
        {"write_temp", "running read save backup write_temp discard_temp drop_backup save", REG_FAILED},
        {"commit", "running read save backup write_temp running commit discard_temp drop_backup save", REG_FAILED},
    };
    size_t i;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        memset(&R, 0, sizeof R);
        fresh(ORIGINAL);
        S.fail_at = cases[i].fail;
        CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == cases[i].code);
        if (strcmp(S.calls, cases[i].calls) != 0) {
            (void)fprintf(stderr, "  failing at %s:\n    got  %s\n    want %s\n", cases[i].fail, S.calls, cases[i].calls);
            CHECK(0);
        }
        CHECK(file_is(ORIGINAL) && !S.temp_exists && S.backups == 0 && !ENTRY->present);
        CHECK(!said("registered. Start"));
        check_no_secret();
    }
    /* the client is started between the first check and the rename: nothing is touched */
    memset(&R, 0, sizeof R);
    fresh(ORIGINAL);
    S.running_after = 1;
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_REFUSED);
    CHECK(strcmp(S.calls, "running read save backup write_temp running discard_temp drop_backup save") == 0);
    CHECK(file_is(ORIGINAL) && !S.temp_exists && S.backups == 0 && !ENTRY->present && said("was started while this ran"));
    /* the read back fails after the rename: said plainly, and the backup of the original is kept */
    memset(&R, 0, sizeof R);
    fresh(ORIGINAL);
    S.fail_at = "verify";
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_FAILED);
    CHECK(S.backups == 1 && ENTRY->present && said("The backup of the original is kept") && said(".winperf-backup-1"));
    /* the record cannot take the backup's name at the end: said, and the entry stays recorded */
    memset(&R, 0, sizeof R);
    fresh(ORIGINAL);
    S.fail_at = "save2";
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_DONE && file_is(WITH_OURS) && ENTRY->present);
    CHECK(said("could not be added to this program's record"));
}

static void test_register_refusals(void)
{
    static const struct { reg_file kind; const char *why; } kinds[] = {
        {REG_FILE_ABSENT, "was not found"},
        {REG_FILE_LINK, "is a link to somewhere else"},
        {REG_FILE_NOT_ORDINARY, "not an ordinary, writable file"},
        {REG_FILE_TOO_LARGE, "larger than 1 MiB"},
        {REG_FILE_UNREADABLE, "could not be read"},
    };
    static const struct { const char *file; const char *why; } texts[] = {
        {"{\"mcpServers\": {\"a\": \"" SECRET "\",}}", "not valid JSON"},
        {"// " SECRET "\n{\"mcpServers\": {}}", "has a comment in it"},
        {"{\"mcpServers\": {\"a\": 1, \"a\": \"" SECRET "\"}}", "the same key twice"},
        {"{\"mcpServers\": [\"" SECRET "\"]}", "mcpServers is not an object"},
        {"[\"" SECRET "\"]", "top level is not an object"},
    };
    size_t i;
    /* the client is running: asked to close it, and the file is not even read */
    memset(&R, 0, sizeof R);
    fresh(ORIGINAL);
    S.running = true;
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_REFUSED);
    CHECK(strcmp(S.calls, "running") == 0 && said("Antigravity is running") && said("close it first"));

    for (i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        fresh(ORIGINAL);
        S.kind = kinds[i].kind;
        CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_REFUSED);
        /* nothing after the read; the reason; the steps to do it by hand, with this program's path */
        CHECK(strcmp(S.calls, "running read") == 0 && said(kinds[i].why) && said("nothing was changed") &&
              said("To add it by hand in Antigravity") && said(EXE) && said("--stdio") && !ENTRY->present);
    }
    for (i = 0; i < sizeof texts / sizeof texts[0]; i++) {
        fresh(texts[i].file);
        CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_REFUSED);
        CHECK(strcmp(S.calls, "running read") == 0 && said(texts[i].why) && said("To add it by hand") &&
              file_is(texts[i].file) && !ENTRY->present);
        check_no_secret();
    }
    /* an entry of our name that this program did not write: left alone */
    fresh("{\"mcpServers\": {\"winperf\": {\"command\": \"D:\\\\dev\\\\" SECRET ".exe\", \"args\": [\"--stdio\"]}}}");
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_REFUSED);
    CHECK(strcmp(S.calls, "running read") == 0 && said("this program did not write it") && !ENTRY->present);
    check_no_secret();
    /* one that starts this very program, with no record: left, and said not to be ours */
    fresh(WITH_OURS);
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_DONE);
    CHECK(strcmp(S.calls, "running read") == 0 && said("no record of writing it") && !ENTRY->present && file_is(WITH_OURS));
}

/* ---- unregister ----------------------------------------------------------------------------- */

static void registered(void)
{
    memset(&R, 0, sizeof R);
    fresh(ORIGINAL);
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE, &MEM) == REG_DONE);
    S.calls[0] = '\0';
    S.said[0] = '\0';
    S.saves = 0;
}

/* ---- which copy is named, and moving an entry to the other copy (batch 2, decision 2) -------- */

#define WITH_USER_COPY "{\n  \"mcpServers\": {\n    \"files\": {\"command\": \"npx\", \"env\": {\"API_KEY\": \"" SECRET "\"}},\n    " \
                       "\"winperf\": {\"command\": \"" EXE2_J "\", \"args\": [\"--stdio\"]}\n  }\n}\n"

static void test_target(void)
{
    static const char build[] = "D:\\src\\winperf-mcp\\build\\release\\winperf-mcp.exe";
    reg_places p;
    const char *path = build; /* the copy running the command: never what is chosen */
    unsigned bits;

    /* 1: the service is installed: its file in Program Files */
    memset(&p, 0, sizeof p);
    p.service_path = EXE;
    p.user_path = EXE2;
    p.service = p.service_same = true;
    p.user = p.user_same = true; /* a user copy left over does not win */
    CHECK(reg_target_pick(&p, &path) == REG_TARGET_OK && strcmp(path, EXE) == 0);
    /* 2: no service: the user's copy */
    p.service = p.service_same = false;
    CHECK(reg_target_pick(&p, &path) == REG_TARGET_OK && strcmp(path, EXE2) == 0);
    /* 3: neither: not installed */
    p.user = p.user_same = false;
    CHECK(reg_target_pick(&p, &path) == REG_TARGET_NOT_INSTALLED && path == NULL);
    /* the copies differ: refused, whichever copy would have been chosen */
    p.service = true;
    p.user = p.user_same = true; /* the user copy is this build, but the service's file is what the apps run */
    CHECK(reg_target_pick(&p, &path) == REG_TARGET_DIFFERS && strcmp(path, EXE) == 0);
    p.service = false;
    p.user_same = false;
    CHECK(reg_target_pick(&p, &path) == REG_TARGET_DIFFERS && strcmp(path, EXE2) == 0);
    /* a service registered as some other program: refused, and its registration is what is named */
    memset(&p, 0, sizeof p);
    p.service_path = EXE;
    p.user_path = EXE2;
    p.service_elsewhere = true;
    p.service_registered = "\"D:\\other\\winperf-mcp.exe\" --service";
    p.user = p.user_same = true; /* even with a good user copy: this program does not know which copy the apps should run */
    CHECK(reg_target_pick(&p, &path) == REG_TARGET_SERVICE_ELSEWHERE && strstr(path, "D:\\other") != NULL);
    p.service_elsewhere = false;
    /* every combination: what is chosen is an install place or nothing, never the build folder's
     * exe, and it is accepted only when it is byte for byte the running copy */
    for (bits = 0; bits < 16u; bits++) {
        reg_target t;
        p.service = (bits & 1u) != 0;
        p.service_same = (bits & 2u) != 0;
        p.user = (bits & 4u) != 0;
        p.user_same = (bits & 8u) != 0;
        path = build;
        t = reg_target_pick(&p, &path);
        CHECK(path == NULL || path == p.service_path || path == p.user_path);
        CHECK((t == REG_TARGET_NOT_INSTALLED) == (path == NULL));
        if (t == REG_TARGET_OK) CHECK(path == p.service_path ? p.service && p.service_same : p.user && p.user_same);
    }
}

static void test_move(void)
{
    char first_backup[REG_PATH_MAX];
    /* registered for the service's copy; the service is removed; registering again names the
     * user's copy, in one write, and nothing else in the file moves */
    registered();
    (void)snprintf(first_backup, sizeof first_backup, "%s", ENTRY->backup);
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE2, &MEM) == REG_DONE);
    /* the same steps as a first registration, and then the earlier backup is taken away */
    CHECK(strcmp(S.calls, "running read save backup write_temp running commit verify drop_backup save") == 0);
    CHECK(file_is(WITH_USER_COPY) && !S.temp_exists);
    CHECK(ENTRY->present && strcmp(ENTRY->command, EXE2) == 0 && strcmp(ENTRY->file, CFG_PATH) == 0);
    CHECK(S.backups == 1 && strcmp(ENTRY->backup, first_backup) != 0); /* the earlier backup is replaced by this one */
    /* said before it was done: what changes, where, and the path the entry will name */
    CHECK(said("will change which copy of the program the entry winperf starts, and nothing else, in") && said("Options added to the entry stay as they are") && said(CFG_PATH) &&
          said("instead of the one it names now") && said(EXE2) && said("--unregister-client antigravity") &&
          said("now starts the installed copy"));
    check_no_secret();
    /* and the undo still gives the original back, byte for byte */
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE);
    CHECK(file_is(ORIGINAL) && !ENTRY->present && S.backups == 0);

    /* D22: options the person added since do not make the entry someone else's. Moving it
     * replaces the command's text and nothing else: the options, a client's key and the
     * spelling of everything around stay, byte for byte */
    registered();
    fresh("{\n  \"mcpServers\": {\n    \"winperf\": {\"disabled\": false, \"args\": [\"--stdio\", \"--enable-ping\", \"--ping-public\", \"" SECRET "\"],\n"
          "      \"command\" :  \"c:/program files/WINPERF-MCP/winperf-mcp.exe\"}\n  }\n}\n");
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE2, &MEM) == REG_DONE);
    CHECK(strncmp(S.calls, "running read save backup write_temp running commit verify", 57) == 0); /* one write, as any edit */
    CHECK(file_is("{\n  \"mcpServers\": {\n    \"winperf\": {\"disabled\": false, \"args\": [\"--stdio\", \"--enable-ping\", \"--ping-public\", \"" SECRET "\"],\n"
                  "      \"command\" :  \"" EXE2_J "\"}\n  }\n}\n"));
    CHECK(strcmp(ENTRY->command, EXE2) == 0 && said("now starts the installed copy"));
    check_no_secret(); /* what the person added is never printed */
    /* and that entry is still this program's to remove, whole, saying it held more */
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE);
    CHECK(file_is("{\n  \"mcpServers\": {\n    \n  }\n}\n") && !ENTRY->present && said("with the options added to it since") &&
          said("the entry is removed, with the options added to it, and this program's backups"));
    check_no_secret();

    /* an entry whose command no longer names this program's copy (a wrapper) is the person's: left, and said */
    registered();
    fresh("{\n  \"mcpServers\": {\n    \"winperf\": {\"command\": \"cmd.exe\", \"args\": [\"/c\", \"" EXE_J "\", \"--stdio\"]}\n  }\n}\n");
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE2, &MEM) == REG_REFUSED);
    CHECK(strcmp(S.calls, "running read") == 0 && said("this program did not write it") && said(EXE2) && !S.temp_exists);
    CHECK(strcmp(ENTRY->command, EXE) == 0); /* the record is as it was */

    /* an entry for another copy with no record: someone else's, left */
    memset(&R, 0, sizeof R);
    fresh(WITH_OURS);
    CHECK(reg_register(&OPS, ANTI, ENTRY, EXE2, &MEM) == REG_REFUSED);
    CHECK(strcmp(S.calls, "running read") == 0 && file_is(WITH_OURS) && !ENTRY->present);

    /* a failure at each step of a move, for an entry with the person's options in it, leaves
     * the file byte for byte and the record as they were; the app starting midway does too */
    {
        static const char *const EDITED = "{\"mcpServers\": {\"winperf\": {\"command\": \"" EXE_J "\", \"args\": [\"--stdio\", "
                                          "\"--enable-ping\"], \"env\": {\"K\": \"" SECRET "\"}}}}";
        static const char *const steps[] = {"save", "backup", "write_temp", "commit"};
        size_t k;
        for (k = 0; k <= sizeof steps / sizeof steps[0]; k++) {
            registered();
            fresh(EDITED);
            if (k < sizeof steps / sizeof steps[0]) S.fail_at = steps[k]; else S.running_after = 1;
            CHECK(reg_register(&OPS, ANTI, ENTRY, EXE2, &MEM) != REG_DONE);
            CHECK(file_is(EDITED) && !S.temp_exists && ENTRY->present && strcmp(ENTRY->command, EXE) == 0);
            CHECK(!said("now starts the installed copy"));
            check_no_secret();
        }
        /* the read back fails after the rename: said, the backup of the original kept */
        registered();
        fresh(EDITED);
        S.fail_at = "verify";
        CHECK(reg_register(&OPS, ANTI, ENTRY, EXE2, &MEM) == REG_FAILED && said("The backup of the original is kept"));
        check_no_secret();
    }

    /* --verify-install's view of one registration */
    registered();
    CHECK(reg_entry_state(&OPS, ENTRY, EXE, &MEM, &MORE) == REG_STATE_OK);
    CHECK(reg_entry_state(&OPS, ENTRY, EXE2, &MEM, &MORE) == REG_STATE_OTHER_COPY);
    CHECK(!MORE);
    fresh("{\n  \"mcpServers\": {\n    \"winperf\": {\"command\": \"" EXE_J "\", \"args\": [\"--stdio\", \"--no-service\"]}\n  }\n}\n");
    CHECK(reg_entry_state(&OPS, ENTRY, EXE, &MEM, &MORE) == REG_STATE_OK && MORE); /* D22: still ours, with options added */
    CHECK(reg_entry_state(&OPS, ENTRY, EXE2, &MEM, &MORE) == REG_STATE_OTHER_COPY && MORE);
    reg_describe(&OPS, ANTI, ENTRY, EXE, &MEM);
    CHECK(said("registered by this program, with options added since") && !said("--no-service"));
    fresh("{\n  \"mcpServers\": {\n    \"winperf\": {\"command\": \"C:\\\\PROGRA~1\\\\winperf-mcp\\\\WINPER~1.EXE\", \"args\": [\"--stdio\"]}\n  }\n}\n");
    CHECK(reg_entry_state(&OPS, ENTRY, EXE, &MEM, &MORE) == REG_STATE_CHANGED && !MORE); /* a short name: not resolved, kept */
    fresh(ORIGINAL);
    CHECK(reg_entry_state(&OPS, ENTRY, EXE, &MEM, &MORE) == REG_STATE_GONE);
    fresh("// a comment\n{}");
    CHECK(reg_entry_state(&OPS, ENTRY, EXE, &MEM, &MORE) == REG_STATE_UNREADABLE);
    fresh(ORIGINAL);
    S.kind = REG_FILE_ABSENT;
    CHECK(reg_entry_state(&OPS, ENTRY, EXE, &MEM, &MORE) == REG_STATE_GONE);
    S.kind = REG_FILE_LINK;
    CHECK(reg_entry_state(&OPS, ENTRY, EXE, &MEM, &MORE) == REG_STATE_UNREADABLE);
    CHECK(!S.temp_exists && S.backups <= 1); /* reading only: nothing was written */

    /* --list-clients: an entry of ours that names the other copy says so */
    registered();
    reg_describe(&OPS, ANTI, ENTRY, EXE2, &MEM);
    CHECK(said("registered by this program, for another copy of it") && said("--register-client"));
}

static void test_unregister(void)
{
    registered();
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE);
    CHECK(strcmp(S.calls, "running read backup write_temp running commit verify drop_backup drop_backup save") == 0);
    /* the file is byte for byte what it was before the registration, and nothing of ours is left */
    CHECK(file_is(ORIGINAL) && !S.temp_exists && S.backups == 0 && !ENTRY->present);
    CHECK(said("will remove the entry winperf") && said("the entry and this program's backups are removed"));
    check_no_secret();

    /* no record: nothing is read, nothing removed, even if such an entry is there */
    memset(&R, 0, sizeof R);
    fresh(WITH_OURS);
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE);
    CHECK(S.calls[0] == '\0' && file_is(WITH_OURS) && said("no record of registering itself"));

    /* D22: the person added an option to our entry: it is still ours and goes whole, and that is said */
    registered();
    fresh("{\"mcpServers\": {\"winperf\": {\"command\": \"" EXE_J "\", \"args\": [\"--stdio\", \"--enable-ping\"]}}}");
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE);
    CHECK(file_is("{\"mcpServers\": {}}") && !ENTRY->present && said("the entry is removed, with the options added to it") &&
          !said("--enable-ping"));
    /* the entry's command no longer names this program's copy: it is left, the record forgets it, the backup goes */
    registered();
    fresh("{\"mcpServers\": {\"winperf\": {\"command\": \"D:\\\\tools\\\\wrap.cmd\", \"args\": [\"--stdio\"]}}}");
    S.backups = 1;
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE);
    CHECK(strcmp(S.calls, "running read drop_backup save") == 0 && said("no longer starts this program's installed copy") &&
          !ENTRY->present && S.backups == 0 && S.file_len > 0 && strstr(S.file, "wrap.cmd") != NULL);

    /* the entry, or the whole file, is gone already */
    registered();
    fresh(ORIGINAL);
    S.backups = 1;
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE && said("no longer in the file") && !ENTRY->present);
    registered();
    S.kind = REG_FILE_ABSENT;
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_DONE && said("is gone") && !ENTRY->present);

    /* running, or a file that cannot be trusted: nothing changes and the record is kept */
    registered();
    S.running = true;
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_REFUSED && strcmp(S.calls, "running") == 0 && ENTRY->present);
    registered();
    S.kind = REG_FILE_LINK;
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_REFUSED && ENTRY->present && file_is(WITH_OURS));
}

static void test_unregister_failures(void)
{
    static const char *const steps[] = {"backup", "write_temp", "commit"};
    size_t i;
    for (i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        registered();
        S.fail_at = steps[i];
        CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_FAILED);
        /* our entry is still there, untouched; the register-time backup too; the record is kept */
        CHECK(file_is(WITH_OURS) && !S.temp_exists && S.backups == 1 && ENTRY->present && S.saves == 0);
        check_no_secret();
    }
    registered();
    S.running_after = 1;
    CHECK(reg_unregister(&OPS, ANTI, ENTRY, &MEM) == REG_REFUSED && file_is(WITH_OURS) && S.backups == 1 && ENTRY->present);
}

/* ---- the list, the record, the clients ------------------------------------------------------- */

static void test_describe(void)
{
    registered();
    reg_describe(&OPS, ANTI, ENTRY, EXE, &MEM);
    CHECK(said("antigravity") && said("registered by this program") && said(CFG_PATH));
    check_no_secret();
    memset(&R, 0, sizeof R);
    fresh(ORIGINAL);
    reg_describe(&OPS, ANTI, ENTRY, EXE, &MEM);
    CHECK(said("not registered"));
    fresh("{\"mcpServers\": {\"winperf\": {\"command\": \"D:\\\\dev\\\\x.exe\"}}}");
    S.running = true;
    reg_describe(&OPS, ANTI, ENTRY, EXE, &MEM);
    CHECK(said("does not start this program's installed copy") && said("Antigravity is running"));
    fresh("{\"mcpServers\": []}");
    reg_describe(&OPS, ANTI, ENTRY, EXE, &MEM);
    CHECK(said("mcpServers is not an object"));
    fresh(ORIGINAL);
    S.kind = REG_FILE_ABSENT;
    reg_describe(&OPS, ANTI, ENTRY, EXE, &MEM);
    CHECK(said("was not found"));
}

static bool reads(const char *text)
{
    reg_record r;
    return reg_record_read(text, strlen(text), &r);
}

static void test_record(void)
{
    static char text[REG_RECORD_MAX];
    reg_record a, b;
    size_t n;
    memset(&a, 0, sizeof a);
    n = reg_record_write(&a, text, sizeof text);
    CHECK(n > 0 && reg_record_read(text, n, &b) && !b.e[0].present && !b.e[1].present);
    a.e[REG_CLAUDE_DESKTOP].present = true;
    a.e[REG_CLAUDE_DESKTOP].created_servers = true;
    (void)snprintf(a.e[REG_CLAUDE_DESKTOP].file, REG_PATH_MAX, "C:\\Users\\alice\\AppData\\Local\\Claude-Data\\x \"y\"\\c.json");
    (void)snprintf(a.e[REG_CLAUDE_DESKTOP].command, CFG_COMMAND_MAX, EXE);
    a.e[REG_ANTIGRAVITY].present = true;
    (void)snprintf(a.e[REG_ANTIGRAVITY].file, REG_PATH_MAX, CFG_PATH);
    (void)snprintf(a.e[REG_ANTIGRAVITY].command, CFG_COMMAND_MAX, "C:\\\xC3\xBC\\w.exe");
    (void)snprintf(a.e[REG_ANTIGRAVITY].backup, REG_PATH_MAX, CFG_PATH ".winperf-backup-20261207T120000Z");
    n = reg_record_write(&a, text, sizeof text);
    CHECK(n > 0 && reg_record_read(text, n, &b) && memcmp(&a, &b, sizeof a) == 0); /* written and read back the same */
    CHECK(reg_record_write(&a, text, 40) == 0);                                     /* no room: nothing */
    CHECK(reg_record_read("", 0, &b) && reg_record_read(" \r\n", 3, &b));           /* no record yet */
    /* anything this program would not have written is refused, never guessed at */
    CHECK(!reads("{}") && !reads("[1]") && !reads("{\"version\": 2, \"clients\": {}}") && !reads("not json"));
    CHECK(reads("{\"version\": 1, \"clients\": {}}"));
    CHECK(!reads("{\"version\": 1, \"clients\": {\"antigravity\": {\"file\": 7}}}"));
    CHECK(!reads("{\"version\": 1, \"clients\": {\"antigravity\": {\"file\": \"f\", \"command\": \"\", \"created_servers\": false, "
                 "\"backup\": \"\"}}}"));
}

/* The same owner and access rules, whatever Windows did with the inheritance flags. */
static void test_sddl(void)
{
#define OWNER "O:S-1-5-21-1111111111-2222222222-3333333333-1001"
    CHECK(reg_sddl_same(OWNER "D:AI(A;ID;FA;;;SY)(A;ID;FA;;;BA)", OWNER "D:AI(A;ID;FA;;;SY)(A;ID;FA;;;BA)"));
    CHECK(reg_sddl_same(OWNER "D:(A;ID;FA;;;SY)(A;ID;FA;;;BA)", OWNER "D:AI(A;ID;FA;;;SY)(A;ID;FA;;;BA)"));
    CHECK(reg_sddl_same(OWNER "D:PAI(A;;FA;;;SY)", OWNER "D:P(A;;FA;;;SY)") && reg_sddl_same(OWNER "D:ARAI(A;;FA;;;SY)", OWNER "D:(A;;FA;;;SY)"));
    CHECK(!reg_sddl_same(OWNER "D:P(A;;FA;;;SY)", OWNER "D:(A;;FA;;;SY)"));                       /* inheritance blocked or not */
    CHECK(!reg_sddl_same(OWNER "D:AI(A;ID;FA;;;SY)", OWNER "D:AI(A;ID;FA;;;SY)(A;;FR;;;WD)"));     /* one rule more */
    CHECK(!reg_sddl_same(OWNER "D:AI(A;ID;FA;;;SY)", OWNER "D:AI(A;ID;FR;;;SY)"));                 /* other rights */
    CHECK(!reg_sddl_same(OWNER "D:AI(A;ID;FA;;;SY)", "O:BAD:AI(A;ID;FA;;;SY)"));                   /* another owner */
    CHECK(!reg_sddl_same(OWNER "D:AI(A;ID;FA;;;SY)", OWNER "D:AI(A;;FA;;;SY)"));                   /* inherited or set on the file */
    CHECK(!reg_sddl_same("", "") && !reg_sddl_same(NULL, OWNER));
    /* "AI" inside a rule is not a flag: an account named by the letters AI stays */
    CHECK(!reg_sddl_same(OWNER "D:(A;;FA;;;AI)", OWNER "D:(A;;FA;;;)"));
#undef OWNER
}

static void test_clients(void)
{
    const reg_client *c = reg_client_of(REG_CLAUDE_DESKTOP);
    CHECK(reg_client_named("claude-desktop") == REG_CLAUDE_DESKTOP && reg_client_named("antigravity") == REG_ANTIGRAVITY);
    CHECK(reg_client_named("chatgpt") == REG_CLIENT_COUNT && reg_client_named("") == REG_CLIENT_COUNT &&
          reg_client_named(NULL) == REG_CLIENT_COUNT && reg_client_of(REG_CLIENT_COUNT) == NULL);
    CHECK(reg_client_is_process(c, "claude.exe") && reg_client_is_process(c, "Claude.EXE") && reg_client_is_process(c, "claude"));
    CHECK(!reg_client_is_process(c, "claude-helper.exe") && !reg_client_is_process(c, "claud") &&
          !reg_client_is_process(c, "xclaude.exe") && !reg_client_is_process(c, ""));
    CHECK(reg_client_is_process(ANTI, "Antigravity.exe") && !reg_client_is_process(ANTI, "claude.exe"));
}

int main(void)
{
    test_register();
    test_empty_file();
    test_register_failures();
    test_register_refusals();
    test_unregister();
    test_target();
    test_move();
    test_unregister_failures();
    test_describe();
    test_record();
    test_clients();
    test_sddl();
    return CHECK_DONE();
}
