/* test_services.c - the pure half of core/services.h: sorting and finding by pid. */
#include <string.h>

#include "core/services.h"
#include "support/check.h"

int main(void)
{
    svc_entry items[] = {
        {1200, "Winmgmt"}, {980, "Dhcp"}, {1200, "AudioSrv"}, {4, "?"}, {980, "Dnscache"}, {1200, "Appinfo"},
    };
    svc_list l;
    size_t first = 99, n;

    l.items = items;
    l.count = sizeof items / sizeof items[0];
    svc_list_sort(&l);
    CHECK(l.items[0].pid == 4 && l.items[5].pid == 1200);
    CHECK(strcmp(l.items[3].name, "Appinfo") == 0 && strcmp(l.items[5].name, "Winmgmt") == 0);

    n = svc_find(&l, 1200, &first);
    CHECK(n == 3 && first == 3);
    n = svc_find(&l, 980, &first);
    CHECK(n == 2 && first == 1 && strcmp(l.items[first].name, "Dhcp") == 0);
    CHECK(svc_find(&l, 4, &first) == 1 && first == 0);
    CHECK(svc_find(&l, 5, &first) == 0);           /* between entries */
    CHECK(svc_find(&l, 0, &first) == 0);           /* before all */
    CHECK(svc_find(&l, 0xFFFFFFFFu, &first) == 0); /* after all */

    l.count = 0;                                   /* empty list */
    CHECK(svc_find(&l, 4, &first) == 0);
    svc_list_sort(&l);
    return CHECK_DONE();
}
