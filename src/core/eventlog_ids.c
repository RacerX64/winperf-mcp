/*
 * eventlog_ids.c - device instance IDs masked in event message text (eventlog.h,
 * ev_mask_instance_ids; owner's decision, 2026-12-04, after the survey of 30 days of the owner's
 * logs). Pure: tests/test_eventlog.c and tests/fuzz/fuzz_instance_ids.c.
 *
 * A device instance ID is ENUMERATOR\device-part\instance-part, e.g.
 * PCI\VEN_10DE&DEV_2803&SUBSYS_51731462&REV_A1\4&22a14bb8&0&0008. The instance part can be a
 * serial number (USB, USBSTOR) or a hardware address (some network adapters, Bluetooth), the same
 * class as drive serials and the access point address, which this server never reports. So:
 *   - the instance part is always replaced with '*' (generated IDs are not told from serials);
 *   - in the device part, a standalone run of exactly 12 hex digits is replaced with '*': classic
 *     and LE Bluetooth put the device address there (BTHENUM\Dev_AABBCCDDEEFF\...,
 *     BTHLE\Dev_aabbccddeeff\...). "Standalone": not next to another hex digit, and not inside
 *     braces, so GUIDs ({...-00805f9b34fb}) and VEN_/DEV_ fields stay;
 *   - the enumerator must be one of a fixed list, in any letter case (the survey could not show
 *     how USB or Bluetooth IDs are written), except ROOT, matched in upper case only, so the WMI
 *     namespace root\cimv2\... stays;
 *   - it must start the text or follow whitespace, ( " ' = [ < : or "\Enum\" (an ID inside a
 *     registry path); any other character before it (a letter, \ or /) means no match, which
 *     leaves file, registry, NT and UNC paths alone.
 * The parts end at whitespace or one of " ' , ; ) ] > < and a NUL; the instance part also at a
 * further backslash; a full stop ending the instance part is kept as the sentence's.
 *
 * In place: the result is never longer, so it is written over the input from the left (the write
 * position never passes the read position). The characters before the read position may already
 * be overwritten, so the last six characters *read* are kept apart (`hist`) for the boundary test.
 * Called after ev_mask_sids and before the cut.
 */
#include "core/eventlog.h"

#include <string.h>

static const char *const enumerators[] = {
    "PCI", "USB", "USBSTOR", "HID", "BTHENUM", "BTHLE", "BTHLEDEVICE", "BTH", "BTHHFENUM", "SWD",
    "DISPLAY", "MONITOR", "SCSI", "ACPI", "ACPI_HAL", "HDAUDIO", "INTELAUDIO", "STORAGE", "NVME", "UMB",
    "SD", "SDBUS", "USBPRINT", "WSDPRINT", "WPDBUSENUMROOT", "SWMUXBUS", "UEFI", "VMBUS", "COMPOSITEBUS",
    "USB4", "IDE", "HTREE", "TS_USB_HUB_ENUMERATOR",
};

static char upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c; }

static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }

/* Where a part stops (besides the backslash between parts). */
static bool ends_part(char c)
{
    return c == '\0' || is_space(c) || c == '"' || c == '\'' || c == ',' || c == ';' || c == ')' || c == ']' ||
           c == '>' || c == '<';
}

static bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

/* The last six characters read, oldest first; n of them are real (fewer at the start). */
typedef struct hist6 {
    char c[6];
    size_t n;
} hist6;

static void hist_push(hist6 *h, char c)
{
    memmove(h->c, h->c + 1, 5u);
    h->c[5] = c;
    if (h->n < 6u) h->n++;
}

/* May an ID start after these characters? */
static bool boundary_ok(const hist6 *h)
{
    char p;
    if (h->n == 0u) return true;
    p = h->c[5];
    if (is_space(p) || p == '(' || p == '"' || p == '\'' || p == '=' || p == '[' || p == '<' || p == ':') return true;
    if (p == '\\' && h->n == 6u) { /* ...\Enum\PCI\...: a registry path to a device */
        return h->c[0] == '\\' && upper(h->c[1]) == 'E' && upper(h->c[2]) == 'N' && upper(h->c[3]) == 'U' &&
               upper(h->c[4]) == 'M';
    }
    return false;
}

static bool is_enumerator(const char *s, size_t n)
{
    size_t i, k;
    if (n == 4u && memcmp(s, "ROOT", 4u) == 0) return true; /* upper case only: root\cimv2 stays */
    for (i = 0; i < sizeof enumerators / sizeof enumerators[0]; i++) {
        if (strlen(enumerators[i]) != n) continue;
        for (k = 0; k < n && upper(s[k]) == enumerators[i][k]; k++) {
        }
        if (k == n) return true;
    }
    return false;
}

/* Is s[i..i+12) a standalone 12-hex-digit run inside [from, to), outside braces (depth 0)? */
static bool hex12_at(const char *s, size_t from, size_t to, size_t i, int depth)
{
    size_t k;
    if (depth != 0 || i + 12u > to) return false;
    if (i > from && is_hex(s[i - 1u])) return false;
    for (k = 0; k < 12u; k++) {
        if (!is_hex(s[i + k])) return false;
    }
    return i + 12u == to || !is_hex(s[i + 12u]);
}

size_t ev_mask_instance_ids(char *s, size_t len)
{
    size_t r = 0, w = 0;
    hist6 h;
    memset(&h, 0, sizeof h);
    while (r < len) {
        size_t e = r, d, d_end, x, x_end, i;
        int depth = 0;
        bool alpha = (s[r] >= 'A' && s[r] <= 'Z') || (s[r] >= 'a' && s[r] <= 'z');
        if (alpha && boundary_ok(&h)) {
            while (e < len && e - r <= 24u &&
                   ((upper(s[e]) >= 'A' && upper(s[e]) <= 'Z') || (s[e] >= '0' && s[e] <= '9') || s[e] == '_')) {
                e++;
            }
        }
        if (e == r || e >= len || s[e] != '\\' || !is_enumerator(s + r, e - r)) {
            hist_push(&h, s[r]);
            s[w++] = s[r++];
            continue;
        }
        d = e + 1u; /* the device part */
        for (d_end = d; d_end < len && s[d_end] != '\\' && !ends_part(s[d_end]); d_end++) {
        }
        x = d_end + 1u; /* the instance part */
        if (d_end == d || d_end >= len || s[d_end] != '\\') {
            hist_push(&h, s[r]);
            s[w++] = s[r++];
            continue;
        }
        for (x_end = x; x_end < len && s[x_end] != '\\' && !ends_part(s[x_end]); x_end++) {
        }
        if (x_end > x && s[x_end - 1u] == '.') x_end--; /* a sentence's full stop */
        if (x_end == x) {
            hist_push(&h, s[r]);
            s[w++] = s[r++];
            continue;
        }
        /* Read what follows needs before anything is written: all of it lies at or after r >= w. */
        for (i = x_end >= r + 6u ? x_end - 6u : r; i < x_end; i++) hist_push(&h, s[i]);
        for (i = r; i <= e; i++) s[w++] = s[i]; /* the enumerator and its backslash, as written */
        for (i = d; i < d_end;) {
            if (s[i] == '{') depth++;
            if (s[i] == '}' && depth > 0) depth--;
            if (hex12_at(s, d, d_end, i, depth)) {
                s[w++] = '*';
                i += 12u;
            } else {
                s[w++] = s[i++];
            }
        }
        s[w++] = '\\';
        s[w++] = '*';
        r = x_end;
    }
    return w;
}
