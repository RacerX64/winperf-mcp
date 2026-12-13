/*
 * pv_versions.h - the five version fields shared by process_detail, services_overview and
 * startup_items (Phase 9, item 4; owner's batch 4, 2026-12-03; core/file_version.h):
 * file_version, file_version_parts, product_version, product_version_parts, product_name.
 *
 *  - read as given: the five fields, each null when the file lacks it;
 *  - no version information in the file: five nulls and no degraded[] entry;
 *  - no known program path, skipped (not a local fixed drive), unreadable: five nulls and a
 *    degraded[] entry; in the list tools one entry per reason with how many rows it covers.
 */
#ifndef WP_TOOLS_PV_VERSIONS_H
#define WP_TOOLS_PV_VERSIONS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/file_version.h"
#include "tools/envelope.h"
#include "tools/tool.h"

/* The description text the three tools share (owner's wording, batch 4 item 0). */
#define WP_VERSION_NOTE                                                                                     \
    "file_version, file_version_parts, product_version, product_version_parts and product_name come "     \
    "from the program file's version information, self-reported by its maker (anyone can write any "      \
    "version). A version identifies the release, to look up known problems for it: quote the text "       \
    "(file_version, product_version) when matching an advisory, and compare with the numbers. Compare "    \
    "part by part as numbers, never as text or decimals: 5.54 is newer than 5.9. Each *_parts entry is "  \
    "[major, minor, build, revision], 16 bits each, so a build above 65535 wraps and the numbers can "     \
    "differ from the text. All five null with no degraded[] entry means the file has no version "         \
    "information. Versions are read only from files on local fixed drives; a network path, mapped drive " \
    "or removable media is skipped with a degraded[] reason."

/* Add the five fields to `o`: the values when read, else nulls. False if out of memory. */
bool versions_add(yyjson_mut_doc *doc, yyjson_mut_val *o, const file_version *v);

/* The five field names, in output order. */
extern const char *const pv_version_fields[5];

/* process_detail: the five fields' degraded[] entry for one read, if it needs one. */
wp_status versions_degraded(envelope *env, tool_call *call, const file_version *v);

/* The list tools: count rows per reason, then one degraded[] entry per reason. */
#define VERSIONS_REASONS 8u
typedef struct versions_tally {
    char reason[VERSIONS_REASONS][200];
    uint32_t count[VERSIONS_REASONS];
    size_t n;
    uint32_t other;           /* rows past VERSIONS_REASONS distinct reasons */
} versions_tally;

void versions_tally_init(versions_tally *t);
void versions_tally_add(versions_tally *t, const file_version *v);
/* `list` is the list's name ("services", "items"), `noun` its rows ("services", "entries"). */
wp_status versions_tally_flush(const versions_tally *t, envelope *env, tool_call *call, const char *list,
                               const char *noun);

#endif
