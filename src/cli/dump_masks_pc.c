/*
 * dump_masks_pc.c - `--dump masks`, the part for rule A5 (this PC's name; Phase 12a item 1,
 * build\p12a-batch2.md): what A5 masked by place and by form, what is left after masking (must be
 * 0), and the lookalikes: parts of the name (4 characters or more, cut at case changes and digit
 * runs, as survey M1 did) found outside the whole name, counted before and after masking (must be
 * equal: A5 masks the whole name only). Counts only: no name and no part is ever printed.
 */
#include "cli/dump_masks_pc.h"

#include <string.h>

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }
static bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
static bool is_lower(char c) { return c >= 'a' && c <= 'z'; }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }

static bool ieq(const char *a, const char *b, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (lower(a[i]) != lower(b[i])) return false;
    }
    return true;
}

static size_t name_len(const char *p)
{
    size_t n = 0;
    while (n < EV_NAME_MAX && p[n] != '\0') n++;
    return n;
}

/* A part is kept once; the whole names are dropped afterwards (masks_pc_init). */
static void add_part(masks_pc *p, const char *s, size_t n)
{
    size_t i;
    if (n < 4u || n >= MASKS_PC_PART_MAX) return;
    for (i = 0; i < p->part_count; i++) {
        if (strlen(p->part[i]) == n && ieq(p->part[i], s, n)) return;
    }
    if (p->part_count >= MASKS_PC_PARTS) return;
    memcpy(p->part[p->part_count], s, n);
    p->part[p->part_count++][n] = '\0';
}

/* Pieces at case changes and digit runs ("AbcDef12" -> Abc, Def, 12), within each run of letters
 * and digits; every run of neighbouring pieces of 4 characters or more is a part. */
static void find_parts(masks_pc *p, const char *name)
{
    size_t n = name_len(name), seg = 0;
    while (seg < n) {
        size_t start[32], count = 0, i, a, b;
        while (seg < n && !(is_upper(name[seg]) || is_lower(name[seg]) || is_digit(name[seg]))) seg++;
        i = seg;
        while (i < n && (is_upper(name[i]) || is_lower(name[i]) || is_digit(name[i])) && count < 31u) {
            start[count++] = i;
            if (is_digit(name[i])) {
                while (i < n && is_digit(name[i])) i++;
            } else if (is_upper(name[i]) && i + 1u < n && is_upper(name[i + 1])) {
                while (i < n && is_upper(name[i]) && !(i + 1u < n && is_lower(name[i + 1]))) i++;
            } else {
                if (is_upper(name[i])) i++;
                while (i < n && is_lower(name[i])) i++;
            }
        }
        start[count] = i;
        for (a = 0; a < count; a++) {
            for (b = a + 1u; b <= count; b++) add_part(p, name + start[a], start[b] - start[a]);
        }
        seg = i == seg ? seg + 1u : i;
    }
}

void masks_pc_init(masks_pc *p, const ev_names *names)
{
    size_t k, i;
    memset(p, 0, sizeof *p);
    if (names == NULL) return;
    p->names = *names; /* a struct of arrays: the names are copied, not pointed to */
    for (k = 0; k < EV_NAME_COUNT; k++) find_parts(p, names->name[k]);
    /* A run of every piece is a whole name: dropped, since A5 masks those. */
    for (i = 0; i < p->part_count;) {
        size_t n = strlen(p->part[i]);
        bool whole = false;
        for (k = 0; k < EV_NAME_COUNT; k++) whole = whole || (name_len(names->name[k]) == n && ieq(names->name[k], p->part[i], n));
        if (whole) {
            memmove(p->part[i], p->part[p->part_count - 1u], MASKS_PC_PART_MAX);
            p->part_count--;
        } else {
            i++;
        }
    }
    p->ready = true;
}

