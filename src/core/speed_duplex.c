/* speed_duplex.c - the pure part of speed_duplex.h. */
#include "core/speed_duplex.h"

#include <stdio.h>
#include <string.h>

/* Learn's table, values 1-10 (0 is auto negotiation). Index = value. */
static const struct { uint32_t mbps; sd_duplex duplex; } k_table[11] = {
    {0u, SD_DUPLEX_UNKNOWN},                                  /* 0: auto, handled apart */
    {10u, SD_DUPLEX_HALF},     {10u, SD_DUPLEX_FULL},
    {100u, SD_DUPLEX_HALF},    {100u, SD_DUPLEX_FULL},
    {1000u, SD_DUPLEX_HALF},   {1000u, SD_DUPLEX_FULL},
    {10000u, SD_DUPLEX_FULL},  {20000u, SD_DUPLEX_FULL},
    {40000u, SD_DUPLEX_FULL},  {100000u, SD_DUPLEX_FULL},
};

/* Text to a number by hand, so nothing is accepted that is not plain decimal digits. */
static bool parse_u32(const char *s, uint32_t *out)
{
    uint64_t v = 0;
    size_t i;
    if (s == NULL || s[0] == '\0') return false;
    for (i = 0; s[i] != '\0'; i++) {
        if (i == 10 || s[i] < '0' || s[i] > '9') return false; /* at most 10 digits */
        v = v * 10u + (uint64_t)(s[i] - '0');
    }
    if (v > UINT32_MAX) return false;
    *out = (uint32_t)v;
    return true;
}

sd_value speed_duplex_decode(const char *text)
{
    sd_value r;
    uint32_t v;
    memset(&r, 0, sizeof r);
    if (!parse_u32(text, &v)) return r;
    if (v == 0u) {
        r.recognised = true;
        r.is_auto = true;
    } else if (v <= 10u) {
        r.recognised = true;
        r.mbps = k_table[v].mbps;
        r.duplex = k_table[v].duplex;
    } else if (v >= 1000u) { /* "the value directly in Mbps", at least 1 000 */
        r.recognised = true;
        r.mbps = v;
    }
    return r;
}

sd_info speed_duplex_summarise(const sd_raw *raw)
{
    sd_info info;
    size_t i;
    memset(&info, 0, sizeof info);
    if (raw->state != SD_READ) {
        info.degraded = true;
        return info;
    }
    if (!raw->has_keyword) {
        return info; /* the driver has no such setting: null, no reason (owner's B1) */
    }
    info.present = true;
    if (raw->has_setting) {
        sd_value s = speed_duplex_decode(raw->setting);
        if (!s.recognised) {
            info.setting = "unrecognised";
        } else if (s.is_auto) {
            info.setting = "auto";
        } else {
            info.setting = "forced";
            info.setting_mbps = s.mbps;
            info.setting_duplex = s.duplex;
        }
    }
    for (i = 0; i < raw->offered_count && i < SD_MAX_OFFERED; i++) {
        sd_value o = speed_duplex_decode(raw->offered[i]);
        if (!o.recognised) {
            info.offered_unrecognised++;
        } else if (!o.is_auto && o.mbps > info.max_offered_mbps) {
            info.max_offered_mbps = o.mbps;
        }
    }
    info.offered_unrecognised += (uint32_t)raw->offered_more; /* not decoded, so not recognised */
    return info;
}

bool speed_duplex_reason(const sd_raw *raw, char *buf, size_t cap)
{
    int n = -1;
    if (cap == 0) return false;
    buf[0] = '\0';
    if (raw->state == SD_UNREADABLE) {
        n = snprintf(buf, cap, "the adapter's driver settings could not be read (%s, Win32 error %lu)",
                     raw->failed_call != NULL ? raw->failed_call : "registry", (unsigned long)raw->error);
    } else if (raw->state == SD_NO_DEVICE) {
        n = snprintf(buf, cap, "no device found for this interface");
    }
    return n > 0;
}
