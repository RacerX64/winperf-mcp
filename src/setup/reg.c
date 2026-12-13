/*
 * reg.c - reg.h: the order of the steps, and every sentence the person reads.
 *
 * Nothing here formats a byte of the client's file into a message: the messages are fixed
 * text, the client's name, the file's path, and this program's own path.
 */
#include "setup/reg.h"

#include <stdio.h>
#include <string.h>

static void sayf(const reg_ops *o, const char *fmt, const char *a, const char *b)
{
    char line[2 * REG_PATH_MAX + 600];
    (void)snprintf(line, sizeof line, fmt, a, b);
    o->say(o->ctx, line);
}

void reg_say_steps(const reg_ops *o, const reg_client *c, const char *command)
{
    sayf(o, "To add it by hand in %s: open the app's own MCP server settings and add a server named " REG_NAME
            " whose command is%s", c->shown, "");
    sayf(o, "    %s", command, "");
    o->say(o->ctx, "  with the one argument --stdio. (If the path above shows a *, put your user folder's name there.)");
}

/* D22: a file that is zero bytes long, or holds only white space, is an empty configuration.
 * (Seen: a freshly installed Antigravity has a 0-byte mcp_config.json.) The editor is then
 * given "{}", so the entry can be added; removing it again leaves "{}", not zero bytes: the one
 * case where the file does not come back byte for byte. Anything else that is not valid JSON is
 * refused as before.
 *
 * `*text` is what the editor reads: the file's bytes, or the two characters "{}". The bytes
 * that were read stay as they are in m->text: the backup is compared with them afterwards
 * (reg_file_win.c), so writing "{}" over them made the backup of a white-space file fail
 * (CI, 2026-12-10). */
static reg_file read_file(const reg_ops *o, const reg_mem *m, const char **text, size_t *len)
{
    reg_file f = o->read(o->ctx, m->text, m->cap, len);
    size_t i;
    *text = m->text;
    if (f != REG_FILE_OK) return f;
    for (i = 0; i < *len; i++) {
        char ch = m->text[i];
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') return f;
    }
    *text = "{}";
    *len = 2;
    return f;
}

static const char *file_reason(reg_file f)
{
    switch (f) {
    case REG_FILE_ABSENT: return "its configuration file was not found";
    case REG_FILE_LINK: return "its configuration file, or the folder it is in, is a link to somewhere else";
    case REG_FILE_NOT_ORDINARY: return "its configuration file is not an ordinary, writable file";
    case REG_FILE_TOO_LARGE: return "its configuration file is larger than 1 MiB";
    case REG_FILE_UNREADABLE: return "its configuration file could not be read";
    case REG_FILE_OK:
    default: return "ok";
    }
}

static int refuse(const reg_ops *o, const reg_client *c, const char *why, const char *command)
{
    sayf(o, "%s: nothing was changed, because %s.", c->shown, why);
    if (command != NULL) reg_say_steps(o, c, command);
    return REG_REFUSED;
}

/* Steps 6 to 9 for a new text already worked out. `backup`: where the backup's path goes. */
static int replace_file(const reg_ops *o, const reg_client *c, const char *new_text, size_t new_len, char *backup,
                        size_t backup_cap)
{
    backup[0] = '\0';
    if (o->backup(o->ctx, backup, backup_cap) != WP_OK) {
        backup[0] = '\0';
        sayf(o, "%s: the backup could not be made and checked, so the file was not touched.%s", c->shown, "");
        return REG_FAILED;
    }
    if (o->write_temp(o->ctx, new_text, new_len) != WP_OK) {
        o->discard_temp(o->ctx);
        o->drop_backup(o->ctx, backup);
        backup[0] = '\0';
        sayf(o, "%s: the new file could not be written beside the original with the same security, so the original "
                "was not touched. The temporary file and the backup were removed.%s", c->shown, "");
        return REG_FAILED;
    }
    if (o->running(o->ctx)) { /* it was started while this ran */
        o->discard_temp(o->ctx);
        o->drop_backup(o->ctx, backup);
        backup[0] = '\0';
        sayf(o, "%s was started while this ran, so its file was not touched. Close it and run this again.%s", c->shown, "");
        return REG_REFUSED;
    }
    if (o->commit(o->ctx) != WP_OK) {
        o->discard_temp(o->ctx);
        o->drop_backup(o->ctx, backup);
        backup[0] = '\0';
        sayf(o, "%s: the new file could not take the original's place, so the original is as it was. The temporary "
                "file and the backup were removed.%s", c->shown, "");
        return REG_FAILED;
    }
    if (o->verify(o->ctx, new_text, new_len) != WP_OK) {
        sayf(o, "%s: the file was replaced, but it does not read back as written, or its security differs. Something "
                "else may have changed it. The backup of the original is kept:%s", c->shown, "");
        sayf(o, "    %s", backup, "");
        return REG_FAILED;
    }
    return REG_DONE;
}

