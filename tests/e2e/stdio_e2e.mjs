// stdio_e2e.mjs - drive the real executable over stdin/stdout.
//
// Usage: node tests/e2e/stdio_e2e.mjs <path-to-winperf-mcp.exe>
//
// Each scenario starts a fresh server process, writes raw bytes to its stdin, closes
// stdin, and then checks:
//   - every stdout line is a valid JSON-RPC 2.0 response (the "stdout hygiene" rule)
//   - the expected replies arrived, in order
//   - the process exited with code 0 within the time limit (it must not crash or hang)
//   - no result came from the winperf-mcp service (via_service true): every MCP run passes
//     --no-service, so the test always exercises the build under test, never an installed
//     service that happens to have the same identity (D17; FINDINGS 2e). The service path
//     has its own deliberate test: the "service" job in .github/workflows/ci.yml.
import { spawn } from "node:child_process";

import { existsSync, mkdtempSync, readFileSync } from "node:fs";
import { cpus, tmpdir } from "node:os";
import { join } from "node:path";
import { validate } from "./schema_check.mjs";

const exe = process.argv[2];
if (!exe) {
  console.error("usage: node stdio_e2e.mjs <server-exe>");
  process.exit(2);
}
if (!existsSync(exe)) {
  console.error(`FAIL: server executable not found: ${exe} (did the build succeed?)`);
  process.exit(1);
}

const META = {
  "io.modelcontextprotocol/protocolVersion": "2026-07-28",
  "io.modelcontextprotocol/clientCapabilities": {},
  "io.modelcontextprotocol/clientInfo": { name: "e2e", version: "1" },
};
const line = (obj) => JSON.stringify(obj) + "\n";

// A child stopped at its time limit: print its whole stderr, not the first 200 characters a
// failed check shows, so the last log line before the stall can be read (Phase 14,
// build\p13-issue-flakes.md: "dump cores: exit null" once in CI, with nothing to say where the
// time went). A child's stderr is its log: masked like every log line, never an answer.
function stoppedAtLimit(what, limitMs, ranMs, stderrText) {
  console.error(`--- stopped at its ${limitMs} ms limit, ${ranMs} ms after it was started: ${what}`);
  console.error(`--- its whole stderr (${stderrText.length} characters):`);
  console.error(stderrText);
  console.error("--- end of that stderr");
}

function run(name, chunks, { timeoutMs = 10000, pauseMs = 0 } = {}) {
  return new Promise((resolve) => {
    const child = spawn(exe, ["--stdio", "--no-service", "--no-log-file", "--log-level", "debug"], { stdio: ["pipe", "pipe", "pipe"] });
    const out = [];
    let err = "";
    child.stdout.on("data", (d) => out.push(d));
    child.stderr.on("data", (d) => (err += d.toString("utf8")));
    const timer = setTimeout(() => {
      child.kill();
      stoppedAtLimit(`${name} (--stdio)`, timeoutMs, timeoutMs, err);
      resolve({ name, code: "timeout", stdout: Buffer.concat(out), stderr: err });
    }, timeoutMs);
    child.on("error", (e) => {
      clearTimeout(timer);
      resolve({ name, code: `spawn error: ${e.message}`, stdout: Buffer.concat(out), stderr: err });
    });
    child.on("close", (code) => {
      clearTimeout(timer);
      resolve({ name, code, stdout: Buffer.concat(out), stderr: err });
    });
    (async () => {
      for (const c of chunks) {
        child.stdin.write(c);
        if (pauseMs) await new Promise((r) => setTimeout(r, pauseMs));
      }
      child.stdin.end();
    })();
  });
}

let failures = 0;
function check(cond, what) {
  if (!cond) {
    failures++;
    console.error("FAIL: " + what);
  }
}

// Parse stdout and enforce the JSON-RPC response shape on every line.
function replies(r) {
  const text = r.stdout.toString("utf8");
  check(!text.includes("\r"), `${r.name}: stdout contains a CR`);
  check(text === "" || text.endsWith("\n"), `${r.name}: stdout does not end with a newline`);
  const lines = text.split("\n").filter((l) => l.length > 0);
  return lines.map((l, i) => {
    let msg;
    try {
      msg = JSON.parse(l);
    } catch {
      check(false, `${r.name}: stdout line ${i + 1} is not JSON: ${l.slice(0, 120)}`);
      return null;
    }
    const keys = Object.keys(msg).sort().join(",");
    check(msg.jsonrpc === "2.0", `${r.name}: line ${i + 1} jsonrpc != 2.0`);
    check(keys === "error,id,jsonrpc" || keys === "id,jsonrpc,result", `${r.name}: line ${i + 1} keys ${keys}`);
    if (msg.error) {
      check(Number.isInteger(msg.error.code) && typeof msg.error.message === "string",
            `${r.name}: line ${i + 1} malformed error object`);
    }
    check(msg.result?.structuredContent?.via_service !== true,
          `${r.name}: line ${i + 1} came from the service (via_service true) despite --no-service`);
    return msg;
  });
}

function exitedCleanly(r) {
  check(r.code === 0, `${r.name}: exit code ${r.code}\n--- stderr ---\n${r.stderr}`);
}

const scenarios = [];

// 1. Legacy handshake.
scenarios.push(async () => {
  const r = await run("legacy", [
    line({ jsonrpc: "2.0", id: 1, method: "initialize",
           params: { protocolVersion: "2025-11-25", capabilities: {}, clientInfo: { name: "e2e", version: "1" } } }),
    line({ jsonrpc: "2.0", method: "notifications/initialized" }),
    line({ jsonrpc: "2.0", id: 2, method: "tools/list" }),
    line({ jsonrpc: "2.0", id: 3, method: "tools/call", params: { name: "server_info", arguments: {} } }),
    line({ jsonrpc: "2.0", id: 4, method: "ping" }),
  ]);
  exitedCleanly(r);
  const m = replies(r);
  check(m.length === 4, `legacy: expected 4 replies, got ${m.length}`);
  check(m[0]?.result?.protocolVersion === "2025-11-25", "legacy: initialize version");
  check(m[1]?.result?.tools?.[0]?.name === "server_info", "legacy: tools/list");
  check(m[2]?.result?.structuredContent?.data?.protocol?.era === "legacy", "legacy: server_info era");
  check(m[2]?.result?.isError === false, "legacy: server_info isError");
  check(m[3]?.id === 4 && Object.keys(m[3]?.result ?? { x: 1 }).length === 0, "legacy: ping");
});

