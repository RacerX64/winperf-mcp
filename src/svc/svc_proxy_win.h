/*
 * svc_proxy_win.h - the proxy's pipe, for the stdio front-end (main.c). The decisions are in
 * svc_proxy.c; this fills its proxy_ops with svc_client_win.c and desktop_foreground_pid.
 */
#ifndef WP_SVC_PROXY_WIN_H
#define WP_SVC_PROXY_WIN_H

#include "svc/svc_win.h"

#include "svc/svc_proxy.h"

typedef struct svc_proxy_win {
    svc_proxy proxy;   /* proxy.remote goes into tool_ctx.remote */
    proxy_ops ops;
    HANDLE pipe;       /* open only between open and close of one call */
} svc_proxy_win;

/* Set up `w`; afterwards `&w->proxy.remote` may be stored in tool_ctx.remote. */
void svc_proxy_win_init(svc_proxy_win *w, wp_log *log);

/* 0.14.1: what Windows' service manager says about the service `name`: registered or not, and
 * its state. One read-only question (svc_proxy_win.c). The front-end asks it about SVC_NAME
 * only, and only when the pipe did not answer; the name is a parameter for the test. */
proxy_scm svc_proxy_win_scm(const wchar_t *name);

#endif
