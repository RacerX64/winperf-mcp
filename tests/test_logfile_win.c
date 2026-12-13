/*
 * test_logfile_win.c - the front-end's own log file on the real file system (core/logfile.h;
 * Phase 13, batch 2, decision 3 and the design reviewer's conditions of 2026-12-08).
 *
 * Several front-ends write to one log at once. Here each "front-end" is a thread with its own
 * logfile, so its own lock handle and its own opens of the file, as separate processes have.
 *   - below the cap: every line of every writer is in the file, whole, in that writer's order
 *   - above the cap: at most two files, neither over the cap, every line whole, each writer's
 *     lines without a gap, nothing dropped
 *   - a new file is for the user's account only
 *   - a path that is not an ordinary file is refused
 *   - when the older file cannot be replaced, the log is emptied instead and writing goes on
 */
#include <windows.h>

#include <aclapi.h>
#include <sddl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "core/logfile.h"
#include "support/check.h"

#define WRITERS 4
#define LINES 500
#define LOCK_NAME L"Local\\winperf-mcp-test-log"

static wchar_t dir[MAX_PATH], path[MAX_PATH], older[MAX_PATH];

typedef struct writer {
    logfile f;
    int id;
    bool opened;
    HANDLE thread;
} writer;

static DWORD WINAPI write_lines(LPVOID arg)
{
    writer *w = arg;
    char line[64];
    int i;
    for (i = 0; i < LINES; i++) {
        int n = snprintf(line, sizeof line, "writer %d line %03d of the test log\n", w->id, i);
        logfile_write(&w->f, line, (size_t)n);
    }
    return 0;
}

/* Runs WRITERS writers at once on `path` with this cap. Returns the lines dropped. When any
 * was, it prints why (Phase 14, build\p13-issue-flakes.md): this test has failed under load
 * in CI, and the total alone does not say whether the lock, the rotation or the write did it. */
static uint64_t run_writers(uint64_t cap)
{
    static writer w[WRITERS];
    uint64_t dropped = 0;
    ULONGLONG started = GetTickCount64();
    uint32_t error = 0;
    int i;
    for (i = 0; i < WRITERS; i++) {
        w[i].id = i;
        w[i].opened = logfile_open(&w[i].f, path, cap, LOCK_NAME, 1, &error) == WP_OK;
        CHECK(w[i].opened);
    }
    for (i = 0; i < WRITERS; i++) w[i].thread = CreateThread(NULL, 0, write_lines, &w[i], 0, NULL);
    for (i = 0; i < WRITERS; i++) {
        /* a copy of the handle, and the writer's own set to NULL before the copy is closed:
         * nothing is read again after CloseHandle (which is what the compiler's analyzer checks) */
        HANDLE t = w[i].thread;
        w[i].thread = NULL;
        CHECK(t != NULL);
        if (t != NULL) {
            (void)WaitForSingleObject(t, 60000);
            CloseHandle(t);
        }
    }
    for (i = 0; i < WRITERS; i++) dropped += w[i].f.dropped;
    if (dropped != 0) {
        fprintf(stderr, "run_writers(cap %llu): %llu lines dropped in %llu ms (the lock wait is %u ms)\n",
                (unsigned long long)cap, (unsigned long long)dropped, (unsigned long long)(GetTickCount64() - started),
                (unsigned)LOGFILE_LOCK_WAIT_MS);
        for (i = 0; i < WRITERS; i++) {
            const logfile_drops *y = &w[i].f.why;
            fprintf(stderr, "  writer %d: dropped %llu = lock timeout %llu + lock failed %llu + open %llu + open after rename %llu"
                            " + empty %llu + write %llu; renames refused %llu; last Windows error %lu\n",
                    i, (unsigned long long)w[i].f.dropped, (unsigned long long)y->lock_timeout, (unsigned long long)y->lock_failed,
                    (unsigned long long)y->open, (unsigned long long)y->open_after_rename, (unsigned long long)y->empty,
                    (unsigned long long)y->write, (unsigned long long)y->rename_refused, (unsigned long)y->last_error);
        }
    }
    for (i = 0; i < WRITERS; i++) {
        const logfile_drops *y = &w[i].f.why;
        /* the reasons add up to the total, dropped or not */
        CHECK(y->lock_timeout + y->lock_failed + y->open + y->open_after_rename + y->empty + y->write == w[i].f.dropped);
        logfile_close(&w[i].f);
    }
    return dropped;
}