// 2. Modern, stateless, including the dual-era probe a client sends first.
scenarios.push(async () => {
  const r = await run("modern", [
    line({ jsonrpc: "2.0", id: "d", method: "server/discover", params: { _meta: META } }),
    line({ jsonrpc: "2.0", id: 2, method: "tools/list", params: { _meta: META } }),
    line({ jsonrpc: "2.0", id: 3, method: "tools/call", params: { name: "server_info", arguments: {}, _meta: META } }),
    line({ jsonrpc: "2.0", id: 4, method: "tools/list", params: { _meta: { ...META, "io.modelcontextprotocol/protocolVersion": "1900-01-01" } } }),
  ]);
  exitedCleanly(r);
  const m = replies(r);
  check(m.length === 4, `modern: expected 4 replies, got ${m.length}`);
  check(m[0]?.result?.resultType === "complete" && m[0]?.result?.supportedVersions?.[0] === "2026-07-28", "modern: discover");
  check(m[0]?.result?.ttlMs === 3600000 && m[0]?.result?.cacheScope === "public", "modern: discover cache fields");
  const names = (m[1]?.result?.tools ?? []).map((t) => t.name).join(",");
  check(m[1]?.result?.resultType === "complete" && names === "server_info,system_snapshot,top_processes,find_processes,process_detail,cpu_core_activity,gpu_activity,disk_net_activity,recent_events,startup_items,services_overview,drive_health,wmi_activity,history",
        `modern: tools/list (${names})`);
  const re = (m[1]?.result?.tools ?? []).find((t) => t.name === "recent_events");
  check(re?.inputSchema?.additionalProperties === false && re?.outputSchema?.properties?.tool?.const === "recent_events",
        "modern: recent_events schemas served from docs/schemas");
  check(m[2]?.result?.structuredContent?.data?.protocol?.era === "modern", "modern: server_info era");
  check(m[3]?.error?.code === -32022, "modern: unsupported version code");
});

// 2a. The diagnose_slow_pc prompt over real pipes, both eras (Phase 5).
scenarios.push(async () => {
  const r = await run("prompts", [
    line({ jsonrpc: "2.0", id: 1, method: "prompts/list", params: { _meta: META } }),
    line({ jsonrpc: "2.0", id: 2, method: "prompts/get", params: { name: "diagnose_slow_pc", arguments: { symptom: "slow since boot" }, _meta: META } }),
    line({ jsonrpc: "2.0", id: 3, method: "initialize",
           params: { protocolVersion: "2025-11-25", capabilities: {}, clientInfo: { name: "e2e", version: "1" } } }),
    line({ jsonrpc: "2.0", id: 4, method: "prompts/list" }),
    line({ jsonrpc: "2.0", id: 5, method: "prompts/get", params: { name: "nope" } }),
  ]);
  exitedCleanly(r);
  const m = replies(r);
  check(m.length === 5, `prompts: expected 5 replies, got ${m.length}`);
  check(m[0]?.result?.resultType === "complete" && m[0]?.result?.prompts?.[0]?.name === "diagnose_slow_pc", "prompts: modern list");
  const text = m[1]?.result?.messages?.[0]?.content?.text ?? "";
  check(m[1]?.result?.messages?.[0]?.role === "user" && text.startsWith("Diagnose this Windows PC") && text.includes('"slow since boot"'),
        "prompts: modern get with the symptom quoted");
  check(m[2]?.result?.capabilities?.prompts !== undefined, "prompts: legacy capability");
  check(m[3]?.result?.prompts?.length === 1 && m[3]?.result?.resultType === undefined, "prompts: legacy list");
  check(m[4]?.error?.code === -32602, "prompts: unknown name is -32602");
});

// 2b. recent_events over MCP: the real event logs, clamping, and a refused input.
scenarios.push(async () => {
  const r = await run("recent_events", [
    line({ jsonrpc: "2.0", id: 1, method: "tools/call",
           params: { name: "recent_events", arguments: { minutes_back: 99999, severity: "info", top_n: 5 }, _meta: META } }),
    line({ jsonrpc: "2.0", id: 2, method: "tools/call",
           params: { name: "recent_events", arguments: { logs: ["Security"] }, _meta: META } }),
  ], { timeoutMs: 30000 });
  exitedCleanly(r);
  const m = replies(r);
  const sc = m[0]?.result?.structuredContent;
  check(m[0]?.result?.isError === false && sc?.tool === "recent_events" && Array.isArray(sc?.data?.groups),
        `recent_events: result (${JSON.stringify(m[0] ?? null).slice(0, 200)})`);
  check(sc?.clamped?.[0]?.input === "minutes_back" && sc?.clamped?.[0]?.requested === 99999 && sc?.clamped?.[0]?.used === 1440,
        "recent_events: minutes_back clamped to 1440 and reported");
  check((sc?.data?.groups?.length ?? 99) <= 5 && sc?.window_ms_actual === 0, "recent_events: top_n respected, no window");
  const hidden = /[\u0000-\u001f\u007f-\u009f\u00ad\u061c\u200b-\u200f\u202a-\u202e\u2060-\u206f\ufeff]/;
  const bad = (sc?.data?.groups ?? []).filter((g) => hidden.test(`${g.provider}${g.sample_message ?? ""}`));
  check(bad.length === 0, `recent_events: no control or invisible characters (${bad.length} groups)`);
  check(m[1]?.result?.isError === true && /Security log is not readable/.test(m[1]?.result?.content?.[0]?.text ?? ""),
        "recent_events: the Security log is refused as a tool error");
});

