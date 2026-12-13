// cost-run.mjs - measure each tool's cost_ms against the Phase 4 budgets (ORACLE.md,
// "Collector cost"). For each tool it starts a fresh server, so the first call is that
// tool's real first call (it opens the tool's PDH sets), then makes `rounds` calls in all
// and prints the first call and the min / median / max of the later ones. Prints only
// costs: no tool output is shown.
//
// Usage (PowerShell, from the repository root):
//   node scripts\cost-run.mjs [server-exe] [--rounds 10] [--label idle]
// The default exe is build\release\winperf-mcp.exe. cost_ms is the server's own CPU time
// (user + kernel), which Windows counts in ticks of about 15.6 ms.
import { spawn } from "node:child_process";
import { existsSync } from "node:fs";
import { createInterface } from "node:readline";

const args = process.argv.slice(2);
let exe = "build\\release\\winperf-mcp.exe";
let rounds = 10;
let label = "idle";
for (let i = 0; i < args.length; i++) {
  if (args[i] === "--rounds") rounds = Number(args[++i]);
  else if (args[i] === "--label") label = args[++i];
  else exe = args[i];
}
if (!existsSync(exe)) {
  console.error(`server executable not found: ${exe}`);
  process.exit(1);
}
if (!Number.isInteger(rounds) || rounds < 2 || rounds > 50) {
  console.error("--rounds must be a whole number from 2 to 50");
  process.exit(1);
}

// Budgets from the Phase 4 design, section 5 (ms of CPU). null = no budget set.
const tools = [
  { name: "system_snapshot", args: { window_seconds: 1 }, first: 600, later: 70 },
  { name: "cpu_core_activity", args: { window_seconds: 1 }, first: 250, later: 15 },
  { name: "gpu_activity", args: { window_seconds: 1, top_n: 3 }, first: 400, later: 40 },
  // later: 25 in the design; raised to 47 (three ticks) by the owner on 2026-11-28, because
  // its per-process I/O list takes two process snapshots, as top_processes does.
  { name: "disk_net_activity", args: { window_seconds: 1, top_n: 3 }, first: 250, later: 47 },
  { name: "top_processes", args: { window_seconds: 1, top_n: 3 }, first: null, later: 61 }, // 31 before Phase 4, + 30
  { name: "process_detail", args: { pid: process.pid, window_seconds: 1, top_threads: 3 }, first: null, later: null },
  { name: "find_processes", args: { name: "svchost.exe" }, first: null, later: null }, // Phase 10: measured, no budget
  // network_latency (Phase 11) is left out on purpose: it sends ICMP echo and is not listed
  // without --enable-ping (DESIGN D21). This run is the "every other tool" run of D21's capture.
  // Phase 5 design budgets (ms of CPU), checked against the --dump measurements of 2026-11-28.
  { name: "startup_items", args: {}, first: 150, later: 50 },
  { name: "startup_items", args: { include_tasks: true }, first: null, later: null }, // tasks: measured, no budget
  { name: "services_overview", args: { window_seconds: 1 }, first: 120, later: 60 },
  { name: "drive_health", args: {}, first: 100, later: 30 },
  { name: "wmi_activity", args: { window_seconds: 1 }, first: 100, later: 60 },
];

function startServer() {
  const child = spawn(exe, ["--stdio", "--no-log-file"], { stdio: ["pipe", "pipe", "ignore"] });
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
    const timer = setTimeout(() => reject(new Error(`${method}: no reply in 60 s`)), 60000);
    waiting.set(id, (m) => { clearTimeout(timer); resolve(m); });
    child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id, method, params }) + "\n");
  });
  const notify = (method) => child.stdin.write(JSON.stringify({ jsonrpc: "2.0", method }) + "\n");
  return { child, request, notify };
}

function costOf(reply) {
  const r = reply.result;
  if (!r || r.isError) throw new Error(`tool error: ${JSON.stringify(reply.error ?? r?.content ?? reply)}`);
  const s = r.structuredContent ?? JSON.parse(r.content?.[0]?.text ?? "{}");
  return { cost: s.cost_ms, window: s.window_ms_actual, degraded: s.degraded ?? [] };
}

const median = (xs) => { const s = [...xs].sort((a, b) => a - b); const m = s.length >> 1; return s.length % 2 ? s[m] : (s[m - 1] + s[m]) / 2; };
const verdict = (v, budget) => (budget === null ? "  -  " : v <= budget ? " ok  " : "OVER ");

console.log(`cost-run: ${exe}, ${rounds} calls per tool, label "${label}", ${new Date().toISOString()}`);
console.log("tool                 first  budget       later min/median/max  budget       degraded");
let over = 0;
const notes = [];
for (const t of tools) {
  const srv = startServer();
  try {
    await srv.request("initialize", { protocolVersion: "2025-11-25", capabilities: {}, clientInfo: { name: "cost-run", version: "1" } });
    srv.notify("notifications/initialized");
    const costs = [];
    let degraded = 0;
    const reasons = new Set();
    for (let i = 0; i < rounds; i++) {
      const c = costOf(await srv.request("tools/call", { name: t.name, arguments: t.args }));
      costs.push(c.cost);
      degraded = Math.max(degraded, c.degraded.length);
      for (const d of c.degraded) reasons.add(`call ${i + 1}: ${(d.fields ?? []).join(", ")}: ${d.reason}`);
    }
    const later = costs.slice(1);
    const med = median(later), max = Math.max(...later);
    const v1 = verdict(costs[0], t.first), v2 = verdict(med, t.later);
    over += (v1 === "OVER " ? 1 : 0) + (v2 === "OVER " ? 1 : 0);
    console.log(
      `${t.name.padEnd(20)} ${String(costs[0]).padStart(5)}  ${v1} ${String(t.first ?? "-").padStart(4)}   ` +
      `${String(Math.min(...later)).padStart(4)} / ${String(med).padStart(5)} / ${String(max).padStart(4)}     ` +
      `${v2} ${String(t.later ?? "-").padStart(4)}   ${degraded}`);
    for (const r of reasons) notes.push(`  ${t.name} ${r}`);
  } catch (e) {
    over++;
    console.log(`${t.name.padEnd(20)} FAILED: ${e.message}`);
  } finally {
    srv.child.stdin.end();
  }
}
if (notes.length > 0) console.log("degraded[] entries seen (most calls had none unless listed):\n" + notes.join("\n"));
console.log(over === 0 ? "all within budget (the later-call verdict uses the median)" : `${over} result(s) over budget or failed`);
process.exit(over === 0 ? 0 : 1);
