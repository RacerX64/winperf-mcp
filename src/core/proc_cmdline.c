/*
 * proc_cmdline.c - the pure parts of proc_cmdline.h: stage names, the FNV-1a hash, the
 * bounds check of the answer NtQueryInformationProcess gives (pc_parse, in
 * proc_cmdline_parse.h), and the visible text (pc_finish). No Windows calls, so
 * test_proc_cmdline and the tool tests cover them.
 */
#include "core/proc_cmdline.h"
#include "core/proc_cmdline_parse.h"

#include <string.h>

#include "core/text.h"

const char *pc_stage_name(pc_stage s)
{
    switch (s) {
    case PC_STAGE_DONE:
        return "done";
    case PC_STAGE_UNAVAILABLE:
        return "NtQueryInformationProcess not found in ntdll";
    case PC_STAGE_OPEN:
        return "OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)";
    case PC_STAGE_NOT_SAME:
        return "pid reused";
    case PC_STAGE_QUERY:
        return "NtQueryInformationProcess(ProcessCommandLineInformation)";
    case PC_STAGE_MALFORMED:
        return "answer out of bounds";
    }
    return "unknown";
}

size_t pc_visible_units(const uint16_t *units, size_t count)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (units[i] == 0u) {
            return i;
        }
    }
    return count;
}

uint32_t pc_fnv32(const uint16_t *units, size_t count)
{
    uint32_t h = 2166136261u; /* FNV-1a 32-bit offset basis */
    size_t i;
    for (i = 0; i < count; i++) {
        /* Little-endian bytes of each UTF-16 unit, low byte first, as Windows stores them. */
        h = (h ^ (uint32_t)(units[i] & 0xFFu)) * 16777619u;
        h = (h ^ (uint32_t)(units[i] >> 8)) * 16777619u;
    }
    return h;
}

/* UTF-16 to UTF-8, by hand so the tests run it too. A surrogate pair is one character of
 * four bytes; a lone half of a pair is written as '?' (text_clean keeps it). At most 3 bytes
 * per unit, so `dst` needs count * 3 + 1 bytes. Returns the bytes written. */
static size_t utf16_to_utf8(const uint16_t *u, size_t count, char *dst)
{
    size_t i, n = 0;
    for (i = 0; i < count; i++) {
        uint32_t cp = u[i];
        if (cp >= 0xD800u && cp <= 0xDBFFu && i + 1u < count && u[i + 1u] >= 0xDC00u && u[i + 1u] <= 0xDFFFu) {
            cp = 0x10000u + ((cp - 0xD800u) << 10) + (uint32_t)(u[i + 1u] - 0xDC00u);
            i++;
        } else if (cp >= 0xD800u && cp <= 0xDFFFu) {
            dst[n++] = '?';
            continue;
        }
        if (cp < 0x80u) {
            dst[n++] = (char)cp;
        } else if (cp < 0x800u) {
            dst[n++] = (char)(0xC0u | (cp >> 6));
            dst[n++] = (char)(0x80u | (cp & 0x3Fu));
        } else if (cp < 0x10000u) {
            dst[n++] = (char)(0xE0u | (cp >> 12));
            dst[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            dst[n++] = (char)(0x80u | (cp & 0x3Fu));
        } else {
            dst[n++] = (char)(0xF0u | (cp >> 18));
            dst[n++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
            dst[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            dst[n++] = (char)(0x80u | (cp & 0x3Fu));
        }
    }
    dst[n] = '\0';
    return n;
}

wp_status pc_finish(arena *a, const uint16_t *units, size_t count, unsigned flags, size_t max_chars,
                    proc_cmdline *out)
{
    /* The owner's rule: nothing after the first NUL is shown, counted or hashed. */
    size_t visible = pc_visible_units(units, count);
    size_t take = visible, n, cap;
    char *raw;

    out->stage = PC_STAGE_DONE;
    out->error = 0;
    out->chars = (uint32_t)visible;
    out->nul_cut = visible < count;
    out->fnv32 = pc_fnv32(units, visible);
    out->text = NULL;
    out->cut = false;
    out->text_raw = NULL;
    out->text_raw_len = 0;
    out->text_raw_short = false;
    if ((flags & PC_WANT_TEXT) == 0u) {
        return WP_OK;
    }
    /* Two units per character is enough even if every character is a surrogate pair; never
     * end on the first half of a pair. Only what can be shown is converted. */
    if (take > max_chars * 2u) {
        take = max_chars * 2u;
        if (take > 0u && units[take - 1u] >= 0xD800u && units[take - 1u] <= 0xDBFFu) {
            take--;
        }
    }
    raw = arena_alloc(a, take * 3u + 1u);
    cap = max_chars * 4u + 1u;
    out->text = arena_alloc(a, cap);
    if (raw == NULL || out->text == NULL) {
        return WP_ERR_NOMEM;
    }
    n = utf16_to_utf8(units, take, raw);
    raw[n] = '\0';
    out->text_raw = raw;
    out->text_raw_len = n;
    out->text_raw_short = take < visible;
    out->cut = text_clean(out->text, cap, raw, n, max_chars, TEXT_KEEP_SPACES) || take < visible;
    return WP_OK;
}

bool pc_parse(const unsigned char *buf, size_t size, uint64_t buf_addr, size_t *offset, size_t *units)
{
    /* The answer starts with a UNICODE_STRING (x64 layout: USHORT Length in bytes, USHORT
     * MaximumLength, 4 bytes of padding, then the 8-byte Buffer pointer), followed by the
     * text it points at. Nothing here is trusted: the pointer must land inside `buf`, after
     * the header, and the text must end inside `buf`. memcpy reads the fields, so `buf`
     * needs no particular alignment. */
    uint16_t length;
    uint64_t text_addr;
    if (buf == NULL || size < PC_US_SIZE) {
        return false;
    }
    memcpy(&length, buf, sizeof length);
    memcpy(&text_addr, buf + 8, sizeof text_addr);
    if ((length & 1u) != 0u) {
        return false; /* half a UTF-16 unit */
    }
    if (length == 0u) {
        *offset = PC_US_SIZE;
        *units = 0;
        return true; /* an empty command line; the pointer may be anything */
    }
    if (text_addr < buf_addr + PC_US_SIZE || text_addr - buf_addr > size ||
        (uint64_t)length > (uint64_t)size - (text_addr - buf_addr)) {
        return false;
    }
    if (((text_addr - buf_addr) & 1u) != 0u) {
        return false; /* UTF-16 text on an odd byte */
    }
    *offset = (size_t)(text_addr - buf_addr);
    *units = (size_t)length / 2u;
    return true;
}