// 2c. Every tool's real output matches the outputSchema the server serves for it.
scenarios.push(async () => {
  const calls = [
    ["server_info", {}],
    ["system_snapshot", { window_seconds: 2 }],
    ["system_snapshot", { window_seconds: 1 }],
    ["top_processes", { window_seconds: 1, top_n: 25, sort_by: "core_peg" }],
    ["top_processes", { window_seconds: 1, group_by: "name" }],
    ["recent_events", { minutes_back: 1440, severity: "info", top_n: 50 }],
  ];
  const r = await run("schemas", [
    line({ jsonrpc: "2.0", id: 0, method: "tools/list", params: { _meta: META } }),
    ...calls.map(([name, args], i) => line({ jsonrpc: "2.0", id: i + 1, method: "tools/call",
                                             params: { name, arguments: args, _meta: META } })),
    line({ jsonrpc: "2.0", id: 90, method: "tools/call",
           params: { name: "top_processes", arguments: { group_by: "app" }, _meta: META } }),
  ], { timeoutMs: 30000 });
  exitedCleanly(r);
  const m = replies(r);
  const tools = m[0]?.result?.tools ?? [];
  calls.forEach(([name], i) => {
    const schema = tools.find((t) => t.name === name)?.outputSchema;
    const res = m[i + 1]?.result;
    const problems = schema && res?.structuredContent ? validate(schema, res.structuredContent) : ["no schema or result"];
    check(res?.isError === false && problems.length === 0,
          `${name} ${JSON.stringify(calls[i][1])}: output matches outputSchema (${problems.slice(0, 3).join("; ")})`);
  });
  // system_snapshot: the first call opens the PDH set, the second reuses it.
  const s1 = m[2]?.result?.structuredContent, s2 = m[3]?.result?.structuredContent;
  const sd = s1?.data;
  console.error(`system_snapshot: cpu ${sd?.cpu?.total_pct}% (max core ${sd?.cpu?.max_core_pct}% on ` +
                `${sd?.cpu?.max_core_group},${sd?.cpu?.max_core_number}), perf ${sd?.cpu?.perf_pct}, dpc ${sd?.cpu?.dpc_pct}, ` +
                `hard faults ${sd?.memory?.hard_faults_per_s}/s, pages input ${sd?.memory?.pages_input_per_s}/s, ` +
                `standby ${sd?.memory?.standby_bytes}, plan ${JSON.stringify(sd?.host?.power_plan)}; volumes ` +
                (sd?.volumes ?? []).map((v) => `${v.root} ${v.file_system} ${v.free_pct}% free`).join(", ") +
                `; cost ${s1?.cost_ms} ms then ${s2?.cost_ms} ms; degraded ${JSON.stringify(s1?.degraded ?? [])}`);
  check((s1?.degraded ?? []).length === 0 && (s2?.degraded ?? []).length === 0, "system_snapshot: nothing degraded");
  check(sd?.cpu?.perf_pct > 0 && sd?.cpu?.max_core_pct >= 0 && typeof sd?.memory?.standby_bytes === "number" &&
        typeof sd?.host?.power_plan === "string", "system_snapshot: PDH figures and power plan present");
  check((sd?.volumes ?? []).some((v) => v.root === "C:\\" && v.total_bytes > 0), "system_snapshot: C:\\ listed with a size");
  check(!Object.values(sd?.top ?? {}).flat().some((e) => e.pid === 0), "system_snapshot: the Idle process is never ranked");
  check(s1?.window_ms_actual >= 1990 && s1?.window_ms_actual <= 2250, `system_snapshot: window_ms_actual ${s1?.window_ms_actual}`);
  const top = m[4]?.result?.structuredContent;
  check(top?.window_ms_actual >= 990 && top?.window_ms_actual <= 1250, `top_processes: window_ms_actual ${top?.window_ms_actual}`);
  check(m[calls.length + 1]?.result?.isError === true &&
        /must be one of: process, name/.test(m[calls.length + 1]?.result?.content?.[0]?.text ?? ""),
        "top_processes: group_by app refused with the allowed values");
});

// 2c'. history (Phase 6): it needs the service's ring. With --no-service it is a tool error that
// names the service and the option (Phase 14: what to do, and no document), and it never runs a
// sampler in this process. (Its answer through the
// service is checked in CI's "service" job.)
scenarios.push(async () => {
  const r = await run("history", [
    line({ jsonrpc: "2.0", id: 0, method: "tools/list", params: { _meta: META } }),
    line({ jsonrpc: "2.0", id: 1, method: "tools/call", params: { name: "history", arguments: {}, _meta: META } }),
  ], { timeoutMs: 15000 });
  exitedCleanly(r);
  const m = replies(r);
  const res = m[1]?.result;
  const said = res?.content?.[0]?.text ?? "";
  check(res?.isError === true && /needs the background service, and this program was started with --no-service/.test(said) &&
        /Remove that option from the AI app's entry for winperf\.$/.test(said) && !/BUILDING|\.md/.test(said),
        `history with --no-service: a tool error that names the service and the option, and no document (${said.slice(0, 200)})`);
});

