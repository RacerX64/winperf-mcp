/*
 * test_file_version.c - the pure parts of core/file_version.h (Phase 9, item 4): which paths
 * are opened (local fixed drives only; owner's batch 4) and what a tool says about a read.
 * Classification only: no file is opened and no network is touched, so the UNC and the
 * mapped-drive cases run anywhere.
 */
#include <string.h>

#include "core/file_version.h"
#include "support/check.h"

static void test_roots(void)
{
    wchar_t root[4];
    CHECK(fv_drive_root(L"C:\\Program Files\\x.exe", root) && root[0] == L'C' && root[1] == L':' &&
          root[2] == L'\\' && root[3] == 0);
    CHECK(fv_drive_root(L"\\\\?\\D:\\x.exe", root) && root[0] == L'D');
    CHECK(fv_drive_root(L"z:/x.exe", root) && root[0] == L'z');
    CHECK(!fv_drive_root(L"\\\\server\\share\\x.exe", root));
    CHECK(!fv_drive_root(L"\\\\?\\UNC\\server\\share\\x.exe", root));
    CHECK(!fv_drive_root(L"C:x.exe", root));   /* drive-relative: not a full path */
    CHECK(!fv_drive_root(L"x.exe", root));
    CHECK(!fv_drive_root(NULL, root));
}

static void test_classify(void)
{
    /* The owner's two cases: a UNC path and a mapped network drive. */
    CHECK(fv_classify(L"\\\\fileserver\\apps\\tool.exe", FV_DRIVE_FIXED) == FV_UNC); /* type ignored */
    CHECK(fv_classify(L"\\\\?\\UNC\\fileserver\\apps\\tool.exe", FV_DRIVE_UNKNOWN) == FV_UNC);
    CHECK(fv_classify(L"\\\\?\\unc\\fileserver\\apps\\tool.exe", FV_DRIVE_UNKNOWN) == FV_UNC);
    CHECK(fv_classify(L"Z:\\apps\\tool.exe", FV_DRIVE_REMOTE) == FV_REMOTE_DRIVE);
    /* the rest of GetDriveTypeW's answers */
    CHECK(fv_classify(L"C:\\Windows\\System32\\kernel32.dll", FV_DRIVE_FIXED) == FV_LOCAL_FIXED);
    CHECK(fv_classify(L"\\\\?\\C:\\Windows\\x.exe", FV_DRIVE_FIXED) == FV_LOCAL_FIXED);
    CHECK(fv_classify(L"E:\\x.exe", FV_DRIVE_REMOVABLE) == FV_REMOVABLE);
    CHECK(fv_classify(L"F:\\setup.exe", FV_DRIVE_CDROM) == FV_CDROM);
    CHECK(fv_classify(L"R:\\x.exe", FV_DRIVE_RAMDISK) == FV_RAMDISK);
    CHECK(fv_classify(L"Q:\\x.exe", FV_DRIVE_UNKNOWN) == FV_UNKNOWN_DRIVE);
    CHECK(fv_classify(L"Q:\\x.exe", FV_DRIVE_NO_ROOT_DIR) == FV_UNKNOWN_DRIVE);
    CHECK(fv_classify(L"Q:\\x.exe", 99u) == FV_UNKNOWN_DRIVE);
    /* device paths: never opened */
    CHECK(fv_classify(L"\\\\.\\pipe\\x", FV_DRIVE_FIXED) == FV_DEVICE_PATH);
    CHECK(fv_classify(L"\\\\?\\Volume{0000}\\x.exe", FV_DRIVE_FIXED) == FV_DEVICE_PATH);
    CHECK(fv_classify(L"\\\\?\\GLOBALROOT\\Device\\x", FV_DRIVE_FIXED) == FV_DEVICE_PATH);
    CHECK(fv_classify(L"x.exe", FV_DRIVE_FIXED) == FV_UNKNOWN_DRIVE);
    CHECK(fv_classify(NULL, FV_DRIVE_FIXED) == FV_UNKNOWN_DRIVE);
}

static void test_outcomes(void)
{
    file_version v;
    char r[200];
    memset(&v, 0, sizeof v);
    CHECK(fv_outcome_of(&v) == FV_NO_PATH);
    fv_reason(&v, r, sizeof r);
    CHECK(strcmp(r, "version not read: no known program path") == 0);

    v.skipped = true;
    v.where = FV_UNC;
    CHECK(fv_outcome_of(&v) == FV_SKIPPED);
    fv_reason(&v, r, sizeof r);
    CHECK(strstr(r, "not on a local fixed drive (network path)") != NULL && strstr(r, "not opened") != NULL);
    v.where = FV_REMOTE_DRIVE;
    fv_reason(&v, r, sizeof r);
    CHECK(strstr(r, "(mapped network drive)") != NULL);
    v.where = FV_REMOVABLE;
    fv_reason(&v, r, sizeof r);
    CHECK(strstr(r, "(removable drive)") != NULL);

    memset(&v, 0, sizeof v);
    v.tried = true;
    CHECK(fv_outcome_of(&v) == FV_READ);
    v.error = FV_ERROR_NO_VERSION_TYPE; /* 1813: no version information, a complete answer */
    CHECK(fv_outcome_of(&v) == FV_NO_INFO);
    v.error = FV_ERROR_NO_RESOURCE_SECTION;
    CHECK(fv_outcome_of(&v) == FV_NO_INFO);
    v.error = FV_ERROR_NO_VERSION_NAME;
    CHECK(fv_outcome_of(&v) == FV_NO_INFO);
    v.error = 5;
    CHECK(fv_outcome_of(&v) == FV_UNREADABLE);
    fv_reason(&v, r, sizeof r);
    CHECK(strstr(r, "could not be read (Win32 error 5)") != NULL);
    v.error = 32;
    fv_reason(&v, r, sizeof r);
    CHECK(strstr(r, "(Win32 error 32)") != NULL);
}

int main(void)
{
    test_roots();
    test_classify();
    test_outcomes();
    return CHECK_DONE();
}
