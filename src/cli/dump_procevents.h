/*
 * dump_procevents.h - the two halves of `--dump procevents` (Phase 7 Step 0,
 * build\p7-design.md section 4): dump_procevents_agg.c runs on the ETW consumer thread and
 * fills a `pev_agg`; dump_procevents.c starts the session, waits, stops it, then reads the
 * `pev_agg` (only after the consumer thread has ended, so nothing is shared while it runs).
 */
#ifndef WP_CLI_DUMP_PROCEVENTS_H
#define WP_CLI_DUMP_PROCEVENTS_H

#include "cli/dump_args.h"
#include "core/procev_win.h"

#include <tdh.h> /* TRACE_EVENT_INFO and the TDH_INTYPE_ values (tdh.lib, System32) */

#define PEV_KEYS 32u        /* distinct (event id, version) pairs kept */
#define PEV_PROPS 32u       /* top-level properties kept per pair */
#define PEV_TIME_PROPS 4u   /* FILETIME properties whose values are studied */
#define PEV_SAMPLES 16u     /* raw values kept per time property */
#define PEV_NAME 64u
#define PEV_PAYLOADS 4u     /* per pair: the first three events, and the longest one seen */
#define PEV_PAYLOAD_MAX 2048u /* bytes kept of each; a longer one is marked cut */

typedef struct pev_prop {
    char name[PEV_NAME];
    uint16_t intype;        /* TDH_INTYPE_* */
    uint16_t outtype;       /* TDH_OUTTYPE_* */
    uint32_t flags;         /* PROPERTY_FLAGS */
    uint32_t size;          /* TdhGetPropertySize for the first event of this pair */
    int32_t offset;         /* bytes from the start of UserData; -1 once a size is unknown */
} pev_prop;

/* One event's UserData exactly as delivered: the parser's unit-test fixtures (design 2.2)
 * are made from these, one per (id, version), after the paths in them are masked. */
typedef struct pev_payload {
    uint16_t header_flags;   /* EventHeader.Flags: says whether pointers are 32 or 64 bits */
    uint16_t length;         /* UserDataLength */
    bool cut;                /* longer than PEV_PAYLOAD_MAX; only the start is kept */
    uint8_t bytes[PEV_PAYLOAD_MAX];
} pev_payload;

/* Which provider a (id, version) pair came from. */
typedef enum pev_source { PEV_KERNEL_PROCESS = 0, PEV_LOST_EVENT, PEV_OTHER } pev_source;

typedef struct pev_key {
    uint8_t source;            /* pev_source */
    uint16_t id;
    uint8_t version;
    uint8_t opcode;
    uint64_t keyword;
    uint64_t count;
    uint32_t user_bytes_first; /* UserDataLength of the first event seen */
    uint32_t layout_status;    /* TdhGetEventInformation's result for the first event */
    uint32_t prop_count;       /* TopLevelPropertyCount */
    pev_prop props[PEV_PROPS];
    bool layout_done;
    pev_payload payloads[PEV_PAYLOADS]; /* [0..2] the first three, [3] the longest */
    uint32_t payload_count;             /* of the first three */
} pev_key;

/* What the values of one FILETIME property say about its resolution (owner's question). */
typedef struct pev_time {
    char name[PEV_NAME];
    uint64_t count;
    uint64_t zero;            /* 0: not set (a stop event's field on a start, for example) */
    uint64_t not_whole_us;    /* value % 10 != 0: finer than a microsecond */
    uint64_t not_whole_ms;    /* value % 10 000 != 0 */
    uint64_t off_tick;        /* value % 156 250 != 0: not on a 15.625 ms clock tick */
    uint64_t samples[PEV_SAMPLES];
    uint32_t sample_count;
} pev_time;

/* A union puts its members in the same memory; here it makes the byte buffer aligned like
 * TRACE_EVENT_INFO, which TDH writes into it. */
typedef union pev_info_buf {
    TRACE_EVENT_INFO info;
    unsigned char bytes[16384];
} pev_info_buf;

typedef struct pev_agg {
    bool tdh;                 /* parse every property of every event (the cost ceiling) */
    uint64_t qpc_frequency;
    uint64_t events;
    volatile LONG64 delivered; /* the same count, read by the main thread while the consumer runs:
                                * InterlockedIncrement64 / InterlockedCompareExchange64 */
    uint64_t lost_markers[3]; /* Lost_Event opcodes 32, 33, 34 */
    pev_key keys[PEV_KEYS];
    uint32_t key_count;
    uint64_t key_overflow;    /* events of pairs beyond PEV_KEYS */
    pev_time times[PEV_TIME_PROPS];
    uint32_t time_count;
    uint64_t tdh_failed;      /* events whose information or a property TDH refused */
    uint64_t *delay_us;       /* event timestamp to callback, per event (capped) */
    size_t delay_cap, delay_n;
    uint64_t *tdh_cycles;     /* the TDH section's cycles, per event (capped) */
    size_t tdh_cap, tdh_n;
    uint64_t tdh_cycles_total;
    uint64_t layout_cycles_total; /* first event of each pair: not part of either cost */
    pev_info_buf info;
    unsigned char value[1024];
} pev_agg;

/* The consumer thread's callback (procev_callback); `context` is the pev_agg. */
void pev_on_event(const EVENT_RECORD *rec, void *context);

/* dump_procevents_out.c: add the events, their layouts, the time resolution, the delivery
 * delay and the cost to the output. `per_us` is the measured cycles per microsecond,
 * `timer_cyc` what one cycle read costs, `consumer_cycles` the thread's final total. */
bool pev_add_results(dump_ctx *ctx, const pev_agg *a, uint32_t seconds, double per_us, double timer_cyc,
                     uint64_t consumer_cycles);

#endif