// 2d. process_detail on real processes: our parent (node, same user: the limited right works),
// System, the Idle process, a pid that does not exist, and up to five service-hosting
// svchost.exe (unelevated they refuse even the limited right: degraded[] must say so).
scenarios.push(async () => {
  const first = await run("detail-find", [
    line({ jsonrpc: "2.0", id: 1, method: "tools/call", params: { name: "server_info", arguments: {}, _meta: META } }),
  ], { timeoutMs: 20000 });
  exitedCleanly(first);
  const info = replies(first)[0]?.result?.structuredContent?.data;
  // --no-service: every result is read with this process's own rights (CI's runner is
  // elevated, a developer's terminal usually not), and server_info has no service section.
  console.error(`server_info: front-end elevated=${info?.process?.elevated}, service ${info?.service?.state ?? "not used"}`);
  check(info !== undefined && info.service === undefined, "server_info with --no-service: no service section");
  // Every process, not a top-25 cut (svchost rarely ranks there): the raw collector output.
  const all = await runArgs(["--dump", "processes", "window_ms=100", "top_n=0"]);
  let listed = [];
  try { listed = JSON.parse(all.out)?.processes ?? []; } catch { listed = []; }
  const hosts = listed.filter((p) => p.name === "svchost.exe" && p.session === 0 && (p.services ?? []).length > 0)
    .slice(0, 5).map((p) => p.pid);
  const targets = [process.pid, 4, 0, 4294967295, ...hosts];
  const r = await run("detail", [
    line({ jsonrpc: "2.0", id: 0, method: "tools/list", params: { _meta: META } }),
    ...targets.map((pid, i) => line({ jsonrpc: "2.0", id: i + 1, method: "tools/call",
      params: { name: "process_detail", arguments: { pid, window_seconds: 1 }, _meta: META } })),
  ], { timeoutMs: 40000 });
  exitedCleanly(r);
  const m = replies(r);
  const schema = (m[0]?.result?.tools ?? []).find((t) => t.name === "process_detail")?.outputSchema;
  const ok = (i) => m[i + 1]?.result?.isError === false ? m[i + 1].result.structuredContent : null;
  const reason = (sc, field) => (sc?.degraded ?? []).find((d) => (d.fields ?? []).includes(field))?.reason ?? "";
  // A service host can exit between the process list and its call (Windows stops idle
  // trigger-start services): CI run 47681942320, asan, pid 992. Such a host is a tool error
  // naming the pid, and is skipped; the hosts that answered are still checked below, and at
  // least one must answer.
  const gone = (i) => m[i + 1]?.result?.isError === true &&
    /^(no process with pid \d+ is running|process \d+ exited during)/.test(m[i + 1]?.result?.content?.[0]?.text ?? "");
  const exited = targets.filter((pid, i) => i >= 4 && gone(i)).length;
  if (exited > 0) console.error(`process_detail: ${exited} service host(s) exited after the process list; skipped`);
  targets.forEach((pid, i) => {
    if (pid === 4294967295) return;
    if (i >= 4 && gone(i)) return;
    const sc = ok(i);
    const problems = schema && sc ? validate(schema, sc) : ["no schema or result"];
    check(problems.length === 0, `process_detail ${pid}: output matches outputSchema (${problems.slice(0, 3).join("; ")})`);
  });
  const node = ok(0)?.data;
  check(node?.pid === process.pid && /node/i.test(node?.name ?? "") && typeof node?.image_path === "string" &&
        node?.is_self === false && (node?.threads?.length ?? 0) >= 1,
        `process_detail: our parent ${node?.name} has image_path ${node?.image_path}`);
  const sys = ok(1)?.data;
  check(sys?.name === "System" && sys?.parent_chain_end === "root" && sys?.image_path === null &&
        reason(ok(1), "image_path") !== "", `process_detail 4: System, root, image_path null (${reason(ok(1), "image_path")})`);
  check(/System Idle Process/.test(reason(ok(2), "image_path")), `process_detail 0: ${reason(ok(2), "image_path")}`);
  check(m[4]?.result?.isError === true && /no process with pid 4294967295/.test(m[4]?.result?.content?.[0]?.text ?? ""),
        "process_detail: an unknown pid is a tool error");
  const svc = hosts.map((pid, j) => ok(4 + j)).filter((sc) => sc !== null);
  const elevated = svc.length > 0 && svc.every((sc) => sc.elevated === true);
  console.error(`process_detail svchost (${elevated ? "elevated" : "unelevated"}): ` +
                svc.map((sc) => `${sc.data.pid} ${sc.data.services.join("/")} -> ${sc.data.image_path ?? reason(sc, "image_path")}`).join("; "));
  check(hosts.length > 0 && svc.length > 0 && svc.every((sc) => sc.data.services.length > 0),
        `process_detail: svchost rows keep their services (${svc.length} of ${hosts.length})`);
  if (elevated) {
    check(svc.every((sc) => typeof sc.data.image_path === "string"), "process_detail elevated: svchost image paths read");
  } else {
    check(svc.some((sc) => sc.data.image_path === null && /access denied.*elevated/.test(reason(sc, "image_path"))),
          "process_detail unelevated: a refused svchost says access denied and suggests elevation");
  }
});

// 3. Malformed input of every kind, then a valid request: the server must survive.
scenarios.push(async () => {
  const big = "x".repeat(2 * 1024 * 1024 + 5);
  const r = await run("malformed", [
    "not json\n",
    "[1,2,3]\n",
    '{"jsonrpc":"2.0","id":null,"method":"ping"}\n',
    Buffer.from([0x7b, 0xff, 0xfe, 0x7d, 0x0a]), // { 0xFF 0xFE } : invalid UTF-8
    big + "\n",
    "\n\r\n   \n", // blank lines are skipped silently
    line({ jsonrpc: "2.0", id: "after", method: "ping" }),
  ]);
  exitedCleanly(r);
  const m = replies(r);
  const codes = m.map((x) => x?.error?.code ?? "ok");
  check(JSON.stringify(codes) === JSON.stringify([-32700, -32600, -32600, -32700, -32600, "ok"]),
        `malformed: codes ${JSON.stringify(codes)}`);
  check(m[5]?.id === "after", "malformed: server alive after bad input");
});

// 4. A message split across many small writes, and a final line with no newline.
scenarios.push(async () => {
  const msg = line({ jsonrpc: "2.0", id: 1, method: "ping" });
  const pieces = [];
  for (let i = 0; i < msg.length; i += 3) pieces.push(msg.slice(i, i + 3));
  pieces.push('{"jsonrpc":"2.0","id":2,"method":"ping"}'); // no trailing newline
  const r = await run("partial", pieces, { pauseMs: 5 });
  exitedCleanly(r);
  const m = replies(r);
  check(m.length === 2 && m[0]?.id === 1 && m[1]?.id === 2, `partial: got ${JSON.stringify(m)}`);
});

// 5. A truncated message at end of input is a parse error, not a crash.
scenarios.push(async () => {
  const r = await run("truncated", ['{"jsonrpc":"2.0","id":1,"meth']);
  exitedCleanly(r);
  const m = replies(r);
  check(m.length === 1 && m[0]?.error?.code === -32700, `truncated: got ${JSON.stringify(m)}`);
});

