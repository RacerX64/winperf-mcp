/*
 * svc_names.c - text about accounts for the service's log and the installer's output (Phase 12a
 * item 5; svc_names.h).
 */
#include "svc/svc_names.h"

#include <stdio.h>
#include <string.h>

/* ASCII case-insensitive equality: the names Windows gives are compared this way. */
static bool same_name(const char *a, const char *b)
{
    size_t i;
    for (i = 0; a[i] != '\0' && b[i] != '\0'; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return false;
    }
    return a[i] == '\0' && b[i] == '\0';
}

static bool is_this_pc(const char *domain, const ev_names *pc)
{
    size_t i;
    if (pc == NULL || domain == NULL || domain[0] == '\0') return false;
    for (i = 0; i < EV_NAME_COUNT; i++) {
        if (pc->name[i][0] != '\0' && same_name(domain, pc->name[i])) return true;
    }
    return false;
}

void svc_sid_masked(char *dst, size_t cap, const char *sid)
{
    size_t n;
    if (cap == 0) return;
    (void)snprintf(dst, cap, "%s", sid != NULL ? sid : "");
    n = ev_mask_sids(dst, strlen(dst));
    dst[n] = '\0';
}

bool svc_sid_is_local_or_domain(const char *sid)
{
    static const char prefix[] = "S-1-5-21-";
    return sid != NULL && strlen(sid) > sizeof prefix - 1u && memcmp(sid, prefix, sizeof prefix - 1u) == 0;
}

void svc_account_name(char *dst, size_t cap, const char *domain, const char *name, const char *sid,
                      const ev_names *pc)
{
    bool has_domain = domain != NULL && domain[0] != '\0';
    if (cap == 0) return;
    if (name == NULL || name[0] == '\0') {
        (void)snprintf(dst, cap, "unknown account");
    } else if (svc_sid_is_local_or_domain(sid)) {
        /* a person's or this PC's account: never its name; this PC's name never either */
        (void)snprintf(dst, cap, "%s\\*", !has_domain || is_this_pc(domain, pc) ? "*" : domain);
    } else {
        (void)snprintf(dst, cap, "%s%s%s", has_domain ? domain : "", has_domain ? "\\" : "", name);
    }
}

void svc_pipe_access_text(char *dst, size_t cap, const char *service_sid, const char *user_sid, unsigned long rights)
{
    char s[200], u[200];
    svc_sid_masked(s, sizeof s, service_sid);
    svc_sid_masked(u, sizeof u, user_sid);
    if (cap == 0) return;
    (void)snprintf(dst, cap, "pipe: access for SYSTEM, this service (%s) and %s only (user rights 0x%08lX)", s, u,
                   rights);
}

size_t svc_mask_line(char *line, const ev_names *pc)
{
    size_t n = ev_mask_text(line, strlen(line), pc, NULL);
    line[n] = '\0';
    return n;
}

svc_allowed_source svc_allowed_pick(bool named, bool signed_in)
{
    if (named) return SVC_ALLOWED_NAMED;
    return signed_in ? SVC_ALLOWED_SIGNED_IN : SVC_ALLOWED_COMMAND;
}

const char *svc_allowed_words(svc_allowed_source source)
{
    switch (source) {
    case SVC_ALLOWED_NAMED:
        return "the account named with --allow-user";
    case SVC_ALLOWED_SIGNED_IN:
        return "the person signed in to this Windows session";
    case SVC_ALLOWED_COMMAND:
    default:
        return "the account that ran this command (nobody is signed in to its session)";
    }
}