reg_target reg_target_pick(const reg_places *p, const char **path)
{
    *path = NULL;
    if (p->service_elsewhere) {
        *path = p->service_registered;
        return REG_TARGET_SERVICE_ELSEWHERE;
    }
    if (p->service) {
        *path = p->service_path;
        return p->service_same ? REG_TARGET_OK : REG_TARGET_DIFFERS;
    }
    if (p->user) {
        *path = p->user_path;
        return p->user_same ? REG_TARGET_OK : REG_TARGET_DIFFERS;
    }
    return REG_TARGET_NOT_INSTALLED;
}

reg_state reg_entry_state(const reg_ops *o, const reg_entry *e, const char *target, const reg_mem *m, bool *more)
{
    size_t len = 0;
    const char *text = NULL;
    reg_file f = read_file(o, m, &text, &len);
    cfg_status st;
    *more = false;
    if (f == REG_FILE_ABSENT) return REG_STATE_GONE;
    if (f != REG_FILE_OK) return REG_STATE_UNREADABLE;
    st = cfg_check(text, len, REG_NAME, target, m->work, more);
    if (st == CFG_OK) return REG_STATE_OK;
    if (st == CFG_ABSENT) return REG_STATE_GONE;
    if (st != CFG_CHANGED) return REG_STATE_UNREADABLE;
    return cfg_check(text, len, REG_NAME, e->command, m->work, more) == CFG_OK ? REG_STATE_OTHER_COPY : REG_STATE_CHANGED;
}

static void say_race(const reg_ops *o, const reg_client *c)
{
    sayf(o, "  If %s was started while this ran, or a helper of it was still running under another name, it may rewrite "
            "its file and drop the change. That damages nothing: open the app, then check with --list-clients.%s",
         c->shown, "");
}

