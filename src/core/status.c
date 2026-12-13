#include "core/status.h"

const char *wp_status_name(wp_status st)
{
    switch (st) {
    case WP_OK: return "ok";
    case WP_ERR_NOMEM: return "out of memory";
    case WP_ERR_IO: return "i/o error";
    case WP_ERR_INVALID: return "invalid argument";
    case WP_ERR_TOO_BIG: return "too big";
    case WP_ERR_INTERNAL: return "internal error";
    }
    return "unknown status";
}
