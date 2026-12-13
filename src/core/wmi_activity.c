/* wmi_activity.c - the pure part of wmi_activity.h. */
#include "core/wmi_activity.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/text.h"

#define RAW_MAX 2048u /* bytes of one field taken from the XML before cleaning and cutting */

/* Decode the five predefined XML entities in place (&amp; &lt; &gt; &quot; &apos;); returns
 * the new length. Numeric references (&#10;) stay as written; cleaning handles the rest. */
static size_t decode_entities(char *s, size_t n)
{
    static const struct { const char *name; char c; } ents[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''},
    };
    size_t r = 0, w = 0, k;
    while (r < n) {
        bool done = false;
        if (s[r] == '&') {
            for (k = 0; k < sizeof ents / sizeof ents[0] && !done; k++) {
                size_t len = strlen(ents[k].name);
                if (r + len <= n && memcmp(s + r, ents[k].name, len) == 0) {
                    s[w++] = ents[k].c;
                    r += len;
                    done = true;
                }
            }
        }
        if (!done) {
            s[w++] = s[r++];
        }
    }
    return w;
}

/* The raw text of <tag> inside <UserData>, entities decoded, into raw[RAW_MAX] (zero-
 * terminated). False if absent; an empty element (<Tag/>) is present with "". */
static bool raw_field(const char *xml, const char *tag, char *raw)
{
    char open[64], close[64];
    const char *start, *body, *end;
    size_t n;

    raw[0] = '\0';
    if (xml == NULL || (start = strstr(xml, "<UserData>")) == NULL) {
        return false;
    }
    (void)snprintf(open, sizeof open, "<%s>", tag);
    (void)snprintf(close, sizeof close, "</%s>", tag);
    if ((body = strstr(start, open)) == NULL) {
        (void)snprintf(open, sizeof open, "<%s/>", tag);
        return strstr(start, open) != NULL;
    }
    body += strlen(open);
    if ((end = strstr(body, close)) == NULL) {
        return false;
    }
    n = (size_t)(end - body);
    if (n > RAW_MAX - 1u) {
        n = RAW_MAX - 1u; /* cut further when cleaned */
    }
    (void)memcpy(raw, body, n);
    n = decode_entities(raw, n);
    raw[n] = '\0';
    return true;
}

bool wmi_xml_field(const char *xml, const char *tag, char *dst, size_t cap, size_t max_chars)
{
    char raw[RAW_MAX];
    bool found = raw_field(xml, tag, raw);
    if (cap > 0) {
        (void)text_clean(dst, cap, raw, strlen(raw), max_chars, 0u);
    }
    return found;
}

void wmi_mask_literals(const char *src, char *dst, size_t cap)
{
    size_t w = 0;
    if (cap == 0) {
        return;
    }
    while (*src != '\0' && w + 1u < cap) {
        char q = *src;
        if (q == '\'' || q == '"') {
            /* WQL strings escape with a backslash (\" inside "...", \\ for a backslash), so
               the literal ends at the first quote that no backslash escapes, not at the first
               quote. close walks the text one character at a time; after a backslash it
               steps over the next character too (but never past the terminating NUL). */
            const char *close = src + 1;
            while (*close != '\0' && *close != q) {
                if (*close == '\\' && close[1] != '\0') {
                    close++;
                }
                close++;
            }
            if (*close == '\0') {
                close = NULL;
            }
            /* q ... q: five bytes, written only if they fit whole */
            if (w + 5u < cap) {
                dst[w++] = q;
                dst[w++] = '.';
                dst[w++] = '.';
                dst[w++] = '.';
                dst[w++] = q;
            }
            if (close == NULL) {
                break; /* an unclosed literal: the rest is masked */
            }
            src = close + 1;
            continue;
        }
        dst[w++] = *src++;
    }
    dst[w] = '\0';
}

const char *wmi_mask_user(const char *user)
{
    static const char *const known[] = {"SYSTEM", "LOCAL SERVICE", "NETWORK SERVICE"};
    const char *name = strrchr(user, '\\');
    size_t i;
    name = name != NULL ? name + 1 : user;
    if (user[0] == '\0') {
        return "";
    }
    for (i = 0; i < sizeof known / sizeof known[0]; i++) {
        if (strcmp(name, known[i]) == 0) {
            return known[i];
        }
    }
    return "user account";
}

/* The file name at the end of a path ("%systemroot%\system32\wbem\ntevt.dll" -> "ntevt.dll"). */
static const char *file_part(const char *path)
{
    const char *slash = strrchr(path, '\\');
    return slash != NULL ? slash + 1 : path;
}

void wmi_event_from_xml(wmi_event *e, uint32_t id, uint64_t filetime, const char *xml)
{
    char raw[RAW_MAX], masked[RAW_MAX], user[64];
    const char *pid_tag = id == 5857 ? "ProcessID" : (id == 5858 ? "ClientProcessId" : "ProcessID");

    memset(e, 0, sizeof *e);
    e->id = id;
    e->filetime = filetime;
    if (raw_field(xml, pid_tag, raw) && raw[0] != '\0') {
        char *end = NULL;
        unsigned long v = strtoul(raw, &end, 10);
        if (end != NULL && *end == '\0' && v <= 0xFFFFFFFFul) {
            e->pid = (uint32_t)v;
            e->pid_known = true;
        }
    }
    if (id == 5857) {
        (void)wmi_xml_field(xml, "ProviderName", e->provider, sizeof e->provider, WMI_NAME_MAX);
        if (raw_field(xml, "ProviderPath", raw)) {
            (void)text_clean(e->path, sizeof e->path, file_part(raw), strlen(file_part(raw)), WMI_TEXT_MAX, 0u);
        }
    } else if (id == 5858) {
        if (raw_field(xml, "Operation", raw)) {
            size_t keep;
            wmi_mask_literals(raw, masked, sizeof masked);
            (void)text_clean(e->operation, sizeof e->operation, masked, strlen(masked), WMI_TEXT_MAX, 0u);
            /* Phase 12a: also kept raw for the masks, cut only between whole UTF-8 characters. */
            keep = strlen(masked);
            if (keep > sizeof e->operation_raw - 1u) {
                keep = sizeof e->operation_raw - 1u;
                while (keep > 0u && ((unsigned char)masked[keep] & 0xC0u) == 0x80u) keep--;
            }
            memcpy(e->operation_raw, masked, keep);
            e->operation_raw[keep] = '\0';
        }
        (void)wmi_xml_field(xml, "ResultCode", e->result_code, sizeof e->result_code, WMI_NAME_MAX);
        (void)wmi_xml_field(xml, "User", user, sizeof user, 60u);
        (void)snprintf(e->user, sizeof e->user, "%s", wmi_mask_user(user));
    }
}

