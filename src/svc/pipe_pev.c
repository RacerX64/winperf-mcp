/*
 * pipe_pev.c - the hello's "pev" object (Phase 7, P2-2): the service's process-event state,
 * built on the service side and checked on the proxy side as strictly as the rest of
 * pipe_proto.c (exact keys and types, every number in range). Pure; tests in
 * tests/test_pipe_proto.c and tests/fuzz/fuzz_pipe.c.
 */
#include "svc/pipe_proto.h"
#include "svc/pipe_proto_util.h"

bool pipe_pev_add(yyjson_mut_doc *doc, yyjson_mut_val *o, const procev_report *r)
{
    yyjson_mut_val *p = yyjson_mut_obj(doc), *arr = yyjson_mut_arr(doc);
    uint8_t i, n = r->unread_n < PROCEV_REPORT_UNREAD_MAX ? r->unread_n : (uint8_t)PROCEV_REPORT_UNREAD_MAX;
    if (p == NULL || arr == NULL || !yyjson_mut_obj_add_str(doc, p, "state", procev_state_name(r->state)) ||
        !yyjson_mut_obj_add_uint(doc, p, "win_error", r->win_error) || !yyjson_mut_obj_add_uint(doc, p, "step", r->step) ||
        !yyjson_mut_obj_add_uint(doc, p, "since_100ns", r->since_100ns)) {
        return false;
    }
    for (i = 0; i < n; i++) {
        yyjson_mut_val *e = yyjson_mut_obj(doc);
        if (e == NULL || !yyjson_mut_obj_add_uint(doc, e, "id", r->unread_id[i]) ||
            !yyjson_mut_obj_add_uint(doc, e, "version", r->unread_version[i]) || !yyjson_mut_arr_append(arr, e)) {
            return false;
        }
    }
    return yyjson_mut_obj_add_val(doc, p, "unread", arr) && yyjson_mut_obj_add_bool(doc, p, "unread_more", r->unread_more) &&
           yyjson_mut_obj_add_val(doc, o, "pev", p);
}

/* The hello's "pev", checked as strictly as the rest: exact keys and types, every number in
 * range, at most PROCEV_REPORT_UNREAD_MAX unread pairs. */
bool pipe_pev_decode(yyjson_val *v, procev_report *r)
{
    static const char *const keys[] = {"state", "win_error", "step", "since_100ns", "unread", "unread_more"};
    static const char *const pair_keys[] = {"id", "version"};
    yyjson_val *state, *since, *unread, *more, *e;
    uint32_t step, id, ver;
    size_t idx, max;
    if (!yyjson_is_obj(v) || !pipe_keys_ok(v, keys, sizeof keys / sizeof keys[0])) return false;
    state = yyjson_obj_get(v, "state");
    since = yyjson_obj_get(v, "since_100ns");
    unread = yyjson_obj_get(v, "unread");
    more = yyjson_obj_get(v, "unread_more");
    if (!yyjson_is_str(state) || !procev_state_from_name(yyjson_get_str(state), yyjson_get_len(state), &r->state) ||
        !pipe_get_u32(yyjson_obj_get(v, "win_error"), &r->win_error) || !pipe_get_u32(yyjson_obj_get(v, "step"), &step) ||
        step > 255u || !yyjson_is_uint(since) || !yyjson_is_arr(unread) ||
        yyjson_arr_size(unread) > PROCEV_REPORT_UNREAD_MAX || !yyjson_is_bool(more)) {
        return false;
    }
    r->step = (uint8_t)step;
    r->since_100ns = yyjson_get_uint(since);
    r->unread_more = yyjson_get_bool(more);
    yyjson_arr_foreach(unread, idx, max, e) {
        if (!yyjson_is_obj(e) || !pipe_keys_ok(e, pair_keys, 2u) || !pipe_get_u32(yyjson_obj_get(e, "id"), &id) || id > 65535u ||
            !pipe_get_u32(yyjson_obj_get(e, "version"), &ver) || ver > 255u) {
            return false;
        }
        r->unread_id[r->unread_n] = (uint16_t)id;
        r->unread_version[r->unread_n] = (uint8_t)ver;
        r->unread_n++;
    }
    r->present = true;
    return true;
}
