/*
 * main.c - argument parsing and mode selection (DESIGN.md section 3).
 *
 * Exit codes: 0 clean shutdown (stdin closed), 1 fatal error, 2 bad command line.
 *
 * The program starts in wmain(), not main(). With main(), Windows hands us the command line
 * converted to the machine's legacy "ANSI" code page, where a path like D:\журнал\日志.log
 * can lose characters before we ever see it. wmain() receives the original UTF-16 text,
 * which we convert to UTF-8 once, here, so every later part of the program sees UTF-8.
 */
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "cli/dump.h"
#include "cli/usage.h"
#include "core/arena.h"
#include "core/log.h"
#include "core/logfile.h"
#include "core/platform.h"
#include "mcp/framing.h"
#include "mcp/server.h"
#include "setup/setup_main.h" /* D22: the client-registration commands */
#include "svc/svc_main.h"
#include "svc/svc_proxy_win.h"
#include "tools/tool.h" /* TOOL_GATE_PING */
#include "tools/tool_ctx.h"
#include "version.h"

/* Adapters between the platform's stdin/stdout and the framer / JSON-RPC writer. */
static wp_status read_stdin(void *ctx, char *buf, size_t cap, size_t *got)
{
    (void)ctx;
    return platform_read_stdin(buf, cap, got);
}

static wp_status write_stdout(void *ctx, const char *data, size_t len)
{
    (void)ctx;
    return platform_write_stdout(data, len);
}

static void write_text(const char *s)
{
    (void)platform_write_stdout(s, strlen(s));
}

static void write_err(const char *s)
{
    platform_write_stderr(s, strlen(s));
}

typedef struct options {
    const char *log_file;
    log_level level;
    int dump_index; /* index of the collector name after --dump; 0 = MCP mode */
    int probe_index; /* --probe-pipe: index of what follows it (debug builds); 0 = not asked */
    uint32_t test_slow_ms; /* --test-slow-ms (debug builds only); 0 = off */
    bool gpu_vendor_off;   /* --gpu-vendor off */
    bool service;          /* --service */
    bool no_service;       /* --no-service: never use the service's pipe */
    bool no_log_file;      /* --no-log-file: no log file of its own (core/logfile.h) */
    bool bundle;           /* --bundle (0.14.1): this copy is inside an AI app's bundle */
    int install;           /* 1 --install-service, 2 --uninstall-service, 0 neither */
    const char *allow_user;/* --allow-user */
    unsigned install_flags;/* --start, --wait-on-error (svc/svc_main.h), for the installer */
    int process_events;    /* --process-events: 1 on, 0 off, -1 not given (D20) */
    int etw_access_index;  /* --etw-access: index of its action (D20); 0 = not asked */
    int setup_index;       /* --list-clients, --register-client, --unregister-client (D22): its index */
    bool enable_ping;      /* --enable-ping (D21) */
    const char *ping_public; /* --ping-public's text; never logged (D21) */
} options;

#ifdef WP_TEST_HOOKS
int probe_pipe(int argc, char **argv); /* cli/probe_pipe.c, debug builds only */

/*
 * `#ifdef` is decided by the compiler, not at run time: CMake defines WP_TEST_HOOKS only
 * for Debug builds, so in a release build this function and the option do not exist at
 * all, and "--test-slow-ms" is an unknown option there.
 */
static bool parse_ms(const char *text, uint32_t *out)
{
    char *end = NULL;
    unsigned long v = strtoul(text, &end, 10);
    if (end == text || *end != '\0' || text[0] == '-' || v < 1ul || v > 600000ul) {
        return false;
    }
    *out = (uint32_t)v;
    return true;
}
#endif

