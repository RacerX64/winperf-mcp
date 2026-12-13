/*
 * diag_win.c - `--diagnostics FILE` on Windows: collects the facts and writes the file whose
 * text diag.c makes (Phase 13, decision 9; the design reviewer's conditions of 2026-12-08).
 *
 * A command, never an MCP tool: no tool an assistant calls through this program can reach it
 * (lint rule 13). It sends nothing. It never writes over an existing file. It reads:
 *   - each tool's answer, in this process or through the service like any call, and keeps only
 *     whether it ran, how long it took and the reasons in degraded[] (diag_tool)
 *   - the Windows build and edition, the CPU's model name, the memory size, the GPU names
 *   - which AI apps this program registered itself with (names only; diag_clients)
 *   - the end of the service's own log
 *   - the end of the front-end's own log (core/logfile.h), through the same allow-list
 * It does not read an AI app's configuration file, so a log a front-end was told to write
 * elsewhere with --log-file is not included.
 *
 * Every line of the file, whoever wrote the text, goes through the masks in diag_add. The
 * words masked wherever they stand are read here: the account name, the profile folder's name
 * and this PC's names.
 *
 * Sources (Microsoft Learn): RegGetValueW, GetUserNameW, SHGetKnownFolderPath (FOLDERID_Profile,
 * FOLDERID_ProgramData), GetActiveProcessorCount, GlobalMemoryStatusEx, CreateFileW (CREATE_NEW),
 * SetFilePointerEx, ReadFile, WriteFile, FlushFileBuffers.
 */
#include "setup/reg_win.h"
#include "setup/setup_main.h"

#include <knownfolders.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "core/arena.h"
#include "core/gpu_adapters.h"
#include "core/log.h"
#include "core/logfile.h"
#include "core/platform.h"
#include "core/status.h"
#include "setup/diag.h"
#include "svc/svc_proxy_win.h" /* the link to the service, and the service log's place */
#include "tools/collector_ops.h"
#include "tools/tool.h"
#include "tools/tool_ctx.h"

#define DIAG_CALL_ARENA (32u * 1024u * 1024u) /* what a request gets in the server */
#define DIAG_LOG_TAIL_BYTES (48u * 1024u)

/* ---- small readers --------------------------------------------------------------------------- */

/* A text value from the registry (HKEY_LOCAL_MACHINE), as UTF-8; "" when it cannot be read. */
static void reg_text(const wchar_t *key, const wchar_t *value, char *out, size_t cap)
{
    wchar_t w[256];
    DWORD bytes = sizeof w;
    out[0] = '\0';
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_SZ, NULL, w, &bytes) != ERROR_SUCCESS) return;
    w[sizeof w / sizeof w[0] - 1] = L'\0';
    if (!reg_win_utf8(w, out, cap)) out[0] = '\0';
}

static bool reg_number(const wchar_t *key, const wchar_t *value, DWORD *out)
{
    DWORD bytes = sizeof *out;
    return RegGetValueW(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_DWORD, NULL, out, &bytes) == ERROR_SUCCESS;
}

/* The words that are masked wherever they stand: the account name and the profile folder's
 * name (they differ on some PCs), and this PC's names. */
static void read_names(diag_names *names)
{
    wchar_t user[257];
    DWORD chars = sizeof user / sizeof user[0];
    PWSTR profile = NULL;
    memset(names, 0, sizeof *names);
    ev_this_pc_names(&names->pc);
    if (GetUserNameW(user, &chars)) (void)reg_win_utf8(user, names->word[0], sizeof names->word[0]);
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Profile, 0, NULL, &profile))) {
        const wchar_t *leaf = wcsrchr(profile, L'\\');
        if (leaf != NULL && leaf[1] != L'\0') (void)reg_win_utf8(leaf + 1, names->word[1], sizeof names->word[1]);
    }
    CoTaskMemFree(profile);
}

/* ---- the sections ---------------------------------------------------------------------------- */

