/*
 * status.h - the one error type used across the code base.
 *
 * C has no exceptions. Instead, every function that can fail returns a status value and
 * the caller checks it ("if (st != WP_OK) ..."). An `enum` is a set of named integer
 * constants; `typedef` gives the type a short name so we can write `wp_status` instead
 * of `enum wp_status`.
 *
 * About headers: a `.h` file is the public interface (types and function declarations)
 * that other files `#include`; the matching `.c` file holds the code. The
 * `#ifndef ... #define ... #endif` "include guard" stops the same header being pasted
 * twice into one file.
 */
#ifndef WP_CORE_STATUS_H
#define WP_CORE_STATUS_H

typedef enum wp_status {
    WP_OK = 0,
    WP_ERR_NOMEM,    /* allocation failed or an arena hit its cap */
    WP_ERR_IO,       /* read/write on a stream or file failed */
    WP_ERR_INVALID,  /* caller passed something unusable */
    WP_ERR_TOO_BIG,  /* input exceeds a hard limit */
    WP_ERR_INTERNAL  /* a bug: should never happen */
} wp_status;

/* Short human-readable name, for logs. Never returns NULL. */
const char *wp_status_name(wp_status st);

#endif
