/*
 * test_devdriver.c - the pure part of core/devdriver.h (Phase 10, item 6a): a driver version's
 * text as four numbers, by the INF DriverVer rule (w.x.y.z, each 0-65535), nothing guessed.
 */
#include "core/devdriver.h"
#include "support/check.h"

static bool parts_are(const char *text, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t p[4] = {9, 9, 9, 9};
    return devdriver_version_parts(text, p) && p[0] == a && p[1] == b && p[2] == c && p[3] == d;
}

static bool refused(const char *text)
{
    uint32_t p[4] = {7, 7, 7, 7};
    return !devdriver_version_parts(text, p) && p[0] == 7u && p[3] == 7u; /* untouched */
}

int main(void)
{
    CHECK(parts_are("10.80.20.407", 10, 80, 20, 407));   /* the Realtek driver on the owner's PC */
    CHECK(parts_are("10.0.26100.1", 10, 0, 26100, 1));
    CHECK(parts_are("65535.0.0.0", 65535, 0, 0, 0));
    CHECK(parts_are("0.0.0.0", 0, 0, 0, 0));             /* not valid in an INF, but a number */
    CHECK(refused("65536.0.0.0"));                       /* over 16 bits */
    CHECK(refused("10.80.20"));                          /* three parts */
    CHECK(refused("10.80.20.407.1"));                    /* five parts */
    CHECK(refused("10.80..407"));
    CHECK(refused(".10.80.20"));
    CHECK(refused("10.80.20.407 "));
    CHECK(refused("v10.80.20.407"));
    CHECK(refused("10.80.20.-1"));
    CHECK(refused("000010.1.1.1"));                      /* more than five digits */
    CHECK(refused(""));
    CHECK(refused(NULL));
    return CHECK_DONE();
}