static void add_pc(diag_out *d)
{
    static const wchar_t nt[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    static gpu_adapter_list gpus;
    char build[64], edition[64], display[64], cpu[128];
    DWORD ubr = 0;
    MEMORYSTATUSEX mem;
    size_t i;

    diag_add(d, 0, "");
    diag_add(d, 0, "This PC");
    reg_text(nt, L"CurrentBuild", build, sizeof build);
    reg_text(nt, L"EditionID", edition, sizeof edition);
    reg_text(nt, L"DisplayVersion", display, sizeof display);
    if (reg_number(nt, L"UBR", &ubr)) {
        diag_addf(d, DIAG_KEEP_DOTTED, "  Windows build %s.%lu, version %s, edition %s", build[0] != '\0' ? build : "?",
                  (unsigned long)ubr, display[0] != '\0' ? display : "?", edition[0] != '\0' ? edition : "?");
    } else {
        diag_addf(d, DIAG_KEEP_DOTTED, "  Windows build %s, version %s, edition %s", build[0] != '\0' ? build : "?",
                  display[0] != '\0' ? display : "?", edition[0] != '\0' ? edition : "?");
    }
    reg_text(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString", cpu, sizeof cpu);
    diag_addf(d, 0, "  CPU: %s, %lu logical processors", cpu[0] != '\0' ? cpu : "model name not read",
              (unsigned long)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    mem.dwLength = sizeof mem; /* the call checks this size before it fills the struct */
    if (GlobalMemoryStatusEx(&mem)) {
        diag_addf(d, 0, "  memory: %llu MiB", (unsigned long long)(mem.ullTotalPhys / (1024u * 1024u)));
    } else {
        diag_add(d, 0, "  memory: not read");
    }
    if (gpu_adapters_read(&gpus) != WP_OK || gpus.failed_call != NULL) {
        diag_addf(d, 0, "  GPUs: not read (%s failed)", gpus.failed_call != NULL ? gpus.failed_call : "the adapter list");
        return;
    }
    for (i = 0; i < gpus.count; i++) {
        if (!gpus.items[i].software) diag_addf(d, 0, "  GPU: %s", gpus.items[i].name);
    }
    diag_add(d, 0, "  (GPU driver versions are not collected)");
}

/* The arguments each tool is called with: the defaults, with the shortest window, and for the
 * two tools that need a subject, this program itself. */
static void tool_arguments(const char *name, char *out, size_t cap)
{
    static const char *const windowed[] = {"system_snapshot", "top_processes", "cpu_core_activity", "gpu_activity",
                                           "disk_net_activity", "services_overview", "wmi_activity"};
    size_t i;
    (void)snprintf(out, cap, "{}");
    if (strcmp(name, "process_detail") == 0) {
        (void)snprintf(out, cap, "{\"pid\":%lu,\"window_seconds\":1}", (unsigned long)GetCurrentProcessId());
    } else if (strcmp(name, "find_processes") == 0) {
        (void)snprintf(out, cap, "{\"name\":\"winperf-mcp\"}");
    }
    for (i = 0; i < sizeof windowed / sizeof windowed[0]; i++) {
        if (strcmp(name, windowed[i]) == 0) (void)snprintf(out, cap, "{\"window_seconds\":1}");
    }
}

/* Runs one tool as the server would. `facts`: write server_info's facts instead of the tool's
 * line. */
static void run_tool(diag_out *d, const tool_def *def, tool_ctx *tools, wp_log *log, bool facts)
{
    arena a;
    yyjson_alc alc;
    yyjson_mut_doc *doc;
    yyjson_doc *args_doc;
    tool_call call;
    char args[96];
    uint64_t start;
    wp_status st;

    arena_init(&a, DIAG_CALL_ARENA);
    alc = json_arena_allocator(&a);
    doc = yyjson_mut_doc_new(&alc);
    tool_arguments(def->name, args, sizeof args);
    args_doc = yyjson_read_opts(args, strlen(args), YYJSON_READ_NOFLAG, &alc, NULL);
    if (doc == NULL || args_doc == NULL) {
        if (facts) {
            diag_server_facts(d, NULL);
        } else {
            diag_tool(d, def->name, false, false, "out of memory", NULL, 0);
        }
        arena_free(&a);
        return;
    }
    memset(&call, 0, sizeof call);
    call.arena = &a;
    call.doc = doc;
    call.args = yyjson_doc_get_root(args_doc);
    call.log = log;
    call.era = "none";
    call.protocol_version = "none"; /* no client: this is the command line */
    call.ctx = tools;
    start = platform_steady_us();
    st = tool_run(def, &call); /* through the service when it is there, like any call */
    if (facts) {
        diag_server_facts(d, st == WP_OK && !call.is_error && call.structured != NULL
                                 ? yyjson_mut_obj_get(call.structured, "data") : NULL);
    } else {
        diag_tool(d, def->name, st == WP_OK, call.is_error, st == WP_OK ? call.error_text : wp_status_name(st),
                  call.structured, (platform_steady_us() - start) / 1000u);
    }
    arena_free(&a);
}

bool setup_server_info(bool *service_running, bool *same_build, char *state, size_t state_cap, int *token_restricted)
{
    static tool_ctx tools;
    static svc_proxy_win proxy;
    const tool_def *def = tool_find("server_info", sizeof "server_info" - 1);
    static const char empty[] = "{}";
    char args[4];
    arena a;
    yyjson_alc alc;
    yyjson_doc *args_doc;
    tool_call call;
    wp_log log;
    bool answered = false;

    *service_running = *same_build = false;
    *token_restricted = 0; /* D14: 0 not reported, 1 the service says its token is write-restricted, 2 it says not */
    (void)snprintf(state, state_cap, "%s", "not reported");
    if (def == NULL) return false;
    log_init(&log, LOG_ERROR);
    log.to_stderr = 0;
    tool_ctx_init(&tools, &collector_ops_win, &log);
    svc_proxy_win_init(&proxy, &log);
    tools.remote = &proxy.proxy.remote;
    arena_init(&a, DIAG_CALL_ARENA);
    alc = json_arena_allocator(&a);
    memcpy(args, empty, sizeof empty);
    args_doc = yyjson_read_opts(args, sizeof empty - 1, YYJSON_READ_NOFLAG, &alc, NULL);
    memset(&call, 0, sizeof call);
    call.arena = &a;
    call.doc = yyjson_mut_doc_new(&alc);
    call.log = &log;
    call.era = "none";
    call.protocol_version = "none";
    call.ctx = &tools;
    if (args_doc != NULL && call.doc != NULL) {
        call.args = yyjson_doc_get_root(args_doc);
        if (tool_run(def, &call) == WP_OK && !call.is_error && call.structured != NULL) {
            yyjson_mut_val *data = yyjson_mut_obj_get(call.structured, "data");
            yyjson_mut_val *server = yyjson_mut_is_obj(data) ? yyjson_mut_obj_get(data, "server") : NULL;
            yyjson_mut_val *service = yyjson_mut_is_obj(data) ? yyjson_mut_obj_get(data, "service") : NULL;
            yyjson_mut_val *st = yyjson_mut_is_obj(service) ? yyjson_mut_obj_get(service, "state") : NULL;
            yyjson_mut_val *mine = yyjson_mut_is_obj(server) ? yyjson_mut_obj_get(server, "build_id") : NULL;
            yyjson_mut_val *theirs = yyjson_mut_is_obj(service) ? yyjson_mut_obj_get(service, "build_id") : NULL;
            answered = yyjson_mut_is_obj(server);
            if (yyjson_mut_is_str(st)) {
                (void)snprintf(state, state_cap, "%s", yyjson_mut_get_str(st));
                /* "version_mismatch": it runs, as another build (D17); same_build says so */
                *service_running = strcmp(yyjson_mut_get_str(st), "running") == 0 ||
                                   strcmp(yyjson_mut_get_str(st), "version_mismatch") == 0;
            }
            *same_build = yyjson_mut_is_str(mine) && yyjson_mut_is_str(theirs) &&
                          strcmp(yyjson_mut_get_str(mine), yyjson_mut_get_str(theirs)) == 0;
            {
                yyjson_mut_val *wr = yyjson_mut_is_obj(service) ? yyjson_mut_obj_get(service, "token_write_restricted") : NULL;
                if (yyjson_mut_is_bool(wr)) *token_restricted = yyjson_mut_get_bool(wr) ? 1 : 2;
            }
        }
    }
    tool_ctx_close(&tools);
    arena_free(&a);
    return answered;
}

static void add_tools(diag_out *d, bool facts_only)
{
    static tool_ctx tools;
    static svc_proxy_win proxy;
    wp_log log;
    size_t i;

    log_init(&log, LOG_ERROR);
    log.to_stderr = 0; /* the tools' own log lines are not wanted on the terminal */
    tool_ctx_init(&tools, &collector_ops_win, &log);
    svc_proxy_win_init(&proxy, &log);
    tools.remote = &proxy.proxy.remote;
    if (facts_only) {
        const tool_def *info = tool_find("server_info", sizeof "server_info" - 1);
        if (info != NULL) run_tool(d, info, &tools, &log, true);
    } else {
        diag_add(d, 0, "");
        diag_add(d, 0, "Each tool, called once with its defaults (only whether it ran; none of its answer is kept)");
        for (i = 0; i < all_tools_count; i++) {
            if (tool_listed(all_tools[i], &tools)) {
                run_tool(d, all_tools[i], &tools, &log, false);
            } else {
                diag_addf(d, 0, "  %s: not called (it is off unless the AI app's entry turns it on)", all_tools[i]->name);
            }
        }
    }
    tool_ctx_close(&tools);
}

/* The end of one of this program's two logs, through the allow-list (diag_log_tail).
 * `absent`: what to say when there is no such file. */
static void add_log(diag_out *d, const char *title, const wchar_t *path, const char *absent)
{
    static char text[DIAG_LOG_TAIL_BYTES];
    HANDLE h;
    LARGE_INTEGER size = {0}, from;
    DWORD got = 0, total = 0, error;
    bool ok = true;

    /* shared for writing and deleting: the log is still being written to, and is renamed when full */
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        diag_add(d, 0, "");
        diag_add(d, 0, title);
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            diag_add(d, 0, absent);
        } else {
            diag_addf(d, 0, "  (not readable from this account: Windows error %lu)", (unsigned long)error);
        }
        return;
    }
    from.QuadPart = 0;
    if (GetFileSizeEx(h, &size) && size.QuadPart > (LONGLONG)sizeof text) from.QuadPart = size.QuadPart - (LONGLONG)sizeof text;
    ok = SetFilePointerEx(h, from, NULL, FILE_BEGIN) != 0;
    while (ok && total < sizeof text) {
        ok = ReadFile(h, text + total, (DWORD)(sizeof text - total), &got, NULL) != 0;
        if (got == 0) break;
        total += got;
    }
    CloseHandle(h);
    if (!ok) {
        diag_add(d, 0, "");
        diag_add(d, 0, title);
        diag_add(d, 0, "  (it could not be read)");
        return;
    }
    diag_log_tail(d, title, text, total, from.QuadPart == 0);
}

/* The front-end's own log (core/logfile.h) and the service's. A standard account may not be
 * allowed to read the service's. */
static void add_logs(diag_out *d)
{
    wchar_t path[MAX_PATH * 2];
    PWSTR base = NULL;
    if (logfile_default_path(path, sizeof path / sizeof path[0])) {
        add_log(d, "This program's own log (its last lines)", path,
                "  (there is none: no AI app has started this program since it was installed, or it runs with "
                "--log-file or --no-log-file)");
    }
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_ProgramData, 0, NULL, &base)) &&
        _snwprintf_s(path, sizeof path / sizeof path[0], _TRUNCATE, L"%ls%ls%ls", base, SVC_LOG_SUBDIR, SVC_LOG_FILE) > 0) {
        add_log(d, "The service's log (its last lines)", path,
                "  (there is none: the service is not installed, or has never run)");
    }
    CoTaskMemFree(base);
}

