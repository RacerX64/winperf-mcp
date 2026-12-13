/*
 * test_privacy_text.c - rule P1: text from other software that holds a path or a command, shown with
 * the masks of event text first (core/privacy_text.c, ev_mask_text; Phase 12a item 2,
 * build\p12a-batch3.md and the engineering team's conditions of 2026-12-06).
 *
 * Shapes from survey M6 on the owner's PC, with invented names: the account "alice", the PC "FAKEPC",
 * the domain "CONTOSO", documentation addresses. What is tested:
 *   - profile folders in image paths and command lines (\\?\, forward slashes, the 8.3 form);
 *   - a scheduled task's SID; an e-mail, an address with a port, a UNC path to this PC;
 *   - what must not change: version folders, Office16, kept folders, %LOCALAPPDATA%, Microsoft Office\root;
 *   - the order: masks before cleaning (a tab after "--user") and before the cut (a name across it);
 *   - direction marks keep their '?' outside event text; never longer; idempotent; no names known.
 */
#include <stdio.h>
#include <string.h>

#include "core/arena.h"
#include "core/eventlog.h"
#include "core/privacy_text.h"
#include "core/text.h"
#include "support/check.h"

static const ev_names NAMES = {{"FAKEPC", "fakepc", ""}};
static arena A;

/* Shown as a path (spaces kept) or as arguments, at `max` characters. */
static void expect_shown(const char *raw, size_t max, unsigned flags, const char *want)
{
    bool cut = false;
    const char *got = privacy_shown(&A, raw, strlen(raw), max, flags, &NAMES, NULL, &cut);
    CHECK(got != NULL);
    if (got == NULL) return;
    if (strcmp(got, want) != 0) (void)fprintf(stderr, "  raw:  %s\n  got:  %s\n  want: %s\n", raw, got, want);
    CHECK(strcmp(got, want) == 0);
    {
        /* idempotent: the shown text shown again is the same */
        const char *again = privacy_shown(&A, got, strlen(got), max, flags, &NAMES, NULL, NULL);
        CHECK(again != NULL && strcmp(again, got) == 0);
    }
}
static void path(const char *raw, const char *want) { expect_shown(raw, 520u, TEXT_KEEP_SPACES, want); }
static void same_path(const char *raw) { path(raw, raw); }

static void test_profiles(void)
{
    path("C:\\Users\\alice\\AppData\\Local\\Microsoft\\OneDrive\\OneDrive.exe",
         "C:\\Users\\*\\AppData\\Local\\Microsoft\\OneDrive\\OneDrive.exe");
    path("\"\\\\?\\C:\\Users\\alice\\AppData\\Local\\Discord\\app-1.0.9213\\modules\\x\\DiscordSystemHelper.exe\" \"tools\" \"--pid\" \"4242\"",
         "\"\\\\?\\C:\\Users\\*\\AppData\\Local\\Discord\\app-1.0.9213\\modules\\x\\DiscordSystemHelper.exe\" \"tools\" \"--pid\" \"4242\"");
    path("crashpad_handler.exe --database=C:\\Users\\alice\\AppData\\Local\\Corsair\\CrashData --metrics-dir=C:/Users/alice/AppData/x",
         "crashpad_handler.exe --database=C:\\Users\\*\\AppData\\Local\\Corsair\\CrashData --metrics-dir=C:/Users/*/AppData/x");
    path("C:\\Users\\ALICE~1\\AppData\\Local\\Temp\\setup.exe", "C:\\Users\\*\\AppData\\Local\\Temp\\setup.exe");
    path("C:\\Users\\John Smith\\AppData\\Local\\Programs\\Zed\\zed.exe", "C:\\Users\\*\\AppData\\Local\\Programs\\Zed\\zed.exe");
    path("C:\\Users\\alice\\AppData\\Local\\Google\\GoogleUpdater\\145.0.7584.0\\updater.exe --wake",
         "C:\\Users\\*\\AppData\\Local\\Google\\GoogleUpdater\\145.0.7584.0\\updater.exe --wake"); /* the version stays */
}

static void test_not_changed(void)
{
    same_path("C:\\Program Files\\Microsoft Office\\root\\Office16\\EXCEL.EXE");
    same_path("C:\\Users\\Public\\Desktop\\Shortcut.lnk");
    same_path("C:\\Users\\Default\\AppData\\x");
    same_path("%LOCALAPPDATA%\\Discord\\Update.exe --processStart Discord.exe");
    same_path("C:\\Program Files\\WindowsApps\\Microsoft.YourPhone_1.26092.119.0_x64__8wekyb3d8bbwe\\PhoneExperienceHost.exe");
    same_path("\"C:\\Program Files\\App\\app.exe\" --user-data-dir=D:\\data --version 10.0.26100.8737 --lang=en-US");
    same_path("C:\\WINDOWS\\system32\\svchost.exe -k LocalServiceNoNetwork -p");
    same_path("C:\\Users\\*\\AppData\\x"); /* already masked */
    {
        static const ev_names office = {{"OFFICE", "Office", ""}};
        const char *raw = "C:\\Program Files\\Microsoft Office\\root\\Office16\\WINWORD.EXE";
        const char *got = privacy_shown(&A, raw, strlen(raw), 520u, TEXT_KEEP_SPACES, &office, NULL, NULL);
        CHECK(got != NULL && strcmp(got, raw) == 0); /* A1's path guard, on a PC named OFFICE */
    }
}