int reg_register(const reg_ops *o, const reg_client *c, reg_entry *e, const char *command, const reg_mem *m)
{
    reg_entry before = *e, now;
    size_t len = 0, out_len = 0;
    const char *text = NULL;
    bool created = false, moving = false;
    reg_file f;
    cfg_status st;
    int code;
    const char *path = o->path(o->ctx);

    if (strlen(command) > CFG_COMMAND_MAX || strlen(path) >= REG_PATH_MAX) return refuse(o, c, "a path is too long", NULL);
    if (o->running(o->ctx)) {
        sayf(o, "%s is running. It rewrites its own configuration file, so close it first (quit it fully, from the "
                "tray if it has an icon there), then run this again. Nothing was changed.%s", c->shown, "");
        return REG_REFUSED;
    }
    f = read_file(o, m, &text, &len);
    if (f != REG_FILE_OK) return refuse(o, c, file_reason(f), command);

    st = cfg_add(text, len, REG_NAME, command, m->work, m->out, m->cap, &out_len, &created);
    if (st == CFG_EXISTS) {
        if (cfg_check(text, len, REG_NAME, command, m->work, NULL) == CFG_OK) {
            if (before.present && strcmp(before.file, path) == 0 && strcmp(before.command, command) == 0) {
                sayf(o, "%s: already registered by this program. Nothing to do.%s", c->shown, "");
            } else {
                sayf(o, "%s: an entry named " REG_NAME " that starts this program is already there. This program has "
                        "no record of writing it, so it is left as it is and will not be removed by an uninstall.%s",
                     c->shown, "");
            }
            return REG_DONE;
        }
        /* This program's own entry (D22: its record names it and its command still names the
         * copy the record holds), for another copy of the program than the installed one (the
         * service was added or removed since). Only the command's text is replaced: arguments
         * the person added, and everything else in the entry, stay. */
        if (before.present && strcmp(before.file, path) == 0 && strcmp(before.command, command) != 0 &&
            cfg_set_command(text, len, REG_NAME, before.command, command, m->work, m->out, m->cap, &out_len) == CFG_OK) {
            moving = true;
            created = before.created_servers; /* whose mcpServers it is does not change */
        } else {
            sayf(o, "%s: an entry named " REG_NAME " is already there, and this program did not write it. It is left "
                    "as it is. To use the installed copy of the program, change that entry's command yourself to%s",
                 c->shown, "");
            sayf(o, "    %s", command, "");
            return REG_REFUSED;
        }
    } else if (st != CFG_OK) {
        return refuse(o, c, cfg_status_text(st), command);
    }

    /* 4: what will change, and its undo, before anything changes */
    if (moving) {
        sayf(o, "%s: will change which copy of the program the entry " REG_NAME " starts, and nothing else, in%s", c->shown, "");
    } else {
        sayf(o, "%s: will add one entry, " REG_NAME ", to%s", c->shown, "");
    }
    sayf(o, "    %s", path, "");
    o->say(o->ctx, moving ? "  The entry will start this copy of the program instead of the one it names now:"
                          : "  The entry will start this copy of the program:");
    sayf(o, "    %s", command, "");
    o->say(o->ctx, moving ? "  A backup is made beside it first (the same name with .winperf-backup- and the time). Options "
                            "added to the entry stay as they are, and nothing else in the file changes."
                          : "  A backup is made beside it first (the same name with .winperf-backup- and the time). Nothing else "
                            "in the file changes.");
    sayf(o, "  Undo: this program with --unregister-client %s", c->name, "");

    /* 5: the record first, so the entry is never there without it */
    memset(&now, 0, sizeof now);
    now.present = true;
    now.created_servers = created;
    (void)snprintf(now.file, sizeof now.file, "%s", path);
    (void)snprintf(now.command, sizeof now.command, "%s", command);
    *e = now;
    if (o->save(o->ctx) != WP_OK) {
        *e = before;
        sayf(o, "%s: this program's record could not be written, so nothing was changed.%s", c->shown, "");
        return REG_FAILED;
    }
    code = replace_file(o, c, m->out, out_len, e->backup, sizeof e->backup);
    if (code != REG_DONE && e->backup[0] == '\0') { /* the original is untouched: the record goes back */
        *e = before;
        (void)o->save(o->ctx);
        return code;
    }
    if (before.present && before.backup[0] != '\0' && strcmp(before.backup, e->backup) != 0) {
        o->drop_backup(o->ctx, before.backup); /* an earlier registration's backup, replaced by this one */
    }
    if (o->save(o->ctx) != WP_OK) {
        sayf(o, "%s: the entry was written, but the backup's name could not be added to this program's record. The "
                "backup is beside the file.%s", c->shown, "");
    }
    if (code != REG_DONE) return code;
    sayf(o, moving ? "%s: the entry now starts the installed copy. Start the app again to use it.%s"
                   : "%s: registered. Start the app again to use it.%s", c->shown, "");
    say_race(o, c);
    return REG_DONE;
}

