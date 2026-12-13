/*
 * proc_cmdline_parse.h - pure helpers behind proc_cmdline_win.c, separate so the tests can
 * reach them without Windows (proc_cmdline.c).
 */
#ifndef WP_CORE_PROC_CMDLINE_PARSE_H
#define WP_CORE_PROC_CMDLINE_PARSE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* sizeof(UNICODE_STRING) on x64; checked against winternl.h in proc_cmdline_win.c. */
#define PC_US_SIZE 16u

/* The visible length: the index of the first NUL (U+0000) in `units`, or `count` if none. */
size_t pc_visible_units(const uint16_t *units, size_t count);

/* FNV-1a 32 over UTF-16 units taken as little-endian bytes. */
uint32_t pc_fnv32(const uint16_t *units, size_t count);

/*
 * Check the answer of NtQueryInformationProcess(ProcessCommandLineInformation): `buf` holds
 * `size` bytes that Windows filled, and lives at address `buf_addr` (so the UNICODE_STRING's
 * Buffer pointer can be checked against it). On success, the text is the `units` UTF-16
 * units starting `offset` bytes into `buf`. False when anything points outside `buf`.
 */
bool pc_parse(const unsigned char *buf, size_t size, uint64_t buf_addr, size_t *offset, size_t *units);

#endif