// 6. Empty input: start and exit cleanly with nothing on stdout.
scenarios.push(async () => {
  const r = await run("empty", []);
  exitedCleanly(r);
  check(r.stdout.length === 0, "empty: stdout not empty");
});

// 7. CRLF line endings (e.g. a Windows tool that writes text mode).
scenarios.push(async () => {
  const r = await run("crlf", ['{"jsonrpc":"2.0","id":1,"method":"ping"}\r\n']);
  exitedCleanly(r);
  const m = replies(r);
  check(m.length === 1 && m[0]?.id === 1 && m[0]?.result, "crlf: ping");
});

// 8. --version and --help print to stdout and exit 0 without reading stdin.
scenarios.push(async () => {
  const v = await new Promise((resolve) => {
    const child = spawn(exe, ["--version"]);
    let s = "";
    child.stdout.on("data", (d) => (s += d));
    child.on("close", (code) => resolve({ code, s }));
  });
  check(v.code === 0 && /^winperf-mcp \d+\.\d+\.\d+\n$/.test(v.s), `--version: ${JSON.stringify(v)}`);
  const bad = await new Promise((resolve) => {
    const child = spawn(exe, ["--bogus"]);
    child.on("close", (code) => resolve(code));
  });
  check(bad === 2, `--bogus exit code ${bad}`);
});

// 9. Non-ASCII paths (review fix 2): wmain() + UTF-8 conversion must keep Cyrillic, CJK
//    and an emoji (a UTF-16 surrogate pair) intact, in both MCP mode and --dump mode.
function runArgs(given, input = "") {
  // A test's server keeps no log file of its own (the default log is the user's), unless the
  // test names one.
  const server = given.includes("--stdio") || given.includes("--no-service");
  const args = server && !given.includes("--log-file") ? ["--no-log-file", ...given] : given;
  return new Promise((resolve) => {
    const child = spawn(exe, args, { stdio: ["pipe", "pipe", "pipe"] });
    let out = "", err = "";
    child.stdout.on("data", (d) => (out += d.toString("utf8")));
    child.stderr.on("data", (d) => (err += d.toString("utf8")));
    const started = Date.now();
    let stopped = false;
    const timer = setTimeout(() => { stopped = true; child.kill(); }, 20000);
    child.on("close", (code) => {
      clearTimeout(timer);
      if (stopped) stoppedAtLimit(args.join(" "), 20000, Date.now() - started, err);
      resolve({ code, out, err });
    });
    child.stdin.end(input);
  });
}
scenarios.push(async () => {
  const dir = mkdtempSync(join(tmpdir(), "wp-журнал-日志-\u{1F600}-"));
  const stdioLog = join(dir, "stdio-é.log");
  const r = await runArgs(["--stdio", "--no-service", "--log-file", stdioLog], line({ jsonrpc: "2.0", id: 1, method: "ping" }));
  check(r.code === 0, `unicode log (stdio): exit ${r.code}\n${r.err}`);
  check(existsSync(stdioLog) && readFileSync(stdioLog, "utf8").includes("starting"),
        `unicode log (stdio): ${stdioLog} not written`);

  const dumpLog = join(dir, "dump-ü.log");
  const d = await runArgs(["--log-file", dumpLog, "--dump", "processes", "window_ms=100", "top_n=3"]);
  check(d.code === 0, `unicode log (dump): exit ${d.code}\n${d.err}`);
  check(existsSync(dumpLog) && readFileSync(dumpLog, "utf8").includes("dump mode"),
        `unicode log (dump): ${dumpLog} not written`);
  let parsed = null;
  try { parsed = JSON.parse(d.out); } catch { /* reported below */ }
  check(parsed?.collector === "processes" && parsed?.processes?.length === 3,
        `dump: stdout is the processes JSON (${d.out.slice(0, 80)})`);
});

// 10. --dump argument errors exit with code 2 and print nothing on stdout.
scenarios.push(async () => {
  for (const args of [["--dump"], ["--dump", "nope"], ["--dump", "processes", "bogus=1"],
                      ["--dump", "processes", "window_ms=abc"], ["--dump", "processes", "sort_by=x"],
                      ["--dump", "processes", "{not json"]]) {
    const r = await runArgs(args);
    check(r.code === 2 && r.out === "", `${args.join(" ")}: exit ${r.code}, stdout ${JSON.stringify(r.out.slice(0, 40))}`);
  }
  const c = await runArgs(["--dump", "processes", "window_ms=5", "top_n=1"]);
  let parsed = null;
  try { parsed = JSON.parse(c.out); } catch { /* reported below */ }
  const entry = parsed?.clamped?.find((x) => x.input === "window_ms");
  check(c.code === 0 && entry?.requested === 5 && entry?.used === 100 && parsed?.window_ms_requested === 100,
        `window_ms=5 is clamped to 100 and reported as {input, requested, used} (${c.out.slice(0, 80)})`);
});

// 11. --dump system: internally consistent numbers from the real machine. A 2 s window:
// Windows adds CPU time in clock ticks of about 15.6 ms, so over 300 ms accounted_pct
// scattered 94.7-107.0 on a quiet PC and reached 112.75 and 115.23 beside a build; over 2 s it
// stays within 99.0-101.1, also beside a build (COLLECTOR_NOTES 3, measured 2026-11-30).
scenarios.push(async () => {
  const r = await runArgs(["--dump", "system", "window_ms=2000"]);
  let s = null;
  try { s = JSON.parse(r.out); } catch { /* reported below */ }
  check(r.code === 0 && s?.collector === "system", `dump system: exit ${r.code} ${r.out.slice(0, 80)}`);
  if (!s) return;
  const c = s.cpu, m = s.memory, h = s.host;
  check(s.rates_valid === true, "dump system: rates_valid");
  check(h.logical_processors === cpus().length, `dump system: logical ${h.logical_processors} vs OS ${cpus().length}`);
  check(h.physical_cores === null || (h.physical_cores >= 1 && h.physical_cores <= h.logical_processors),
        `dump system: physical_cores ${h.physical_cores}`);
  check(c.total_pct >= 0 && c.total_pct <= 100, `dump system: total_pct ${c.total_pct}`);
  check(Math.abs(c.user_pct + c.kernel_pct + c.idle_pct - 100) < 0.1, "dump system: user + kernel + idle = 100");
  check(Math.abs(c.total_pct - (c.user_pct + c.kernel_pct)) < 0.1, "dump system: total = user + kernel");
  check(c.accounted_pct >= 90 && c.accounted_pct <= 110, `dump system: accounted_pct ${c.accounted_pct}`);
  check(m.total_bytes > 0 && m.available_bytes > 0 && m.available_bytes <= m.total_bytes,
        `dump system: memory ${m.available_bytes} / ${m.total_bytes}`);
  check(m.commit_bytes > 0 && m.commit_peak_bytes >= m.commit_bytes, "dump system: commit <= commit peak");
  check(m.page_size_bytes === 4096, `dump system: page size ${m.page_size_bytes}`);
  check(h.process_count > 10 && h.thread_count > h.process_count, "dump system: process and thread counts");
});

