/*
 * startup_win.c - startup_read (startup.h): the Run and RunOnce keys, StartupApproved, the
 * two Startup folders, packaged apps' startup tasks, and each program's version resource.
 *
 * Sources (Microsoft Learn, read 2026-11-28): RegOpenKeyExW, RegEnumValueW, RegGetValueW,
 * "Registry Key Security and Access Rights" (KEY_QUERY_VALUE to read and list values,
 * KEY_ENUMERATE_SUB_KEYS to list subkeys), "Accessing an Alternate Registry View"
 * (KEY_WOW64_64KEY / KEY_WOW64_32KEY), SHGetKnownFolderPath, FindFirstFileExW, IShellLinkW
 * (GetPath with SLGP_RAWPATH; Resolve is never called: it can search the disk and the
 * network for a moved target), IPersistFile::Load with STGM_READ. Version resources: since
 * Phase 9 in file_version_win.c (startup_version_info). COLLECTOR_NOTES section 15.
 *
 * Rights: registry keys are opened with KEY_QUERY_VALUE or KEY_ENUMERATE_SUB_KEYS only; files
 * are only read (a .lnk, a version resource). No process is opened and nothing is written.
 *
 * C note: COBJMACROS makes the Windows headers define C macros for COM calls, so
 * IShellLinkW_GetPath(link, ...) stands for link->lpVtbl->GetPath(link, ...): a COM object
 * in C is a pointer to a table of function pointers, and every call passes the object
 * itself as the first argument.
 */
#define COBJMACROS
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <knownfolders.h>

#include <stdio.h>
#include <string.h>

#include "core/platform.h"
#include "core/startup_parts.h"
#include "core/text.h"

#define RUN_PATH L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUNONCE_PATH L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce"
#define APPROVED L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\"
#define APPDATA_PATH L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\SystemAppData"
#define NAME_CHARS 16384u  /* the registry's limit for a value name */
#define DATA_BYTES 65536u

/* ---- shared helpers ------------------------------------------------------------------- */

startup_item *startup_new_item(startup_list *l, startup_source source)
{
    startup_item *it;
    if (l->count == STARTUP_MAX_ITEMS) {
        l->cut = true;
        return NULL;
    }
    it = &l->items[l->count++];
    memset(it, 0, sizeof *it);
    it->source = source;
    it->approved_byte = -1;
    it->packaged_state = -1;
    it->show_notification = -1;
    it->task_state = -1;
    it->executable = "";
    it->arguments = "";
    return it;
}

/* Wide -> raw (uncleaned) UTF-8 in the arena; NULL when out of memory. */
static char *to_utf8_raw(arena *a, const wchar_t *w, size_t *len)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s;
    *len = 0;
    if (n <= 0) {
        s = arena_alloc(a, 1);
        if (s != NULL) s[0] = '\0';
        return s;
    }
    s = arena_alloc(a, (size_t)n);
    if (s == NULL) {
        return NULL;
    }
    (void)WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    *len = (size_t)n - 1u;
    return s;
}

static const char *clean_n(arena *a, const char *raw, size_t len, size_t max_chars, unsigned flags)
{
    size_t cap = max_chars * 4u + 1u;
    char *out = arena_alloc(a, cap);
    if (out != NULL) {
        (void)text_clean(out, cap, raw, len, max_chars, flags);
    }
    return out;
}

const char *startup_clean_w(arena *a, const wchar_t *w, size_t max_chars)
{
    size_t len;
    char *raw = to_utf8_raw(a, w, &len);
    return raw != NULL ? clean_n(a, raw, len, max_chars, 0u) : NULL;
}

const char *startup_raw_w(arena *a, const wchar_t *w)
{
    size_t len;
    return to_utf8_raw(a, w, &len);
}

/* A copy of n bytes, terminated: the program and argument parts of a raw command. */
static const char *raw_part(arena *a, const char *p, size_t n)
{
    char *s = arena_alloc(a, n + 1u);
    if (s != NULL) {
        memcpy(s, p, n);
        s[n] = '\0';
    }
    return s;
}

