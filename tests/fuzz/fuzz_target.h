/* fuzz_target.h - the libFuzzer entry point, shared by the targets (fuzz_server.c, fuzz_pipe.c) and fuzz_main.c. */
#ifndef WP_FUZZ_TARGET_H
#define WP_FUZZ_TARGET_H

#include <stddef.h>
#include <stdint.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/* Seeds for the built-in driver (fuzz_main.c), provided by each target: seed `i` of
 * `fuzz_seed_count`, as bytes (a seed may hold zero bytes). Unused with libFuzzer. */
extern const size_t fuzz_seed_count;
size_t fuzz_seed(size_t i, const unsigned char **data);

#endif
