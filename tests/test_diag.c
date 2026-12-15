/*
 * test_diag.c - the diagnostics file's text (src/setup/diag.h; Phase 13, decision 9 and the
 * design reviewer's conditions of 2026-12-08).
 *
 * The file is the one output meant to be posted in public. So this test plants one of each
 * kind of personal detail in everything the writer reads (the facts, a tool's answer and error,
 * the registration record, both logs) and then searches the whole file for each of them. All
 * the names here are invented: PC FAKEPC, people alice and bob, example.com.
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "setup/diag.h"
#include "support/check.h"

#define ACCOUNT "alice"
#define PC "FAKEPC"
#define PROFILE "C:\\Users\\alice"
#define PROFILE_J "C:\\\\Users\\\\alice" /* inside JSON text: each backslash doubled */
#define SID "S-1-5-21-1111111111-2222222222-3333333333-1001"
#define EMAIL "bob@example.com"
#define IP "203.0.113.77"
#define SECRET "sk-made-up-SECRET-123"
#define PROGRAM "discord.exe"

/* The service's ten-minute line, with the heap address versions before this one wrote. */
#define BUDGET(pct)                                                                                              \
    "2026-12-08T09:00:02.800Z 900 INFO  history budget: " pct " % of one core by cycles over 600 s (600 system "  \
    "readings, 30 snapshots, 0 failed), whole process 0.0833 % by GetProcessTimes; since start (52800 s): "      \
    "0.0929 % by cycles, whole process 0.1008 %; process interval 20 s, predicted 0.0845 % (process events "     \
    "0.0022 % of it); events dropped 0, ring rows overwritten 90093; private bytes 10780672; heaps 4 of 4 "       \
    "read: allocated 7498812, committed 9302016 (default heap 7486839 / 9252864; largest other 0x1cf1fb00000 "    \
    "11685 / 36864); outside heaps 1478656; growth -7 KiB an hour over 80 quiet readings in 1 runs\n"

static const diag_names NAMES = {{{PC, "fakepc", "fakepc.corp.example.net"}}, {ACCOUNT, "alice", "", "", "", ""}};

static char BUF[DIAG_CAP + 16];
static arena A;

