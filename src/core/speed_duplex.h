/*
 * speed_duplex.h - an Ethernet adapter's "Speed & Duplex" setting and the speeds its driver
 * offers (Phase 10, item 1; owner's B1, 2026-12-04). speed_duplex_win.c reads the driver's
 * registry key; this pure part (speed_duplex.c, test_speed_duplex) decodes it.
 *
 * Source (Microsoft Learn, "Enumeration keywords", read 2026-12-04): the standardized keyword
 * *SpeedDuplex lists the "speed and duplex settings that a device supports" under the driver's
 * Ndi\params\*SpeedDuplex\enum; its values are 0 auto negotiation, 1 10 Mbps half, 2 10 Mbps full,
 * 3 100 Mbps half, 4 100 Mbps full, 5 1.0 Gbps half, 6 1.0 Gbps full, 7 10 Gbps full, 8 20 Gbps
 * full, 9 40 Gbps full, 10 100 Gbps full, and "speed values that are not specifically defined
 * already ... may be set as a number that is the value directly in Mbps", at least 1 000 (Intel
 * lists 2500 and 5000 that way). Nothing else is decoded: other values are counted, never guessed.
 *
 * Owner's conditions: read from the registry only, never the adapter's device; an unreadable key
 * is null with a degraded[] reason.
 */
#ifndef WP_CORE_SPEED_DUPLEX_H
#define WP_CORE_SPEED_DUPLEX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/arena.h"
#include "core/status.h"

/* An enum names a small set of integer constants, so code says SD_DUPLEX_FULL instead of 2. */
typedef enum sd_duplex { SD_DUPLEX_UNKNOWN = 0, SD_DUPLEX_HALF, SD_DUPLEX_FULL } sd_duplex;

/* One value of the keyword, decoded by Learn's table. */
typedef struct sd_value {
    bool recognised;   /* in the table (0-10) or a direct value of 1 000 Mbps or more */
    bool is_auto;      /* 0: auto negotiation */
    uint32_t mbps;     /* the speed when forced; 0 for auto or unrecognised */
    sd_duplex duplex;  /* unknown for auto, direct values (Learn gives no duplex) and unrecognised */
} sd_value;

/* Where the read stopped (speed_duplex_win.c fills it; the pure summary reads it). */
typedef enum sd_state {
    SD_READ = 0,       /* the key was read (the keyword may still be absent: has_keyword) */
    SD_NO_DEVICE,      /* no device node matched the interface */
    SD_UNREADABLE      /* a registry call was refused: `error` and `failed_call` say which */
} sd_state;

#define SD_MAX_OFFERED 32u /* values kept from the driver's list; more are counted, not decoded */

/* What was read, before decoding: the configured value and the driver's list, as the strings the
 * registry holds ("0", "4", "2500"). */
typedef struct sd_raw {
    sd_state state;
    uint32_t error;            /* Win32 error when SD_UNREADABLE */
    const char *failed_call;   /* e.g. "CM_Open_DevNode_Key" */
    bool has_keyword;          /* the driver defines *SpeedDuplex */
    bool has_setting;          /* a configured value was found */
    char setting[16];          /* the configured value as text */
    size_t offered_count;      /* entries in `offered` */
    size_t offered_more;       /* entries past SD_MAX_OFFERED, not decoded */
    char offered[SD_MAX_OFFERED][16];
} sd_raw;

/* The answer for one adapter (the tool's speed_duplex object). */
typedef struct sd_info {
    bool present;              /* false: the field is null (no keyword, no device, unreadable) */
    bool degraded;             /* true when null because something could not be read */
    const char *setting;       /* "auto", "forced" or "unrecognised"; NULL when no value is set */
    uint32_t setting_mbps;     /* 0 = null */
    sd_duplex setting_duplex;
    uint32_t max_offered_mbps; /* 0 = null: nothing in the list was a recognised speed */
    uint32_t offered_unrecognised;
} sd_info;

/* Read (with scratch memory from `a`) the adapter whose interface GUID is `guid` (speed_duplex_win.c): its device node in the Net
 * class, then its driver's software key with KEY_QUERY_VALUE / KEY_ENUMERATE_SUB_KEYS only. Never
 * opens the device. Every refusal is in `out` (state, error, failed_call); WP_OK unless the arena
 * is out of memory. */
wp_status speed_duplex_read(arena *a, const uint8_t guid[16], sd_raw *out);

/* Decode one value as text: digits only, no sign, no spaces, at most 10 digits, fits 32 bits.
 * Anything else is not recognised. */
sd_value speed_duplex_decode(const char *text);

/* Summarise a read. Pure. */
sd_info speed_duplex_summarise(const sd_raw *raw);

/* The degraded[] reason for an unreadable key or a missing device, written into `buf` (always
 * NUL-terminated); false when there is nothing to report. */
bool speed_duplex_reason(const sd_raw *raw, char *buf, size_t cap);

#endif
