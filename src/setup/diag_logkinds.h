/*
 * diag_logkinds.h - every message this program writes to a log, and what the diagnostics file
 * does with a line of that kind (DESIGN.md D23; the design reviewer's ruling of 2026-12-08: the
 * log section is built by allow-list like the rest of the file).
 *
 * Included by diag.c only. Each entry is a log_msg format exactly as it stands in the source,
 * in three pieces: {kind, head, drop, rest}. head + drop + rest is the format.
 *   DIAG_LOG_KEEP    the line is shown: the text that head and rest matched. What `drop` matched
 *                    is text a caller supplied (a tool's arguments, a method name, an error's
 *                    echo of a name) and is replaced by a note.
 *   DIAG_LOG_LAST2   as KEEP, but only the last two such lines of the log are shown.
 *   DIAG_LOG_OUT     the line is left out: it names a program.
 * A log line that matches no entry is left out and counted.
 *
 * tests/log_kinds.mjs (ctest: log_kinds) fails the build when a log_msg format in src/ is not
 * here word for word, when an entry here is no longer in the source, or when the order below
 * is broken. So a new or changed log message cannot be added without deciding its kind.
 *
 * The order matters, because the first entry that matches a line decides: first every entry
 * that drops text or leaves the line out, then the plain ones, then those that begin with a
 * conversion.
 *
 * How a format matches a line (diag.c, log_match): text matches itself; %d %u %lu and the like
 * match a number, %f a decimal number, %.*s a tool's name (letters, digits, _), %s any text
 * (at the very start of a format: one word), %% a percent sign.
 */
#ifndef WP_SETUP_DIAG_LOGKINDS_H
#define WP_SETUP_DIAG_LOGKINDS_H

typedef enum diag_log_kind { DIAG_LOG_KEEP, DIAG_LOG_LAST2, DIAG_LOG_OUT } diag_log_kind;

typedef struct diag_log_entry {
    diag_log_kind kind;
    const char *head, *drop, *rest;
} diag_log_entry;

