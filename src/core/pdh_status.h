/*
 * pdh_status.h - names and short meanings for PDH status codes, so a degraded[] reason
 * can say why a counter value was refused instead of only giving a hex number (Issue #14).
 *
 * Pure: the numeric values are written out here, so tests and the tools can use them
 * without <pdh.h>. pdh_set_win.c checks every value against the Windows SDK's <pdhmsg.h>
 * at compile time (_Static_assert), so a wrong number here stops the MSVC build.
 * Meanings: Microsoft Learn, "Checking PDH Interface Return Values" (read 2026-11-28),
 * shortened. COLLECTOR_NOTES section 4.
 */
#ifndef WP_CORE_PDH_STATUS_H
#define WP_CORE_PDH_STATUS_H

#include <stdint.h>

#define WP_PDH_CSTATUS_VALID_DATA          0x00000000u
#define WP_PDH_CSTATUS_NEW_DATA            0x00000001u
#define WP_PDH_CSTATUS_NO_MACHINE          0x800007D0u
#define WP_PDH_CSTATUS_NO_INSTANCE         0x800007D1u
#define WP_PDH_CSTATUS_ITEM_NOT_VALIDATED  0x800007D3u
#define WP_PDH_NO_DATA                     0x800007D5u
#define WP_PDH_CALC_NEGATIVE_DENOMINATOR   0x800007D6u
#define WP_PDH_CALC_NEGATIVE_TIMEBASE      0x800007D7u
#define WP_PDH_CALC_NEGATIVE_VALUE         0x800007D8u
#define WP_PDH_CSTATUS_NO_OBJECT           0xC0000BB8u
#define WP_PDH_CSTATUS_NO_COUNTER          0xC0000BB9u
#define WP_PDH_CSTATUS_INVALID_DATA        0xC0000BBAu
#define WP_PDH_CSTATUS_NO_COUNTERNAME      0xC0000BBFu
#define WP_PDH_CSTATUS_BAD_COUNTERNAME     0xC0000BC0u

/* "PDH_CSTATUS_INVALID_DATA", or NULL for a code not in the table. */
const char *pdh_status_name(uint32_t code);

/* A short plain-English meaning ("the raw value went backwards ..."), or NULL. */
const char *pdh_status_meaning(uint32_t code);

#endif
