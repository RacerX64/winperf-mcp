/*
 * test_wmi_activity.c - the pure part of wmi_activity.h on event XML shaped like the
 * owner's WMI-Activity/Operational log (probe 2026-11-28: element and field names from
 * real 5857 and 5858 events): fields, entities, masking of query literals and user names,
 * grouping by host and client, and hostile text.
 */
#include <string.h>

#include "core/arena.h"
#include "core/wmi_activity.h"
#include "support/check.h"

static const char ev5857[] =
    "<Event xmlns='http://schemas.microsoft.com/win/2004/08/events/event'><System><EventID>5857</EventID></System>"
    "<UserData><Operation_StartedOperational xmlns='http://manifests.microsoft.com/win/2006/windows/WMI'>"
    "<ProviderName>MS_NT_EVENTLOG_PROVIDER</ProviderName><Code>0x0</Code><HostProcess>wmiprvse.exe</HostProcess>"
    "<ProcessID>556</ProcessID><ProviderPath>%systemroot%\\system32\\wbem\\ntevt.dll</ProviderPath>"
    "</Operation_StartedOperational></UserData></Event>";

static const char ev5858[] =
    "<Event><System><EventID>5858</EventID></System><UserData><Operation_ClientFailure xmlns='x'>"
    "<Id>{00000000-0000-0000-0000-000000000000}</Id><ClientMachine>FAKEPC</ClientMachine>"
    "<User>FAKEPC\\alice</User><ClientProcessId>6404</ClientProcessId><Component>Unknown</Component>"
    "<Operation>Start IWbemServices::ExecQuery - root\\cimv2 : SELECT * FROM Win32_Process WHERE "
    "Name = 'secret.exe' AND CommandLine LIKE \"%--token=abc%\" AND X &lt; 3</Operation>"
    "<ResultCode>0x80041032</ResultCode><PossibleCause>Unknown</PossibleCause>"
    "</Operation_ClientFailure></UserData></Event>";

static void test_fields(void)
{
    wmi_event e;
    char buf[64];
    wmi_event_from_xml(&e, 5857, 100, ev5857);
    CHECK(e.pid_known && e.pid == 556 && strcmp(e.provider, "MS_NT_EVENTLOG_PROVIDER") == 0);
    CHECK(strcmp(e.path, "ntevt.dll") == 0); /* only the file name of the path */

    wmi_event_from_xml(&e, 5858, 200, ev5858);
    CHECK(e.pid_known && e.pid == 6404 && strcmp(e.result_code, "0x80041032") == 0);
    CHECK(strcmp(e.user, "user account") == 0); /* a personal account name is not kept */
    CHECK(strstr(e.operation, "secret") == NULL && strstr(e.operation, "token") == NULL);
    CHECK(strstr(e.operation, "Name = '...' AND CommandLine LIKE \"...\" AND X < 3") != NULL);

    /* absent field, empty element, no UserData */
    CHECK(!wmi_xml_field(ev5857, "Nope", buf, sizeof buf, 60) && buf[0] == '\0');
    CHECK(wmi_xml_field("<UserData><A/></UserData>", "A", buf, sizeof buf, 60) && buf[0] == '\0');
    CHECK(!wmi_xml_field("<System><A>1</A></System>", "A", buf, sizeof buf, 60));
    /* a pid that is not a plain number is not used */
    wmi_event_from_xml(&e, 5858, 1, "<UserData><ClientProcessId>12x</ClientProcessId></UserData>");
    CHECK(!e.pid_known);
}

