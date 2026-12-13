/*
 * cfg_edit.h - add this program's entry to an AI client's JSON configuration, or take it out
 * again, changing nothing else (Phase 13, decision 5; build\p13-batch1.md).
 *
 * The entry is
 *     "<name>": {"command": "<the installed exe>", "args": ["--stdio"]}
 * in the object `mcpServers`. Both functions work on text in memory and write nothing to disk.
 *
 * What they promise (tests/test_cfg_edit.c, tests/fuzz/fuzz_cfg.c):
 *   - Every byte of the original outside the edit stays where it was: the result is the
 *     original with one run of bytes inserted (add) or one run removed (remove).
 *   - Before a result is returned it gets a second opinion: the original and the result are
 *     both read by yyjson, a different JSON reader from cfg_json.c, and must be equal once the
 *     entry is set aside. If not, nothing is returned (CFG_CHECK_FAILED).
 *   - On any refusal `*out_len` is 0 and `out` holds nothing to use.
 *   - Adding and then removing gives back the original, byte for byte.
 *   - Whose entry it is (DESIGN.md D22): an entry of that name is this program's own while
 *     its "command" still names the same file as the command given (cfg_same_path). Arguments
 *     the person added (--no-log-file, the ping options) and keys a client added do not make it
 *     someone else's. An entry whose command names anything else is never removed and never
 *     changed (CFG_CHANGED).
 */
#ifndef WP_SETUP_CFG_EDIT_H
#define WP_SETUP_CFG_EDIT_H

#include "setup/cfg_json.h"

/* The longest path of the installed exe this code writes (UTF-8 bytes, before escaping). */
#define CFG_COMMAND_MAX 1024u
/* Room the result needs beyond the original, at most. */
#define CFG_ADD_ROOM (6u * CFG_COMMAND_MAX + 256u)

/* Adds the entry. `command`: the exe's full path, UTF-8. `*created_servers`: true when the file
 * had no mcpServers and one was added for the entry (cfg_remove takes it away again when told).
 * CFG_EXISTS when an entry of that name is there already, whatever it holds. */
cfg_status cfg_add(const char *text, size_t len, const char *name, const char *command, cfg_work *work,
                   char *out, size_t cap, size_t *out_len, bool *created_servers);

/* Do the two spellings name the same file, as far as text can tell? '/' and '\\' alike, runs
 * of separators as one, A to Z without regard to case, trailing spaces and dots dropped; every
 * other character identical (cfg_path.c says what that leaves out, and why). */
bool cfg_same_path(const char *a, const char *b);

/* Removes the entry, whole, if its command still names `command`'s file. `created_servers`:
 * what cfg_add reported; then an mcpServers that holds nothing else is removed with it.
 * `*more` (may be NULL): the entry held more than cfg_add wrote - other arguments, or a key
 * other than "command", "args" and the "disabled" a client adds. */
cfg_status cfg_remove(const char *text, size_t len, const char *name, const char *command, bool created_servers,
                      cfg_work *work, char *out, size_t cap, size_t *out_len, bool *more);

/* Is the entry there, and does its command still name `command`'s file? CFG_OK: yes (`*more`
 * as for cfg_remove). CFG_ABSENT, CFG_CHANGED, or why the file is refused. */
cfg_status cfg_check(const char *text, size_t len, const char *name, const char *command, cfg_work *work, bool *more);

/* Replaces the text of the entry's "command" with `new_command` and changes nothing else: the
 * arguments and every other key of the entry stay as they are (cfg_setcmd.c). The entry's
 * command must still name `old_command`'s file (else CFG_CHANGED). The result is the original
 * with one run of bytes replaced, and gets the same second opinion as add and remove. */
cfg_status cfg_set_command(const char *text, size_t len, const char *name, const char *old_command,
                           const char *new_command, cfg_work *work, char *out, size_t cap, size_t *out_len);

#endif