/* Parts found in s[0..n) outside any whole-name occurrence (any case, anywhere). */
static uint64_t lookalikes(const masks_pc *p, const char *s, size_t n)
{
    uint64_t found = 0;
    size_t i, k, j;
    for (i = 0; i < p->part_count; i++) {
        size_t pl = strlen(p->part[i]);
        for (j = 0; j + pl <= n; j++) {
            bool inside = false;
            if (!ieq(s + j, p->part[i], pl)) continue;
            for (k = 0; k < EV_NAME_COUNT && !inside; k++) {
                size_t nl = name_len(p->names.name[k]), st;
                if (nl == 0u) continue;
                for (st = j + pl > nl ? j + pl - nl : 0; st <= j && st + nl <= n && !inside; st++) {
                    inside = ieq(s + st, p->names.name[k], nl);
                }
            }
            if (!inside) found++;
        }
    }
    return found;
}

void masks_pc_add(masks_pc *p, const ev_mask_stats *st, const char *before, size_t nb, const char *after, size_t na)
{
    size_t k;
    uint32_t total = 0;
    if (!p->ready) return;
    for (k = 0; k < EV_PC_PLACES; k++) {
        total += st->pc_name[k];
        p->place_replacements[k] += st->pc_name[k];
        if (st->pc_name[k] > 0u) p->place_messages[k]++;
    }
    for (k = 0; k < EV_NAME_COUNT; k++) p->form_replacements[k] += st->pc_name_form[k];
    if (total > 0u) p->messages++;
    p->found_before += ev_count_pc_names(before, nb, &p->names);
    {
        size_t left = ev_count_pc_names(after, na, &p->names);
        p->left_after += left;
        if (left > 0u) p->left_messages++;
    }
    p->lookalikes_before += lookalikes(p, before, nb);
    p->lookalikes_after += lookalikes(p, after, na);
}

bool masks_pc_json(yyjson_mut_doc *doc, yyjson_mut_val *root, const masks_pc *p)
{
    static const char *const forms[EV_NAME_COUNT] = {"netbios", "dns_host", "fully_qualified"};
    yyjson_mut_val *o = yyjson_mut_obj(doc), *places = yyjson_mut_obj(doc), *by_form = yyjson_mut_obj(doc);
    size_t k;
    if (o == NULL || places == NULL || by_form == NULL) return false;
    for (k = 0; k < EV_PC_PLACES; k++) {
        yyjson_mut_val *x = yyjson_mut_obj(doc);
        if (x == NULL || !yyjson_mut_obj_add_uint(doc, x, "messages", p->place_messages[k]) ||
            !yyjson_mut_obj_add_uint(doc, x, "replacements", p->place_replacements[k]) ||
            !yyjson_mut_obj_add_val(doc, places, ev_pc_place_names[k], x)) {
            return false;
        }
    }
    for (k = 0; k < EV_NAME_COUNT; k++) {
        if (!yyjson_mut_obj_add_uint(doc, by_form, forms[k], p->form_replacements[k])) return false;
    }
    return yyjson_mut_obj_add_bool(doc, o, "names_known", p->ready) &&
           yyjson_mut_obj_add_uint(doc, o, "messages", p->messages) &&
           yyjson_mut_obj_add_val(doc, o, "by_place", places) &&
           yyjson_mut_obj_add_val(doc, o, "by_form", by_form) &&
           yyjson_mut_obj_add_uint(doc, o, "found_before_masking", p->found_before) &&
           yyjson_mut_obj_add_uint(doc, o, "left_after_masking", p->left_after) &&
           yyjson_mut_obj_add_uint(doc, o, "left_after_masking_messages", p->left_messages) &&
           yyjson_mut_obj_add_uint(doc, o, "name_parts_searched", p->part_count) &&
           yyjson_mut_obj_add_uint(doc, o, "lookalikes_before", p->lookalikes_before) &&
           yyjson_mut_obj_add_uint(doc, o, "lookalikes_after", p->lookalikes_after) &&
           yyjson_mut_obj_add_val(doc, root, "pc_name", o);
}