/* ---- the command ----------------------------------------------------------------------------- */

static int usage(void)
{
    reg_win_say(NULL, "usage: winperf-mcp --diagnostics FILE");
    reg_win_say(NULL, "  Writes one text file about this program for a bug report: versions, whether each tool ran, the");
    reg_win_say(NULL, "  end of the service's log, with names and addresses masked. Sends nothing. FILE must not exist yet.");
    return 2;
}

int diag_main(int argc, char **argv)
{
    static char buf[DIAG_CAP];
    static diag_names names;
    static reg_record record;
    wchar_t path[REG_PATH_MAX];
    char line[REG_PATH_MAX * 3 + 96], path8[REG_PATH_MAX * 3];
    diag_out d;
    HANDLE h;
    size_t len, done = 0;
    bool ok = true;

    if (argc != 2 || argv[1][0] == '\0' || argv[1][0] == '-' || !reg_win_wide(argv[1], path, REG_PATH_MAX)) return usage();
    /* The file is made first, empty: a file that already exists stops the command before
     * anything is collected, and nothing of the user's is ever written over. */
    h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_EXISTS) {
            reg_win_say(NULL, "nothing was written: that file exists already, and this command never writes over a file. "
                              "Give a name that is not in use.");
            return REG_REFUSED;
        }
        (void)snprintf(line, sizeof line, "error: the file could not be created (Windows error %lu). Nothing was written.",
                       (unsigned long)error);
        reg_win_say(NULL, line);
        return REG_FAILED;
    }
    reg_win_say(NULL, "Collecting: each tool is called once. This takes about 20 seconds. Nothing is sent anywhere.");

    read_names(&names);
    diag_begin(&d, buf, sizeof buf, &names);
    add_tools(&d, true); /* this program and the service, from server_info */
    add_pc(&d);
    add_tools(&d, false);
    diag_clients(&d, reg_win_record_read(&record) ? &record : NULL);
    add_logs(&d);
    len = diag_end(&d);

    while (ok && done < len) {
        DWORD put = 0;
        ok = WriteFile(h, buf + done, (DWORD)(len - done), &put, NULL) && put > 0;
        done += put;
    }
    ok = ok && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) {
        (void)DeleteFileW(path); /* the file this command made a moment ago, and only that */
        reg_win_say(NULL, "error: the file could not be written. It was removed again.");
        return REG_FAILED;
    }
    if (!reg_win_utf8(path, path8, sizeof path8)) path8[0] = '\0';
    (void)snprintf(line, sizeof line, "Written: %s (%lu bytes%s).", path8, (unsigned long)len,
                   d.cut ? ", cut at its size limit" : "");
    reg_win_say(NULL, line);
    reg_win_say(NULL, "Read it before you attach it to anything: it is plain text, and you decide whether it leaves this PC.");
    return REG_DONE;
}
