// memory-per-tool.mjs - what each tool call costs the winperf-mcp SERVICE in private bytes
// (Phase 7; owner's request, 2026-12-01; FINDINGS 2f). Two modes:
//
//   per-tool   For each tool, in order: the service's private bytes before, after one call,
//              and after a second identical call. The first call shows what the tool keeps
//              (state opened on first use, D9); the second shows what one more call adds.
//   rotation   Calls every tool in turn for --minutes (default 60) and reads private bytes
//              after each full round; prints the least-squares slope per call and per hour
//              (core/lsq.c's method), from the second round on, so the first-use state of
//              per-tool is left out.
//   local      Splits the GPU part of the first-use state. It measures fresh front-ends run
//              with --no-service (the same tool code, in this user's process), once as is
//              and once with --gpu-vendor off, calling cpu_core_activity first (pdh.dll and
//              a small counter set) and then gpu_activity twice. The difference between the
//              two runs is the vendor library; what is left is the GPU counter set plus the
//              DXGI adapter list (this cannot separate those two). The service is not used.
//
// Usage (a normal, not elevated, PowerShell, from the repository root; the service installed
// from the same build and running; Claude desktop and Antigravity quit, so no other client
// calls the service meanwhile):
//   Restart-Service winperf-mcp        (elevated; a fresh service for per-tool)
//   node scripts\memory-per-tool.mjs build\release\winperf-mcp.exe per-tool [--reverse] [--csv file]
//   node scripts\memory-per-tool.mjs build\release\winperf-mcp.exe rotation [--minutes 60] [--csv file]
//   node scripts\memory-per-tool.mjs build\release\winperf-mcp.exe local
//
// --reverse runs per-tool in the opposite order (restart the service first): state that
// several tools share (pdh.dll, for example) shows up under whichever tool comes first, and
// the two orders together tell shared state from a tool's own.
//
// Private bytes are read the way the service's own log line reads them, from outside:
// Get-Process's PrivateMemorySize64, which Windows gives without opening the process. Each
// "before" and "after" is the median of five reads one second apart, with their range,
// because the history sampler's own allocations move the figure between reads.
//
// Every call must come back with via_service true, from a service of the same build
// (server_info); otherwise the script stops: it measures the service, never the front-end.
import { spawn, execFile } from "node:child_process";
import { existsSync, writeFileSync } from "node:fs";
import { createInterface } from "node:readline";

const argv = process.argv.slice(2);
const exe = argv[0];
const mode = argv[1];
let minutes = 60, reverse = false, csvPath = null;
for (let i = 2; i < argv.length; i++) {
  if (argv[i] === "--minutes") minutes = Number(argv[++i]);
  else if (argv[i] === "--reverse") reverse = true;
  else if (argv[i] === "--csv") csvPath = argv[++i];
  else { console.error(`unknown argument: ${argv[i]}`); process.exit(2); }
}
if (!exe || !existsSync(exe) || !["per-tool", "rotation", "local"].includes(mode)) {
  console.error("usage: node scripts\\memory-per-tool.mjs <winperf-mcp.exe> per-tool|rotation|local [--reverse] [--minutes N] [--csv file]");
  process.exit(2);
}
if (!Number.isFinite(minutes) || minutes < 1 || minutes > 240) {
  console.error("--minutes must be from 1 to 240");
  process.exit(2);
}

// The calls: every tool the service runs (svc/svc_policy.c), with the arguments clients and
// the end-to-end tests use. server_info and startup_items are answered by the front-end, so
// they cost the service nothing and are left out. Three tools appear twice, because their
// heavier form opens more (thread modules; a day of events, and a 30-day page of one group; groups
// by name).
const tools = [
  { name: "system_snapshot", args: { window_seconds: 2 } },
  { name: "top_processes", args: { window_seconds: 1 } },
  { name: "top_processes", args: { window_seconds: 1, group_by: "name" } },
  { name: "process_detail", args: { pid: process.pid, window_seconds: 1 } },
  { name: "find_processes", args: { name: "svchost.exe" } }, // Phase 10 item 2
  // not network_latency (Phase 11): it sends traffic and is listed only with --enable-ping (D21)
  { name: "process_detail", args: { pid: process.pid, window_seconds: 3, top_threads: 3, include_thread_modules: true } },
  { name: "cpu_core_activity", args: { window_seconds: 1 } },
  { name: "gpu_activity", args: { window_seconds: 1 } },
  { name: "disk_net_activity", args: { window_seconds: 1 } },
  { name: "recent_events", args: {} },
  { name: "recent_events", args: { minutes_back: 1440, severity: "info", top_n: 50 } },
  // Phase 12 item 1: one page that formats many events (1 722 identical on the owner's PC, one row);
  // the page's scratch arena is emptied before each event, so this should cost what a small page does.
  { name: "recent_events", args: { messages_of: { log: "Application", provider: "Microsoft-Windows-Security-SPP", event_id: 16394 },
                                   minutes_back: 43200, severity: "info", max_messages: 50 } },
  { name: "services_overview", args: { window_seconds: 1 } },
  { name: "drive_health", args: {} },
  { name: "wmi_activity", args: { window_seconds: 1 } },
  { name: "history", args: {} },
];
const label = (t) => `${t.name} ${JSON.stringify(t.args).replace(String(process.pid), "<node>")}`;