int reg_unregister(const reg_ops *o, const reg_client *c, reg_entry *e, const reg_mem *m)
{
    size_t len = 0, out_len = 0;
    const char *text = NULL;
    reg_file f;
    cfg_status st;
    char undo_backup[REG_PATH_MAX];
    int code;
    bool more = false; /* the entry holds more than this program wrote: said, never printed */

    if (!e->present) {
        sayf(o, "%s: this program has no record of registering itself there, so it removes nothing. An entry named "
                REG_NAME " that someone else wrote is theirs to remove.%s", c->shown, "");
        return REG_DONE;
    }
    if (o->running(o->ctx)) {
        sayf(o, "%s is running. It rewrites its own configuration file, so close it first (quit it fully), then run "
                "this again. Nothing was changed.%s", c->shown, "");
        return REG_REFUSED;
    }
    f = read_file(o, m, &text, &len);
    if (f == REG_FILE_ABSENT) {
        sayf(o, "%s: its configuration file is gone, and the entry with it.%s", c->shown, "");
        st = CFG_ABSENT;
    } else if (f != REG_FILE_OK) {
        return refuse(o, c, file_reason(f), NULL);
    } else {
        st = cfg_remove(text, len, REG_NAME, e->command, e->created_servers, m->work, m->out, m->cap, &out_len, &more);
    }
    if (st == CFG_ABSENT || st == CFG_CHANGED) {
        /* not ours any more: forget it, and take away the backup this program made */
        if (st == CFG_ABSENT && f == REG_FILE_OK) sayf(o, "%s: the entry is no longer in the file.%s", c->shown, "");
        if (st == CFG_CHANGED) {
            sayf(o, "%s: the entry named " REG_NAME " no longer starts this program's installed copy (its command was "
                    "changed), so it is left in place. Remove it yourself if you no longer want it.%s", c->shown, "");
        }
        if (e->backup[0] != '\0') o->drop_backup(o->ctx, e->backup);
        memset(e, 0, sizeof *e);
        if (o->save(o->ctx) != WP_OK) sayf(o, "%s: this program's record could not be updated.%s", c->shown, "");
        return REG_DONE;
    }
    if (st != CFG_OK) return refuse(o, c, cfg_status_text(st), NULL);

    sayf(o, more ? "%s: will remove the entry " REG_NAME " that this program wrote, with the options added to it since, and "
                   "nothing else, from%s"
                 : "%s: will remove the entry " REG_NAME " that this program wrote, and nothing else, from%s", c->shown, "");
    sayf(o, "    %s", e->file, "");
    code = replace_file(o, c, m->out, out_len, undo_backup, sizeof undo_backup);
    if (code != REG_DONE) return code; /* the original is untouched, or the backup's place was printed */
    /* done: the backups this program made are no longer needed, and the record forgets the client */
    o->drop_backup(o->ctx, undo_backup);
    if (e->backup[0] != '\0') o->drop_backup(o->ctx, e->backup);
    memset(e, 0, sizeof *e);
    if (o->save(o->ctx) != WP_OK) sayf(o, "%s: this program's record could not be updated.%s", c->shown, "");
    sayf(o, more ? "%s: the entry is removed, with the options added to it, and this program's backups.%s"
                 : "%s: the entry and this program's backups are removed.%s", c->shown, "");
    say_race(o, c);
    return REG_DONE;
}

void reg_describe(const reg_ops *o, const reg_client *c, const reg_entry *e, const char *command, const reg_mem *m)
{
    size_t len = 0;
    const char *text = NULL;
    reg_file f = read_file(o, m, &text, &len);
    cfg_status st;
    const char *what;
    bool more = false, ours = e->present && strcmp(e->file, o->path(o->ctx)) == 0;
    if (f != REG_FILE_OK) {
        sayf(o, "%-15s %s", c->name, file_reason(f));
        return;
    }
    st = cfg_check(text, len, REG_NAME, command, m->work, &more);
    if (st == CFG_ABSENT) {
        what = "not registered";
    } else if (st == CFG_OK) {
        what = !ours ? "has an entry named " REG_NAME " for this program, not written by it"
               : more ? "registered by this program, with options added since" : "registered by this program";
    } else if (st == CFG_CHANGED && ours && cfg_check(text, len, REG_NAME, e->command, m->work, NULL) == CFG_OK) {
        what = "registered by this program, for another copy of it: run --register-client again to name the installed copy";
    } else if (st == CFG_CHANGED) {
        what = "has an entry named " REG_NAME " that does not start this program's installed copy; this program leaves it alone";
    } else {
        what = cfg_status_text(st); /* why the file cannot be edited */
    }
    sayf(o, "%-15s %s", c->name, what);
    sayf(o, "                %s", o->path(o->ctx), "");
    if (o->running(o->ctx)) sayf(o, "                (%s is running: close it before registering or unregistering)", c->shown, "");
}