static char *copy(arena *a, const char *s)
{
    size_t n = strlen(s) + 1u;
    char *d = arena_alloc(a, n);
    if (d != NULL) {
        (void)memcpy(d, s, n);
    }
    return d;
}

static wp_status add_host(wmi_summary *s, const wmi_event *e, arena *a)
{
    wmi_host *h = NULL;
    char label[WMI_NAME_MAX * 4 + WMI_TEXT_MAX * 4 + 8];
    size_t i;
    for (i = 0; i < s->host_count && h == NULL; i++) {
        h = s->hosts[i].pid == e->pid ? &s->hosts[i] : NULL;
    }
    if (h == NULL) {
        if (s->host_count == WMI_MAX_HOSTS) {
            s->hosts_cut = true;
            return WP_OK;
        }
        h = &s->hosts[s->host_count++];
        memset(h, 0, sizeof *h);
        h->pid = e->pid;
    }
    h->loads++;
    if (e->filetime > h->newest_filetime) {
        h->newest_filetime = e->filetime;
    }
    (void)snprintf(label, sizeof label, "%s (%s)", e->provider, e->path);
    for (i = 0; i < h->provider_count; i++) {
        if (strcmp(h->providers[i], label) == 0) {
            return WP_OK;
        }
    }
    if (h->provider_count == WMI_MAX_PROVIDERS) {
        h->providers_cut = true;
        return WP_OK;
    }
    if ((h->providers[h->provider_count] = copy(a, label)) == NULL) {
        return WP_ERR_NOMEM;
    }
    h->provider_count++;
    return WP_OK;
}

static wp_status add_client(wmi_summary *s, const wmi_event *e, arena *a)
{
    wmi_client *c = NULL;
    size_t i;
    for (i = 0; i < s->client_count && c == NULL; i++) {
        c = s->clients[i].pid == e->pid ? &s->clients[i] : NULL;
    }
    if (c == NULL) {
        if (s->client_count == WMI_MAX_CLIENTS) {
            s->clients_cut = true;
            return WP_OK;
        }
        c = &s->clients[s->client_count++];
        memset(c, 0, sizeof *c);
        c->pid = e->pid;
        c->first_filetime = e->filetime;
    }
    if (e->filetime < c->first_filetime) {
        c->first_filetime = e->filetime;
    }
    if (e->id == 5858) {
        c->failures++;
        if (e->filetime >= c->newest_filetime) {
            c->newest_filetime = e->filetime;
            if ((c->newest_result = copy(a, e->result_code)) == NULL ||
                (c->sample_operation = copy(a, e->operation)) == NULL ||
                (c->sample_operation_raw = copy(a, e->operation_raw)) == NULL || (c->user = copy(a, e->user)) == NULL) {
                return WP_ERR_NOMEM;
            }
        }
    } else {
        c->subscriptions++;
        if (e->filetime > c->newest_filetime) {
            c->newest_filetime = e->filetime;
        }
    }
    return WP_OK;
}

wp_status wmi_summary_add(wmi_summary *s, const wmi_event *e, arena *a)
{
    if (e->id >= 5857 && e->id <= 5861) {
        s->by_id[e->id - 5857]++;
    }
    if (!e->pid_known) {
        s->without_pid++;
        return WP_OK;
    }
    if (e->id == 5857) {
        return add_host(s, e, a);
    }
    if (e->id >= 5858 && e->id <= 5861) {
        return add_client(s, e, a);
    }
    return WP_OK;
}

/* C note: qsort calls these with pointers to two array elements; the return value is
 * negative, zero or positive, like strcmp, to say which comes first. */
static int cmp_host(const void *pa, const void *pb)
{
    const wmi_host *a = pa, *b = pb;
    if (a->newest_filetime != b->newest_filetime) return a->newest_filetime > b->newest_filetime ? -1 : 1;
    return a->pid < b->pid ? -1 : (a->pid > b->pid ? 1 : 0);
}

static int cmp_client(const void *pa, const void *pb)
{
    const wmi_client *a = pa, *b = pb;
    uint32_t na = a->failures + a->subscriptions, nb = b->failures + b->subscriptions;
    if (na != nb) return na > nb ? -1 : 1;
    if (a->newest_filetime != b->newest_filetime) return a->newest_filetime > b->newest_filetime ? -1 : 1;
    return a->pid < b->pid ? -1 : (a->pid > b->pid ? 1 : 0);
}

void wmi_summary_sort(wmi_summary *s)
{
    if (s->host_count > 1) qsort(s->hosts, s->host_count, sizeof s->hosts[0], cmp_host);
    if (s->client_count > 1) qsort(s->clients, s->client_count, sizeof s->clients[0], cmp_client);
}
