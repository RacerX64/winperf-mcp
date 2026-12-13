/*
 * reg_record.h - this program's record of the client registrations it made (Phase 13,
 * decision 5; the owner's conditions of 2026-12-07).
 *
 * It is what makes the undo exact: `--unregister-client` and uninstall remove an entry only
 * when the record says this program wrote it, and only if it is still as written. The record
 * is one small JSON file in the user's own folder, %LOCALAPPDATA%\winperf-mcp\registrations.json.
 *
 * It holds only what this program wrote: which file it edited, the command it wrote there,
 * whether it added the mcpServers object, and the name of the backup it made. Nothing read
 * from a client's file is ever stored in it.
 *
 * Pure: the text in memory. Tests: tests/test_reg.c.
 */
#ifndef WP_SETUP_REG_RECORD_H
#define WP_SETUP_REG_RECORD_H

#include <stdbool.h>
#include <stddef.h>

#include "setup/cfg_edit.h"

#define REG_NAME "winperf"   /* the entry's name in every client */
#define REG_PATH_MAX 1024u   /* a path as UTF-8, with its ending zero */
#define REG_RECORD_MAX 16384u

/* The clients the installer writes to (decision 5). ChatGPT desktop is not one: shown steps. */
typedef enum reg_client_id { REG_CLAUDE_DESKTOP = 0, REG_ANTIGRAVITY, REG_CLIENT_COUNT } reg_client_id;

typedef struct reg_client {
    const char *name;    /* on the command line: claude-desktop, antigravity */
    const char *shown;   /* in sentences */
    const char *process; /* its program's file name without .exe, lower case */
} reg_client;

/* The client of that id; NULL for an unknown one. */
const reg_client *reg_client_of(reg_client_id id);
/* The id of a client named on the command line, or REG_CLIENT_COUNT. */
reg_client_id reg_client_named(const char *name);
/* Is `process_name` (as Windows gives it, e.g. "Claude.exe") that client's program? */
bool reg_client_is_process(const reg_client *c, const char *process_name);

typedef struct reg_entry {
    bool present;                      /* this program registered itself with the client */
    bool created_servers;              /* and added the mcpServers object to do it */
    char file[REG_PATH_MAX];           /* the file it edited */
    char command[CFG_COMMAND_MAX + 1]; /* the exe path it wrote */
    char backup[REG_PATH_MAX];         /* the backup it made, or "" */
} reg_entry;

typedef struct reg_record {
    reg_entry e[REG_CLIENT_COUNT];
} reg_record;

/* Do two security descriptors, as Windows writes them in text (SDDL: "O:<owner>D:<flags>(<rule>)..."),
 * give the same owner and the same access rules? Compared as text, except that the two flags
 * Windows sets or leaves out by itself when rules are inherited ("AI", "AR") do not count;
 * "P" (inheritance blocked) does. Used to check that a file written beside a client's file,
 * and then put in its place, is protected exactly as the original was. */
bool reg_sddl_same(const char *a, const char *b);

/* The record as JSON text in out[0..cap). The length, or 0 if it does not fit. */
size_t reg_record_write(const reg_record *r, char *out, size_t cap);

/* Reads a record. An empty text is an empty record. False for anything this program would not
 * have written: the caller then stops and says so, and never overwrites it. */
bool reg_record_read(const char *text, size_t len, reg_record *r);

#endif
