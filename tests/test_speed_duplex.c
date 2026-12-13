/*
 * test_speed_duplex.c - the pure part of core/speed_duplex.h (Phase 10, item 1; owner's B1 and
 * its tests): auto, forced 100, a value not in Learn's table, no such setting, an unreadable key,
 * a direct value in Mbps, and text that is not a plain number.
 */
#include <string.h>

#include "core/speed_duplex.h"
#include "support/check.h"

static void set(char *dst, const char *s)
{
    size_t n = strlen(s);
    memcpy(dst, s, n + 1);
}

/* A Realtek-like 2.5GbE list: auto, 10/100 half and full, 1 Gbps full, 2.5 Gbps as a direct value. */
static sd_raw realtek(const char *setting)
{
    static const char *const list[] = {"0", "1", "2", "3", "4", "6", "2500"};
    sd_raw r;
    size_t i;
    memset(&r, 0, sizeof r);
    r.state = SD_READ;
    r.has_keyword = true;
    if (setting != NULL) {
        r.has_setting = true;
        set(r.setting, setting);
    }
    for (i = 0; i < sizeof list / sizeof list[0]; i++) {
        set(r.offered[r.offered_count++], list[i]);
    }
    return r;
}

static void test_decode(void)
{
    sd_value v = speed_duplex_decode("0");
    CHECK(v.recognised && v.is_auto && v.mbps == 0u);
    v = speed_duplex_decode("4");
    CHECK(v.recognised && !v.is_auto && v.mbps == 100u && v.duplex == SD_DUPLEX_FULL);
    v = speed_duplex_decode("3");
    CHECK(v.mbps == 100u && v.duplex == SD_DUPLEX_HALF);
    v = speed_duplex_decode("10");
    CHECK(v.mbps == 100000u && v.duplex == SD_DUPLEX_FULL);
    v = speed_duplex_decode("2500");
    CHECK(v.recognised && v.mbps == 2500u && v.duplex == SD_DUPLEX_UNKNOWN);
    v = speed_duplex_decode("1000");
    CHECK(v.recognised && v.mbps == 1000u);
    CHECK(!speed_duplex_decode("11").recognised);   /* between the table and 1 000 */
    CHECK(!speed_duplex_decode("999").recognised);
    CHECK(!speed_duplex_decode("").recognised);
    CHECK(!speed_duplex_decode(NULL).recognised);
    CHECK(!speed_duplex_decode("-4").recognised);
    CHECK(!speed_duplex_decode(" 4").recognised);
    CHECK(!speed_duplex_decode("4a").recognised);
    CHECK(!speed_duplex_decode("4294967296").recognised); /* over 32 bits */
    CHECK(speed_duplex_decode("4294967295").recognised);
    CHECK(!speed_duplex_decode("00000000001").recognised); /* 11 digits */
}

static void test_auto(void)
{
    sd_raw r = realtek("0");
    sd_info i = speed_duplex_summarise(&r);
    CHECK(i.present && !i.degraded);
    CHECK(i.setting != NULL && strcmp(i.setting, "auto") == 0);
    CHECK_EQ_INT(i.setting_mbps, 0);
    CHECK_EQ_INT(i.max_offered_mbps, 2500);
    CHECK_EQ_INT(i.offered_unrecognised, 0);
}

static void test_forced_100(void)
{
    sd_raw r = realtek("4");
    sd_info i = speed_duplex_summarise(&r);
    CHECK(i.setting != NULL && strcmp(i.setting, "forced") == 0);
    CHECK_EQ_INT(i.setting_mbps, 100);
    CHECK(i.setting_duplex == SD_DUPLEX_FULL);
    CHECK_EQ_INT(i.max_offered_mbps, 2500);
}

static void test_not_in_table(void)
{
    sd_raw r = realtek("42");          /* a vendor value: never guessed */
    sd_info i;
    set(r.offered[r.offered_count++], "42");
    set(r.offered[r.offered_count++], "fast");
    i = speed_duplex_summarise(&r);
    CHECK(i.setting != NULL && strcmp(i.setting, "unrecognised") == 0);
    CHECK_EQ_INT(i.setting_mbps, 0);
    CHECK_EQ_INT(i.offered_unrecognised, 2);
    CHECK_EQ_INT(i.max_offered_mbps, 2500); /* the recognised ones still count */
}

/* The driver lists only values outside the table: no maximum. */
static void test_nothing_recognised(void)
{
    sd_raw r;
    sd_info i;
    memset(&r, 0, sizeof r);
    r.state = SD_READ;
    r.has_keyword = true;
    set(r.offered[r.offered_count++], "0");
    set(r.offered[r.offered_count++], "50");
    i = speed_duplex_summarise(&r);
    CHECK(i.present);
    CHECK(i.setting == NULL);          /* no configured value */
    CHECK_EQ_INT(i.max_offered_mbps, 0);
    CHECK_EQ_INT(i.offered_unrecognised, 1);
}

static void test_no_setting(void)
{
    sd_raw r;
    sd_info i;
    char buf[160];
    memset(&r, 0, sizeof r);
    r.state = SD_READ;                 /* read, but the driver has no *SpeedDuplex */
    i = speed_duplex_summarise(&r);
    CHECK(!i.present && !i.degraded);  /* null, no reason */
    CHECK(!speed_duplex_reason(&r, buf, sizeof buf));
}

static void test_unreadable(void)
{
    sd_raw r;
    sd_info i;
    char buf[160];
    memset(&r, 0, sizeof r);
    r.state = SD_UNREADABLE;
    r.error = 5u;
    r.failed_call = "CM_Open_DevNode_Key";
    i = speed_duplex_summarise(&r);
    CHECK(!i.present && i.degraded);
    CHECK(speed_duplex_reason(&r, buf, sizeof buf));
    CHECK(strstr(buf, "CM_Open_DevNode_Key") != NULL && strstr(buf, "error 5") != NULL);
    r.state = SD_NO_DEVICE;
    i = speed_duplex_summarise(&r);
    CHECK(!i.present && i.degraded);
    CHECK(speed_duplex_reason(&r, buf, sizeof buf));
}

static void test_more_than_kept(void)
{
    sd_raw r = realtek("0");
    sd_info i;
    r.offered_more = 3;
    i = speed_duplex_summarise(&r);
    CHECK_EQ_INT(i.offered_unrecognised, 3);
}

int main(void)
{
    test_decode();
    test_auto();
    test_forced_100();
    test_not_in_table();
    test_nothing_recognised();
    test_no_setting();
    test_unreadable();
    test_more_than_kept();
    return CHECK_DONE();
}