// ---- a front-end process; per-tool and rotation use one for the whole run, as a client --
function startFrontEnd(extra) {
  const child = spawn(exe, ["--stdio", "--no-log-file", ...extra], { stdio: ["pipe", "pipe", "ignore"] });
  const waiting = new Map();
  createInterface({ input: child.stdout }).on("line", (l) => {
    let msg;
    try { msg = JSON.parse(l); } catch { return; }
    const w = waiting.get(msg.id);
    if (w) { waiting.delete(msg.id); w(msg); }
  });
  let nextId = 1;
  const request = (method, params) => new Promise((resolve, reject) => {
    const id = nextId++;
    const timer = setTimeout(() => reject(new Error(`${method}: no reply in 120 s`)), 120000);
    waiting.set(id, (m) => { clearTimeout(timer); resolve(m); });
    child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id, method, params }) + "\n");
  });
  return { child, request };
}
let fe = null;
const request = (method, params) => fe.request(method, params);
const stop = (code) => { if (fe) fe.child.stdin.end(); process.exit(code); };

async function call(t) {
  const r = await request("tools/call", { name: t.name, arguments: t.args });
  const s = r.result?.structuredContent;
  if (r.error || r.result?.isError) {
    return { error: JSON.stringify(r.error ?? r.result?.content?.[0]?.text ?? r).slice(0, 160) };
  }
  if (s?.via_service !== true) {
    console.error(`STOP: ${label(t)} ran in the front-end (via_service ${s?.via_service}); this measures the service only`);
    stop(1);
  }
  return { cost: s.cost_ms, sc: s };
}

// ---- private bytes of the service, from outside ------------------------------------------
function readPrivate(pid, count) {
  const ps = `$ErrorActionPreference='Stop'; 1..${count} | ForEach-Object { ` +
             `(Get-Process -Id ${pid}).PrivateMemorySize64; if ($_ -lt ${count}) { Start-Sleep -Milliseconds 1000 } }`;
  return new Promise((resolve, reject) => {
    execFile("powershell.exe", ["-NoProfile", "-NonInteractive", "-Command", ps], (err, out) => {
      if (err) return reject(new Error(`Get-Process ${pid}: ${err.message}`));
      const v = out.split(/\r?\n/).filter((x) => x.trim() !== "").map(Number);
      if (v.length !== count || v.some((x) => !Number.isFinite(x) || x <= 0)) {
        return reject(new Error(`Get-Process ${pid} gave ${JSON.stringify(out.slice(0, 80))}`));
      }
      resolve(v);
    });
  });
}
const median = (xs) => { const s = [...xs].sort((a, b) => a - b); const m = s.length >> 1; return s.length % 2 ? s[m] : (s[m - 1] + s[m]) / 2; };
const mib = (b) => (b / 1048576).toFixed(2);
const kib = (b) => (b / 1024).toFixed(0);
async function sample(pid) {
  const v = await readPrivate(pid, 5);
  return { med: median(v), lo: Math.min(...v), hi: Math.max(...v) };
}

