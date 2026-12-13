/*
 * devdriver.h - the driver installed for a device, from its device properties (Phase 10, item 6a;
 * measured first with `--dump driver`, contract pending). devdriver_win.c reads the properties;
 * this pure part (devdriver.c, tests/test_devdriver.c) turns the version text into numbers.
 *
 * Sources (Microsoft Learn, read 2026-12-04):
 *  - CM_Get_DevNode_PropertyW "retrieves a device instance property" for a device instance
 *    "bound to the local machine"; ulFlags reserved, 0. No device handle is opened.
 *  - DEVPKEY_Device_DriverProvider (string): "the name of the provider of the driver package",
 *    from the INF's Provider directive.
 *  - DEVPKEY_Device_DriverVersion (string) and DEVPKEY_Device_DriverDate (FILETIME): from the
 *    INF's DriverVer directive, "the version of the driver that is currently installed" and "the
 *    date of the driver"; DriverVer: "Each of w, x, y, and z must be an integer that is greater
 *    than or equal to zero and less than 65535."
 *  - DEVPKEY_Device_InstallDate (FILETIME): "when the device instance was last installed"; "This
 *    time stamp value changes for each successive update of the device driver", including
 *    through Windows Update. DEVPKEY_Device_FirstInstallDate: the first install.
 * These properties belong to every device instance, not only network adapters.
 *
 * Owner's 6a (2026-12-04): disk_net_activity's physical rows carry provider, version, its four
 * numbers, the date and the last install time; null with no degraded[] entry when the interface
 * has no device, null with an entry when the read is refused. Provider and version are text from
 * a driver package: cleaned as untrusted text when read.
 */
#ifndef WP_CORE_DEVDRIVER_H
#define WP_CORE_DEVDRIVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

#define DD_TEXT_MAX 128u       /* bytes of cleaned UTF-8 kept of each text property */

/* One property's outcome: read, absent (CR_NO_SUCH_VALUE), or refused with a Win32 error. */
typedef enum dd_outcome { DD_READ = 0, DD_ABSENT, DD_FAILED } dd_outcome;

/* Whether the interface's device was found (devdriver_read_for). */
typedef enum dd_state {
    DD_FOUND = 0,
    DD_NO_DEVICE,                   /* no present network device names this interface */
    DD_UNREADABLE                   /* a call was refused before a match: failed_call, error */
} dd_state;

/* Property indexes, in the order of devdriver_prop_names. */
enum { DD_P_FRIENDLY, DD_P_DESC, DD_P_PROVIDER, DD_P_VERSION, DD_P_DATE, DD_P_INSTALL, DD_P_FIRST, DD_P_INF };

typedef struct dd_info {
    dd_state state;
    const char *failed_call;        /* DD_UNREADABLE: which call */
    uint32_t list_error;            /* DD_UNREADABLE: its Win32 error */
    char description[DD_TEXT_MAX];  /* FriendlyName, else DeviceDesc: the adapter's name */
    char cfg_id[40];                /* the driver key's NetCfgInstanceId ("{GUID}"), "" if none */
    char provider[DD_TEXT_MAX];
    char version[DD_TEXT_MAX];
    char inf[64];                   /* DEVPKEY_Device_DriverInfPath, e.g. "oem12.inf" */
    uint64_t driver_date;           /* FILETIME, 0 when absent */
    uint64_t install_date;
    uint64_t first_install_date;
    dd_outcome outcome[8];          /* per property, in the order of devdriver_prop_names */
    uint32_t error[8];              /* Win32 error when DD_FAILED */
    uint64_t read_us;               /* time to read this device's properties */
} dd_info;

#define DD_PROP_COUNT 8u
extern const char *const devdriver_prop_names[DD_PROP_COUNT];

typedef struct dd_list {
    dd_info *items;
    size_t count;
    uint32_t error;                 /* the device list's error, 0 if it was read */
    const char *failed_call;
} dd_list;

/* "10.80.20.407" -> {10, 80, 20, 407}: exactly four decimal parts, each 0-65535, nothing else
 * (no spaces, signs or leading '+'). False, parts untouched, for anything else. */
bool devdriver_version_parts(const char *text, uint32_t parts[4]);

/* Why a row's driver is null with a degraded[] entry: the device list or a match refused
 * (DD_UNREADABLE), or one of the four properties the tool reports (provider, version, date,
 * install date) refused. False when there is nothing to report (found and read, or no device). */
bool devdriver_reason(const dd_info *d, char *buf, size_t cap);

/* Every present device of the Net class (devdriver_win.c). */
wp_status devdriver_read_net(arena *a, dd_list *out);

/* The present Net-class device whose driver key's NetCfgInstanceId is the interface `guid`
 * (netif_row.guid), read as above (devdriver_win.c). Never fails but for memory. */
wp_status devdriver_read_for(arena *a, const uint8_t guid[16], dd_info *out);

#endif
