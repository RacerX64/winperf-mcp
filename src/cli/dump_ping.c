/*
 * dump_ping.c - `--dump ping` in the program: dump_ping_run (dump_ping_run.c) with the real
 * Windows calls (core/ping_win.c). Arguments and output: dump_ping.h.
 */
#include "cli/dump.h"
#include "cli/dump_ping.h"

wp_status dump_ping(dump_ctx *ctx)
{
    return dump_ping_run(ctx, &ping_ops_win);
}
