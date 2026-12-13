/*
 * procev_parse.h - read one Kernel-Process start or stop event (Phase 7, D20; design 2.2).
 * Pure: no Windows headers, no allocation, no global state. The Windows side
 * (procev_win.c) works out which provider an event came from and hands over the bytes.
 *
 * Every read is checked against the event's data length first. Layouts come from one table
 * per event version, measured on the owner's PC with TDH (COLLECTOR_NOTES 20):
 *   ProcessStart  id 1 version 4
 *   ProcessStop   id 2 version 2
 * Any other version of those ids is never read: it is reported as PROCEV_UNSUPPORTED with
 * its id and version, so the caller can count it, say so in `history`, and fall back to
 * snapshot events (design 2.2). Image names are cut to the file name here (D16: no paths).
 */
#ifndef WP_CORE_PROCEV_PARSE_H
#define WP_CORE_PROCEV_PARSE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROCEV_NAME_CAP 48u   /* the history ring's name size: 47 bytes of UTF-8 and a zero */

/* Which provider an event came from; decided by GUID on the Windows side. */
typedef enum procev_source {
    PROCEV_SRC_KERNEL_PROCESS = 0,  /* {22FB2CD6-0E7B-422B-A0C7-2FAD1FD0E716} */
    PROCEV_SRC_LOST_EVENT,          /* {6A399AE0-4BC6-4DE9-870B-3657F8947E7E}, ETW's own */
    PROCEV_SRC_OTHER
} procev_source;

typedef enum procev_result {
    PROCEV_PARSED = 0,    /* `out` holds a start or a stop */
    PROCEV_LOST_MARKER,   /* ETW says events or buffers were lost (opcode in `out->lost_opcode`) */
    PROCEV_IGNORED,       /* another provider, or a Kernel-Process event we do not use */
    PROCEV_UNSUPPORTED,   /* a start or stop at a version with no table here: not read */
    PROCEV_MALFORMED      /* a supported version whose bytes do not fit its table */
} procev_result;

typedef enum procev_kind { PROCEV_KIND_NONE = 0, PROCEV_KIND_START = 1, PROCEV_KIND_STOP = 2 } procev_kind;

/* What the Windows side passes in. `data` may be NULL only when `len` is 0. */
typedef struct procev_raw {
    uint8_t source;       /* procev_source */
    uint16_t id;          /* EventDescriptor.Id */
    uint8_t version;      /* EventDescriptor.Version */
    uint8_t opcode;       /* EventDescriptor.Opcode */
    const uint8_t *data;  /* UserData */
    size_t len;           /* UserDataLength */
} procev_raw;

/* One process start or stop. Fields a kind does not carry are 0. */
typedef struct procev_event {
    uint8_t kind;              /* procev_kind */
    uint8_t lost_opcode;       /* PROCEV_LOST_MARKER: 32 events lost, 33 buffer lost, 34 file */
    uint32_t pid;
    uint64_t seq;              /* ProcessSequenceNumber: unique per process until reboot */
    uint64_t create_100ns;     /* CreateTime, FILETIME (UTC), 100 ns */
    uint32_t parent_pid;       /* start only */
    uint64_t parent_seq;       /* start only */
    uint32_t session_id;       /* start only */
    uint64_t exit_100ns;       /* stop only: ExitTime */
    uint32_t exit_code;        /* stop only */
    char name[PROCEV_NAME_CAP];/* the file name only, UTF-8, always zero-terminated */
    bool name_cut;             /* longer than 47 bytes, cut at a character boundary */
} procev_event;

/*
 * Read `raw` into `out`. `out` is always fully written (zeroed first), whatever the result.
 * On PROCEV_UNSUPPORTED, `out->kind` says which event it was, so the caller can report
 * "start version N" without reading anything else.
 */
procev_result procev_parse(const procev_raw *raw, procev_event *out);

/*
 * The words for an unread event, the same in the log, `server_info` and `history`:
 * "start (id 1) version 5: not read", "stop (id 2) version 3: not read", or "event id 9
 * version 1: not read" for any other id. Always zero-terminated when cap > 0; returns the
 * length it wrote (cut to fit).
 */
size_t procev_unread_text(char *buf, size_t cap, uint16_t id, uint8_t version);

/*
 * The (id, version) pairs seen unread since the service started, so the log says each one once
 * (design 12.4: "once per change of state"), not again at every session restart. Zero it to
 * start. procev_unread_note returns true when the pair is new: the caller logs it. When the
 * table is full, one more call returns true once with `*overflow` set ("and more"), then false.
 */
#define PROCEV_UNREAD_KEPT 8u
typedef struct procev_unread_set {
    struct {
        uint16_t id;
        uint8_t version;
    } seen[PROCEV_UNREAD_KEPT];
    uint32_t n;
    bool overflowed;
} procev_unread_set;

bool procev_unread_note(procev_unread_set *set, uint16_t id, uint8_t version, bool *overflow);

#endif
