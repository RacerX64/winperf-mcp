/*
 * test_services_cfg.c - the pure part of services_cfg.h: state and start-type names, the
 * Windows-directory test behind `origin`, and the account mask.
 */
#include <string.h>

#include "core/services_cfg.h"
#include "support/check.h"

int main(void)
{
    CHECK(strcmp(svc_state_name(4), "running") == 0 && strcmp(svc_state_name(1), "stopped") == 0);
    CHECK(strcmp(svc_state_name(99), "unknown") == 0);
    CHECK(strcmp(svc_start_name(2, false), "auto") == 0 && strcmp(svc_start_name(2, true), "delayed_auto") == 0);
    CHECK(strcmp(svc_start_name(3, false), "manual") == 0 && strcmp(svc_start_name(4, false), "disabled") == 0);

    CHECK(svc_under_windows("C:\\WINDOWS\\system32\\svchost.exe", "C:\\Windows"));
    CHECK(svc_under_windows("c:\\windows\\System32\\x.exe", "C:\\WINDOWS"));
    CHECK(!svc_under_windows("C:\\WINDOWSOLD\\x.exe", "C:\\WINDOWS"));          /* a longer name is not inside */
    CHECK(!svc_under_windows("C:\\Program Files\\Norton\\NortonSvc.exe", "C:\\WINDOWS"));
    CHECK(svc_under_windows("\\SystemRoot\\System32\\x.exe", "C:\\WINDOWS"));
    CHECK(svc_under_windows("%SystemRoot%\\System32\\x.exe", ""));
    CHECK(!svc_under_windows("", "C:\\WINDOWS") && !svc_under_windows("C:\\WINDOWS", "C:\\WINDOWS"));

    CHECK(strcmp(svc_mask_account("LocalSystem"), "LocalSystem") == 0);
    CHECK(strcmp(svc_mask_account("NT AUTHORITY\\LocalService"), "LocalService") == 0);
    CHECK(strcmp(svc_mask_account("nt authority\\networkservice"), "NetworkService") == 0);
    CHECK(strcmp(svc_mask_account("NT SERVICE\\MSSQLSERVER"), "service account") == 0);
    CHECK(strcmp(svc_mask_account(".\\alice"), "user account") == 0);
    CHECK(strcmp(svc_mask_account(""), "") == 0 && strcmp(svc_mask_account(NULL), "") == 0);
    return CHECK_DONE();
}