/* Characters (not bytes) in UTF-8 text: count the bytes that start a character. */
static size_t utf8_chars(const char *s, size_t n)
{
    size_t i, c = 0;
    for (i = 0; i < n; i++) {
        c += ((unsigned char)s[i] & 0xC0u) != 0x80u ? 1u : 0u;
    }
    return c;
}

bool startup_set_command(arena *a, startup_item *it, const wchar_t *cmd)
{
    size_t len, es, el, as;
    char *raw = to_utf8_raw(a, cmd, &len);
    if (raw == NULL) {
        return false;
    }
    it->command_problem = startup_check_command(raw); /* read from the raw text, before cleaning */
    startup_split_command(raw, &es, &el, &as);
    it->executable = clean_n(a, raw + es, el, STARTUP_EXE_MAX, TEXT_KEEP_SPACES);
    it->arguments = clean_n(a, raw + as, len - as, STARTUP_ARGS_MAX, 0u);
    it->args_chars = utf8_chars(raw + as, len - as);
    it->executable_raw = raw_part(a, raw + es, el);
    it->arguments_raw = raw + as; /* the end of raw: already terminated */
    return it->executable != NULL && it->arguments != NULL && it->executable_raw != NULL;
}

/* ---- StartupApproved -------------------------------------------------------------------- */

/* Look up `name` under StartupApproved\<sub> of `root`; leaves the item ST_UNKNOWN if absent. */
static void approved(HKEY root, const wchar_t *sub, const wchar_t *name, startup_item *it)
{
    wchar_t key[128];
    BYTE v[64];
    DWORD size = sizeof v;
    startup_state st;
    int first;
    uint64_t when;
    (void)_snwprintf_s(key, sizeof key / sizeof key[0], _TRUNCATE, L"%ls%ls", APPROVED, sub);
    if (RegGetValueW(root, key, name, RRF_RT_REG_BINARY, NULL, v, &size) == ERROR_SUCCESS &&
        startup_decode_approved(v, size, &st, &first, &when)) {
        it->state = st;
        it->approved_byte = first;
        it->changed_filetime = when;
    } else {
        it->state = ST_ENABLED; /* no entry: Task Manager shows the item as enabled */
    }
}

/* ---- Run / RunOnce ---------------------------------------------------------------------- */

static wp_status read_run_key(arena *a, startup_list *l, HKEY root, const wchar_t *path, REGSAM view,
                              startup_source src, const wchar_t *approved_sub, wchar_t *name, BYTE *data)
{
    HKEY k;
    DWORD i;
    LSTATUS rc = RegOpenKeyExW(root, path, 0, KEY_QUERY_VALUE | view, &k);
    if (rc != ERROR_SUCCESS) {
        l->source_error[src] = rc == ERROR_FILE_NOT_FOUND ? 0u : (uint32_t)rc;
        return WP_OK;
    }
    for (i = 0;; i++) {
        DWORD name_len = NAME_CHARS, data_len = DATA_BYTES - sizeof(wchar_t), type = 0;
        startup_item *it;
        rc = RegEnumValueW(k, i, name, &name_len, NULL, &type, data, &data_len);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) continue;
        data[data_len] = 0; /* registry strings need not be terminated */
        data[data_len + 1] = 0;
        if ((it = startup_new_item(l, src)) == NULL) break;
        if ((it->name = startup_clean_w(a, name, STARTUP_NAME_MAX)) == NULL ||
            (it->name_raw = startup_raw_w(a, name)) == NULL || !startup_set_command(a, it, (const wchar_t *)data)) {
            RegCloseKey(k);
            return WP_ERR_NOMEM;
        }
        if (approved_sub != NULL) {
            approved(root, approved_sub, name, it);
        } else {
            it->state = ST_ENABLED; /* RunOnce has no StartupApproved entry */
        }
    }
    RegCloseKey(k);
    return WP_OK;
}

/* ---- Startup folders --------------------------------------------------------------------- */