// 11b. --dump access: what PROCESS_QUERY_LIMITED_INFORMATION gives, and the start-module
// probe on this server's own threads (COLLECTOR_NOTES section 7). Prints the summary so the
// owner's run records the real numbers.
scenarios.push(async () => {
  const r = await runArgs(["--dump", "access"]);
  let d = null;
  try { d = JSON.parse(r.out); } catch { /* reported below */ }
  check(r.code === 0 && d?.collector === "access", `dump access: exit ${r.code} ${r.err.slice(0, 200)}`);
  if (!d) return;
  console.error(`dump access summary (elevated=${d.elevated}): ${JSON.stringify(d.summary)}`);
  for (const by of d.thread_probe?.by_right ?? []) {
    console.error(`thread probe ${by.right}: ${JSON.stringify(by.threads)}`);
  }
  check(d.summary?.processes > 50, `dump access: ${d.summary?.processes} processes`);
  const self = (d.processes ?? []).find((p) => p.pid === d.self_pid);
  check(/winperf-mcp\.exe$/i.test(self?.image_path ?? ""), `dump access: own image_path ${self?.image_path}`);
  // Any documented class: the server inherits its parent's (CI runner jobs run BelowNormal).
  check(/^(Idle|BelowNormal|Normal|AboveNormal|High|Realtime)$/.test(self?.priority_class ?? "") &&
        /^0x[0-9A-F]+$/.test(self?.affinity_mask ?? ""),
        `dump access: own priority ${self?.priority_class}, affinity ${self?.affinity_mask}`);
  const resolved = (d.thread_probe?.by_right ?? []).some((by) =>
    by.threads.some((t) => t.stage === "done" && /\.(exe|dll)$/i.test(t.module ?? "")));
  check(resolved, "dump access: some thread right resolves an own thread's start module to an .exe or .dll");
});

// 12. --dump cores, and the PDH memory lists in --dump system. Limits: docs/ORACLE.md.
scenarios.push(async () => {
  // 2 s, not shorter: the two sources update at the ~15.6 ms clock tick, so over 500 ms
  // their totals differ by up to ~2 points (once 5.3) from granularity alone; over 2 s by
  // under 0.6 (docs/ORACLE.md, "Changes", 2026-11-27).
  const r = await runArgs(["--dump", "cores", "window_ms=2000"]);
  let c = null;
  try { c = JSON.parse(r.out); } catch { /* reported below */ }
  check(r.code === 0 && c?.collector === "cores", `dump cores: exit ${r.code} ${r.out.slice(0, 80)} ${r.err.slice(0, 200)}`);
  if (c) {
    check(c.core_count === cpus().length, `dump cores: ${c.core_count} cores vs OS ${cpus().length}`);
    // A null per-processor value passes only when degraded[] names that processor and field
    // with PDH's status (PDH marks one processor invalid now and then, COLLECTOR_NOTES 11;
    // owner, 2026-12-01). An unexplained null, a value out of range, or a field null on every
    // processor fails.
    const required = ["total_pct", "user_pct", "kernel_pct", "dpc_pct", "interrupt_pct"];
    const explained = (k, f) => (c.degraded ?? []).some((d) => d.field === `cores[${k.id}].${f}` &&
                                                           /^PDH status 0x[0-9A-F]{8}/.test(d.reason ?? ""));
    const problems = [], excused = [];
    for (const k of c.cores) {
      for (const f of required) {
        const v = k[f];
        if (v === null && explained(k, f)) excused.push(`${k.id} ${f}`);
        else if (typeof v !== "number" || v < 0 || v > 100) problems.push(`${k.id} ${f}=${JSON.stringify(v)}`);
      }
    }
    check(problems.length === 0, `dump cores: every required value valid or explained by PDH (${problems.length} bad: ${problems.slice(0, 4).join("; ")})`);
    for (const f of required) {
      check(c.cores.some((k) => typeof k[f] === "number"), `dump cores: ${f} null on every processor`);
    }
    if (excused.length > 0) {
      console.error(`note: dump cores: PDH marked invalid (accepted): ${excused.join("; ")}; ` +
                    JSON.stringify(c.degraded.filter((d) => d.field.startsWith("cores["))));
    }
    check(c.summary.busiest !== null, "dump cores: a busiest core");
    check(Number.isInteger(c.summary.busiest.group) && Number.isInteger(c.summary.busiest.number) &&
          !("core" in c.summary.busiest), "dump cores: busiest core is group + number integers");
    const x = c.cross_check;
    check(typeof x.pdh_total_pct === "number" && typeof x.get_system_times_total_pct === "number" &&
          Math.abs(x.pdh_total_pct - x.get_system_times_total_pct) <= 3,
          `dump cores: PDH total ${x.pdh_total_pct} vs GetSystemTimes ${x.get_system_times_total_pct} within 3 points`);
    if (c.degraded.length > 0) console.error(`note: dump cores degraded: ${JSON.stringify(c.degraded)}`);
  }

  const s = await runArgs(["--dump", "system", "window_ms=200"]);
  let m = null;
  try { m = JSON.parse(s.out).memory; } catch { /* reported below */ }
  check(s.code === 0 && m !== null, `dump system (memory lists): exit ${s.code}`);
  if (m) {
    check(typeof m.standby_bytes === "number" && typeof m.free_zero_bytes === "number",
          `dump system: standby ${m.standby_bytes}, free+zero ${m.free_zero_bytes}`);
    // GetPerformanceInfo's "available" is documented as standby + free + zero lists.
    const sum = m.standby_bytes + m.free_zero_bytes;
    const tol = Math.max(64 * 1024 * 1024, 0.02 * m.available_bytes);
    check(Math.abs(sum - m.available_bytes) <= tol,
          `dump system: standby + free/zero ${sum} vs available ${m.available_bytes} (limit +/-${Math.round(tol)})`);
  }
});

