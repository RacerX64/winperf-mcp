#!/usr/bin/env python3
"""make_procev_fixtures.py - turn payloads saved by `--dump procevents` (build/p7-*.json, local and
ignored by git) into masked C fixtures for tests/test_procev_parse.c and tests/fuzz/fuzz_procev.c.

Phase 7 Step 1, owner's rule (2026-12-01): every identifying field is masked AT THE SAME LENGTH, so
every offset in the payload stays real; the report printed on stdout says which bytes changed.

Masking:
  ProcessStart v4
    MandatoryLabel (a SID)    sub-authority values -> 0 (revision and count kept: they set the length)
    ImageName (UTF-16 path)   every character before the last backslash -> 'x' (backslashes kept);
                              the file name kept only if Windows ships it (KEEP_NAMES), else its stem
                              -> 'x' (the extension kept)
    ImageChecksum, TimeDateStamp   -> 0 (they identify the exact build of a program)
    PackageFullName, PackageRelativeAppId (UTF-16)   every character -> 'x'
  ProcessStop v2
    ImageName (8-bit short name)   kept if in KEEP_NAMES (by its 14-character prefix), else the stem -> 'x'
  Kept as they are: process ids, sequence numbers, times, session id, flags, counters (no identity).

Expected values are decoded here, independently of the C parser, from the MASKED bytes.
Run from the repository root:  python3 tests/fixtures/make_procev_fixtures.py
"""
import glob
import json
import struct
import sys

KEEP_NAMES = {"cmd.exe", "conhost.exe", "backgroundTaskHost.exe", "RuntimeBroker.exe", "svchost.exe"}
NAME_CAP = 47

# (which, id, version, pick): pick chooses one payload among the saved ones
WANT = [
    ("start_v4_cmd", 1, 4, lambda name, n: name.endswith("\\cmd.exe")),
    ("start_v4_package", 1, 4, lambda name, n: name.endswith("\\backgroundTaskHost.exe")),
    ("start_v4_longest", 1, 4, None),  # the longest start saved
    ("stop_v2_conhost", 2, 2, lambda name, n: name == "conhost.exe"),
    ("stop_v2_short_name", 2, 2, lambda name, n: name == "backgroundTask"),
]


def u16z(b, o):
    e = o
    while e + 1 < len(b) and (b[e] or b[e + 1]):
        e += 2
    return e  # offset of the terminator


def start_parts(b):
    cnt = b[49]
    sid_end = 48 + 8 + 4 * cnt
    name_end = u16z(b, sid_end)
    chk = name_end + 2
    pkg = chk + 8
    pkg_end = u16z(b, pkg)
    app = pkg_end + 2
    app_end = u16z(b, app)
    return cnt, sid_end, name_end, chk, pkg, pkg_end, app, app_end


