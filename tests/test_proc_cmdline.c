/* test_proc_cmdline.c - pc_parse (the bounds check of NtQueryInformationProcess's answer for
 * ProcessCommandLineInformation) and pc_fnv32 (the hash --dump access reports). */
#include <stdint.h>
#include <string.h>

#include "core/proc_cmdline.h"
#include "core/proc_cmdline_parse.h"
#include "support/check.h"

/* Build an answer in `buf` as Windows lays it out on x64: Length, MaximumLength, padding,
 * Buffer (an address), then the text. `text_at` is the text's offset in buf. */
static void make(unsigned char *buf, size_t size, uint64_t base, uint16_t length, size_t text_at)
{
    uint16_t maxlen = (uint16_t)(length + 2u);
    uint64_t addr = base + text_at;
    memset(buf, 0, size);
    memcpy(buf, &length, 2);
    memcpy(buf + 2, &maxlen, 2);
    memcpy(buf + 8, &addr, 8);
}

static void test_parse(void)
{
    unsigned char buf[64];
    const uint64_t base = 0x10000u;
    size_t off = 0, units = 0;

    make(buf, sizeof buf, base, 20, 16); /* 10 units right after the header */
    CHECK(pc_parse(buf, sizeof buf, base, &off, &units));
    CHECK_EQ_INT(off, 16);
    CHECK_EQ_INT(units, 10);

    make(buf, sizeof buf, base, 48, 16); /* exactly fills the buffer */
    CHECK(pc_parse(buf, sizeof buf, base, &off, &units));
    CHECK_EQ_INT(units, 24);

    make(buf, sizeof buf, base, 50, 16); /* one unit past the end */
    CHECK(!pc_parse(buf, sizeof buf, base, &off, &units));

    make(buf, sizeof buf, base, 20, 8);  /* text over the header */
    CHECK(!pc_parse(buf, sizeof buf, base, &off, &units));

    make(buf, sizeof buf, base, 2, 200); /* pointer far outside */
    CHECK(!pc_parse(buf, sizeof buf, base, &off, &units));

    make(buf, sizeof buf, base - 0x1000u, 2, 0); /* pointer before the buffer */
    CHECK(!pc_parse(buf, sizeof buf, base, &off, &units));

    make(buf, sizeof buf, base, 3, 16);  /* odd byte count */
    CHECK(!pc_parse(buf, sizeof buf, base, &off, &units));

    make(buf, sizeof buf, base, 4, 17);  /* text on an odd address */
    CHECK(!pc_parse(buf, sizeof buf, base, &off, &units));

    make(buf, sizeof buf, base, 0, 9999); /* empty: the pointer is not used */
    CHECK(pc_parse(buf, sizeof buf, base, &off, &units));
    CHECK_EQ_INT(units, 0);

    CHECK(!pc_parse(buf, 15, base, &off, &units)); /* shorter than the header */
    CHECK(!pc_parse(NULL, 64, base, &off, &units));

    { /* a Length that would wrap if added to the offset carelessly */
        make(buf, sizeof buf, base, 0xFFFEu, 16);
        CHECK(!pc_parse(buf, sizeof buf, base, &off, &units));
    }
}

static void test_fnv(void)
{
    /* FNV-1a 32 of the bytes 'a', 0 (the UTF-16LE of "a"): computed by hand from the
     * definition, and the empty input is the offset basis. */
    const uint16_t a[] = {0x0061};
    const uint16_t ab[] = {0x0061, 0x0062};
    uint32_t h = 2166136261u;
    h = (h ^ 0x61u) * 16777619u;
    h = (h ^ 0x00u) * 16777619u;
    CHECK_EQ_INT(pc_fnv32(a, 0), 2166136261u);
    CHECK_EQ_INT(pc_fnv32(a, 1), h);
    CHECK(pc_fnv32(ab, 2) != pc_fnv32(a, 1));
    /* The value scripts/oracle-cmdline.ps1 must also produce for "a". */
    CHECK_EQ_INT(pc_fnv32(a, 1), 0x2B24D044u);
}

/* The owner's rule (2026-12-03): nothing after the first NUL is shown, counted or hashed. */
static void test_visible_nul(void)
{
    /* "ab<NUL>cd": what a program leaves after blanking the rest of its own command line. */
    const uint16_t start[] = {0x0000, 0x0061, 0x0062};               /* NUL at the start */
    const uint16_t middle[] = {0x0061, 0x0062, 0x0000, 0x0063, 0x0064}; /* in the middle */
    const uint16_t end[] = {0x0061, 0x0062, 0x0063, 0x0000};          /* at the end */
    const uint16_t none[] = {0x0061, 0x0062, 0x0063};
    const uint16_t two[] = {0x0061, 0x0000, 0x0000, 0x0078};          /* two in a row */
    const uint16_t secret1[] = {0x0061, 0x0062, 0x0000, 0x0070, 0x0077, 0x0031}; /* ab<NUL>pw1 */
    const uint16_t secret2[] = {0x0061, 0x0062, 0x0000, 0x0071, 0x0071};         /* ab<NUL>qq  */

    CHECK_EQ_INT(pc_visible_units(start, 3), 0);
    CHECK_EQ_INT(pc_fnv32(start, pc_visible_units(start, 3)), 2166136261u); /* as an empty line */
    CHECK_EQ_INT(pc_visible_units(middle, 5), 2);
    CHECK_EQ_INT(pc_visible_units(end, 4), 3);
    CHECK_EQ_INT(pc_visible_units(none, 3), 3);
    CHECK_EQ_INT(pc_visible_units(two, 4), 1);
    CHECK_EQ_INT(pc_visible_units(none, 0), 0);
    /* A NUL at the end is not part of the text: the same length and hash as without it. */
    CHECK_EQ_INT(pc_fnv32(end, pc_visible_units(end, 4)), pc_fnv32(none, 3));
    /* What follows a NUL changes neither the visible length nor the hash (no length or
     * fingerprint of a removed password leaks through command_line_chars or the dump). */
    CHECK_EQ_INT(pc_visible_units(secret1, 6), pc_visible_units(secret2, 5));
    CHECK_EQ_INT(pc_fnv32(secret1, pc_visible_units(secret1, 6)), pc_fnv32(secret2, pc_visible_units(secret2, 5)));
    CHECK_EQ_INT(pc_fnv32(middle, pc_visible_units(middle, 5)), pc_fnv32(secret1, 2));
}

static void test_names(void)
{
    CHECK(strcmp(pc_stage_name(PC_STAGE_DONE), "done") == 0);
    CHECK(strcmp(pc_stage_name(PC_STAGE_QUERY), "NtQueryInformationProcess(ProcessCommandLineInformation)") == 0);
    CHECK(strcmp(pc_stage_name((pc_stage)99), "unknown") == 0);
}

int main(void)
{
    test_parse();
    test_fnv();
    test_visible_nul();
    test_names();
    return CHECK_DONE();
}
