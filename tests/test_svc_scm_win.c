/*
 * test_svc_scm_win.c - the real read of Windows' service manager (0.14.1; svc_scm_query_win.c),
 * run as whoever runs the tests: on the owner's PC an ordinary, not elevated window.
 *
 * It asks about a service every Windows has and that is running (EventLog), about a name that
 * no service has, and about this project's own service, whatever its state on this PC. Each
 * answer is printed with the time the question took, so the cost is measured and not guessed.
 * Nothing is changed: the function only reads.
 */
#include <stdio.h>

#include "support/check.h"
#include "svc/svc_proxy_win.h"

/* Ask about `name`; returns the answer, and in *ms how long it took. */
static proxy_scm ask(const wchar_t *name, double *ms)
{
    LARGE_INTEGER freq, t0, t1;
    proxy_scm r;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    r = svc_proxy_win_scm(name);
    QueryPerformanceCounter(&t1);
    *ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
    return r;
}

static const char *word(proxy_scm r)
{
    static const char *const words[PROXY_SCM_COUNT] = {
        "not known", "not registered", "registered, state not read", "stopped", "start pending",
        "running", "stop pending", "paused",
    };
    return r < PROXY_SCM_COUNT ? words[r] : "out of range";
}

int main(void)
{
    double ms;
    proxy_scm r;

    r = ask(L"EventLog", &ms); /* Windows' own event log service */
    (void)fprintf(stderr, "svc_scm: EventLog: %s, %.3f ms (the first question of this process)\n", word(r), ms);
    CHECK(r == PROXY_SCM_RUNNING);

    r = ask(L"EventLog", &ms);
    (void)fprintf(stderr, "svc_scm: EventLog again: %s, %.3f ms\n", word(r), ms);
    CHECK(r == PROXY_SCM_RUNNING);

    r = ask(L"winperf-mcp-no-such-service", &ms);
    (void)fprintf(stderr, "svc_scm: a name no service has: %s, %.3f ms\n", word(r), ms);
    CHECK(r == PROXY_SCM_NOT_REGISTERED);

    r = ask(L"winperf-mcp", &ms); /* this project's service: there or not, an ordinary user gets an answer */
    (void)fprintf(stderr, "svc_scm: winperf-mcp on this PC: %s, %.3f ms\n", word(r), ms);
    CHECK(r != PROXY_SCM_UNKNOWN && r < PROXY_SCM_COUNT);

    r = ask(L"TrustedInstaller", &ms); /* Windows Modules Installer: usually stopped; printed, not checked */
    (void)fprintf(stderr, "svc_scm: TrustedInstaller: %s, %.3f ms\n", word(r), ms);

    return CHECK_DONE();
}
