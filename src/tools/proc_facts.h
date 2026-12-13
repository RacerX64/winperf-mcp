/*
 * proc_facts.h - process_detail's handle-based fields (docs/TOOLS.md section 3): image_path,
 * package, priority_class, affinity_mask and eco_qos from a proc_info (core/proc_info.h),
 * each null with its own degraded[] entry when Windows refused it.
 */
#ifndef WP_TOOLS_PROC_FACTS_H
#define WP_TOOLS_PROC_FACTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/eventlog.h"
#include "core/proc_info.h"
#include "tools/envelope.h"
#include "tools/tool.h"

/* Add `key`: `src` cleaned (core/text.h; `flags` TEXT_KEEP_SPACES for paths) and cut to
 * `max_chars`, or null when `src` is NULL. Scratch memory from `a`. False if out of memory. */
bool proc_facts_add_text(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *src,
                         size_t max_chars, unsigned flags, arena *a);

/* Phase 12a item 2, rule P1 (build\p12a-batch3.md): this PC's names for the masks, from the
 * collector ops (all empty when the call has no context: protocol-only tests). */
void tool_pc_names(const tool_call *call, ev_names *out);

/* Add `key` from text from other software that holds a path or a command, shown through the masks:
 * `raw` masked (ev_mask_text), cleaned (`flags`) and cut to `max_chars` (core/privacy_text.h); null
 * when `raw` is NULL. *cut (may be NULL) is set when the text was cut. False if out of memory. */
bool proc_facts_add_shown(yyjson_mut_doc *doc, yyjson_mut_val *o, const char *key, const char *raw,
                          size_t max_chars, unsigned flags, arena *a, const ev_names *names, bool *cut);

/* The reason the limited open failed, worded as for the five fields (pid 0, a reused pid,
 * withheld by the service, access denied, any other error), so that a later field refused
 * for the same reason joins the same degraded[] entry. */
void proc_facts_open_reason(const proc_info *pi, uint32_t pid, char *buf, size_t cap);

/* Add the five fields to env->data, and their degraded[] entries. `pid` only words the
 * reasons (pid 0 is the System Idle Process). */
wp_status proc_facts_add(tool_call *call, envelope *env, const proc_info *pi, uint32_t pid);

#endif
