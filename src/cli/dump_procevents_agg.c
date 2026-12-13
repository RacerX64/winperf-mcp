/*
 * dump_procevents_agg.c - the consumer-thread half of `--dump procevents` (Phase 7 Step 0).
 *
 * For every event: count it under its (id, version), measure how late it arrived, and (when
 * `tdh` is on) read every top-level property through TDH, timing that work with this
 * thread's cycle counter. The first event of each (id, version) also records the layout TDH
 * reports, name by name, with sizes and offsets: the per-version offset tables (design 2.2)
 * are written from this output and the manifest, never from memory.
 *
 * Sources (Microsoft Learn): TdhGetEventInformation, TRACE_EVENT_INFO, EVENT_PROPERTY_INFO,
 * TdhGetPropertySize, TdhGetProperty, PROPERTY_DATA_DESCRIPTOR, EVENT_HEADER.
 */
#include "cli/dump_procevents.h"

#include <string.h>

#include "core/sampler_sys.h"

#define TICK_100NS 156250u /* 15.625 ms */

static void wide_to_utf8(const wchar_t *w, char *out, size_t cap)
{
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) <= 0) {
        out[0] = '\0';
    }
}

static const wchar_t *prop_name(const TRACE_EVENT_INFO *info, ULONG i)
{
    return (const wchar_t *)((const BYTE *)info + info->EventPropertyInfoArray[i].NameOffset);
}

/* A property is "simple" when it is one value, not a struct and not an array (a fixed array
 * size is in `count`, a variable one is flagged PropertyParamCount): only then is its size
 * enough to find the next property's offset in this event. A string's size varies from event
 * to event; the layout shows its in-type, so the offset table can tell. */
static bool is_simple(const EVENT_PROPERTY_INFO *pi)
{
    return (pi->Flags & (PropertyStruct | PropertyParamCount)) == 0 && pi->count == 1;
}

static bool is_time(const EVENT_PROPERTY_INFO *pi)
{
    return (pi->Flags & PropertyStruct) == 0 &&
           (pi->nonStructType.InType == TDH_INTYPE_FILETIME ||
            (pi->nonStructType.InType == TDH_INTYPE_UINT64 && pi->nonStructType.OutType == TDH_OUTTYPE_DATETIME));
}

static ULONG property_size(PEVENT_RECORD rec, const wchar_t *name, ULONG *size)
{
    PROPERTY_DATA_DESCRIPTOR d;
    d.PropertyName = (ULONGLONG)(ULONG_PTR)name;
    d.ArrayIndex = ULONG_MAX;
    d.Reserved = 0;
    return TdhGetPropertySize(rec, 0, NULL, 1, &d, size);
}

static ULONG property_value(PEVENT_RECORD rec, const wchar_t *name, ULONG size, BYTE *out)
{
    PROPERTY_DATA_DESCRIPTOR d;
    d.PropertyName = (ULONGLONG)(ULONG_PTR)name;
    d.ArrayIndex = ULONG_MAX;
    d.Reserved = 0;
    return TdhGetProperty(rec, 0, NULL, 1, &d, size, out);
}

static uint8_t source_of(const EVENT_HEADER *h)
{
    if (IsEqualGUID(&h->ProviderId, &procev_provider_guid)) return PEV_KERNEL_PROCESS;
    if (IsEqualGUID(&h->ProviderId, &procev_lost_event_guid)) return PEV_LOST_EVENT;
    return PEV_OTHER;
}

static pev_key *find_key(pev_agg *a, uint8_t source, const EVENT_DESCRIPTOR *d)
{
    uint32_t i;
    for (i = 0; i < a->key_count; i++) {
        if (a->keys[i].source == source && a->keys[i].id == d->Id && a->keys[i].version == d->Version &&
            (source != PEV_LOST_EVENT || a->keys[i].opcode == d->Opcode)) {
            return &a->keys[i];
        }
    }
    if (a->key_count == PEV_KEYS) {
        return NULL;
    }
    a->keys[a->key_count].source = source;
    a->keys[a->key_count].id = d->Id;
    a->keys[a->key_count].version = d->Version;
    a->keys[a->key_count].opcode = d->Opcode;
    a->keys[a->key_count].keyword = d->Keyword;
    return &a->keys[a->key_count++];
}

static pev_time *find_time(pev_agg *a, const wchar_t *name)
{
    char utf8[PEV_NAME];
    uint32_t i;
    wide_to_utf8(name, utf8, sizeof utf8);
    for (i = 0; i < a->time_count; i++) {
        if (strcmp(a->times[i].name, utf8) == 0) {
            return &a->times[i];
        }
    }
    if (a->time_count == PEV_TIME_PROPS) {
        return NULL;
    }
    memcpy(a->times[a->time_count].name, utf8, sizeof utf8);
    return &a->times[a->time_count++];
}

static void note_time(pev_agg *a, const wchar_t *name, uint64_t v)
{
    pev_time *t = find_time(a, name);
    if (t == NULL) {
        return;
    }
    t->count++;
    if (v == 0) {
        t->zero++;
        return;
    }
    t->not_whole_us += v % 10u != 0;
    t->not_whole_ms += v % 10000u != 0;
    t->off_tick += v % TICK_100NS != 0;
    if (t->sample_count < PEV_SAMPLES) {
        t->samples[t->sample_count++] = v;
    }
}