/* Returns -1 to exit with code 2, 1 to exit 0 (help/version shown), 0 to run. */
static int parse_args(int argc, char **argv, options *opt)
{
    int i;
    opt->log_file = NULL;
    opt->level = LOG_INFO;
    opt->dump_index = 0;
    opt->probe_index = 0;
    opt->test_slow_ms = 0;
    opt->gpu_vendor_off = false;
    opt->service = false;
    opt->no_service = false;
    opt->no_log_file = false;
    opt->bundle = false;
    opt->install = 0;
    opt->install_flags = 0;
    opt->process_events = -1;
    opt->etw_access_index = 0;
    opt->setup_index = 0;
    opt->allow_user = NULL;
    opt->enable_ping = false;
    opt->ping_public = NULL;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--stdio") == 0) {
            /* default mode; accepted for clarity in client configs */
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            write_text(usage_text);
            return 1;
        } else if (strcmp(a, "--version") == 0) {
            write_text(WP_SERVER_NAME " " WP_SERVER_VERSION "\n");
            return 1;
        } else if (strcmp(a, "--log-file") == 0 && i + 1 < argc) {
            opt->log_file = argv[++i];
        } else if (strcmp(a, "--log-level") == 0 && i + 1 < argc) {
            if (log_level_parse(argv[++i], &opt->level) != 0) {
                write_err("error: --log-level must be error, warn, info or debug\n");
                return -1;
            }
        } else if (strcmp(a, "--gpu-vendor") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "on") != 0 && strcmp(v, "off") != 0) {
                write_err("error: --gpu-vendor must be on or off\n");
                return -1;
            }
            opt->gpu_vendor_off = strcmp(v, "off") == 0;
        } else if (strcmp(a, "--dump") == 0) {
            if (i + 1 >= argc) {
                write_err("error: --dump needs a collector name (try --help)\n");
                return -1;
            }
            opt->dump_index = i + 1; /* everything after it belongs to the collector */
            return 0;
#ifdef WP_TEST_HOOKS
        } else if (strcmp(a, "--probe-pipe") == 0) {
            opt->probe_index = i + 1; /* everything after it belongs to the probe */
            return 0;
        } else if (strcmp(a, "--test-slow-ms") == 0 && i + 1 < argc) {
            if (!parse_ms(argv[++i], &opt->test_slow_ms)) {
                write_err("error: --test-slow-ms must be a whole number from 1 to 600000\n");
                return -1;
            }
#endif
        } else if (strcmp(a, "--enable-ping") == 0) {
            opt->enable_ping = true;
        } else if (strcmp(a, "--ping-public") == 0 && i + 1 < argc) {
            opt->ping_public = argv[++i];
        } else if (strcmp(a, "--service") == 0) {
            opt->service = true;
        } else if (strcmp(a, "--no-service") == 0) {
            opt->no_service = true;
        } else if (strcmp(a, "--no-log-file") == 0) {
            opt->no_log_file = true;
        } else if (strcmp(a, "--bundle") == 0) {
            opt->bundle = true;
        } else if (setup_is_action(a)) {
            if (i != 1) { /* D22: a setup action stands alone, first; no server option goes with it */
                write_err("error: a setup action (--list-clients, --register-client, --unregister-client, --diagnostics, "
                          "--verify-install, --uninstall-user) takes no server option before it\n");
                return -1;
            }
            opt->setup_index = i; /* the action and what follows it belong to setup_main */
            return 0;
        } else if (strcmp(a, "--etw-access") == 0) {
            if (i + 1 >= argc) {
                write_err("error: --etw-access needs show, grant RIGHT... or remove\n");
                return -1;
            }
            opt->etw_access_index = i + 1; /* everything after it belongs to --etw-access */
            return 0;
        } else if (strcmp(a, "--install-service") == 0) {
            opt->install = 1;
        } else if (strcmp(a, "--uninstall-service") == 0) {
            opt->install = 2;
        } else if (strcmp(a, "--start") == 0) {
            opt->install_flags |= SVC_INSTALL_START;
        } else if (strcmp(a, "--wait-on-error") == 0) {
            opt->install_flags |= SVC_INSTALL_WAIT_ON_ERROR;
        } else if (strcmp(a, "--allow-user") == 0 && i + 1 < argc) {
            opt->allow_user = argv[++i];
        } else if (strcmp(a, "--process-events") == 0) {
            const char *v = i + 1 < argc ? argv[++i] : "";
            if (strcmp(v, "on") != 0 && strcmp(v, "off") != 0) {
                write_err("error: --process-events must be on or off\n");
                return -1;
            }
            opt->process_events = strcmp(v, "on") == 0 ? 1 : 0;
        } else {
            write_err("error: unknown or incomplete option (try --help)\n");
            return -1;
        }
    }
    return 0;
}