// 13. --dump events: well-formed groups from the real logs; refused arguments exit 2.
scenarios.push(async () => {
  const r = await runArgs(["--dump", "events", "minutes_back=1440", "severity=info", "top_n=5"]);
  let e = null;
  try { e = JSON.parse(r.out); } catch { /* reported below */ }
  check(r.code === 0 && e?.collector === "events", `dump events: exit ${r.code} ${r.out.slice(0, 80)} ${r.err.slice(0, 200)}`);
  if (e) {
    check(JSON.stringify(e.logs) === JSON.stringify(["System", "Application"]), `dump events: default logs ${JSON.stringify(e.logs)}`);
    check(e.per_log.every((l) => l.ok), `dump events: both logs readable ${JSON.stringify(e.per_log)}`);
    check(e.groups.length > 0 && e.groups.length <= 5, `dump events: ${e.groups.length} groups (top_n=5)`);
    let shown = 0;
    for (const g of e.groups) {
      shown += g.count;
      check(g.count >= 1 && g.first_utc <= g.last_utc && ["critical", "error", "warning", "info"].includes(g.level),
            `dump events: group shape ${JSON.stringify(g).slice(0, 160)}`);
      if (g.sample_message !== null) {
        check(!/[\u0000-\u001f\u007f\u200b-\u200f\u202a-\u202e\u2066-\u2069]/.test(g.sample_message),
              `dump events: message has no control or invisible characters (${g.provider} ${g.event_id})`);
        check([...g.sample_message].length <= 300, `dump events: message at most 300 characters`);
      }
    }
    check(e.events_matched >= shown && e.group_count >= e.groups.length, "dump events: totals cover the shown groups");
  }
  for (const args of [["logs=Security"], ["providers=a'b"], ["severity=loud"], ["top_n=x"]]) {
    const b = await runArgs(["--dump", "events", ...args]);
    check(b.code === 2 && b.out === "", `dump events ${args[0]}: exit ${b.code}`);
  }
});

// 14. Test hooks (docs/CLIENTS.md): a debug build accepts --test-slow-ms and server_info
// waits that long; two requests sent together show up as "input already waiting" in the
// debug log. A release build does not have the option at all (exit 2).
scenarios.push(async () => {
  const two = [1, 2].map((id) => line({ jsonrpc: "2.0", id, method: "tools/call",
    params: { name: "server_info", arguments: {}, _meta: META } })).join("");
  const t0 = Date.now();
  const r = await runArgs(["--stdio", "--no-service", "--log-level", "debug", "--test-slow-ms", "400"], two);
  const ms = Date.now() - t0;
  if (r.code === 2) {
    check(/unknown or incomplete option/.test(r.err) && r.out === "", "test hook: absent from this (release) build");
    return;
  }
  const got = r.out.split("\n").filter((x) => x.trim() !== "").map((x) => JSON.parse(x));
  check(got.length === 2 && got.every((x) => x.result?.isError === false), "test hook: both slow server_info calls answered");
  check(ms >= 800, `test hook: two calls took ${ms} ms (>= 2 x 400)`);
  const logLines = r.err.split(/\r?\n/).filter((x) => x !== "");
  check(logLines.length > 0 && logLines.every((x) => /^\d{4}-\d\d-\d\dT[\d:.]+Z \d+ (ERROR|WARN |INFO |DEBUG) /.test(x)),
        `log lines carry time, pid and level (${logLines[0]})`);
  check((r.err.match(/test hook: server_info sleeping 400 ms/g) ?? []).length === 2, "test hook: each call logged its sleep");
  check(/input already waiting after this message: \d+ bytes buffered/.test(r.err),
        "test hook: the second request is seen waiting while the first is answered");
  const bad = await runArgs(["--test-slow-ms", "0"]);
  check(bad.code === 2 && /from 1 to 600000/.test(bad.err), "test hook: --test-slow-ms 0 refused");
});