static void keep_payload(pev_payload *p, const EVENT_RECORD *rec)
{
    size_t n = rec->UserDataLength < PEV_PAYLOAD_MAX ? rec->UserDataLength : PEV_PAYLOAD_MAX;
    p->header_flags = rec->EventHeader.Flags;
    p->length = rec->UserDataLength;
    p->cut = rec->UserDataLength > PEV_PAYLOAD_MAX;
    if (n > 0 && rec->UserData != NULL) {
        memcpy(p->bytes, rec->UserData, n);
    }
}

/* The first three payloads of a pair, and the longest seen (long image names test the
 * parser's bounds checks best). */
static void note_payload(pev_key *k, const EVENT_RECORD *rec)
{
    if (k->payload_count < PEV_PAYLOADS - 1u) {
        keep_payload(&k->payloads[k->payload_count++], rec);
    }
    if (rec->UserDataLength > k->payloads[PEV_PAYLOADS - 1u].length) {
        keep_payload(&k->payloads[PEV_PAYLOADS - 1u], rec);
    }
}

/* The first event of a pair: its layout as TDH reports it. */
static void capture_layout(pev_agg *a, pev_key *k, PEVENT_RECORD rec)
{
    ULONG size = (ULONG)sizeof a->info.bytes;
    const TRACE_EVENT_INFO *info = &a->info.info;
    int32_t offset = 0;
    ULONG i;

    k->layout_done = true;
    k->user_bytes_first = rec->UserDataLength;
    k->layout_status = TdhGetEventInformation(rec, 0, NULL, &a->info.info, &size);
    if (k->layout_status != ERROR_SUCCESS) {
        return;
    }
    k->prop_count = info->TopLevelPropertyCount;
    for (i = 0; i < info->TopLevelPropertyCount && i < PEV_PROPS; i++) {
        const EVENT_PROPERTY_INFO *pi = &info->EventPropertyInfoArray[i];
        pev_prop *p = &k->props[i];
        ULONG psize = 0;
        wide_to_utf8(prop_name(info, i), p->name, sizeof p->name);
        p->flags = (uint32_t)pi->Flags;
        if ((pi->Flags & PropertyStruct) == 0) {
            p->intype = pi->nonStructType.InType;
            p->outtype = pi->nonStructType.OutType;
        }
        p->offset = offset;
        if (property_size(rec, prop_name(info, i), &psize) == ERROR_SUCCESS) {
            p->size = psize;
        }
        if (offset < 0 || !is_simple(pi) || p->size == 0) {
            offset = -1; /* every later offset is unknown */
        } else {
            offset += (int32_t)psize;
        }
    }
}

/* Every top-level property, through TDH: the upper bound on parsing cost. FILETIME values
 * are studied on the way. */
static void parse_all(pev_agg *a, PEVENT_RECORD rec)
{
    ULONG size = (ULONG)sizeof a->info.bytes;
    const TRACE_EVENT_INFO *info = &a->info.info;
    ULONG i;
    if (TdhGetEventInformation(rec, 0, NULL, &a->info.info, &size) != ERROR_SUCCESS) {
        a->tdh_failed++;
        return;
    }
    for (i = 0; i < info->TopLevelPropertyCount; i++) {
        const EVENT_PROPERTY_INFO *pi = &info->EventPropertyInfoArray[i];
        ULONG psize = 0;
        if (property_size(rec, prop_name(info, i), &psize) != ERROR_SUCCESS || psize > sizeof a->value ||
            property_value(rec, prop_name(info, i), psize, a->value) != ERROR_SUCCESS) {
            a->tdh_failed++;
            continue;
        }
        if (is_time(pi) && psize == 8u) {
            uint64_t v;
            memcpy(&v, a->value, sizeof v);
            note_time(a, prop_name(info, i), v);
        }
    }
}

void pev_on_event(const EVENT_RECORD *crec, void *context)
{
    pev_agg *a = context;
    /* TDH takes a non-const pointer but does not change the record. */
    PEVENT_RECORD rec = (PEVENT_RECORD)crec;
    LARGE_INTEGER now;
    pev_key *k;

    QueryPerformanceCounter(&now);
    a->events++;
    (void)InterlockedIncrement64(&a->delivered);
    if (a->delay_n < a->delay_cap) {
        int64_t ticks = now.QuadPart - rec->EventHeader.TimeStamp.QuadPart;
        a->delay_us[a->delay_n++] = ticks > 0 ? (uint64_t)ticks * 1000000u / a->qpc_frequency : 0u;
    }
    {
        uint8_t src = source_of(&rec->EventHeader);
        UCHAR op = rec->EventHeader.EventDescriptor.Opcode;
        if (src == PEV_LOST_EVENT && op >= PROCEV_LOST_EVENT && op <= PROCEV_LOST_FILE) {
            a->lost_markers[op - PROCEV_LOST_EVENT]++;
        }
        k = find_key(a, src, &rec->EventHeader.EventDescriptor);
    }
    if (k == NULL) {
        a->key_overflow++;
        return;
    }
    k->count++;
    note_payload(k, rec);
    if (!k->layout_done) {
        uint64_t c0 = sampler_thread_cycles();
        capture_layout(a, k, rec);
        a->layout_cycles_total += sampler_thread_cycles() - c0;
    }
    if (a->tdh) {
        uint64_t c0 = sampler_thread_cycles();
        uint64_t c1;
        parse_all(a, rec);
        c1 = sampler_thread_cycles();
        a->tdh_cycles_total += c1 - c0;
        if (a->tdh_n < a->tdh_cap) {
            a->tdh_cycles[a->tdh_n++] = c1 - c0;
        }
    }
}
