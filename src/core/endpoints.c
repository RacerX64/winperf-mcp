/* endpoints.c - the pure part of endpoints.h. */
#include "core/endpoints.h"

#include <stdio.h>
#include <string.h>

const char *const ep_scope_names[EP_SCOPE_COUNT] = {
    "unspecified", "loopback", "private", "link_local", "multicast", "public",
};

static ep_scope scope4(const uint8_t *a)
{
    if (a[0] == 0 && a[1] == 0 && a[2] == 0 && a[3] == 0) return EP_SCOPE_UNSPECIFIED;
    if (a[0] == 127) return EP_SCOPE_LOOPBACK;
    if (a[0] == 10) return EP_SCOPE_PRIVATE;
    if (a[0] == 172 && (a[1] & 0xF0u) == 16) return EP_SCOPE_PRIVATE;     /* 172.16/12 */
    if (a[0] == 192 && a[1] == 168) return EP_SCOPE_PRIVATE;
    if (a[0] == 100 && (a[1] & 0xC0u) == 64) return EP_SCOPE_PRIVATE;     /* 100.64/10, carrier NAT */
    if (a[0] == 169 && a[1] == 254) return EP_SCOPE_LINK_LOCAL;
    if ((a[0] & 0xF0u) == 224 || (a[0] == 255 && a[1] == 255 && a[2] == 255 && a[3] == 255)) return EP_SCOPE_MULTICAST;
    return EP_SCOPE_PUBLIC;
}

ep_scope ep_address_scope(uint8_t family, const uint8_t *a)
{
    static const uint8_t zero[16] = {0};
    static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    if (family == 4) return scope4(a);
    if (memcmp(a, mapped, 12) == 0) return scope4(a + 12);                /* ::ffff:a.b.c.d */
    if (memcmp(a, zero, 16) == 0) return EP_SCOPE_UNSPECIFIED;
    if (memcmp(a, zero, 15) == 0 && a[15] == 1) return EP_SCOPE_LOOPBACK;  /* ::1 */
    if (a[0] == 0xFE && (a[1] & 0xC0u) == 0x80) return EP_SCOPE_LINK_LOCAL; /* fe80::/10 */
    if ((a[0] & 0xFEu) == 0xFC) return EP_SCOPE_PRIVATE;                    /* fc00::/7 */
    if (a[0] == 0xFF) return EP_SCOPE_MULTICAST;
    return EP_SCOPE_PUBLIC;
}

const char *ep_tcp_state_name(uint8_t state)
{
    /* MIB_TCP_STATE 1-12, as the MIB_TCPROW_OWNER_PID page names them */
    static const char *const names[] = {
        "CLOSED", "LISTEN", "SYN_SENT", "SYN_RCVD", "ESTABLISHED", "FIN_WAIT1",
        "FIN_WAIT2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT", "DELETE_TCB",
    };
    return state >= 1 && state <= 12 ? names[state - 1u] : NULL;
}

void ep_format_address(char *buf, size_t cap, uint8_t family, const uint8_t *a, uint16_t port)
{
    if (family == 4) {
        (void)snprintf(buf, cap, "%u.%u.%u.%u:%u", a[0], a[1], a[2], a[3], (unsigned)port);
        return;
    }
    /* IPv6, eight groups of hex, no "::" shortening: unambiguous and simple */
    (void)snprintf(buf, cap, "[%x:%x:%x:%x:%x:%x:%x:%x]:%u", (unsigned)(a[0] << 8 | a[1]), (unsigned)(a[2] << 8 | a[3]),
                   (unsigned)(a[4] << 8 | a[5]), (unsigned)(a[6] << 8 | a[7]), (unsigned)(a[8] << 8 | a[9]),
                   (unsigned)(a[10] << 8 | a[11]), (unsigned)(a[12] << 8 | a[13]), (unsigned)(a[14] << 8 | a[15]),
                   (unsigned)port);
}