/* Is `what` in text[0..len), in any letter case? */
static bool holds(const char *text, size_t len, const char *what)
{
    size_t n = strlen(what), i, k;
    for (i = 0; i + n <= len; i++) {
        for (k = 0; k < n; k++) {
            char a = text[i + k], b = what[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
        }
        if (k == n) return true;
    }
    return false;
}

/* A tool's answer, from JSON text, as the mutable value a tool hands back. */
static yyjson_mut_val *answer(const char *json)
{
    yyjson_alc alc = json_arena_allocator(&A);
    yyjson_doc *doc = yyjson_read_opts((char *)json, strlen(json), YYJSON_READ_NOFLAG, &alc, NULL);
    yyjson_mut_doc *m = yyjson_mut_doc_new(&alc);
    return doc != NULL && m != NULL ? yyjson_val_mut_copy(m, yyjson_doc_get_root(doc)) : NULL;
}

static void masks_alone(void)
{
    char s[200];
    size_t n;

    (void)snprintf(s, sizeof s, "Alice and ALICE's file, malice, alice2, (alice) alice");
    n = diag_mask_words(s, strlen(s), &NAMES);
    s[n] = '\0';
    CHECK(strcmp(s, "* and *'s file, malice, alice2, (*) *") == 0);

    (void)snprintf(s, sizeof s, "on fakepc.corp.example.net and FakePC; notfakepc");
    n = diag_mask_words(s, strlen(s), &NAMES);
    s[n] = '\0';
    CHECK(!holds(s, n, "fakepc.") && !holds(s, n, " fakepc") && holds(s, n, "notfakepc"));

    (void)snprintf(s, sizeof s, "from 203.0.113.77 to 10.0.0.1:443, 1.1.1.1.");
    n = diag_mask_ipv4(s, strlen(s));
    s[n] = '\0';
    CHECK(strcmp(s, "from *.*.*.* to *.*.*.*:443, *.*.*.*.") == 0);

    /* not addresses: a part over 255, three parts, a longer number */
    (void)snprintf(s, sizeof s, "10.0.26100.2314 0.13.0 1234.1.1.1 1.1.1.1234 256.1.1.1");
    n = diag_mask_ipv4(s, strlen(s));
    s[n] = '\0';
    CHECK(strcmp(s, "10.0.26100.2314 0.13.0 1234.1.1.1 1.1.1.1234 256.1.1.1") == 0);
    /* an address with a port written after a dot, and one after a dot: still masked */
    (void)snprintf(s, sizeof s, "10.0.0.5.3389 x.192.168.1.20");
    n = diag_mask_ipv4(s, strlen(s));
    s[n] = '\0';
    CHECK(strcmp(s, "*.*.*.*.3389 x.*.*.*.*") == 0);

    { /* a word that only stands alone once an address beside it is masked (found by the fuzz) */
        diag_out d;
        size_t len;
        diag_begin(&d, BUF, sizeof BUF, &NAMES);
        diag_add(&d, 0, "x alice10.0.0.1 y");
        diag_add(&d, DIAG_KEEP_DOTTED, "driver 32.0.15.76");
        len = diag_end(&d);
        BUF[len] = '\0';
        CHECK(strstr(BUF, "\nx **.*.*.* y\n") != NULL);
        CHECK(strstr(BUF, "\ndriver 32.0.15.76\n") != NULL);
    }

    /* a 64-bit address does not survive, in either letter case or with leading zeros */
    (void)snprintf(s, sizeof s, "heap 0x1cf1fb00000, image 0x00007FF6A1B20000, 0X7ffe12345678, 0x123456789");
    n = diag_mask_pointers(s, strlen(s));
    s[n] = '\0';
    CHECK(strcmp(s, "heap 0x*, image 0x*, 0X*, 0x*") == 0);
    /* eight hex digits do: an HRESULT, an NTSTATUS, an access mask; and shorter numbers */
    (void)snprintf(s, sizeof s, "HRESULT 0x80070005, NTSTATUS 0xC0000005, rights 0x0012008B, keyword 0x10, 1cf1fb00000");
    n = diag_mask_pointers(s, strlen(s));
    s[n] = '\0';
    CHECK(strcmp(s, "HRESULT 0x80070005, NTSTATUS 0xC0000005, rights 0x0012008B, keyword 0x10, 1cf1fb00000") == 0);
    CHECK_EQ_INT(diag_mask_pointers(s, 0), 0);

    CHECK_EQ_INT(diag_mask_words(s, 0, &NAMES), 0);
    CHECK_EQ_INT(diag_mask_ipv4(s, 0), 0);
}

/* Writes a whole file from planted inputs into BUF[0..cap). Returns its length. */
static size_t planted_file(size_t cap)
{
    static const char frontend_log[] =
        "ial line that started before the tail\n"
        "2026-12-08T10:00:00.000Z 4242 INFO  winperf-mcp 0.13.0 starting, pid 4242, not elevated, stdio mode\n"
        "2026-12-08T10:00:01.000Z 4242 INFO  tools/call find_processes {\"name\":\"" SECRET "\"}\r\n"
        "2026-12-08T10:00:02.000Z 4242 INFO  tools/call server_info\n"
        /* kinds that are shown whole: whatever their %s holds goes through the masks */
        "2026-12-08T10:00:03.000Z 4242 ERROR internal error reply: no memory for " PC "\\" ACCOUNT " at " IP " (" EMAIL ")\n"
        "2026-12-08T10:00:04.000Z 4242 ERROR collector events failed: " PROFILE "\\AppData\\Local\\x could not be opened\n"
        "2026-12-08T10:00:05.000Z 4242 INFO  legacy initialize from " ACCOUNT " " PC ": requested 2025-06-18, answered 2025-06-18\n"
        /* text from the caller: dropped, and what the program wrote after it kept */
        "2026-12-08T10:00:06.000Z 4242 INFO  error reply code=-32602 method=tools/call: Unknown tool: " SECRET "\n"
        "2026-12-08T10:00:07.000Z 4242 DEBUG request method=" SECRET " era=" SECRET " era=legacy\n"
        "2026-12-08T10:00:08.000Z 4242 DEBUG ignoring notification notifications/" SECRET "\n"
        /* 0.14.1: the debug line with a call's lists written out: shown, the caller's text dropped */
        "2026-12-08T10:00:08.500Z 4242 DEBUG call arguments of recent_events: providers=[\"" SECRET "\"]\n"
        /* not a message this program writes, and a line with no level: not shown */
        "2026-12-08T10:00:09.000Z 4242 INFO  something new that names " PROGRAM " and " SECRET "\n"
        "tools/call find_processes " SECRET " without a time or a level\n"
        "2026-12-08T10:00:10.000Z 4242 WARN  service: absent; calls run in this process";
    static const char service_log[] =
        /* a line as a version before 0.12.1 wrote it: full SIDs */
        "2026-11-20T09:00:00.000Z 900 INFO  pipe: access for SYSTEM, this service (S-1-5-80-1-2-3-4-5) and " SID
        " only (user rights 0x0012008B)\n"
        "2026-12-08T09:00:01.000Z 900 INFO  pipe: call 7 process_detail {\"pid\":1,\"x\":\"" SECRET " on connection 9: 1 ms\"} on connection 3: 12 ms\n"
        "2026-12-08T09:00:02.000Z 900 WARN  process events: a stop arrived before its start (pid 77 " PROGRAM "; 1 since start); the two were joined\n"
        "2026-12-08T09:00:02.500Z 900 INFO  process events: the start of pid 78 " PROGRAM " arrived from the session after the check: late, not lost\n"
        "2026-12-08T09:00:02.700Z 900 INFO  process events: disabled (ProcessEvents is not 1); history uses process snapshots\n"
        BUDGET("0.0111") BUDGET("0.0222") BUDGET("0.0333") BUDGET("0.0444")
        "2026-12-08T09:00:03.000Z 900 INFO  service stopped\n";
    static reg_record record;
    diag_out d;
    yyjson_mut_val *info, *good, *bad;

    arena_free(&A);
    arena_init(&A, 4u * 1024u * 1024u);
    info = answer("{\"server\":{\"name\":\"winperf-mcp\",\"version\":\"0.13.0\",\"build_id\":\"aaaa1111bbbb2222\",\"build\":\"release\","
                  "\"compiler\":\"MSVC 195237029\",\"asan\":false,\"arch\":\"x64\",\"extra\":\"" SECRET "\"},"
                  "\"process\":{\"pid\":4242,\"elevated\":false,\"mode\":\"stdio\"},"
                  "\"tools\":[\"" SECRET "\"],"
                  "\"service\":{\"state\":\"running\",\"pid\":900,\"version\":\"0.13.0\",\"build_id\":\"aaaa1111bbbb2222\",\"win_error\":0,\"token_write_restricted\":true,"
                  "\"process_events\":{\"state\":\"running\",\"session\":\"winperf-mcp-procevents\",\"failed_step\":null,\"win_error\":0}}}");
    good = answer("{\"tool\":\"process_detail\",\"via_service\":true,\"truncated\":false,\"cost_ms\":3,"
                  "\"degraded\":[{\"fields\":[\"a\",\"b\"],\"reason\":\"image path " PROFILE_J "\\\\file.bin unreadable for " PC "\\\\" ACCOUNT
                  " (" SID "), mail " EMAIL ", peer " IP "\"}],"
                  "\"data\":{\"name\":\"" PROGRAM "\",\"command_line\":\"app.exe --token " SECRET "\",\"user\":\"" ACCOUNT "\"}}");
    bad = NULL;
    memset(&record, 0, sizeof record);
    record.e[REG_ANTIGRAVITY].present = true;
    (void)snprintf(record.e[REG_ANTIGRAVITY].file, sizeof record.e[0].file, "%s", PROFILE "\\.gemini\\config\\mcp_config.json");
    (void)snprintf(record.e[REG_ANTIGRAVITY].command, sizeof record.e[0].command, "%s", "C:\\x\\winperf-mcp.exe --key " SECRET);
    (void)snprintf(record.e[REG_ANTIGRAVITY].backup, sizeof record.e[0].backup, "%s",
                   PROFILE "\\.gemini\\config\\mcp_config.json.winperf-backup-20261208T100000Z");

    diag_begin(&d, BUF, cap, &NAMES);
    diag_server_facts(&d, info);
    diag_add(&d, 0, "");
    diag_add(&d, 0, "This PC");
    diag_addf(&d, DIAG_KEEP_DOTTED, "  Windows build %s, edition %s", "26100.2314", "Core");
    diag_addf(&d, 0, "  CPU: %s", "Example CPU 9000 of " ACCOUNT "@" PC " <" EMAIL ">");
    diag_addf(&d, 0, "  GPU 1: %s", "Example GPU (" PC ") " IP);
    diag_addf(&d, DIAG_KEEP_DOTTED, "  GPU driver %s", "32.0.15.76");
    diag_add(&d, 0, "");
    diag_add(&d, 0, "Tools");
    diag_tool(&d, "process_detail", true, false, NULL, good, 1034);
    diag_tool(&d, "find_processes", true, true, "no process named " ACCOUNT " for " PC "\\" ACCOUNT " at " IP, bad, 5);
    diag_tool(&d, "history", false, false, "out of memory", NULL, 0);
    diag_clients(&d, &record);
    diag_log_tail(&d, "This program's own log (last lines)", frontend_log, sizeof frontend_log - 1, false);
    diag_log_tail(&d, "The service's log (last lines)", service_log, sizeof service_log - 1, true);
    return diag_end(&d);
}

static void nothing_personal(void)
{
    size_t n = planted_file(sizeof BUF);
    static const char *const planted[] = {
        ACCOUNT, PC, "Users\\alice", "1111111111", "2222222222", "3333333333", EMAIL, "example.com", IP, "203.0.113", SECRET,
        "SECRET", PROGRAM, "discord", "mcp_config", ".gemini", "winperf-backup", "--key", "--token", "command_line", "app.exe",
    };
    size_t i;
    BUF[n] = '\0';
    for (i = 0; i < sizeof planted / sizeof planted[0]; i++) {
        if (holds(BUF, n, planted[i])) (void)fprintf(stderr, "the file holds \"%s\"\n", planted[i]);
        CHECK(!holds(BUF, n, planted[i]));
    }

    /* what it must hold */
    CHECK(strncmp(BUF, DIAG_FIRST_LINE "\n", sizeof DIAG_FIRST_LINE) == 0);
    CHECK(strstr(DIAG_FIRST_LINE, "Read it before you attach it") != NULL);
    CHECK(strstr(BUF, "version 0.13.0, build id aaaa1111bbbb2222, release build") != NULL);
    CHECK(strstr(BUF, "the same build as this program") != NULL && strstr(BUF, "NOT the same") == NULL);
    CHECK(strstr(BUF, "state: running") != NULL && strstr(BUF, "process events: running") != NULL);
    CHECK(strstr(BUF, "token write-restricted: yes") != NULL); /* D14: the service's own finding is in the file */
    CHECK(strstr(BUF, "Windows build 26100.2314, edition Core") != NULL);
    CHECK(strstr(BUF, "GPU driver 32.0.15.76") != NULL); /* a version this program read is kept */
    CHECK(strstr(BUF, "process_detail: ran in 1034 ms, answered by the service, 1 degraded reason(s)") != NULL);
    CHECK(strstr(BUF, "(2 field(s))") != NULL);
    CHECK(strstr(BUF, "find_processes: failed after 5 ms: no process named *") != NULL);
    CHECK(strstr(BUF, "history: did not run: out of memory") != NULL);
    CHECK(strstr(BUF, "Antigravity: registered") != NULL && strstr(BUF, "Claude desktop: not registered by this program") != NULL);
    /* log lines by allow-list: the caller's text gone, the rest of the line kept */
    CHECK(strstr(BUF, "INFO  winperf-mcp 0.13.0 starting, pid 4242, not elevated, stdio mode\n") != NULL);
    CHECK(strstr(BUF, "tools/call find_processes (caller's text left out)\n") != NULL);
    CHECK(strstr(BUF, "tools/call server_info\n") != NULL);
    CHECK(strstr(BUF, "ERROR internal error reply: no memory for *\\* at *.*.*.* (*@*)\n") != NULL);
    CHECK(strstr(BUF, "ERROR collector events failed: C:\\Users\\*\\AppData\\Local\\x could not be opened\n") != NULL);
    CHECK(strstr(BUF, "legacy initialize from * *: requested 2025-06-18, answered 2025-06-18\n") != NULL);
    CHECK(strstr(BUF, "INFO  error reply code=-32602 (caller's text left out)\n") != NULL);
    CHECK(strstr(BUF, "DEBUG request (caller's text left out) era=legacy\n") != NULL);
    CHECK(strstr(BUF, "DEBUG ignoring notification (caller's text left out)\n") != NULL);
    CHECK(strstr(BUF, "WARN  service: absent; calls run in this process\n") != NULL);
    CHECK(strstr(BUF, "something new") == NULL && strstr(BUF, "without a time") == NULL);
    CHECK(strstr(BUF, "(11 line(s) shown. Left out: 0 older line(s); 0 earlier line(s) of a kind shown only twice; "
                      "0 line(s) that name a program; 2 line(s) of no listed kind)") != NULL);
    CHECK(strstr(BUF, "DEBUG call arguments of recent_events: (caller's text left out)\n") != NULL); /* 0.14.1 */
    CHECK(strstr(BUF, "ial line that started") == NULL); /* the tail's partial first line */
    CHECK(strstr(BUF, "pipe: call 7 process_detail (caller's text left out) on connection 3: 12 ms\n") != NULL);
    CHECK(strstr(BUF, "process events: disabled (ProcessEvents is not 1)") != NULL); /* names no program: shown */
    CHECK(strstr(BUF, "a stop arrived") == NULL && strstr(BUF, "the start of pid") == NULL);
    CHECK(strstr(BUF, "service stopped\n") != NULL);
    /* the ten-minute line: only the last two, and no pointer in them */
    CHECK(strstr(BUF, "history budget: 0.0111") == NULL && strstr(BUF, "history budget: 0.0222") == NULL);
    CHECK(strstr(BUF, "history budget: 0.0333") != NULL && strstr(BUF, "history budget: 0.0444") != NULL);
    CHECK(strstr(BUF, "largest other 0x* 11685 / 36864") != NULL && strstr(BUF, "1cf1fb") == NULL);
    CHECK(strstr(BUF, "(6 line(s) shown. Left out: 0 older line(s); 2 earlier line(s) of a kind shown only twice; "
                      "2 line(s) that name a program; 0 line(s) of no listed kind)") != NULL);
    /* the line from before 0.12.1: the SIDs are masked, the last number kept as everywhere else */
    CHECK(strstr(BUF, "pipe: access for SYSTEM, this service (") != NULL);
    CHECK(strstr(BUF, " and S-1-5-21-*-1001 only (user rights 0x0012008B)\n") != NULL); /* an access mask stays */
    CHECK(strstr(BUF, "[cut here") == NULL);
    CHECK(BUF[n - 1] == '\n');
}

static void different_build_and_absent_service(void)
{
    diag_out d;
    size_t n;
    arena_free(&A);
    arena_init(&A, 1024u * 1024u);
    diag_begin(&d, BUF, sizeof BUF, &NAMES);
    diag_server_facts(&d, answer("{\"server\":{\"version\":\"0.13.0\",\"build_id\":\"aaaa\"},\"process\":{\"elevated\":true},"
                                 "\"service\":{\"state\":\"version_mismatch\",\"version\":\"0.12.1\",\"build_id\":\"bbbb\",\"win_error\":0,"
                                 "\"process_events\":{\"state\":\"failed\",\"failed_step\":\"StartTraceW\",\"win_error\":5}}}"));
    diag_server_facts(&d, answer("{\"server\":{\"version\":\"0.13.0\",\"build_id\":\"aaaa\"},\"service\":{\"state\":\"absent\",\"win_error\":2}}"));
    diag_server_facts(&d, NULL);
    diag_clients(&d, NULL);
    diag_log_tail(&d, "empty log", "", 0, true);
    diag_log_tail(&d, "one partial line", "no newline here", 15, false);
    n = diag_end(&d);
    BUF[n] = '\0';
    CHECK(strstr(BUF, "NOT the same build as this program") != NULL);
    CHECK(strstr(BUF, "this command ran elevated") != NULL);
    CHECK(strstr(BUF, "process events failed at: StartTraceW (Windows error 5)") != NULL);
    CHECK(strstr(BUF, "state: absent") != NULL && strstr(BUF, "Windows error 2") != NULL);
    CHECK(strstr(BUF, "not reported (server_info gave no answer)") != NULL);
    CHECK(strstr(BUF, "record could not be read") != NULL);
    CHECK(strstr(BUF, "(no lines)") != NULL);
}

static void long_logs_and_lines(void)
{
    static char log[64 * 1024];
    char big[3000];
    diag_out d;
    size_t n = 0, len, i;
    for (i = 0; i < 500; i++) n += (size_t)snprintf(log + n, sizeof log - n, "2026-12-08T10:00:00.000Z 1 WARN  pipe: connection %u: bad_frame\n", (unsigned)i);
    diag_begin(&d, BUF, sizeof BUF, &NAMES);
    diag_log_tail(&d, "long", log, n, true);
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    big[DIAG_LINE_MAX - 1] = '\xC3'; /* a two-byte character across the cut */
    big[DIAG_LINE_MAX] = '\xA9';
    diag_add(&d, 0, big);
    diag_add(&d, 0, "two\nlines and a\ttab");
    len = diag_end(&d);
    BUF[len] = '\0';
    CHECK(strstr(BUF, "connection 499: bad_frame\n") != NULL && strstr(BUF, "connection 380: bad_frame\n") != NULL);
    CHECK(strstr(BUF, "connection 379: bad_frame\n") == NULL);
    CHECK(strstr(BUF, "(120 line(s) shown. Left out: 380 older line(s);") != NULL);
    CHECK(strstr(BUF, "two?lines and a?tab\n") != NULL);
    CHECK(!holds(BUF, len, "\xC3")); /* the character that did not fit whole is not half there */
    {
        const char *x = strstr(BUF, "xxxx");
        CHECK(x != NULL && strspn(x, "x") == DIAG_LINE_MAX - 1);
    }
}

/* The cap, at many sizes: never longer than the cap, always ends on a whole line, and says
 * that it was cut exactly when something was left out. */
static void the_cap(void)
{
    size_t full = planted_file(sizeof BUF), cap, n, first = sizeof DIAG_FIRST_LINE - 1;
    CHECK(full > first + 1500);
    for (cap = 0; cap <= full + DIAG_END_ROOM + 40; cap += (cap < 600 ? 37 : 211)) {
        memset(BUF, '#', sizeof BUF);
        n = planted_file(cap);
        CHECK(n <= cap);
        CHECK(cap >= sizeof BUF || BUF[cap] == '#'); /* nothing written past the room given */
        if (n == 0) {
            CHECK(cap < first + 1 + DIAG_END_ROOM);
            continue;
        }
        CHECK(BUF[n - 1] == '\n');
        CHECK(strncmp(BUF, DIAG_FIRST_LINE "\n", first + 1) == 0);
        BUF[n] = '\0';
        if (n < full) {
            const char *last = BUF + n - 1;
            while (last > BUF && last[-1] != '\n') last--;
            CHECK(strncmp(last, "[cut here: this file is limited to 256 KiB; ", 44) == 0);
            CHECK(strstr(last, "later line(s) were left out]\n") != NULL);
        } else {
            CHECK_EQ_INT(n, full);
            CHECK(strstr(BUF, "[cut here") == NULL);
        }
        CHECK(!holds(BUF, n, ACCOUNT) && !holds(BUF, n, SECRET) && !holds(BUF, n, IP));
    }
    /* the real ceiling: a file that would be far larger stops at DIAG_CAP */
    {
        diag_out d;
        unsigned i;
        diag_begin(&d, BUF, sizeof BUF, &NAMES); /* a buffer larger than DIAG_CAP is used only up to it */
        for (i = 0; i < 20000; i++) diag_addf(&d, 0, "line %u of a file that is too long to fit under the cap", i);
        n = diag_end(&d);
        BUF[n] = '\0';
        CHECK(n <= DIAG_CAP && n > DIAG_CAP - 400u);
        CHECK(BUF[n - 1] == '\n' && strstr(BUF, "[cut here") != NULL && d.left_out > 0);
    }
}

int main(void)
{
    arena_init(&A, 1024u * 1024u);
    masks_alone();
    nothing_personal();
    different_build_and_absent_service();
    long_logs_and_lines();
    the_cap();
    arena_free(&A);
    return CHECK_DONE();
}
