/*
 * test_verify.c - the lines and the exit code of `--verify-install` (src/setup/verify.h;
 * Phase 13, batch 2, decision 5): every check passing in each install, then each check failing
 * in turn, with its own line; a service registered somewhere else; and that every report says
 * nothing was changed.
 */
#include <stdio.h>
#include <string.h>

#include "setup/verify.h"
#include "support/check.h"

static char SAID[8000];
static void say(void *ctx, const char *line)
{
    size_t n = strlen(SAID);
    (void)ctx;
    (void)snprintf(SAID + n, sizeof SAID - n, "%s\n", line);
}
static bool said(const char *text) { return strstr(SAID, text) != NULL; }

static unsigned count(const char *text)
{
    unsigned n = 0;
    const char *p = SAID;
    while ((p = strstr(p, text)) != NULL) {
        n++;
        p++;
    }
    return n;
}

static int report(const verify_facts *f)
{
    SAID[0] = '\0';
    return verify_report(f, say, NULL);
}

/* A good install with the service: every check passes. */
static verify_facts with_service(void)
{
    verify_facts f;
    memset(&f, 0, sizeof f);
    f.place = VERIFY_AT_SERVICE;
    f.service = VERIFY_SVC_HERE;
    f.folder_admin_only = true;
    f.service_running = true;
    f.service_same_build = true;
    f.service_state = "running";
    f.service_token_restricted = 1;
    f.record_readable = true;
    f.client[REG_ANTIGRAVITY].recorded = true;
    f.client[REG_ANTIGRAVITY].state = REG_STATE_OK;
    f.answers = true;
    return f;
}

static void all_pass(void)
{
    verify_facts f = with_service();
    CHECK_EQ_INT(report(&f), 0);
    CHECK(count("FAIL") == 0 && count("ok    ") == 8);
    CHECK(said("ok    the service's token is write-restricted"));
    CHECK(said("this is the installed copy: the service's file in the Program Files folder"));
    CHECK(said("administrators only") && said("the service is running") && said("the same build as this program"));
    CHECK(said("Antigravity: the entry this program wrote is as written and names the installed copy"));
    /* D22: options the person added do not fail the check; it says so and prints none of them */
    f.client[REG_ANTIGRAVITY].more = true;
    CHECK_EQ_INT(report(&f), 0);
    CHECK(count("FAIL") == 0 && said("ok    Antigravity: the entry this program wrote names the installed copy, with options added since"));
    CHECK(said("Claude desktop: not registered by this program"));
    CHECK(said("the program answers"));
    CHECK(said("Nothing was changed: this command only reads.") && said("Every check passed."));

    /* front-end only */
    memset(&f, 0, sizeof f);
    f.place = VERIFY_AT_USER;
    f.service = VERIFY_SVC_NONE;
    f.service_state = "absent";
    f.record_readable = true;
    f.answers = true;
    CHECK_EQ_INT(report(&f), 0);
    CHECK(count("FAIL") == 0 && said("%LOCALAPPDATA%\\Programs\\winperf-mcp (no service)"));
    CHECK(!said("administrators only") && !said("the service is")); /* no service: no service checks */
    CHECK(said("Nothing was changed: this command only reads."));
}

/* One thing wrong at a time: exit code 1, exactly one FAIL, and the line names it. */
static void one_failure(verify_facts f, const char *line)
{
    CHECK_EQ_INT(report(&f), 1);
    if (count("FAIL") != 1 || !said(line)) (void)fprintf(stderr, "wanted one FAIL with \"%s\", got:\n%s", line, SAID);
    CHECK(count("FAIL") == 1 && said(line));
    CHECK(said("1 check(s) failed.") && said("Nothing was changed: this command only reads."));
}

static void each_failure(void)
{
    verify_facts f;

    f = with_service();
    f.place = VERIFY_ELSEWHERE; /* a build folder's exe, with the service installed */
    one_failure(f, "FAIL  the service is installed, so the installed copy is its file in the Program Files folder; this "
                   "command is running from another copy");
    f = with_service();
    f.place = VERIFY_AT_USER; /* a user copy left over beside the service */
    one_failure(f, "running from another copy");
    f = with_service();
    f.folder_admin_only = false;
    f.folder_why = "access entry 2 lets a non-administrator change it";
    one_failure(f, "FAIL  that folder can be changed by others than administrators: access entry 2");
    f = with_service();
    f.service_running = false;
    f.service_state = "absent";
    one_failure(f, "FAIL  the service is installed but not running (it did not answer; it may be stopped)");
    f.service_state = "refused";
    one_failure(f, "FAIL  the service is installed but not running (refused)");
    CHECK(!said("same build")); /* not judged when it does not run */
    f = with_service();
    f.service_same_build = false;
    f.service_state = "version_mismatch";
    one_failure(f, "FAIL  the service is another build than this program");
    CHECK(!said("write-restricted")); /* another build's answer is not read */
    /* D14: the service says its token is not write-restricted: one failed check, which asks for
     * a restart and says the service keeps running; and a service that does not say fails too */
    f = with_service();
    f.service_token_restricted = 2;
    one_failure(f, "FAIL  the service's token is not write-restricted yet: restart Windows once, then run this check again. "
                   "The service keeps running meanwhile");
    f = with_service();
    f.service_token_restricted = 0;
    one_failure(f, "FAIL  the service did not report whether its token is write-restricted");
    f = with_service();
    f.client[REG_ANTIGRAVITY].state = REG_STATE_OTHER_COPY;
    one_failure(f, "FAIL  Antigravity: the entry this program wrote names another copy of it; run --register-client again");
    f.client[REG_ANTIGRAVITY].state = REG_STATE_CHANGED;
    one_failure(f, "FAIL  Antigravity: the entry no longer starts this program's installed copy (its command was changed)");
    f.client[REG_ANTIGRAVITY].state = REG_STATE_GONE;
    one_failure(f, "FAIL  Antigravity: the entry this program wrote is gone");
    f.client[REG_ANTIGRAVITY].state = REG_STATE_UNREADABLE;
    one_failure(f, "FAIL  Antigravity: its configuration file cannot be read as this program requires");
    f = with_service();
    f.record_readable = false;
    one_failure(f, "FAIL  this program's record of registrations could not be read as its own");
    f = with_service();
    f.answers = false;
    one_failure(f, "FAIL  the program did not answer");

    /* front-end only, from a build folder */
    memset(&f, 0, sizeof f);
    f.place = VERIFY_ELSEWHERE;
    f.record_readable = true;
    f.answers = true;
    one_failure(f, "FAIL  this command is not running from an install place");

    /* a service registered as some other program: said, with where; the same condition
     * --register-client refuses on */
    f = with_service();
    f.service = VERIFY_SVC_ELSEWHERE;
    f.service_registered = "\"D:\\other\\winperf-mcp.exe\" --service";
    one_failure(f, "FAIL  a service named winperf-mcp is registered, but not as this program's copy in the Program Files "
                   "folder; this program did not install it there.");
    CHECK(said("D:\\other\\winperf-mcp.exe"));
    CHECK(!said("administrators only") && !said("the service is running")); /* nothing is claimed about that service */

    /* two things wrong: both are listed */
    f = with_service();
    f.answers = false;
    f.service_same_build = false;
    CHECK_EQ_INT(report(&f), 1);
    CHECK(count("FAIL") == 2 && said("2 check(s) failed."));
}

int main(void)
{
    all_pass();
    each_failure();
    return CHECK_DONE();
}