// Least squares, y = a + b x, with b's standard error (as core/lsq.c).
function fit(xs, ys) {
  const n = xs.length;
  const mx = xs.reduce((a, b) => a + b, 0) / n, my = ys.reduce((a, b) => a + b, 0) / n;
  let sxx = 0, sxy = 0;
  for (let i = 0; i < n; i++) { sxx += (xs[i] - mx) ** 2; sxy += (xs[i] - mx) * (ys[i] - my); }
  const b = sxy / sxx, a = my - b * mx;
  let sse = 0;
  for (let i = 0; i < n; i++) sse += (ys[i] - a - b * xs[i]) ** 2;
  return { slope: b, se: n > 2 ? Math.sqrt(sse / (n - 2) / sxx) : NaN, n };
}

// ---- local: the GPU part, in fresh front-ends with --no-service ------------------------
async function local() {
  console.log(`memory-per-tool local: ${exe}, ${new Date().toISOString()}; front-ends with --no-service, MiB; deltas KiB`);
  const results = [];
  for (const extra of [[], ["--gpu-vendor", "off"]]) {
    fe = startFrontEnd(["--no-service", ...extra]);
    await request("initialize", { protocolVersion: "2025-11-25", capabilities: {}, clientInfo: { name: "memory-per-tool", version: "1" } });
    fe.child.stdin.write(JSON.stringify({ jsonrpc: "2.0", method: "notifications/initialized" }) + "\n");
    const info = (await request("tools/call", { name: "server_info", arguments: {} })).result?.structuredContent?.data;
    const pid = info?.process?.pid;
    if (!Number.isInteger(pid) || info?.service !== undefined) throw new Error("the front-end did not start with --no-service");
    const steps = [{ name: "cpu_core_activity", args: { window_seconds: 1 } },
                   { name: "gpu_activity", args: { window_seconds: 1 } },
                   { name: "gpu_activity", args: { window_seconds: 1 } }];
    const r = { config: extra.length ? "--gpu-vendor off" : "as is", start: await sample(pid), after: [] };
    for (const t of steps) {
      const res = await request("tools/call", { name: t.name, arguments: t.args });
      if (res.error || res.result?.isError) throw new Error(`${t.name}: ${JSON.stringify(res.error ?? res.result?.content)}`);
      const sc = res.result.structuredContent;
      r.after.push({ step: t.name, m: await sample(pid),
                     vendor: t.name === "gpu_activity" ? JSON.stringify(sc?.degraded ?? []).slice(0, 120) : "" });
    }
    fe.child.stdin.end();
    fe = null;
    const m = [r.start, ...r.after.map((a) => a.m)];
    console.log(`${r.config.padEnd(17)} start ${mib(m[0].med)}  cpu_core_activity ${kib(m[1].med - m[0].med).padStart(6)}  ` +
                `gpu_activity 1st ${kib(m[2].med - m[1].med).padStart(6)}  2nd ${kib(m[3].med - m[2].med).padStart(6)}` +
                `  (ranges ${m.map((x) => `${mib(x.lo)}-${mib(x.hi)}`).join(", ")})`);
    if (r.after[1].vendor !== "[]") console.log(`  gpu_activity degraded: ${r.after[1].vendor}`);
    results.push(m);
  }
  const g = (m) => m[2].med - m[1].med;
  console.log(`vendor library (difference of the two gpu_activity first calls): ${kib(g(results[0]) - g(results[1]))} KiB; ` +
              `GPU counter set + DXGI adapter list: ${kib(g(results[1]))} KiB`);
}