/* Reads a whole file into buf (NUL-terminated). Returns its length, or -1 when there is none. */
static long read_all(const wchar_t *file, char *buf, size_t cap)
{
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD got = 0, total = 0;
    if (h == INVALID_HANDLE_VALUE) return -1;
    while (total < cap - 1 && ReadFile(h, buf + total, (DWORD)(cap - 1 - total), &got, NULL) && got > 0) total += got;
    CloseHandle(h);
    buf[total] = '\0';
    return (long)total;
}

/* Checks every line of text is a whole line of some writer, and each writer's lines are in
 * order without a gap, continuing from next[] (updated). Returns the number of lines. */
static int check_lines(const char *text, long len, int next[WRITERS])
{
    const char *p = text, *end = text + len;
    int count = 0;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        int id = -1, i = -1;
        char tail[32] = "";
        bool whole = nl != NULL && (nl - p) == 33 && sscanf_s(p, "writer %d line %d of the test %31s", &id, &i, tail, 32u) == 3 &&
                     strcmp(tail, "log") == 0 && id >= 0 && id < WRITERS;
        if (!whole) {
            CHECK(whole); /* a torn or mixed line */
            return count;
        }
        if (next[id] < 0) next[id] = i; /* the first line of this writer that is still kept */
        CHECK_EQ_INT(i, next[id]);      /* none lost in between */
        next[id] = i + 1;
        count++;
        p = nl + 1;
    }
    return count;
}

static void below_the_cap(void)
{
    static char text[WRITERS * LINES * 40];
    int next[WRITERS] = {0, 0, 0, 0}, i;
    long len;
    (void)DeleteFileW(path);
    (void)DeleteFileW(older);
    CHECK_EQ_INT(run_writers(1024u * 1024u), 0);
    len = read_all(path, text, sizeof text);
    CHECK_EQ_INT(len, WRITERS * LINES * 34); /* each line is 34 bytes */
    CHECK_EQ_INT(check_lines(text, len, next), WRITERS * LINES);
    for (i = 0; i < WRITERS; i++) CHECK_EQ_INT(next[i], LINES); /* every line of every writer */
    CHECK(GetFileAttributesW(older) == INVALID_FILE_ATTRIBUTES);  /* nothing was rotated */
}

static void above_the_cap(void)
{
    static char a[16 * 1024], b[16 * 1024];
    int next[WRITERS] = {-1, -1, -1, -1}, i, kept;
    long la, lb;
    const unsigned cap = 8u * 1024u;
    bool a_last = false;
    (void)DeleteFileW(path);
    (void)DeleteFileW(older);
    CHECK_EQ_INT(run_writers(cap), 0);
    la = read_all(older, a, sizeof a);
    lb = read_all(path, b, sizeof b);
    CHECK(la > 0 && lb > 0);
    CHECK(la <= (long)cap && lb <= (long)cap);        /* neither file passes the cap */
    CHECK(la > (long)cap - 34);                       /* the older one was full when it was set aside */
    kept = check_lines(a, la, next);
    kept += check_lines(b, lb, next);
    CHECK_EQ_INT(kept * 34, la + lb);
    for (i = 0; i < WRITERS; i++) a_last = a_last || next[i] == LINES;
    CHECK(a_last); /* the newest lines are the ones kept */
}

