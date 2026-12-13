# Fuzzing the protocol layer

`fuzz_server.c` feeds arbitrary bytes through the real framer and dispatcher
(`src/mcp`) with the fake platform, and aborts if any reply is not exactly one valid
JSON-RPC response line, or if a frame gets more than one reply. Run under
AddressSanitizer, any memory error also stops it.

Input layout: byte 0 picks how the stream is split into reads (1 byte at a time up to
64 KiB), byte 1 picks the request arena size (256 bytes up to the real 32 MiB cap, to
drive the out-of-memory paths), and the rest is what the server reads on stdin.

**`fuzz_pipe.c` (Phase 6)** fuzzes the service's pipe protocol (`src/svc/pipe_proto.c`), the
parser that runs as SYSTEM. Bytes go through the frame reader, the JSON parser and the
request checks; the service's reply is built, framed and read back with the proxy's checks.
It aborts if the proxy would refuse a reply the service built, if a call re-encoded by the
proxy does not decode to the same id, tool and foreground pid, or if a tool the routing keeps
in the front-end gets a result. Accepted calls run through the real dispatcher and tool
handlers on the fake collectors. Byte 0 bits 0-2 pick the read size, bit 6 makes the rest a
raw stream (headers included) instead of lines the target frames itself, and bit 7 sends the
stream through the connection state machine (`svc_loop`, fake transport) after a correct
hello, aborting on any written frame the proxy could not read; byte 1 picks the per-frame
arena (256 bytes to 4 MiB). ctest runs it as `fuzz_pipe_smoke`; every command below
works with `fuzz_pipe` in place of `fuzz_server`.

There are two ways to drive them.

## 1. Built-in driver (every build, CI)

`fuzz_main.c` mutates a fixed set of seeds with a seeded random generator, so a run can be
repeated exactly. ctest runs it as `fuzz_smoke` (20 000 inputs, seed 1); CI also runs a
longer pass on the ASan preset. From a developer shell (`docs/BUILDING.md`), one line at
a time:

```
cmake --build --preset asan
build\asan\fuzz_server.exe -runs=1000000 -seed=7
```

If it stops, AddressSanitizer or the abort message says where. Note the seed and run
count; the same pair reproduces the failure.

## 2. libFuzzer (long runs, finds much more)

libFuzzer learns which inputs reach new code and keeps them, so it goes far deeper than
random mutation. MSVC supports it together with ASan. Configure a separate build folder
so the normal `asan` build is untouched:

```
cmake --preset asan -B build\fuzz -DWP_LIBFUZZER=ON
cmake --build build\fuzz --target fuzz_server
mkdir build\fuzz\corpus
build\fuzz\fuzz_server.exe -max_total_time=600 -max_len=4096 build\fuzz\corpus tests\fuzz\corpus
```

`tests/fuzz/corpus/` holds the seed messages (each file starts with the two control
bytes). New interesting inputs go into `build\fuzz\corpus`. A crash is saved as
`crash-<hash>` in the current folder; replay it with either build:

```
build\asan\fuzz_server.exe crash-<hash>
```

Turn a crash into a regression test in `tests/test_protocol.c` before fixing it.

On Linux the same files build with clang (this is how the pre-MSVC runs were done):

```
clang -std=c17 -g -O1 -fsanitize=fuzzer,address,undefined -Isrc -Itests -Ithird_party/yyjson \
  third_party/yyjson/yyjson.c src/core/arena.c src/core/log.c src/core/status.c \
  src/core/text.c src/mcp/*.c src/tools/*.c tests/support/platform_fake.c \
  tests/fuzz/fuzz_server.c -lm -o fuzz_server
```

## Runs so far

| Date | Driver | Inputs | Result |
|---|---|---|---|
| 2026-11-26 | Phase 1, GCC ASan/UBSan, custom mutator (not kept) | 300 000 | one bug, fixed with a regression test |
| 2026-11-26 | Phase 2, clang 18 libFuzzer + ASan/UBSan, Linux | about 1.5 million (270 s) | no failures |
| 2026-11-26 | Phase 2, built-in driver, GCC ASan/UBSan, Linux | 20 000 | no failures |