// Phase 11 (DESIGN D21, flags F3-F7): --enable-ping lists network_latency; without it the tool
// is absent and refused like an unknown name; server_info reports the state, never the address;
// a bad --ping-public, or the options outside stdio mode, exit 2 before anything runs. Nothing
// here sends a ping: the calls made stop at their inputs (a wrong type, an unknown alias).
scenarios.push(async () => {
  const msgs = (extra) => [
    line({ jsonrpc: "2.0", id: 1, method: "tools/list", params: { _meta: META } }),
    line({ jsonrpc: "2.0", id: 2, method: "tools/call", params: { name: "server_info", arguments: {}, _meta: META } }),
    line({ jsonrpc: "2.0", id: 3, method: "tools/call", params: { name: "network_latency", arguments: { count: "x" }, _meta: META } }),
    ...extra,
  ].join("");
  const parse = (r) => r.out.split("\n").filter((x) => x.trim() !== "").map((x) => JSON.parse(x));
  const info = (m) => m.find((x) => x.id === 2)?.result?.structuredContent?.data;

  const off = await runArgs(["--stdio", "--no-service", "--log-level", "debug"], msgs([]));
  let m = parse(off);
  check(off.code === 0 && !(m[0]?.result?.tools ?? []).some((t) => t.name === "network_latency"), "ping off: not listed");
  check(m[2]?.error?.code === -32602 && m[2]?.error?.message === "Unknown tool: network_latency", "ping off: refused as unknown");
  check(info(m)?.active_tests?.network_latency?.enabled === false && info(m)?.active_tests?.network_latency?.public_target === null,
        "ping off: server_info active_tests");
  check(!(info(m)?.tools ?? []).includes("network_latency"), "ping off: not in server_info tools");

  const unknownAlias = line({ jsonrpc: "2.0", id: 4, method: "tools/call",
    params: { name: "network_latency", arguments: { interface: "no-such-interface-e2e" }, _meta: META } });
  const on = await runArgs(["--stdio", "--no-service", "--log-level", "debug", "--enable-ping"], msgs([unknownAlias]));
  m = parse(on);
  const names = (m[0]?.result?.tools ?? []).map((t) => t.name);
  check(on.code === 0 && names[names.length - 1] === "network_latency", `ping on: listed last (${names.join(",")})`);
  check(info(m)?.active_tests?.network_latency?.enabled === true &&
        info(m)?.active_tests?.network_latency?.public_target === "not_configured", "ping on: server_info active_tests");
  check(m[2]?.result?.isError === true, "ping on: a wrong input type is a tool error");
  const ua = m[3]?.result;
  check(ua?.isError === true || (ua?.isError === false && ua?.structuredContent?.data?.interfaces?.length === 0),
        "ping on: an unknown alias is refused (or there is no IPv4 default route at all)");
  check(/network_latency enabled \(--enable-ping\); public target not configured/.test(on.err), "ping on: logged");

  const pub = await runArgs(["--stdio", "--no-service", "--log-level", "debug", "--enable-ping", "--ping-public", "192.0.2.1"], msgs([]));
  m = parse(pub);
  check(pub.code === 0 && info(m)?.active_tests?.network_latency?.public_target === "configured", "ping public: configured");
  check(!pub.out.includes("192.0.2.1") && !pub.err.includes("192.0.2.1"), "ping public: the address is never written or logged");
  const priv = await runArgs(["--stdio", "--no-service", "--enable-ping", "--ping-public", "192.168.1.1"], "");
  check(priv.code === 0, `ping public: a private host is allowed (exit ${priv.code})`);

  for (const args of [["--enable-ping", "--ping-public", "example.com"], ["--enable-ping", "--ping-public", "127.0.0.1"],
                      ["--enable-ping", "--ping-public", "0.0.0.0"], ["--enable-ping", "--ping-public", "224.0.0.1"],
                      ["--enable-ping", "--ping-public", "240.0.0.1"], ["--enable-ping", "--ping-public", "255.255.255.255"],
                      ["--enable-ping", "--ping-public", "2001:db8::1"], ["--enable-ping", "--ping-public", "1.2.3"],
                      ["--ping-public", "192.0.2.1"], ["--enable-ping", "--service"], ["--enable-ping", "--install-service"],
                      ["--enable-ping", "--process-events", "on"], ["--enable-ping", "--dump", "route"]]) {
    const r = await runArgs(["--no-service", ...args]);
    check(r.code === 2 && r.out === "", `${args.join(" ")}: exit ${r.code}`);
  }
});

// 0.14.1: --bundle, what an AI app's bundle passes. It stands for --no-service and --no-log-file,
// server_info says so in two fields, history says what is true for a bundle's person (who cannot
// remove an option), network_latency is not there, and it goes with nothing a bundle must not be.
scenarios.push(async () => {
  const input = [
    line({ jsonrpc: "2.0", id: 1, method: "tools/list", params: { _meta: META } }),
    line({ jsonrpc: "2.0", id: 2, method: "tools/call", params: { name: "server_info", arguments: {}, _meta: META } }),
    line({ jsonrpc: "2.0", id: 3, method: "tools/call", params: { name: "history", arguments: {}, _meta: META } }),
  ].join("");
  const r = await runArgs(["--stdio", "--bundle"], input);
  const m = r.out.split("\n").filter((x) => x.trim() !== "").map((x) => JSON.parse(x));
  const info = m.find((x) => x.id === 2)?.result?.structuredContent;
  const names = (m.find((x) => x.id === 1)?.result?.tools ?? []).map((t) => t.name);
  check(r.code === 0 && names.length > 0 && !names.includes("network_latency"), `bundle: tools listed without network_latency (${names.length})`);
  check(info?.data?.process?.from_bundle === true && info?.data?.process?.uses_service === false && info?.data?.service === undefined &&
        info?.via_service === false, "bundle: server_info says from_bundle, not uses_service, and has no service section");
  const said = m.find((x) => x.id === 3)?.result?.content?.[0]?.text ?? "";
  check(m.find((x) => x.id === 3)?.result?.isError === true &&
        /was installed in an AI app as a bundle, and a bundle never uses the service\. The other tools work\./.test(said) &&
        /choose "With the background service"\.$/.test(said) && !/Remove|--no-service|\.md/.test(said),
        `bundle: history says what is true for a bundle (${said.slice(0, 200)})`);
  check(/started from an AI app's bundle \(--bundle\)/.test(r.err), "bundle: logged");

  // the same front-end without --bundle says so too
  const plain = await runArgs(["--stdio", "--no-service"], input);
  const pi = plain.out.split("\n").filter((x) => x.trim() !== "").map((x) => JSON.parse(x)).find((x) => x.id === 2)?.result?.structuredContent;
  check(pi?.data?.process?.from_bundle === false && pi?.data?.process?.uses_service === false, "no-service: from_bundle false, uses_service false");

  for (const args of [["--service"], ["--log-file", "bundle-e2e-must-not-exist.log"], ["--enable-ping"],
                      ["--enable-ping", "--ping-public", "192.0.2.1"], ["--dump", "route"], ["--install-service"],
                      ["--uninstall-service"], ["--process-events", "on"], ["--etw-access", "show"], ["--verify-install"]]) {
    const b = await runArgs(["--bundle", ...args]);
    check(b.code === 2 && b.out === "", `--bundle ${args.join(" ")}: exit ${b.code}`);
  }
  check(!existsSync("bundle-e2e-must-not-exist.log"), "--bundle --log-file: no file was made");
});

for (const s of scenarios) await s();
if (failures) {
  console.error(`${failures} failure(s)`);
  process.exit(1);
}
console.error("stdio e2e: all scenarios passed");
