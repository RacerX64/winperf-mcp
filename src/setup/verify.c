/*
 * verify.c - the lines and the exit code of `--verify-install` (verify.h). Pure.
 */
#include "setup/verify.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "core/log.h" /* WP_FORMAT_STRING */

typedef struct report {
    void (*say)(void *ctx, const char *line);
    void *ctx;
    unsigned failed;
} report;

/* One check's line: "ok    " or "FAIL  " and the text. */
static void line(report *r, bool ok, WP_FORMAT_STRING const char *fmt, ...) WP_PRINTF_ATTR(3, 4);
static void line(report *r, bool ok, WP_FORMAT_STRING const char *fmt, ...)
{
    char text[900];
    va_list args;
    int n = snprintf(text, sizeof text, "%s", ok ? "ok    " : "FAIL  ");
    va_start(args, fmt);
    (void)vsnprintf(text + n, sizeof text - (size_t)n, fmt, args);
    va_end(args);
    if (!ok) r->failed++;
    r->say(r->ctx, text);
}

static void clients(report *r, const verify_facts *f)
{
    int i;
    if (!f->record_readable) {
        line(r, false, "this program's record of registrations could not be read as its own");
        return;
    }
    for (i = 0; i < REG_CLIENT_COUNT; i++) {
        const char *name = reg_client_of((reg_client_id)i)->shown;
        if (!f->client[i].recorded) {
            line(r, true, "%s: not registered by this program (nothing to check)", name);
            continue;
        }
        switch (f->client[i].state) {
        case REG_STATE_OK:
            line(r, true, f->client[i].more ? "%s: the entry this program wrote names the installed copy, with options added since"
                                            : "%s: the entry this program wrote is as written and names the installed copy", name);
            break;
        case REG_STATE_OTHER_COPY:
            line(r, false, "%s: the entry this program wrote names another copy of it; run --register-client again", name);
            break;
        case REG_STATE_CHANGED:
            line(r, false, "%s: the entry no longer starts this program's installed copy (its command was changed)", name);
            break;
        case REG_STATE_GONE:
            line(r, false, "%s: the entry this program wrote is gone (the app may have rewritten its file)", name);
            break;
        default:
            line(r, false, "%s: its configuration file cannot be read as this program requires", name);
            break;
        }
    }
}

int verify_report(const verify_facts *f, void (*say)(void *ctx, const char *line), void *ctx)
{
    report r;
    char end[160];
    r.say = say;
    r.ctx = ctx;
    r.failed = 0;

    if (f->service == VERIFY_SVC_ELSEWHERE) {
        line(&r, false, "a service named winperf-mcp is registered, but not as this program's copy in the Program Files "
                        "folder; this program did not install it there. It is registered as:");
        {
            char where[900];
            (void)snprintf(where, sizeof where, "          %s", f->service_registered != NULL ? f->service_registered : "(unknown)");
            say(ctx, where);
        }
    } else if (f->service == VERIFY_SVC_HERE) {
        line(&r, f->place == VERIFY_AT_SERVICE,
             f->place == VERIFY_AT_SERVICE ? "this is the installed copy: the service's file in the Program Files folder"
                                           : "the service is installed, so the installed copy is its file in the Program "
                                             "Files folder; this command is running from another copy");
        line(&r, f->folder_admin_only, f->folder_admin_only ? "that folder can be changed by administrators only%s"
                                                            : "that folder can be changed by others than administrators: %s",
             f->folder_admin_only ? "" : (f->folder_why != NULL ? f->folder_why : "reason unknown"));
        /* "absent" is the front-end's word for "nothing answered on the pipe": here the service
         * is installed, so that means stopped (found reading CI's log, #81) */
        line(&r, f->service_running, f->service_running ? "the service is running%s" : "the service is installed but not running (%s)",
             f->service_running ? "" : (f->service_state == NULL ? "state unknown"
                                        : strcmp(f->service_state, "absent") == 0 ? "it did not answer; it may be stopped"
                                                                                  : f->service_state));
        if (f->service_running) {
            line(&r, f->service_same_build, f->service_same_build
                                                ? "the service is the same build as this program"
                                                : "the service is another build than this program: calls run without it "
                                                  "and history is unavailable");
        }
        /* D14: Microsoft documents the write-restricted setting as taking effect at the next
         * system start; the service says what it found on its own token. Only a service of
         * this build is asked: another build's answer is not read. */
        if (f->service_running && f->service_same_build) {
            line(&r, f->service_token_restricted == 1,
                 f->service_token_restricted == 1 ? "the service's token is write-restricted: it can write only where it was granted%s"
                 : f->service_token_restricted == 2
                       ? "the service's token is not write-restricted yet: restart Windows once, then run this check again. "
                         "The service keeps running meanwhile%s"
                       : "the service did not report whether its token is write-restricted%s", "");
        }
    } else {
        line(&r, f->place == VERIFY_AT_USER,
             f->place == VERIFY_AT_USER ? "this is the installed copy, in %%LOCALAPPDATA%%\\Programs\\winperf-mcp (no service)"
                                        : "this command is not running from an install place: with no service, the "
                                          "installed copy is the one in %%LOCALAPPDATA%%\\Programs\\winperf-mcp");
    }
    clients(&r, f);
    line(&r, f->answers, f->answers ? "the program answers (server_info ran)" : "the program did not answer (server_info failed)");

    say(ctx, "Nothing was changed: this command only reads.");
    if (r.failed == 0) {
        say(ctx, "Every check passed.");
    } else {
        (void)snprintf(end, sizeof end, "%u check(s) failed.", r.failed);
        say(ctx, end);
    }
    return r.failed == 0 ? 0 : 1;
}