static const diag_log_entry DIAG_LOG_ENTRIES[] = {
    /* ---- text from a caller dropped, or the line left out: matched first ---- */
    {DIAG_LOG_KEEP, "tools/call %s", "%s", ""}, /* mcp/handlers.c */
    {DIAG_LOG_KEEP, "call arguments of %s:", "%s", ""}, /* mcp/handlers.c: only at --log-level debug; a caller's lists */
    {DIAG_LOG_KEEP, "error reply code=%d", " method=%s: %s", ""}, /* mcp/server.c */
    {DIAG_LOG_KEEP, "ignoring notification", " %s", ""}, /* mcp/server.c */
    {DIAG_LOG_KEEP, "request", " method=%s", " era=%s"}, /* mcp/server.c */
    {DIAG_LOG_OUT, "process events: the snapshot found no start from the session for pid %lu %s, started %s (%.1f s "
     "before the check)%s", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_OUT, "process events: the start of pid %lu %s arrived from the session after the check: late, not lost", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_OUT, "process events: a stop arrived before its start (pid %lu %s; %llu since start); the two were "
     "joined", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "pipe: call %u %.*s", "%s", " on connection %u: %llu ms%s"}, /* svc/svc_loop.c */
    {DIAG_LOG_KEEP, "service call %s:", " %s", ""}, /* svc/svc_proxy.c */
    /* ---- shown whole: this program's own wording, with numbers and its own words ---- */
    {DIAG_LOG_KEEP, "collector %s failed: %s", "", ""}, /* cli/dump.c */
    {DIAG_LOG_KEEP, "could not open log file; logging to stderr only", "", ""}, /* main.c */
    {DIAG_LOG_KEEP, "no log file of its own: it could not be opened under %%LOCALAPPDATA%% (Windows error %u); "
     "logging to the app only", "", ""}, /* core/logfile_win.c */
    {DIAG_LOG_KEEP, "also logging to %%LOCALAPPDATA%%\\winperf-mcp\\logs\\frontend.log (which tools were called, "
     "never an answer; at most 512 KiB; this account only; --no-log-file turns it off)", "", ""}, /* core/logfile_win.c */
    {DIAG_LOG_KEEP, "out of memory allocating the input buffer", "", ""}, /* main.c */
    {DIAG_LOG_KEEP, "service not used (--no-service): every tool runs in this process", "", ""}, /* main.c */
    {DIAG_LOG_KEEP, "started from an AI app's bundle (--bundle): the service is never used and no log file is kept", "", ""}, /* main.c */
    {DIAG_LOG_KEEP, "network_latency enabled (--enable-ping); public target %s", "", ""}, /* main.c */
    {DIAG_LOG_KEEP, "GPU vendor libraries off (--gpu-vendor off)", "", ""}, /* main.c */
    {DIAG_LOG_KEEP, "test hook on: server_info will sleep %u ms per call", "", ""}, /* main.c */
    {DIAG_LOG_KEEP, "shutting down (%s): %llu messages, %llu error replies", "", ""}, /* main.c */
    {DIAG_LOG_KEEP, "legacy initialize from %s %s: requested %s, answered %s", "", ""}, /* mcp/handlers.c */
    {DIAG_LOG_KEEP, "modern client %s %s", "", ""}, /* mcp/server.c */
    {DIAG_LOG_KEEP, "ignoring unexpected JSON-RPC response from client", "", ""}, /* mcp/server.c */
    {DIAG_LOG_KEEP, "legacy client sent notifications/initialized", "", ""}, /* mcp/server.c */
    {DIAG_LOG_KEEP, "internal error reply: %s", "", ""}, /* mcp/server.c */
    {DIAG_LOG_KEEP, "input already waiting after this message: %zu bytes buffered, %zu in the pipe", "", ""}, /* mcp/server.c */
    {DIAG_LOG_KEEP, "pipe: instance %u: ConnectNamedPipe error %lu; instance closed", "", ""}, /* svc/pipe_win.c */
    {DIAG_LOG_KEEP, "pipe: a SID is not a plain SID (user %s, service %s)", "", ""}, /* svc/pipe_win.c */
    {DIAG_LOG_KEEP, "pipe: the security descriptor could not be built (error %lu)", "", ""}, /* svc/pipe_win.c */
    {DIAG_LOG_KEEP, "pipe: access for %s", "", ""}, /* svc/pipe_win.c */
    {DIAG_LOG_KEEP, "pipe: the name is taken by another process; its holder could not be opened (error %lu)", "", ""}, /* svc/pipe_win.c */
    {DIAG_LOG_KEEP, "pipe: the name is taken by pid %lu in session %lu; not serving until it is free", "", ""}, /* svc/pipe_win.c */
    {DIAG_LOG_KEEP, "pipe: instance %u could not be created (error %lu)", "", ""}, /* svc/pipe_win.c */
    {DIAG_LOG_KEEP, "pipe: listening on \\\\.\\pipe\\winperf-mcp (%u of %u instances)", "", ""}, /* svc/pipe_win.c */
    {DIAG_LOG_KEEP, "service call %.*s failed: %s", "", ""}, /* svc/svc_dispatch.c */
    {DIAG_LOG_KEEP, "service call %.*s: result over %u bytes", "", ""}, /* svc/svc_dispatch.c */
    {DIAG_LOG_KEEP, "etw probe: switch ProcessEvents: %s (read %ld, value %lu)", "", ""}, /* svc/svc_etw_probe_win.c */
    {DIAG_LOG_KEEP, "etw probe: %s: not reached", "", ""}, /* svc/svc_etw_probe_win.c */
    {DIAG_LOG_KEEP, "etw probe: %s: %lu%s", "", ""}, /* svc/svc_etw_probe_win.c */
    {DIAG_LOG_KEEP, "etw probe: asked for, but the switch is off: no session started (D7)", "", ""}, /* svc/svc_etw_probe_win.c */
    {DIAG_LOG_KEEP, "etw probe: starting %ls, session GUID %ls, keyword 0x10, level 4, independent, %lu x %lu KiB "
     "buffers (max %lu)", "", ""}, /* svc/svc_etw_probe_win.c */
    {DIAG_LOG_KEEP, "etw probe: consumer thread timed out: %s", "", ""}, /* svc/svc_etw_probe_win.c */
    {DIAG_LOG_KEEP, "etw probe: %lu events in %lu s (id 1: %lu, id 2: %lu, other ids: %lu); query %s: %lu buffers of "
     "%lu KiB (min %lu, max %lu); at stop: lost %lu, realtime buffers lost %lu, buffers written %lu", "", ""}, /* svc/svc_etw_probe_win.c */
    {DIAG_LOG_KEEP, "token: %lu privilege(s): %s", "", ""}, /* svc/svc_files_win.c */
    {DIAG_LOG_KEEP, "token: TokenIsElevated %lu", "", ""}, /* svc/svc_files_win.c */
    {DIAG_LOG_KEEP, "token: write-restricted %s", "", ""}, /* svc/svc_files_win.c */
    {DIAG_LOG_KEEP, "history: the first system reading failed; no history", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "history: the ring does not fit its %u-byte cap; no history", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "history: the thread cycle counter reads nothing; no history", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "history: started; %.1f cycles/us (measured over %u ms), ring %zu bytes, system every 1 s, "
     "processes every %u s", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "history: process snapshot failed (%s)", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_LAST2, "history budget: %.4f %% of one core by cycles over %.0f s (%u system readings, %u snapshots, %u "
     "failed), whole process %.4f %% by GetProcessTimes; since start (%.0f s): %.4f %% by cycles, "
     "whole process %.4f %%%s; process interval %u s, %s; events dropped %llu, ring rows overwritten "
     "%llu; %s%s%s", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "process events: events lost (%s%s%s%s%s%s, at least %lu); history uses snapshots for this period", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "process events: complete again after %.0f s of loss (%lu lost at least)", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "process events: after a wake, the cross-check waits for the next snapshot (%llu since start)", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "history: process interval now %u s (predicted %.4f %% of one core%s)", "", ""}, /* svc/svc_history_win.c */
    {DIAG_LOG_KEEP, "pipe: connection %u refused: %s", "", ""}, /* svc/svc_loop.c */
    {DIAG_LOG_KEEP, "pipe: connection %u: %s", "", ""}, /* svc/svc_loop.c */
    {DIAG_LOG_KEEP, "pipe: connection %u timed out %s", "", ""}, /* svc/svc_loop.c */
    {DIAG_LOG_KEEP, "service stopped%s", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "power: suspend", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "power: resumed", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "the system time was changed", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "session change: type %ld, session %ld", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "stop requested", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "wait failed (error %lu)", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "no %s in the service's Parameters key: reinstall the service", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "AllowedUserSid is not a SID", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "the service's own SID could not be resolved", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "service running", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "process events: more than %u unread event versions; further ones are not logged", "", ""}, /* svc/svc_procev_drain_win.c */
    {DIAG_LOG_KEEP, "process events: %s; history uses process snapshots while such events arrive", "", ""}, /* svc/svc_procev_drain_win.c */
    {DIAG_LOG_KEEP, "process events: a sleep or hibernate of %.1f s seen (QPC minus unbiased interrupt time); event "
     "delays across it are counted apart, not as late", "", ""}, /* svc/svc_procev_drain_win.c */
    {DIAG_LOG_KEEP, "process events: an event arrived %.2f s after it happened, across a sleep or hibernate (counted "
     "apart: not late, not in the delay figures)", "", ""}, /* svc/svc_procev_drain_win.c */
    {DIAG_LOG_KEEP, "process events: ETW delivered an event %.2f s after it happened, past the 5 s margin of "
     "complete_through_utc (late; the margin needs a look)", "", ""}, /* svc/svc_procev_drain_win.c */
    {DIAG_LOG_KEEP, "process events: ETW delivered an event %.2f s after it happened (over 4 s; the margin is 5 s)", "", ""}, /* svc/svc_procev_drain_win.c */
    {DIAG_LOG_KEEP, "process events: running (session %ls, independent, 8 KiB x %lu-%lu buffers)", "", ""}, /* svc/svc_procev_win.c */
    {DIAG_LOG_KEEP, "process events: disabled (ProcessEvents is not 1); history uses process snapshots", "", ""}, /* svc/svc_procev_win.c */
    {DIAG_LOG_KEEP, "process events: failed at %s, Windows error %lu; history uses process snapshots, next try in 10 "
     "minutes", "", ""}, /* svc/svc_procev_win.c */
    {DIAG_LOG_KEEP, "process events: a session of the same name was left running (a crash?): stopped (%lu)", "", ""}, /* svc/svc_procev_win.c */
    {DIAG_LOG_KEEP, "process events: the consumer thread did not end within %lu ms; no further starts", "", ""}, /* svc/svc_procev_win.c */
    {DIAG_LOG_KEEP, "process events: out of memory; history uses process snapshots", "", ""}, /* svc/svc_procev_win.c */
    {DIAG_LOG_KEEP, "process events: reload requested; ProcessEvents %s", "", ""}, /* svc/svc_procev_win.c */
    {DIAG_LOG_KEEP, "process events: session stopped with the service (%llu starts, %llu stops since start)", "", ""}, /* svc/svc_procev_win.c */
    {DIAG_LOG_KEEP, "service: running (pid %u); calls go through it", "", ""}, /* svc/svc_proxy.c */
    {DIAG_LOG_KEEP, "service: absent; calls run in this process", "", ""}, /* svc/svc_proxy.c */
    {DIAG_LOG_KEEP, "service: version mismatch (service %s %s); calls run in this process", "", ""}, /* svc/svc_proxy.c */
    {DIAG_LOG_KEEP, "service: %s (Windows error %u); calls run in this process", "", ""}, /* svc/svc_proxy.c */
    {DIAG_LOG_KEEP, "service did not take %s (%s); running it in this process", "", ""}, /* svc/svc_proxy.c */
    {DIAG_LOG_KEEP, "test hook: server_info sleeping %u ms", "", ""}, /* tools/server_info.c */
    {DIAG_LOG_KEEP, "test hook: server_info awake, replying", "", ""}, /* tools/server_info.c */
    {DIAG_LOG_KEEP, "system_snapshot: power-on facts read from the System log", "", ""}, /* tools/snapshot_sections.c */
    {DIAG_LOG_KEEP, "GPU vendor %s: %s; next attempt in %u s", "", ""}, /* tools/tool_ctx.c */
    {DIAG_LOG_KEEP, "PDH %s set: open failed (%s); next attempt in %u s", "", ""}, /* tools/tool_ctx.c */
    {DIAG_LOG_KEEP, "PDH %s set: reopened (open %u)", "", ""}, /* tools/tool_ctx.c */
    {DIAG_LOG_KEEP, "PDH %s set: failed (%s); closed, next attempt in %u s", "", ""}, /* tools/tool_ctx.c */
    /* ---- shown whole; they begin with a conversion, so they are matched last ---- */
    {DIAG_LOG_KEEP, "%s %s starting, pid %u, %s, %s mode", "", ""}, /* main.c */
    {DIAG_LOG_KEEP, "%s %s service starting, build %s, pid %lu, %s", "", ""}, /* svc/svc_main_win.c */
    {DIAG_LOG_KEEP, "%lu calls, %lu refused connections, %lu timeouts, %lu bad frames", "", ""}, /* svc/svc_main_win.c */
};

#define DIAG_LOG_ENTRY_COUNT (sizeof DIAG_LOG_ENTRIES / sizeof DIAG_LOG_ENTRIES[0])

#endif