static void test_masking(void)
{
    char out[32];
    CHECK(strcmp(wmi_mask_user("NT AUTHORITY\\SYSTEM"), "SYSTEM") == 0);
    CHECK(strcmp(wmi_mask_user("NT AUTHORITY\\NETWORK SERVICE"), "NETWORK SERVICE") == 0);
    CHECK(strcmp(wmi_mask_user("DOMAIN\\someone"), "user account") == 0 && strcmp(wmi_mask_user(""), "") == 0);
    wmi_mask_literals("a 'b' c", out, sizeof out);
    CHECK(strcmp(out, "a '...' c") == 0);
    wmi_mask_literals("unclosed 'rest of it", out, sizeof out);
    CHECK(strcmp(out, "unclosed '...'") == 0);
    wmi_mask_literals("x = ''", out, sizeof out);
    CHECK(strcmp(out, "x = '...'") == 0);
    wmi_mask_literals("0123456789 0123456789 0123'abc'", out, sizeof out); /* no room for the mask */
    CHECK(strlen(out) < sizeof out && strstr(out, "abc") == NULL);
    {
        /* The shape seen live (2026-11-28): an escaped quote and doubled backslashes inside
           a "..." literal must not end it early; the machine name stays hidden. */
        char big[256];
        wmi_mask_literals("where PhysicalDisk=\"{1}\\\\HOST\\root:Disk.Id=\\\"{1}\\\\HOST\\\"\" and x=1",
                          big, sizeof big);
        CHECK(strcmp(big, "where PhysicalDisk=\"...\" and x=1") == 0);
        CHECK(strstr(big, "HOST") == NULL);
        /* a backslash just before the end does not step past the terminator */
        wmi_mask_literals("a 'b\\", out, sizeof out);
        CHECK(strcmp(out, "a '...'") == 0);
        /* the other quote kind inside a literal is plain text */
        wmi_mask_literals("a \"it's\" b", out, sizeof out);
        CHECK(strcmp(out, "a \"...\" b") == 0);
    }
}

static void test_hostile_text(void)
{
    wmi_event e;
    /* a control character and an invisible character in the query are neutralised */
    wmi_event_from_xml(&e, 5858, 1,
                       "<UserData><ClientProcessId>7</ClientProcessId><Operation>A\x01" "B\xE2\x80\x8B" "C</Operation></UserData>");
    CHECK(strcmp(e.operation, "A?B?C") == 0);
}

static void test_grouping(void)
{
    arena a;
    wmi_summary *s;
    wmi_event e;
    arena_init(&a, 4u * 1024u * 1024u);
    s = arena_alloc(&a, sizeof *s);
    CHECK(s != NULL);
    if (s == NULL) return;
    memset(s, 0, sizeof *s);
    wmi_event_from_xml(&e, 5857, 100, ev5857);
    CHECK(wmi_summary_add(s, &e, &a) == WP_OK);
    CHECK(wmi_summary_add(s, &e, &a) == WP_OK); /* same provider again: one entry, two loads */
    wmi_event_from_xml(&e, 5858, 300, ev5858);
    CHECK(wmi_summary_add(s, &e, &a) == WP_OK);
    wmi_event_from_xml(&e, 5858, 200, ev5858);
    CHECK(wmi_summary_add(s, &e, &a) == WP_OK);
    memset(&e, 0, sizeof e);
    e.id = 5860; e.pid = 99; e.pid_known = true; e.filetime = 50;
    CHECK(wmi_summary_add(s, &e, &a) == WP_OK);
    e.pid_known = false;
    CHECK(wmi_summary_add(s, &e, &a) == WP_OK);
    wmi_summary_sort(s);
    CHECK(s->host_count == 1 && s->hosts[0].loads == 2 && s->hosts[0].provider_count == 1);
    CHECK(strcmp(s->hosts[0].providers[0], "MS_NT_EVENTLOG_PROVIDER (ntevt.dll)") == 0);
    CHECK(s->client_count == 2 && s->clients[0].pid == 6404 && s->clients[0].failures == 2);
    CHECK(s->clients[0].first_filetime == 200 && s->clients[0].newest_filetime == 300);
    CHECK(strcmp(s->clients[0].newest_result, "0x80041032") == 0);
    CHECK(s->clients[1].pid == 99 && s->clients[1].subscriptions == 1);
    CHECK(s->by_id[0] == 2 && s->by_id[1] == 2 && s->by_id[3] == 2 && s->without_pid == 1);
    arena_free(&a);
}

int main(void)
{
    test_fields();
    test_masking();
    test_hostile_text();
    test_grouping();
    return CHECK_DONE();
}