try {
  if (mode === "local") { await local(); process.exit(0); }
  fe = startFrontEnd([]);
  await request("initialize", { protocolVersion: "2025-11-25", capabilities: {}, clientInfo: { name: "memory-per-tool", version: "1" } });
  fe.child.stdin.write(JSON.stringify({ jsonrpc: "2.0", method: "notifications/initialized" }) + "\n");
  // server_info answers in the front-end; it says which service is on the pipe.
  const info = (await request("tools/call", { name: "server_info", arguments: {} })).result?.structuredContent?.data;
  const svc = info?.service;
  console.log(`memory-per-tool ${mode}: ${exe}, ${new Date().toISOString()}`);
  console.log(`front-end ${info?.server?.version} ${info?.server?.build_id}; service ${svc?.state}, pid ${svc?.pid}, ` +
              `${svc?.version} ${svc?.build_id}`);
  if (svc?.state !== "running" || svc?.build_id !== info?.server?.build_id || !Number.isInteger(svc?.pid)) {
    console.error("STOP: the service is not running this build (install this build, then Start-Service)");
    stop(1);
  }
  const pid = svc.pid;
  const csv = [];

  if (mode === "per-tool") {
    const order = reverse ? [...tools].reverse() : tools;
    console.log(`order: ${reverse ? "reverse" : "forward"}; each figure the median of 5 reads 1 s apart [range], MiB; deltas KiB`);
    console.log(`${"tool and arguments".padEnd(56)}${"before".padEnd(22)}${"after 1st".padEnd(22)}${"after 2nd".padEnd(22)}1st delta  2nd delta`);
    csv.push("tool,before,before_lo,before_hi,after1,after1_lo,after1_hi,after2,after2_lo,after2_hi,cost1_ms,cost2_ms,error");
    const start = await sample(pid);
    for (const t of order) {
      const b = await sample(pid);
      const c1 = await call(t);
      const a1 = await sample(pid);
      const c2 = c1.error ? c1 : await call(t);
      const a2 = await sample(pid);
      const cell = (s) => `${mib(s.med)} [${mib(s.lo)}-${mib(s.hi)}]`.padEnd(22);
      console.log(`${label(t).slice(0, 55).padEnd(55)} ${cell(b)}${cell(a1)}${cell(a2)}` +
                  `${kib(a1.med - b.med).padStart(9)}  ${kib(a2.med - a1.med).padStart(9)}` + (c1.error ? `  ERROR ${c1.error}` : ""));
      csv.push([JSON.stringify(label(t)), b.med, b.lo, b.hi, a1.med, a1.lo, a1.hi, a2.med, a2.lo, a2.hi,
                c1.cost ?? "", c2.cost ?? "", JSON.stringify(c1.error ?? "")].join(","));
    }
    const end = await sample(pid);
    console.log(`service before the first call ${mib(start.med)} MiB, after the last ${mib(end.med)} MiB: ` +
                `${kib(end.med - start.med)} KiB in all`);
  } else {
    const until = Date.now() + minutes * 60000;
    const xsCalls = [], xsHours = [], ys = [];
    let calls = 0, round = 0, errors = 0;
    const t0 = Date.now();
    // Per round, beside memory (owner, 2026-12-01, a lead from the screen saver): how many GPU
    // engine and process-memory counter instances gpu_activity saw, and how many processes
    // top_processes saw. A new GPU-using process adds instances; PDH may keep larger buffers
    // after that, outside our allocations.
    csv.push("round,utc,elapsed_s,calls,private_bytes,gpu_engine_instances,gpu_process_memory_instances,process_count");
    const first = (await readPrivate(pid, 1))[0];
    csv.push(`0,${new Date().toISOString()},0,0,${first},,,`);
    console.log(`rotation: ${tools.length} calls a round for ${minutes} min; private bytes at start ${mib(first)} MiB`);
    const rounds = []; // { round, utc, el, v, engine, pmem, procs }
    while (Date.now() < until) {
      let engine = null, pmem = null, procs = null;
      for (const t of tools) {
        const c = await call(t);
        calls++;
        if (c.error) { errors++; continue; }
        if (t.name === "gpu_activity" && engine === null) {
          engine = c.sc?.data?.instance_counts?.engine ?? null;
          pmem = c.sc?.data?.instance_counts?.process_memory ?? null;
        }
        if (t.name === "top_processes" && procs === null) procs = c.sc?.data?.process_count ?? null;
      }
      round++;
      const v = (await readPrivate(pid, 1))[0];
      const el = (Date.now() - t0) / 1000;
      const utc = new Date().toISOString();
      csv.push(`${round},${utc},${el.toFixed(1)},${calls},${v},${engine ?? ""},${pmem ?? ""},${procs ?? ""}`);
      const prev = rounds[rounds.length - 1];
      rounds.push({ round, utc, el, v, engine, pmem, procs });
      // Any change of the GPU counts is marked (2026-12-02: a 10 % threshold missed the
      // screen saver's +14 of 749); the process count moves by a few every round, so only
      // a change of 5 % is.
      const jumped = (a, b, frac, min) => a !== null && b !== null && Math.abs(a - b) >= Math.max(min, frac * b);
      if (prev && (jumped(engine, prev.engine, 0, 1) || jumped(pmem, prev.pmem, 0, 1) || jumped(procs, prev.procs, 0.05, 5))) {
        rounds[rounds.length - 1].jump = true;
        console.log(`  COUNTS JUMP at round ${round} (${utc}): GPU engine instances ${prev.engine} -> ${engine}, ` +
                    `process memory ${prev.pmem} -> ${pmem}, processes ${prev.procs} -> ${procs}; private ${mib(v)} MiB`);
      }
      if (round >= 2) { xsCalls.push(calls); xsHours.push(el / 3600); ys.push(v); }
      if (round % 10 === 0) console.log(`round ${round}, ${calls} calls, ${(el / 60).toFixed(1)} min: ${mib(v)} MiB; ` +
                                        `GPU instances ${engine}/${pmem}, processes ${procs}`);
    }
    // Memory steps: the median of the next 10 readings at least 1 MiB above the median of the
    // previous 10 (a lasting level, not a one-reading spike). Single readings move between two
    // levels about 3 MiB apart (memory outside the heaps, 2026-12-02), so this list is noisy;
    // the service's 10-minute heap figures are the measure, this is a pointer to where to look. Each step is reported with the
    // count jumps in the 30 rounds before it, or the nearest earlier one.
    const med = (xs) => median(xs);
    const steps = [];
    for (let i = 10; i + 10 <= rounds.length; i++) {
      const d = med(rounds.slice(i, i + 10).map((r) => r.v)) - med(rounds.slice(i - 10, i).map((r) => r.v));
      if (Math.abs(d) >= 1048576) {
        const last = steps[steps.length - 1];
        if (last && i - last.i <= 10) { if (Math.abs(d) > Math.abs(last.d)) { last.i = i; last.d = d; } }
        else steps.push({ i, d });
      }
    }
    if (steps.length === 0) console.log("memory steps of 1 MiB or more (10-round medians): none");
    for (const st of steps) {
      const r = rounds[st.i];
      const near = rounds.slice(Math.max(0, st.i - 30), st.i + 1).filter((x) => x.jump);
      const before = rounds.slice(0, st.i + 1).filter((x) => x.jump).pop();
      console.log(`memory step ${st.d > 0 ? "+" : ""}${kib(st.d)} KiB at round ${r.round} (${r.utc}); ` +
                  (near.length > 0 ? `count jumps in the 30 rounds before: ${near.map((x) => `round ${x.round} (${x.utc})`).join(", ")}`
                                   : `no count jump in the 30 rounds before` +
                                     (before ? `; nearest earlier: round ${before.round} (${before.utc}), ${((r.el - before.el) / 60).toFixed(1)} min before` : "")));
    }
    const last = rounds.length > 0 ? rounds[rounds.length - 1].v : first;
    console.log(`done: ${round} rounds, ${calls} calls (${errors} tool errors), ${((Date.now() - t0) / 60000).toFixed(1)} min; ` +
                `${mib(first)} -> ${mib(last)} MiB`);
    if (ys.length >= 3) {
      const pc = fit(xsCalls, ys), ph = fit(xsHours, ys);
      console.log(`from round 2 (${pc.n} readings): ${(pc.slope / 1024).toFixed(2)} KiB a call +/- ${(pc.se / 1024).toFixed(2)}; ` +
                  `${(ph.slope / 1024).toFixed(0)} KiB an hour +/- ${(ph.se / 1024).toFixed(0)} (standard errors)`);
      // DESIGN.md section 4 (owner, 2026-12-01): under 1 KiB a call over a 60-minute rotation,
      // from round 2. Longer runs are judged the same way, and by halves to see whether the
      // slope keeps on or levels off.
      console.log(`per-call rule (under 1 KiB a call from round 2): ${pc.slope / 1024 < 1 ? "PASS" : "FAIL"}`);
      const half = Math.floor(xsCalls.length / 2);
      if (half >= 3) {
        const a1 = fit(xsCalls.slice(0, half), ys.slice(0, half)), a2 = fit(xsCalls.slice(half), ys.slice(half));
        console.log(`first half ${(a1.slope / 1024).toFixed(2)} +/- ${(a1.se / 1024).toFixed(2)} KiB a call; ` +
                    `second half ${(a2.slope / 1024).toFixed(2)} +/- ${(a2.se / 1024).toFixed(2)}`);
      }
    }
  }
  if (csvPath) { writeFileSync(csvPath, csv.join("\n") + "\n"); console.log(`raw readings: ${csvPath}`); }
  stop(0);
} catch (e) {
  console.error(`STOP: ${e.message}`);
  stop(1);
}