static void test_other_rules(void)
{
    /* a scheduled task's SID (M6: OneDrive Startup Task-S-1-5-21-...): the RID kept, as in event text */
    expect_shown("OneDrive Startup Task-S-1-5-21-111111111-222222222-333333333-1001", 128u, 0u,
                 "OneDrive Startup Task-S-1-5-21-*-1001");
    expect_shown("\\OneDrive Startup Task-S-1-5-21-111111111-222222222-333333333-1001", 260u, 0u,
                 "\\OneDrive Startup Task-S-1-5-21-*-1001");
    /* an address with a port (B1), an e-mail (A4), a labelled account (A2), a UNC path to this PC (A5) */
    expect_shown("--proxy-server=192.0.2.7:8080 --notify bob@contoso.com", 200u, 0u, "--proxy-server=*.*.*.*:8080 --notify *@*");
    expect_shown("--user CONTOSO\\bob --run", 200u, 0u, "--user CONTOSO\\* --run");
    /* Found by the oracle (M7): a folder named "User Data" is not A2's label; its subfolder stays */
    path("crashpad_handler.exe --database=C:\\Users\\alice\\AppData\\Local\\Google\\Chrome\\User Data\\Crashpad --x",
         "crashpad_handler.exe --database=C:\\Users\\*\\AppData\\Local\\Google\\Chrome\\User Data\\Crashpad --x");
    path("C:/Users/alice/Library/Account Name/Profiles/x", "C:/Users/*/Library/Account Name/Profiles/x");
    path("\\\\FAKEPC\\share\\tool.exe /quiet", "\\\\*\\share\\tool.exe /quiet");
    path("\\\\fileserver\\share\\tool.exe", "\\\\fileserver\\share\\tool.exe"); /* another host: B4, not masked */
    /* git and ssh: user@host:path. A4 takes user@host whole; the path after ':' stays */
    expect_shown("git.exe fetch git@example.com:octo/repo.git", 200u, 0u, "git.exe fetch *@*:octo/repo.git");
    expect_shown("ssh.exe -p 22 deploy@example.org uptime", 200u, 0u, "ssh.exe -p 22 *@* uptime");
    /* WMI: a namespace naming this PC */
    expect_shown("Start IWbemServices::ExecQuery - \\\\FAKEPC\\root\\cimv2 : select * from Win32_Process", 200u, 0u,
                 "Start IWbemServices::ExecQuery - \\\\*\\root\\cimv2 : select * from Win32_Process");
}

static void test_order(void)
{
    /* Masks before cleaning: a tab between the label and the account still separates them (A2);
     * cleaning then turns the tab into a space (no TEXT_KEEP_SPACES). */
    expect_shown("--user\tCONTOSO\\bob", 200u, 0u, "--user CONTOSO\\*");
    /* Masks before the cut: an e-mail across character 200 is masked whole, not shown in part. */
    {
        char raw[400];
        const char *got;
        bool cut = false;
        memset(raw, 'x', 190);
        (void)snprintf(raw + 190, sizeof raw - 190, " --to alice.smith@contoso.org --rest");
        got = privacy_shown(&A, raw, strlen(raw), 200u, 0u, &NAMES, NULL, &cut);
        CHECK(got != NULL && cut && strstr(got, "alice") == NULL && strstr(got, "smith") == NULL);
    }
    /* A profile folder across the cut: masked whole too. */
    {
        char raw[400];
        const char *got;
        memset(raw, 'y', 250);
        (void)snprintf(raw + 250, sizeof raw - 250, " C:\\Users\\alice\\AppData\\x.exe");
        got = privacy_shown(&A, raw, strlen(raw), 262u, TEXT_KEEP_SPACES, &NAMES, NULL, NULL);
        CHECK(got != NULL && strstr(got, "alic") == NULL);
    }
    /* Outside event text a direction mark is not removed: cleaning shows it as '?'. */
    expect_shown("a\xE2\x80\x8E b", 200u, TEXT_KEEP_SPACES, "a? b");
}

static void test_bounds(void)
{
    const char *raw = "runas /user:FAKEPC\\bob C:\\Users\\alice\\x.exe";
    char buf[64];
    size_t n;
    /* never longer; no names known: A1 and A5 skipped (A2 still masks the labelled account) */
    (void)snprintf(buf, sizeof buf, "%s", raw);
    n = ev_mask_text(buf, strlen(buf), NULL, NULL);
    buf[n] = '\0';
    CHECK(n <= strlen(raw) && strcmp(buf, "runas /user:FAKEPC\\* C:\\Users\\*\\x.exe") == 0);
    /* with the names: an account after an option's label (found by this test: "/user:" read as a path) */
    (void)snprintf(buf, sizeof buf, "%s", raw);
    n = ev_mask_text(buf, strlen(buf), &NAMES, NULL);
    buf[n] = '\0';
    CHECK(strcmp(buf, "runas /user:*\\* C:\\Users\\*\\x.exe") == 0);
    (void)snprintf(buf, sizeof buf, "%s", "--account=fakepc\\bob D:FAKEPC\\x");
    n = ev_mask_text(buf, strlen(buf), &NAMES, NULL);
    buf[n] = '\0';
    CHECK(strcmp(buf, "--account=*\\* D:FAKEPC\\x") == 0); /* "D:" is a drive, not a label */
    CHECK(ev_mask_text(buf, 0, &NAMES, NULL) == 0);
    {
        const char *e = privacy_shown(&A, "", 0, 10u, 0u, &NAMES, NULL, NULL);
        CHECK(e != NULL && e[0] == '\0');
    }
}

int main(void)
{
    arena_init(&A, 8u << 20);
    test_profiles();
    test_not_changed();
    test_other_rules();
    test_order();
    test_bounds();
    arena_free(&A);
    return CHECK_DONE();
}
