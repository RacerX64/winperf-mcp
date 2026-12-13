/* pv_versions.c - see pv_versions.h. Pure. */
#include "tools/pv_versions.h"

#include <stdio.h>
#include <string.h>

const char *const pv_version_fields[5] = {"file_version", "file_version_parts", "product_version",
                                          "product_version_parts", "product_name"};
#define names pv_version_fields

static bool add_text(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool read, const char *v)
{
    return read && v != NULL ? yyjson_mut_obj_add_strcpy(doc, o, key, v) : yyjson_mut_obj_add_null(doc, o, key);
}

static bool add_parts(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, bool read, const uint16_t p[4])
{
    yyjson_mut_val *arr;
    size_t i;
    if (!read) {
        return yyjson_mut_obj_add_null(doc, o, key);
    }
    if ((arr = yyjson_mut_arr(doc)) == NULL) {
        return false;
    }
    for (i = 0; i < 4; i++) {
        if (!yyjson_mut_arr_add_uint(doc, arr, p[i])) {
            return false;
        }
    }
    return yyjson_mut_obj_add_val(doc, o, key, arr);
}

bool versions_add(yyjson_mut_doc *doc, yyjson_mut_val *o, const file_version *v)
{
    bool read = fv_outcome_of(v) == FV_READ;
    return add_text(doc, o, names[0], read, v->file_version) && add_parts(doc, o, names[1], read && v->fixed, v->file_parts) &&
           add_text(doc, o, names[2], read, v->product_version) &&
           add_parts(doc, o, names[3], read && v->fixed, v->product_parts) &&
           add_text(doc, o, names[4], read, v->product_name);
}

static bool needs_note(const file_version *v)
{
    fv_outcome k = fv_outcome_of(v);
    return k == FV_NO_PATH || k == FV_SKIPPED || k == FV_UNREADABLE;
}

wp_status versions_degraded(envelope *env, tool_call *call, const file_version *v)
{
    char reason[200];
    size_t i;
    wp_status st;
    if (!needs_note(v)) {
        return WP_OK;
    }
    fv_reason(v, reason, sizeof reason);
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        if ((st = envelope_degraded(env, call, names[i], reason)) != WP_OK) {
            return st;
        }
    }
    return WP_OK;
}

void versions_tally_init(versions_tally *t)
{
    memset(t, 0, sizeof *t);
}

void versions_tally_add(versions_tally *t, const file_version *v)
{
    char reason[200];
    size_t i;
    if (!needs_note(v)) {
        return;
    }
    fv_reason(v, reason, sizeof reason);
    for (i = 0; i < t->n; i++) {
        size_t a = strlen(t->reason[i]), b = strlen(reason); /* lengths first (the lint's rule) */
        if (a == b && memcmp(t->reason[i], reason, a) == 0) {
            t->count[i]++;
            return;
        }
    }
    if (t->n < VERSIONS_REASONS) {
        (void)snprintf(t->reason[t->n], sizeof t->reason[t->n], "%s", reason);
        t->count[t->n++] = 1;
    } else {
        t->other++;
    }
}

wp_status versions_tally_flush(const versions_tally *t, envelope *env, tool_call *call, const char *list,
                               const char *noun)
{
    char field[64], reason[260];
    size_t i, f;
    wp_status st;
    for (i = 0; i <= t->n; i++) {
        if (i < t->n) {
            (void)snprintf(reason, sizeof reason, "%s (%u of the %s shown)", t->reason[i], (unsigned)t->count[i], noun);
        } else if (t->other > 0) {
            (void)snprintf(reason, sizeof reason, "version not read for %u more of the %s shown, for other reasons",
                           (unsigned)t->other, noun);
        } else {
            break;
        }
        for (f = 0; f < sizeof names / sizeof names[0]; f++) {
            (void)snprintf(field, sizeof field, "%s.%s", list, names[f]);
            if ((st = envelope_degraded(env, call, field, reason)) != WP_OK) {
                return st;
            }
        }
    }
    return WP_OK;
}