/* A .lnk's target and arguments, read without Resolve. */
static bool read_link(const wchar_t *file, wchar_t *cmd, size_t cap)
{
    IShellLinkW *link = NULL;
    IPersistFile *pf = NULL;
    wchar_t target[MAX_PATH * 2], args[1024];
    bool ok = false;
    target[0] = args[0] = 0;
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link)) &&
        SUCCEEDED(IShellLinkW_QueryInterface(link, &IID_IPersistFile, (void **)&pf)) &&
        SUCCEEDED(IPersistFile_Load(pf, file, STGM_READ)) &&
        SUCCEEDED(IShellLinkW_GetPath(link, target, (int)(sizeof target / sizeof target[0]), NULL, SLGP_RAWPATH))) {
        (void)IShellLinkW_GetArguments(link, args, (int)(sizeof args / sizeof args[0]));
        (void)_snwprintf_s(cmd, cap, _TRUNCATE, args[0] != 0 ? L"\"%ls\" %ls" : L"\"%ls\"", target, args);
        ok = true;
    }
    if (pf != NULL) IPersistFile_Release(pf);
    if (link != NULL) IShellLinkW_Release(link);
    return ok;
}

static wp_status read_folder(arena *a, startup_list *l, REFKNOWNFOLDERID id, startup_source src, HKEY approved_root)
{
    PWSTR dir = NULL;
    wchar_t pattern[MAX_PATH * 2], file[MAX_PATH * 2], cmd[MAX_PATH * 2 + 1100];
    WIN32_FIND_DATAW fd;
    HANDLE f;
    HRESULT hr = SHGetKnownFolderPath(id, 0, NULL, &dir);
    if (FAILED(hr)) {
        l->source_error[src] = (uint32_t)hr;
        return WP_OK;
    }
    (void)_snwprintf_s(pattern, sizeof pattern / sizeof pattern[0], _TRUNCATE, L"%ls\\*", dir);
    f = FindFirstFileExW(pattern, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    if (f == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        l->source_error[src] = e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? 0u : (uint32_t)e;
        CoTaskMemFree(dir);
        return WP_OK;
    }
    do {
        startup_item *it;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 || _wcsicmp(fd.cFileName, L"desktop.ini") == 0) {
            continue;
        }
        if ((it = startup_new_item(l, src)) == NULL) break;
        (void)_snwprintf_s(file, sizeof file / sizeof file[0], _TRUNCATE, L"%ls\\%ls", dir, fd.cFileName);
        if (!read_link(file, cmd, sizeof cmd / sizeof cmd[0])) {
            (void)_snwprintf_s(cmd, sizeof cmd / sizeof cmd[0], _TRUNCATE, L"\"%ls\"", file); /* not a link: the file itself */
        }
        if ((it->name = startup_clean_w(a, fd.cFileName, STARTUP_NAME_MAX)) == NULL ||
            (it->name_raw = startup_raw_w(a, fd.cFileName)) == NULL || !startup_set_command(a, it, cmd)) {
            FindClose(f);
            CoTaskMemFree(dir);
            return WP_ERR_NOMEM;
        }
        approved(approved_root, L"StartupFolder", fd.cFileName, it);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    CoTaskMemFree(dir);
    return WP_OK;
}

/* ---- packaged apps' startup tasks ------------------------------------------------------ */

static wp_status read_packaged(arena *a, startup_list *l)
{
    HKEY root;
    DWORD i;
    LSTATUS rc = RegOpenKeyExW(HKEY_CURRENT_USER, APPDATA_PATH, 0, KEY_ENUMERATE_SUB_KEYS, &root);
    if (rc != ERROR_SUCCESS) {
        l->source_error[SRC_PACKAGED] = rc == ERROR_FILE_NOT_FOUND ? 0u : (uint32_t)rc;
        return WP_OK;
    }
    for (i = 0;; i++) {
        wchar_t family[256];
        DWORD flen = sizeof family / sizeof family[0], j;
        HKEY fk;
        rc = RegEnumKeyExW(root, i, family, &flen, NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS || RegOpenKeyExW(root, family, 0, KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE, &fk) != ERROR_SUCCESS) {
            continue;
        }
        for (j = 0;; j++) {
            wchar_t task[256], name[520];
            DWORD tlen = sizeof task / sizeof task[0], state = 0, shown = 0, size = sizeof state;
            startup_item *it;
            rc = RegEnumKeyExW(fk, j, task, &tlen, NULL, NULL, NULL, NULL);
            if (rc == ERROR_NO_MORE_ITEMS) break;
            if (rc != ERROR_SUCCESS ||
                RegGetValueW(fk, task, L"State", RRF_RT_REG_DWORD, NULL, &state, &size) != ERROR_SUCCESS) {
                continue; /* not a startup task */
            }
            if ((it = startup_new_item(l, SRC_PACKAGED)) == NULL) break;
            (void)_snwprintf_s(name, sizeof name / sizeof name[0], _TRUNCATE, L"%ls/%ls", family, task);
            if ((it->name = startup_clean_w(a, name, STARTUP_NAME_MAX)) == NULL ||
                (it->name_raw = startup_raw_w(a, name)) == NULL) {
                RegCloseKey(fk);
                RegCloseKey(root);
                return WP_ERR_NOMEM;
            }
            it->packaged_state = (int)state;
            size = sizeof shown;
            if (RegGetValueW(fk, task, L"ShowNotification", RRF_RT_REG_DWORD, NULL, &shown, &size) == ERROR_SUCCESS) {
                it->show_notification = (int)shown;
            }
            it->state = startup_packaged_state((int)state, it->show_notification);
        }
        RegCloseKey(fk);
    }
    RegCloseKey(root);
    return WP_OK;
}

/* ---- all of it ----------------------------------------------------------------------- */

wp_status startup_read(arena *a, bool include_tasks, startup_list *out)
{
    wchar_t *name = arena_alloc(a, NAME_CHARS * sizeof(wchar_t));
    BYTE *data = arena_alloc(a, DATA_BYTES);
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    wp_status st = WP_OK;
    uint64_t t0;
    size_t i;

    memset(out, 0, sizeof *out);
    out->items = arena_alloc(a, STARTUP_MAX_ITEMS * sizeof out->items[0]);
    if (name == NULL || data == NULL || out->items == NULL) {
        st = WP_ERR_NOMEM;
    }
    if (st == WP_OK) st = read_run_key(a, out, HKEY_CURRENT_USER, RUN_PATH, 0, SRC_RUN_USER, L"Run", name, data);
    if (st == WP_OK) st = read_run_key(a, out, HKEY_CURRENT_USER, RUNONCE_PATH, 0, SRC_RUNONCE_USER, NULL, name, data);
    if (st == WP_OK) st = read_run_key(a, out, HKEY_LOCAL_MACHINE, RUN_PATH, KEY_WOW64_64KEY, SRC_RUN_MACHINE, L"Run", name, data);
    if (st == WP_OK) st = read_run_key(a, out, HKEY_LOCAL_MACHINE, RUNONCE_PATH, KEY_WOW64_64KEY, SRC_RUNONCE_MACHINE, NULL, name, data);
    if (st == WP_OK) st = read_run_key(a, out, HKEY_LOCAL_MACHINE, RUN_PATH, KEY_WOW64_32KEY, SRC_RUN_MACHINE_32, L"Run32", name, data);
    if (st == WP_OK) st = read_run_key(a, out, HKEY_LOCAL_MACHINE, RUNONCE_PATH, KEY_WOW64_32KEY, SRC_RUNONCE_MACHINE_32, NULL, name, data);
    if (st == WP_OK) st = read_folder(a, out, &FOLDERID_Startup, SRC_FOLDER_USER, HKEY_CURRENT_USER);
    if (st == WP_OK) st = read_folder(a, out, &FOLDERID_CommonStartup, SRC_FOLDER_COMMON, HKEY_LOCAL_MACHINE);
    if (st == WP_OK) st = read_packaged(a, out);
    if (st == WP_OK) {
        t0 = platform_steady_us();
        for (i = 0; i < out->count; i++) {
            startup_item *it = &out->items[i];
            if (it->command_problem == CMD_OK) { /* an unclosed quote's "program" is not a path to open */
                startup_version_info(a, it->executable, &it->display_name, &it->company, &it->version_error);
            }
        }
        out->versions_us = platform_steady_us() - t0;
    }
    if (st == WP_OK && include_tasks) {
        t0 = platform_steady_us();
        st = startup_read_tasks(a, out);
        out->tasks_us = platform_steady_us() - t0;
    }
    if (SUCCEEDED(co)) {
        CoUninitialize(); /* only when this call initialised COM (S_OK or S_FALSE) */
    }
    return st;
}
