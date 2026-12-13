/*
 * test_ping.c - core/ping.c (Phase 11 item 1a): status names, the literal pre-check that keeps
 * a host name away from the parser, address comparison, and the statistics.
 */
#include <string.h>

#include "core/ping.h"
#include "support/check.h"

static void test_status_names(void)
{
    CHECK(strcmp(ping_status_name(0u), "success") == 0);
    CHECK(strcmp(ping_status_name(11010u), "timed_out") == 0);
    CHECK(strcmp(ping_status_name(11003u), "dest_host_unreachable") == 0);
    CHECK(strcmp(ping_status_name(11050u), "general_failure") == 0);
    CHECK(ping_status_name(11019u) == NULL); /* not in Learn's list */
    CHECK(ping_status_name(5u) == NULL);
}

static void test_literal_chars(void)
{
    CHECK(ping_literal_chars_ok("192.0.2.1"));
    CHECK(ping_literal_chars_ok("2001:db8::1"));
    CHECK(ping_literal_chars_ok("::1"));
    CHECK(ping_literal_chars_ok("FE80::1"));
    /* names, and every form that could reach a resolver or carry more than an address */
    CHECK(!ping_literal_chars_ok("example.com"));
    CHECK(!ping_literal_chars_ok("localhost"));
    CHECK(!ping_literal_chars_ok("dead"));            /* hex letters only, no separator */
    CHECK(!ping_literal_chars_ok("192.0.2.1 "));
    CHECK(!ping_literal_chars_ok("[2001:db8::1]:80"));
    CHECK(!ping_literal_chars_ok("fe80::1%17"));      /* no zone: link-local is reached by interface */
    CHECK(!ping_literal_chars_ok("192.0.2.1/24"));
    CHECK(!ping_literal_chars_ok(""));
    CHECK(!ping_literal_chars_ok("1"));
    CHECK(!ping_literal_chars_ok(NULL));
    CHECK(!ping_literal_chars_ok("1111:2222:3333:4444:5555:6666:7777:8888:9999:0")); /* 46 characters */
}

static ping_addr v4(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    ping_addr x;
    memset(&x, 0, sizeof x);
    x.family = PING_IPV4;
    x.bytes[0] = a;
    x.bytes[1] = b;
    x.bytes[2] = c;
    x.bytes[3] = d;
    return x;
}

static void test_addr_equal(void)
{
    ping_addr a = v4(192, 0, 2, 1), b = v4(192, 0, 2, 1), c = v4(192, 0, 2, 2), d;
    CHECK(ping_addr_equal(&a, &b));
    CHECK(!ping_addr_equal(&a, &c));
    b.bytes[10] = 7; /* past the four bytes IPv4 uses: ignored */
    CHECK(ping_addr_equal(&a, &b));
    memset(&d, 0, sizeof d);
    d.family = PING_IPV6;
    memcpy(d.bytes, a.bytes, 4);
    CHECK(!ping_addr_equal(&a, &d)); /* another family */
}

static ping_echo good(uint32_t rtt)
{
    ping_echo e;
    memset(&e, 0, sizeof e);
    e.replied = true;
    e.from_target = true;
    e.rtt_ms = rtt;
    return e;
}

static void test_stats(void)
{
    ping_echo e[6];
    ping_stats s;

    e[0] = good(9);
    e[1] = good(3);
    e[2] = good(5);
    ping_stats_compute(e, 3, &s);
    CHECK(s.sent == 3 && s.received == 3 && s.min_ms == 3 && s.max_ms == 9 && s.median_ms == 5.0 && s.loss_pct == 0.0);

    e[3] = good(7); /* even: the mean of the two middle values, 5 and 7 */
    ping_stats_compute(e, 4, &s);
    CHECK(s.received == 4 && s.median_ms == 6.0);

    /* a timeout, an ICMP error, and a reply from another address are all lost */
    memset(&e[3], 0, sizeof e[3]);
    e[3].status = PING_IP_REQ_TIMED_OUT;
    e[4] = good(1);
    e[4].status = 11003u;
    e[5] = good(1);
    e[5].from_target = false;
    ping_stats_compute(e, 6, &s);
    CHECK(s.sent == 6 && s.received == 3 && s.min_ms == 3 && s.max_ms == 9);
    CHECK(s.loss_pct == 50.0);

    ping_stats_compute(e + 3, 1, &s); /* nothing received */
    CHECK(s.sent == 1 && s.received == 0 && s.loss_pct == 100.0 && s.min_ms == 0 && s.median_ms == 0.0);

    ping_stats_compute(e, 0, &s);
    CHECK(s.sent == 0 && s.loss_pct == 0.0);
}

static void test_public_host(void)
{
    ping_addr a = v4(1, 1, 1, 1), six;
    CHECK(ping_public_host_ok(&a));
    a = v4(192, 168, 1, 1); /* private: allowed (owner) */
    CHECK(ping_public_host_ok(&a));
    a = v4(10, 0, 0, 1);
    CHECK(ping_public_host_ok(&a));
    a = v4(172, 16, 0, 1);
    CHECK(ping_public_host_ok(&a));
    a = v4(223, 255, 255, 254); /* the last unicast /8 */
    CHECK(ping_public_host_ok(&a));
    a = v4(0, 0, 0, 0); /* 0.0.0.0/8 */
    CHECK(!ping_public_host_ok(&a));
    a = v4(0, 1, 2, 3);
    CHECK(!ping_public_host_ok(&a));
    a = v4(127, 0, 0, 1); /* 127.0.0.0/8 */
    CHECK(!ping_public_host_ok(&a));
    a = v4(127, 255, 255, 255);
    CHECK(!ping_public_host_ok(&a));
    a = v4(224, 0, 0, 1); /* multicast */
    CHECK(!ping_public_host_ok(&a));
    a = v4(239, 255, 255, 250);
    CHECK(!ping_public_host_ok(&a));
    a = v4(240, 0, 0, 1); /* reserved */
    CHECK(!ping_public_host_ok(&a));
    a = v4(255, 255, 255, 255); /* limited broadcast */
    CHECK(!ping_public_host_ok(&a));
    memset(&six, 0, sizeof six);
    six.family = PING_IPV6;
    six.bytes[0] = 0x20;
    CHECK(!ping_public_host_ok(&six)); /* IPv4 only in this phase */
}

static void test_target_status(void)
{
    ping_stats s;
    memset(&s, 0, sizeof s);
    s.sent = 4;
    s.received = 4;
    CHECK(strcmp(ping_target_status(&s), "ok") == 0);
    s.received = 3;
    CHECK(strcmp(ping_target_status(&s), "partial_loss") == 0);
    s.received = 1; /* 3 of 4 lost must not read ok (owner) */
    CHECK(strcmp(ping_target_status(&s), "partial_loss") == 0);
    s.received = 0;
    CHECK(strcmp(ping_target_status(&s), "no_reply") == 0);
}

int main(void)
{
    test_status_names();
    test_literal_chars();
    test_addr_equal();
    test_stats();
    test_public_host();
    test_target_status();
    return CHECK_DONE();
}