static int run(int argc, char **argv)
{
    options opt;
    wp_log log;
    framer f;
    mcp_server server;
    tool_ctx tools; /* long-lived tool state: open PDH queries (tools/tool_ctx.h) */
    ping_addr ping_public = {0}; /* --ping-public, parsed (D21); never printed or logged */
    svc_proxy_win proxy; /* the link to the service (Phase 6; svc/svc_proxy.h) */
    static logfile own_log; /* the front-end's own log file; static: it holds two long paths */
    bool own_log_open = false;
    rpc_out out;
    wp_status st;
    int parsed;

    parsed = parse_args(argc, argv, &opt);
    if (parsed != 0) {
        return parsed < 0 ? 2 : 0;
    }
    /* 0.14.1: --bundle is what an AI app's bundle passes (its manifest holds the arguments, which
     * the person cannot edit). It stands for "never the service, no log file of its own", and
     * goes with nothing that a bundle must not be: the service, a named log file, the network
     * test, a dump, or any command that installs or sets up. Checked before anything runs. */
    if (opt.bundle) {
        if (opt.service || opt.log_file != NULL || opt.enable_ping || opt.ping_public != NULL || opt.dump_index != 0 ||
            opt.install != 0 || opt.allow_user != NULL || opt.install_flags != 0 || opt.process_events >= 0 ||
            opt.etw_access_index != 0 || opt.setup_index != 0 || opt.probe_index != 0) {
            write_err("error: --bundle is for the copy inside an AI app's bundle. It goes with --stdio, --log-level and "
                      "--gpu-vendor only: not with --service, --log-file, --enable-ping, --dump, or a set-up or "
                      "install command\n");
            return 2;
        }
        opt.no_service = true;
        opt.no_log_file = true;
    }
    /* D21 (flags F2 and F6): the ping options belong to a client's server configuration only, and
     * a bad address stops the server here, before anything runs. */
    if ((opt.enable_ping || opt.ping_public != NULL) &&
        (opt.install != 0 || opt.allow_user != NULL || opt.service || opt.dump_index != 0 ||
         opt.etw_access_index != 0 || opt.process_events >= 0 || opt.probe_index != 0)) {
        write_err("error: --enable-ping and --ping-public go only in a client's server configuration (stdio mode)\n");
        return 2;
    }
    if (opt.ping_public != NULL && (!opt.enable_ping || ping_public_parse(opt.ping_public, &ping_public) != WP_OK)) {
        write_err(opt.enable_ping ? "error: --ping-public must be one IPv4 host address, as a literal; names are never "
                                    "looked up (not 0.x, 127.x, multicast or reserved)\n"
                                  : "error: --ping-public goes only with --enable-ping\n");
        return 2;
    }
#ifdef WP_TEST_HOOKS
    if (opt.probe_index != 0) {
        return probe_pipe(argc - opt.probe_index, argv + opt.probe_index);
    }
#endif
    if (opt.setup_index != 0) {
        return setup_main(argc - opt.setup_index, argv + opt.setup_index);
    }
    if (opt.etw_access_index != 0) {
        return svc_etw_access_main(argc - opt.etw_access_index, argv + opt.etw_access_index);
    }
    if (opt.process_events >= 0 && opt.install == 0 && opt.allow_user == NULL) {
        if (opt.service || opt.no_service || opt.log_file != NULL || opt.dump_index != 0) {
            write_err("error: --process-events on|off goes alone, or with --install-service\n");
            return 2;
        }
        return svc_pevcmd_main(opt.process_events == 1);
    }
    if (opt.install != 0 || opt.allow_user != NULL || opt.install_flags != 0) {
        if (opt.install == 0 || opt.service ||
            (opt.install == 2 && (opt.allow_user != NULL || opt.process_events >= 0 || (opt.install_flags & SVC_INSTALL_START) != 0))) {
            write_err("error: --allow-user, --process-events and --start go only with --install-service, and --wait-on-error "
                      "only with --install-service or --uninstall-service; they take no other mode\n");
            return 2;
        }
        return svc_install_main(opt.install == 2, opt.allow_user, opt.process_events, opt.install_flags);
    }
    if (opt.service) {
        if (opt.log_file != NULL || opt.test_slow_ms != 0 || opt.no_service) {
            write_err("error: --service writes its own log, and takes no test hooks or --no-service\n");
            return 2;
        }
        return svc_main(opt.level, opt.gpu_vendor_off);
    }

    log_init(&log, opt.level);
    if (opt.log_file != NULL && log_open_file(&log, opt.log_file) != WP_OK) {
        log_msg(&log, LOG_WARN, "could not open log file; logging to stderr only");
    }
    /* The front-end's own log file (core/logfile.h; DESIGN D24): only for the MCP server
     * itself, not for --dump, and not when the person named a file or said none. */
    if (opt.log_file == NULL && !opt.no_log_file && opt.dump_index == 0) own_log_open = logfile_attach_default(&own_log, &log);
    log_msg(&log, LOG_INFO, "%s %s starting, pid %u, %s, %s mode", WP_SERVER_NAME, WP_SERVER_VERSION,
            (unsigned)platform_pid(), platform_is_elevated() ? "elevated" : "not elevated",
            opt.dump_index != 0 ? "dump" : "stdio");
    if (own_log_open) logfile_say_where(&log);

    if (opt.dump_index != 0) {
        int code = dump_run(argc - opt.dump_index, argv + opt.dump_index, &log);
        log_close(&log);
        return code;
    }

    if (framer_init(&f, read_stdin, NULL) != WP_OK) {
        log_msg(&log, LOG_ERROR, "out of memory allocating the input buffer");
        log_close(&log);
        return 1;
    }
    out.write = write_stdout;
    out.ctx = NULL;
    mcp_server_init(&server, &log, out);
    tool_ctx_init(&tools, &collector_ops_win, &log);
    server.tools = &tools;
    server.input_pending = platform_stdin_pending;
    tools.test_slow_ms = opt.test_slow_ms;
    if (!opt.no_service) {
        svc_proxy_win_init(&proxy, &log);
        tools.remote = &proxy.proxy.remote; /* calls go through the service when it is there */
    } else if (opt.bundle) {
        log_msg(&log, LOG_INFO, "started from an AI app's bundle (--bundle): the service is never used and no log file is kept");
    } else {
        log_msg(&log, LOG_INFO, "service not used (--no-service): every tool runs in this process");
    }
    tools.from_bundle = opt.bundle;
    tools.gpu_vendor_off = opt.gpu_vendor_off;
    if (opt.enable_ping) { /* D21: listed only now; the address itself is never logged */
        tools.gates |= TOOL_GATE_PING;
        tools.ping = &ping_ops_win;
        tools.ping_public_set = opt.ping_public != NULL;
        tools.ping_public = ping_public;
        log_msg(&log, LOG_INFO, "network_latency enabled (--enable-ping); public target %s",
                opt.ping_public != NULL ? "configured" : "not configured");
    }
    if (opt.gpu_vendor_off) {
        log_msg(&log, LOG_INFO, "GPU vendor libraries off (--gpu-vendor off)");
    }
    if (opt.test_slow_ms != 0) {
        log_msg(&log, LOG_WARN, "test hook on: server_info will sleep %u ms per call", (unsigned)opt.test_slow_ms);
    }

    st = mcp_run(&server, &f);
    tool_ctx_close(&tools); /* close any PDH query still open */

    log_msg(&log, LOG_INFO, "shutting down (%s): %llu messages, %llu error replies",
            st == WP_OK ? "end of input" : wp_status_name(st),
            (unsigned long long)server.messages, (unsigned long long)server.errors_sent);
    framer_free(&f);
    log_close(&log);
    if (own_log_open) logfile_close(&own_log);
    return st == WP_OK ? 0 : 1;
}

/* The `wmain` entry point (see the comment at the top). MSVC picks it automatically. */
int wmain(int argc, wchar_t **wargv)
{
    arena args_arena; /* lives until the process exits */
    char **argv = NULL;
    wp_status st;
    int code;

    platform_harden_dll_search(); /* first: nothing has loaded a DLL by name yet (D19) */
    platform_init_stdio();
    arena_init(&args_arena, 1024u * 1024u); /* the command line itself is at most 32 KiB */
    st = platform_utf8_argv(argc, wargv, &args_arena, &argv);
    if (st != WP_OK) {
        write_err(st == WP_ERR_INVALID ? "error: an argument is not valid Unicode text\n"
                                       : "error: out of memory reading the command line\n");
        arena_free(&args_arena);
        return 2;
    }
    code = run(argc, argv);
    arena_free(&args_arena);
    return code;
}
