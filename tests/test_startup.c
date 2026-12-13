/*
 * test_startup.c - the pure part of startup.h: commands split into program and arguments
 * (shapes from the owner's Run keys, probe 2026-11-28), StartupApproved values as observed
 * (02 / 06 enabled, 03 disabled with a time, 01), and packaged task states.
 */
#include <string.h>

#include "core/startup.h"
#include "support/check.h"

static void split(const char *cmd, const char *exe, const char *args)
{
    size_t es, el, as;
    startup_split_command(cmd, &es, &el, &as);
    CHECK(el == strlen(exe) && strncmp(cmd + es, exe, el) == 0);
    CHECK(strcmp(cmd + as, args) == 0);
}

static void test_split(void)
{
    split("\"C:\\Program Files\\Steam\\steam.exe\" -silent", "C:\\Program Files\\Steam\\steam.exe", "-silent");
    split("\"C:\\x y\\a.exe\"", "C:\\x y\\a.exe", "");
    split("C:\\Program Files\\Norton\\NortonUI.exe /nogui", "C:\\Program Files\\Norton\\NortonUI.exe", "/nogui");
    split("%windir%\\system32\\SecurityHealthSystray.exe", "%windir%\\system32\\SecurityHealthSystray.exe", "");
    split("C:\\Tools\\RUN.CMD   a b", "C:\\Tools\\RUN.CMD", "a b");               /* case, extra spaces */
    split("C:\\exefiles\\tool.exe --x", "C:\\exefiles\\tool.exe", "--x");          /* ".exe" inside a word */
    split("rundll32 shell32.dll,Control_RunDLL", "rundll32", "shell32.dll,Control_RunDLL"); /* no extension */
    split("\"C:\\unclosed\\a.exe -x", "C:\\unclosed\\a.exe -x", "");                /* unclosed quote */
    split("", "", "");
    split("   ", "", "");
}

/* Phase 6, Step 0: a command that names no program is reported, not shown as "" */
static void test_check_command(void)
{
    CHECK(startup_check_command("\"C:\\x y\\a.exe\" -q") == CMD_OK);
    CHECK(startup_check_command("rundll32 shell32.dll,Control_RunDLL") == CMD_OK);
    CHECK(startup_check_command("  C:\\a.exe") == CMD_OK);
    CHECK(startup_check_command("") == CMD_EMPTY);
    CHECK(startup_check_command("    ") == CMD_EMPTY);
    CHECK(startup_check_command(NULL) == CMD_EMPTY);
    CHECK(startup_check_command("\"\"") == CMD_NO_PROGRAM);          /* EPSDNMON on the owner's PC */
    CHECK(startup_check_command("  \"\"  ") == CMD_NO_PROGRAM);
    CHECK(startup_check_command("\"\" --flag") == CMD_NO_PROGRAM);  /* arguments, but no program */
    CHECK(startup_check_command("\"   \" x") == CMD_NO_PROGRAM);     /* only spaces between the quotes */
    CHECK(startup_check_command("\"C:\\unclosed\\a.exe -x") == CMD_UNCLOSED_QUOTE);
    CHECK(startup_check_command("\"") == CMD_UNCLOSED_QUOTE);
}

static void test_approved(void)
{
    static const uint8_t on2[12] = {0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static const uint8_t on6[12] = {0x06, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static const uint8_t off3[12] = {0x03, 0, 0, 0, 0xF7, 0x8C, 0xB5, 0x5D, 0xE7, 0x6D, 0xDD, 0x01}; /* EADM */
    static const uint8_t one[12] = {0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; /* Docker Desktop */
    startup_state s;
    int b;
    uint64_t t;
    CHECK(startup_decode_approved(on2, 12, &s, &b, &t) && s == ST_ENABLED && b == 2 && t == 0);
    CHECK(startup_decode_approved(on6, 12, &s, &b, &t) && s == ST_ENABLED && b == 6);
    CHECK(startup_decode_approved(off3, 12, &s, &b, &t) && s == ST_DISABLED && t == 0x01DD6DE75DB58CF7ull);
    CHECK(startup_decode_approved(one, 12, &s, &b, &t) && s == ST_DISABLED && b == 1);
    CHECK(!startup_decode_approved(on2, 11, &s, &b, &t) && !startup_decode_approved(NULL, 12, &s, &b, &t));
}

static void test_packaged(void)
{
    /* the owner's 13 tasks (2026-11-28): State, ShowNotification -> Task Manager */
    CHECK(startup_packaged_state(2, -1) == ST_ENABLED);  /* MSI Center, Mobile devices */
    CHECK(startup_packaged_state(2, 1) == ST_DISABLED);  /* HP Display Center, both Teams */
    CHECK(startup_packaged_state(0, 1) == ST_DISABLED && startup_packaged_state(0, -1) == ST_DISABLED);
    CHECK(startup_packaged_state(4, -1) == ST_ENABLED && startup_packaged_state(4, 0) == ST_ENABLED);
    CHECK(startup_packaged_state(1, -1) == ST_DISABLED && startup_packaged_state(3, -1) == ST_DISABLED);
    CHECK(startup_packaged_state(7, -1) == ST_UNKNOWN && startup_packaged_state(-1, -1) == ST_UNKNOWN);
    CHECK(strcmp(startup_source_names[SRC_TASK], "task") == 0 && strcmp(startup_source_names[SRC_RUN_USER], "run_user") == 0);
}

int main(void)
{
    test_split();
    test_check_command();
    test_approved();
    test_packaged();
    return CHECK_DONE();
}