def mask_start(b):
    b = bytearray(b)
    changes = []
    cnt, sid_end, name_end, chk, pkg, pkg_end, app, app_end = start_parts(b)
    if cnt:
        b[56:sid_end] = bytes(sid_end - 56)
        changes.append((56, sid_end, "SID sub-authorities -> 0"))
    name = bytes(b[sid_end:name_end]).decode("utf-16le")
    last = name.rfind("\\")
    for i in range(last):  # directories
        if name[i] != "\\":
            b[sid_end + 2 * i:sid_end + 2 * i + 2] = "x".encode("utf-16le")
    if last > 0:
        changes.append((sid_end, sid_end + 2 * last, "ImageName directories -> x (backslashes kept)"))
    file = name[last + 1:]
    if file not in KEEP_NAMES:
        stem = file.rfind(".")
        stem = len(file) if stem < 0 else stem
        s0 = sid_end + 2 * (last + 1)
        b[s0:s0 + 2 * stem] = ("x" * stem).encode("utf-16le")
        changes.append((s0, s0 + 2 * stem, "ImageName file stem -> x"))
    b[chk:chk + 8] = bytes(8)
    changes.append((chk, chk + 8, "ImageChecksum, TimeDateStamp -> 0"))
    for s, e, what in ((pkg, pkg_end, "PackageFullName"), (app, app_end, "PackageRelativeAppId")):
        if e > s:
            b[s:e] = ("x" * ((e - s) // 2)).encode("utf-16le")
            changes.append((s, e, what + " -> x"))
    return bytes(b), changes


def mask_stop(b):
    b = bytearray(b)
    changes = []
    e = 84
    while b[e]:
        e += 1
    name = bytes(b[84:e]).decode("latin-1")
    if not any(k.startswith(name) for k in KEEP_NAMES):
        stem = name.rfind(".")
        stem = len(name) if stem < 0 else stem
        b[84:84 + stem] = b"x" * stem
        changes.append((84, 84 + stem, "ImageName stem -> x"))
    return bytes(b), changes


def file_name_utf8(name):
    file = name[name.rfind("\\") + 1:]
    out, cut = b"", False
    for ch in file:
        enc = ch.encode("utf-8")
        if len(out) + len(enc) > NAME_CAP:
            cut = True
            break
        out += enc
    return out.decode("utf-8"), cut


def expect_start(b):
    cnt, sid_end, name_end, *_ = start_parts(b)
    pid, = struct.unpack_from("<I", b, 0)
    seq, create = struct.unpack_from("<QQ", b, 4)
    ppid, = struct.unpack_from("<I", b, 20)
    pseq, = struct.unpack_from("<Q", b, 24)
    sess, = struct.unpack_from("<I", b, 32)
    name, cut = file_name_utf8(bytes(b[sid_end:name_end]).decode("utf-16le"))
    return dict(kind=1, pid=pid, seq=seq, create=create, parent_pid=ppid, parent_seq=pseq, session=sess,
                exit=0, exit_code=0, name=name, cut=cut)


def expect_stop(b):
    pid, = struct.unpack_from("<I", b, 0)
    seq, create, exit_ = struct.unpack_from("<QQQ", b, 4)
    code, = struct.unpack_from("<I", b, 28)
    e = 84
    while b[e]:
        e += 1
    name = "".join(c if ord(c) < 0x80 else "?" for c in bytes(b[84:e]).decode("latin-1"))
    return dict(kind=2, pid=pid, seq=seq, create=create, parent_pid=0, parent_seq=0, session=0,
                exit=exit_, exit_code=code, name=name, cut=False)


def main():
    saved = {}
    for f in sorted(glob.glob("build/p7-*.json")):
        d = json.load(open(f))
        for k in d.get("by_event", []):
            if k.get("provider", "kernel_process") != "kernel_process":
                continue
            for p in k.get("payloads", []):
                if p["hex"] and not p["cut"]:
                    saved.setdefault((k["id"], k["version"]), {}).setdefault(p["hex"], (f, p["header_flags"]))
    out = ["/*", " * procev_fixtures.h - GENERATED by tests/fixtures/make_procev_fixtures.py from payloads saved",
           " * by `--dump procevents` on the owner's PC (2026-11-30/12-01), masked at the same length.",
           " * Do not edit by hand: change the generator and run it again. Masked bytes are listed per fixture.",
           " */", "#ifndef WP_TESTS_PROCEV_FIXTURES_H", "#define WP_TESTS_PROCEV_FIXTURES_H", "",
           "#include <stdbool.h>", "#include <stddef.h>", "#include <stdint.h>", "",
           "typedef struct procev_fixture {", "    const char *label;", "    uint16_t id;", "    uint8_t version;",
           "    uint16_t header_flags;", "    const uint8_t *data;", "    size_t len;",
           "    /* expected, decoded by the generator from the masked bytes */",
           "    uint8_t kind;", "    uint32_t pid;", "    uint64_t seq, create_100ns;", "    uint32_t parent_pid;",
           "    uint64_t parent_seq;", "    uint32_t session_id;", "    uint64_t exit_100ns;", "    uint32_t exit_code;",
           "    const char *name;", "    bool name_cut;", "} procev_fixture;", ""]
    table = []
    report = []
    for label, eid, ver, pick in WANT:
        cands = saved.get((eid, ver), {})
        chosen = None
        for h, (f, fl) in sorted(cands.items(), key=lambda kv: (len(kv[0]), kv[0])):
            b = bytes.fromhex(h)
            if pick is None:
                chosen = (b, f, fl)  # keeps the longest
                continue
            if eid == 1:
                name = bytes(b[start_parts(b)[1]:start_parts(b)[2]]).decode("utf-16le")
            else:
                e = 84
                while b[e]:
                    e += 1
                name = b[84:e].decode("latin-1")
            if pick(name, len(b)):
                chosen = (b, f, fl)
                break
        if chosen is None:
            sys.exit(f"no saved payload for {label}")
        raw, src, flags = chosen
        masked, changes = mask_start(raw) if eid == 1 else mask_stop(raw)
        assert len(masked) == len(raw)
        exp = expect_start(masked) if eid == 1 else expect_stop(masked)
        diff = [i for i in range(len(raw)) if raw[i] != masked[i]]
        report.append((label, src, len(raw), changes, len(diff)))
        out.append(f"/* {label}: event id {eid} version {ver}, {len(raw)} bytes, from {src.replace(chr(92), '/')}")
        for s, e, what in changes:
            out.append(f" *   masked bytes {s}-{e - 1}: {what}")
        out.append(f" *   {len(diff)} bytes differ from the saved payload in all */")
        out.append(f"static const uint8_t fx_{label}[{len(masked)}] = {{")
        for i in range(0, len(masked), 16):
            out.append("    " + ", ".join(f"0x{x:02x}" for x in masked[i:i + 16]) + ",")
        out.append("};")
        nm = exp["name"].replace("\\", "\\\\").replace('"', '\\"')
        table.append(f'    {{"{label}", {eid}, {ver}, 0x{flags:04x}, fx_{label}, sizeof fx_{label}, {exp["kind"]}, '
                     f'{exp["pid"]}u, {exp["seq"]}ull, {exp["create"]}ull, {exp["parent_pid"]}u, {exp["parent_seq"]}ull, '
                     f'{exp["session"]}u, {exp["exit"]}ull, {exp["exit_code"]}u, "{nm}", {"true" if exp["cut"] else "false"}}},')
    out += ["", "static const procev_fixture procev_fixtures[] = {"] + table + ["};",
            "#define PROCEV_FIXTURE_COUNT (sizeof procev_fixtures / sizeof procev_fixtures[0])", "", "#endif", ""]
    open("tests/fixtures/procev_fixtures.h", "w", newline="\n").write("\n".join(out))
    for label, src, n, changes, ndiff in report:
        print(f"{label}: {n} bytes from {src}; {ndiff} bytes changed")
        for s, e, what in changes:
            print(f"   {s}-{e - 1}: {what}")


if __name__ == "__main__":
    main()
