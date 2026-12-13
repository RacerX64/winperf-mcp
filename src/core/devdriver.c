/*
 * devdriver.c - the pure part of devdriver.h: a driver version's text as four numbers.
 */
#include "core/devdriver.h"

#include <stdio.h>

const char *const devdriver_prop_names[DD_PROP_COUNT] = {
    "FriendlyName", "DeviceDesc", "DriverProvider", "DriverVersion",
    "DriverDate", "InstallDate", "FirstInstallDate", "DriverInfPath",
};

bool devdriver_version_parts(const char *text, uint32_t parts[4])
{
    uint32_t v[4] = {0, 0, 0, 0};
    size_t part = 0, digits = 0;
    const char *p;
    if (text == NULL) return false;
    for (p = text;; p++) {
        if (*p >= '0' && *p <= '9') {
            v[part] = v[part] * 10u + (uint32_t)(*p - '0');
            if (++digits > 5u || v[part] > 65535u) return false;
        } else if ((*p == '.' || *p == '\0') && digits > 0u) {
            if (*p == '\0') break;
            if (++part == 4u) return false; /* a fifth part */
            digits = 0;
        } else {
            return false;
        }
    }
    if (part != 3u) return false;
    parts[0] = v[0];
    parts[1] = v[1];
    parts[2] = v[2];
    parts[3] = v[3];
    return true;
}

bool devdriver_reason(const dd_info *d, char *buf, size_t cap)
{
    static const int tool_props[] = {DD_P_PROVIDER, DD_P_VERSION, DD_P_DATE, DD_P_INSTALL};
    size_t i;
    if (d->state == DD_UNREADABLE) {
        (void)snprintf(buf, cap, "driver not read: %s failed (Win32 error %u)",
                       d->failed_call != NULL ? d->failed_call : "a device call", (unsigned)d->list_error);
        return true;
    }
    if (d->state != DD_FOUND) return false;
    for (i = 0; i < sizeof tool_props / sizeof tool_props[0]; i++) {
        int k = tool_props[i];
        if (d->outcome[k] == DD_FAILED) {
            (void)snprintf(buf, cap, "driver not read: the %s property was refused (Win32 error %u)",
                           devdriver_prop_names[k], (unsigned)d->error[k]);
            return true;
        }
    }
    return false;
}
