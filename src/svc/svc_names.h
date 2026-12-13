/*
 * svc_names.h - text about accounts for the service's log and the installer's output, masked as
 * event text is (Phase 12a item 5; build\p12a-batch7.md L1 and L5, approved by the owner and the
 * engineering team 2026-12-06). Pure: tests/test_svc_names.c.
 *
 * Before 0.12.1 the service's log named the allowed user by full SID at every start, and the
 * installer printed "<PC>\<account> (<full SID>)". Now a person's SID keeps only its RID (the
 * number that tells accounts on one PC apart), a person's account name is '*', and this PC's name
 * is '*'. Windows' own accounts (SYSTEM, Administrators, NT SERVICE\...) print as Windows names
 * them.
 */
#ifndef WP_SVC_NAMES_H
#define WP_SVC_NAMES_H

#include <stddef.h>

#include "core/eventlog.h"

/* `sid` with the event-text SID mask (ev_mask_sids): S-1-5-21-a-b-c-1001 -> S-1-5-21-*-1001. */
void svc_sid_masked(char *dst, size_t cap, const char *sid);

/* True for a SID that names a person's or this PC's account (S-1-5-21-...), whose name is masked. */
bool svc_sid_is_local_or_domain(const char *sid);

/* One account as the installer prints it, without its SID. A person's or this PC's account:
 * "<domain>\*", the domain '*' when it is one of this PC's names (any case), else kept as
 * event text keeps a domain. Windows' own accounts: "<domain>\<name>" or "<name>". `domain` and
 * `name` NULL or "" (the lookup failed): "unknown account". `pc` may be NULL. */
void svc_account_name(char *dst, size_t cap, const char *domain, const char *name, const char *sid,
                      const ev_names *pc);

/* Whose account `--install-service` allows on the pipe (DESIGN.md D15; Phase 13, decision 4,
 * owner 2026-12-07). In order: the account named with --allow-user; else the person signed in
 * to the Windows session the command runs in; else, when nobody is signed in to that session
 * (a service, a build runner, some remote shells), the account the command runs as.
 * Before 0.13.0 the second case did not exist: an administrator's password typed at a standard
 * user's prompt allowed the administrator, and the signed-in person's AI app could not use the
 * service. */
typedef enum svc_allowed_source {
    SVC_ALLOWED_NAMED = 0, /* --allow-user DOMAIN\name */
    SVC_ALLOWED_SIGNED_IN, /* the session's user, as Windows reports it */
    SVC_ALLOWED_COMMAND    /* the command's own account: nobody is signed in to its session */
} svc_allowed_source;

/* The rule above. `named`: --allow-user was given. `signed_in`: Windows named a user for the
 * command's session. Nothing else decides it: no other argument, no environment variable. */
svc_allowed_source svc_allowed_pick(bool named, bool signed_in);

/* The source in words, for "Allowed to connect: <words> (<account>, <SID>) and Windows itself." */
const char *svc_allowed_words(svc_allowed_source source);

/* The service log's line about who may use the pipe (L1), with both SIDs masked. */
void svc_pipe_access_text(char *dst, size_t cap, const char *service_sid, const char *user_sid, unsigned long rights);

/* A line for the terminal with the event-text masks (L5's net: the PC's name in any form, a
 * profile folder, an e-mail address). In place in a NUL-terminated buffer; returns the new
 * length. `pc` may be NULL. */
size_t svc_mask_line(char *line, const ev_names *pc);

#endif
