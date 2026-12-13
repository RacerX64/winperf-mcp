/*
 * history_name.c - see history_name.h.
 */
#include "tools/history_name.h"

#include <stdio.h>
#include <string.h>

#include "core/hist_name.h"

wp_status history_name_arg(arg_reader *r, bool metric_processes, history_name *n)
{
    const char *raw = NULL, *why = NULL;
    size_t len = 0;
    wp_status st;
    memset(n, 0, sizeof *n);
    st = arg_string(r, "name", HIST_NAME_IN_BYTES, &raw, &len);
    if (st != WP_OK || raw == NULL) return st;
    if (!metric_processes) {
        (void)snprintf(r->error, sizeof r->error, "invalid input name: only with metric=processes");
        return WP_ERR_INVALID;
    }
    if (!hist_name_parse(raw, len, n->name, &n->cut, &why)) {
        /* The reason only: the input itself is not echoed (it failed the rules). */
        (void)snprintf(r->error, sizeof r->error, "invalid input name: %s", why);
        return WP_ERR_INVALID;
    }
    n->given = true;
    return WP_OK;
}

yyjson_mut_val *history_name_json(yyjson_mut_doc *doc, const history_name *n, size_t matches)
{
    yyjson_mut_val *o;
    char note[160];
    if (!n->given) return yyjson_mut_null(doc);
    if ((o = yyjson_mut_obj(doc)) == NULL) return NULL;
    (void)snprintf(note, sizeof note, "no process with this name started or exited in the period");
    if (!yyjson_mut_obj_add_strcpy(doc, o, "name", n->name) || !yyjson_mut_obj_add_bool(doc, o, "cut", n->cut) ||
        !(matches == 0u ? yyjson_mut_obj_add_strcpy(doc, o, "note", note) : yyjson_mut_obj_add_null(doc, o, "note"))) {
        return NULL;
    }
    return o;
}