/* The file's access rules: one entry, for this process's account, and nothing inherited. */
static void for_the_user_only(void)
{
    PSECURITY_DESCRIPTOR sd = NULL;
    PACL dacl = NULL;
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0, size = 0;
    ACCESS_ALLOWED_ACE *ace = NULL;
    HANDLE token = NULL;
    bool have_user;
    union {
        TOKEN_USER user;
        BYTE bytes[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    } u;
    memset(&u, 0, sizeof u); /* so it holds known bytes even if the token cannot be read */
    CHECK(GetNamedSecurityInfoW(path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &dacl, NULL, &sd) == ERROR_SUCCESS);
    have_user = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) && GetTokenInformation(token, TokenUser, &u, sizeof u, &size) &&
                u.user.User.Sid != NULL;
    CHECK(have_user);
    if (sd != NULL && dacl != NULL && have_user) {
        CHECK(GetSecurityDescriptorControl(sd, &control, &revision) && (control & SE_DACL_PROTECTED) != 0);
        CHECK_EQ_INT(dacl->AceCount, 1);
        CHECK(GetAce(dacl, 0, (LPVOID *)&ace) && ace != NULL && ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
              EqualSid((PSID)&ace->SidStart, u.user.User.Sid));
    }
    if (token != NULL) CloseHandle(token);
    if (sd != NULL) LocalFree(sd);
}

static void refusals_and_fallback(void)
{
    static char text[16 * 1024];
    logfile f;
    wchar_t folder[MAX_PATH];
    uint32_t error = 0;
    HANDLE held;
    char line[64];
    long len;
    int i, next[WRITERS] = {-1, -1, -1, -1};

    /* a folder where the file should be: not an ordinary file, refused */
    (void)_snwprintf_s(folder, MAX_PATH, _TRUNCATE, L"%ls\\a-folder.log", dir);
    CHECK(CreateDirectoryW(folder, NULL));
    CHECK(logfile_open(&f, folder, 4096, LOCK_NAME, 1, &error) != WP_OK && error != 0);
    CHECK(RemoveDirectoryW(folder));

    /* the older file is held open by another program, so it cannot be replaced: the log is
     * emptied instead, nothing passes the cap, and no line is dropped */
    (void)DeleteFileW(path);
    (void)DeleteFileW(older);
    held = CreateFileW(older, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(logfile_open(&f, path, 2048, LOCK_NAME, 1, &error) == WP_OK);
    for (i = 0; i < 200; i++) {
        int n = snprintf(line, sizeof line, "writer %d line %03d of the test log\n", 0, i);
        logfile_write(&f, line, (size_t)n);
    }
    CHECK_EQ_INT(f.dropped, 0);
    CHECK(f.why.rename_refused > 0); /* the held file refused each rename, and that was counted */
    len = read_all(path, text, sizeof text);
    CHECK(len > 0 && len <= 2048);
    (void)check_lines(text, len, next);
    CHECK_EQ_INT(next[0], 200); /* the last line written is the last line in the file */
    logfile_close(&f);
    if (held != INVALID_HANDLE_VALUE) CloseHandle(held);
}

int main(void)
{
    wchar_t temp[MAX_PATH];
    CHECK(GetTempPathW(MAX_PATH, temp) > 0);
    (void)_snwprintf_s(dir, MAX_PATH, _TRUNCATE, L"%lswinperf-mcp-logtest-%lu", temp, (unsigned long)GetCurrentProcessId());
    (void)_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%ls\\frontend.log", dir);
    (void)_snwprintf_s(older, MAX_PATH, _TRUNCATE, L"%ls\\frontend.log.1", dir);
    CHECK(CreateDirectoryW(dir, NULL));

    below_the_cap();
    for_the_user_only();
    above_the_cap();
    refusals_and_fallback();

    (void)DeleteFileW(path);
    (void)DeleteFileW(older);
    CHECK(RemoveDirectoryW(dir)); /* nothing else was left in it */
    return CHECK_DONE();
}
