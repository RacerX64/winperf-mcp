/*
 * playbook.h - the server's own guidance text: the short playbook sent in the server
 * instructions at connection, and the full diagnose_slow_pc prompt (docs/TOOLS.md,
 * "Prompt: diagnose_slow_pc"). Both are server-authored; nothing from other software is
 * ever mixed into them, except the user's own symptom, which the prompt quotes after it
 * has been cleaned (DESIGN.md section 7).
 */
#ifndef WP_TOOLS_PLAYBOOK_H
#define WP_TOOLS_PLAYBOOK_H

#include <stdbool.h>
#include <stddef.h>

/*
 * The rules drawn from the Phase 5 scenario (docs/FINDINGS.md section 4; placement approved
 * by the owner on 2026-11-28). Each is one sentence, defined once here so the prompt, the
 * server instructions and the tool descriptions say it in the same words, and
 * tests/test_prompts.c checks that each appears where it is assigned:
 *   rule 1 duplicates:  prompt; top_processes, process_detail
 *   rule 2 memory:      prompt and instructions (the existing memory line)
 *   rule 3 event count: prompt; recent_events
 *   rule 4 security:    prompt and instructions
 *   rule 5 startup:     prompt; startup_items (and its include_arguments input)
 *   rule 6 event time:  prompt; recent_events
 *   rule 7 brief processes (Phase 9, owner 2026-12-04, after a client said "no processes
 *     started" from a top_processes window while cuepkg.exe started every 2.15 s, FINDINGS
 *     2k): prompt; top_processes, process_detail
 *   rule 8 rare events (Phase 12a item 4, owner and engineering team 2026-12-06, after the
 *     Ethernet adapter's two errors of a month ranked 20th of 29 groups, build\p12a-batch5.md
 *     C7): prompt; recent_events
 *
 * C note: these are macros holding string literals, so they can be pasted into other
 * literals ("..." WP_RULE_X "...") and the compiler joins them into one string.
 */
#define WP_RULE_DUPLICATES                                                                         \
    "Before calling two programs duplicates (two antivirus, two updaters), check "                 \
    "process_detail's parent_chain and each program's company: one product often runs "            \
    "processes under another brand's name."
#define WP_RULE_MEMORY                                                                             \
    "Commit above RAM, or a large Memory Compression process, is not memory pressure: pressure "   \
    "is low available memory together with hard faults."
#define WP_RULE_EVENT_COUNT                                                                        \
    "Give the number of events in the window (count); a number inside an event's text, such as "   \
    "'It has done this 4 time(s)', may count since a service started, so quote it as the text's "  \
    "own count."
#define WP_RULE_SECURITY                                                                           \
    "A security warning needs evidence of its own (an unknown publisher, a program in a user "     \
    "folder, a link between two findings); without it, say what is unusual and what the user "     \
    "can check."
#define WP_RULE_STARTUP                                                                            \
    "When a busy process's program matches a startup entry (the same file name), connect the "     \
    "two: call startup_items again for that entry (entry) with include_arguments=true to compare " \
    "its command. Arguments can hold secrets: ask for that one entry only, and quote only what "    \
    "you need."
#define WP_RULE_EVENT_TIME                                                                         \
    "An event explains a slowdown only if its time matches when the user noticed it: give its "    \
    "time and ask, rather than calling it the cause."

#define WP_RULE_EVENT_RARE                                                                         \
    "Groups are ordered by severity, then count: a device that failed twice in a month sorts "      \
    "below errors that repeat daily. For a device or driver question, read 30 days "                \
    "(minutes_back 43200) at severity error; when group_count is above the groups shown, raise "    \
    "top_n (up to 50) or narrow with logs or providers."

#define WP_RULE_BRIEF_PROCESSES                                                                    \
    "top_processes and process_detail compare two snapshots, at the start and end of their "       \
    "window, so a process that starts and exits between them is never seen: an empty "             \
    "exited_in_window or no new row does not mean no process started. For process starts and "      \
    "exits, use history metric=processes, with name for one program."

/* Phase 10 item 2 (owner, 2026-12-04): one pointing sentence in top_processes, process_detail and
 * history, so a client that needs a pid by name finds find_processes (Issue #37). Not a playbook
 * rule; test_prompts checks the three places. */
#define WP_POINT_FIND_PROCESSES "To find a running process's pid by its file name, use find_processes."

/* Phase 10 item 3 (owner's H3, 2026-12-04): history's fixed list defaults, in its description;
 * test_prompts checks it is there. */
#define WP_HISTORY_DEFAULT_LISTS                                                                    \
    "By default the newest 10 rows and the largest 5 runs; events_total and runs_total count them "  \
    "all; pass max_rows (up to 30) and max_runs (up to 8) for more, or name for one program."

/* Not a playbook rule (the diagnose_slow_pc rules are unchanged): one sentence in
 * disk_net_activity's description and in its schema's `metric` text (Phase 10 item 1, owner
 * 2026-12-04), after Claude desktop called a moment's preferred link permanent while Wi-Fi's
 * automatic metric read 30, 35 and 40 within 20 minutes (FINDINGS 2l). test_prompts checks both
 * places, and that it stays out of the prompt and the instructions. */
#define WP_DESC_ROUTE_CHANGES                                                                      \
    "Automatic metrics follow each link's speed, and Wi-Fi's speed changes from moment to moment, "  \
    "so which link is preferred can change between calls: say it is true at the time of the "       \
    "reading."

/* The server instructions stay short: every client receives them on every connection.
 * tests/test_prompts.c fails if they grow past this. */
#define WP_SERVER_INSTRUCTIONS_MAX 2048u

/* Sent as `instructions` in the initialize and server/discover results. */
extern const char wp_server_instructions[];

/* The prompt's identity, as prompts/list shows it. */
#define PLAYBOOK_PROMPT_NAME "diagnose_slow_pc"
#define PLAYBOOK_PROMPT_TITLE "Diagnose a slow PC"
#define PLAYBOOK_PROMPT_DESCRIPTION \
    "A read-only diagnosis of a slow, hot, noisy or stuttering Windows PC with the winperf tools."
#define PLAYBOOK_SYMPTOM_ARG "symptom"
#define PLAYBOOK_SYMPTOM_DESCRIPTION \
    "Optional: what the user notices, in their own words (at most 500 characters)."
#define PLAYBOOK_SYMPTOM_MAX_CHARS 500u

/* The prompt text without a symptom (used by tests to check every tool is named). */
extern const char wp_playbook_text[];

/*
 * Write the prompt's one message into `dst` (capacity `cap` bytes): the playbook, then,
 * if `symptom` is not NULL, the symptom cleaned (control and invisible characters
 * replaced, line breaks collapsed, at most 500 characters, double quotes made single) and
 * quoted as the user's words. Returns false if `dst` is too small (cannot happen with
 * PLAYBOOK_MESSAGE_MAX).
 */
#define PLAYBOOK_MESSAGE_MAX 16384u
bool playbook_message(char *dst, size_t cap, const char *symptom, size_t symptom_len);

#endif
