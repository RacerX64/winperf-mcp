// spinner_e2e.mjs - the Phase 2 acceptance check for the process collector.
//
// Usage: node tests/e2e/spinner_e2e.mjs <winperf-mcp.exe> <spinner.exe>
// ctest runs it through spinner_run.mjs, which keeps what it prints and, on CI only, may run
// it once more after a starved first run (docs/ORACLE.md).
//
// Starts the spinner (one thread at 100%), lets it warm up, then runs
// `winperf-mcp --dump processes` over a 3 s window and checks the spinner's numbers
// against the limits written down in docs/ORACLE.md.
//
// The expected cpu_pct_total is computed from the logical processor count that Node reads
// from the operating system, not from our own output, so the test means the same thing on
// the owner's 24-thread machine and on a 4-thread CI runner.
import { spawn, execFile } from "node:child_process";
import { cpus } from "node:os";
import { appendFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { validate } from "./schema_check.mjs";

const [exe, spinnerExe] = process.argv.slice(2);
if (!exe || !spinnerExe) {
  console.error("usage: node spinner_e2e.mjs <winperf-mcp.exe> <spinner.exe>");
  process.exit(2);
}

const WINDOW_MS = 3000;
// docs/ORACLE.md, "Tolerances"
const ONE_CORE_MIN = 90;
const ONE_CORE_MAX = 102;
const TOTAL_REL = 0.10;
const WINDOW_SLACK_LOW = 10;
// C6 (owner, 2026-12-03; COLLECTOR_NOTES 28): 3031 ms at most in 20 runs beside a build on the
// owner's PC, 3018 ms in 58 CI readings. Over the upper limit the window is measured once more
// (the runner was overloaded twice in about 80 jobs); under the lower one it fails at once.
const WINDOW_SLACK_HIGH = 100;
// Each retry is appended here; CI turns every line into a warning on the run ("Spinner retries").
const RETRY_LOG = join(dirname(exe), "spinner_retries.txt");

let failures = 0;
function check(cond, what) {
  if (!cond) {
    failures++;
    console.error("FAIL: " + what);
  } else {
    console.error("ok:   " + what);
  }
}

const logical = cpus().length;
const expectedTotal = 100 / logical;

// 120 s, well past the whole test, which kills it when done (Phase 10: with 40 s, a slow CI runner
// took 40.33 s and process_detail found the spinning thread gone, OpenThread error 87).
const spinner = spawn(spinnerExe, ["120"], { stdio: "ignore" }); // killed when done
await new Promise((r) => setTimeout(r, 1000)); // let it reach full speed

// One `--dump processes` over the window; exits the test if it cannot be read.
async function dumpProcesses() {
  const dump = await new Promise((resolve) => {
    // All processes, not just the spinner: if the check fails we want to see who else used
    // the CPU during the same window.
    execFile(exe, ["--dump", "processes", `window_ms=${WINDOW_MS}`],
             { timeout: 30000, maxBuffer: 16 << 20 },
             (error, stdout, stderr) => resolve({ error, stdout, stderr }));
  });
  if (dump.error) {
    spinner.kill();
    console.error(`FAIL: --dump processes: ${dump.error.message}\n${dump.stderr}`);
    process.exit(1);
  }
  try {
    return JSON.parse(dump.stdout);
  } catch (e) {
    spinner.kill();
    console.error(`FAIL: --dump output is not JSON: ${e.message}\n${dump.stdout.slice(0, 400)}`);
    process.exit(1);
  }
}

// "TiWorker.exe 43.65%, ..." : the busiest processes other than the spinner and Idle.
function busiest(o, n) {
  return (o.processes ?? []).filter((x) => x.pid !== 0 && x.pid !== spinner.pid)
    .sort((a, b) => (b.cpu_pct_of_one_core ?? 0) - (a.cpu_pct_of_one_core ?? 0)).slice(0, n)
    .map((x) => `${x.name} ${x.cpu_pct_of_one_core}%`).join(", ");
}

let out = await dumpProcesses();
// Printed on every run, pass or fail (Phase 13, step 0): how much of the machine was idle in
// the first window. spinner_run.mjs reads this line; on CI a failed run may be repeated only
// when it is under the line (spinner_retry.mjs). On a starved 2-processor runner it was 0-24 %.
console.error(`idle share of the machine (first window): ${out.processes?.find((x) => x.pid === 0)?.cpu_pct_total}%`);
console.error(`busiest others (first window): ${busiest(out, 3)}`);
// The spinner keeps running: the MCP check below needs it too. Killed before the end.
let retried = false;
if (out.window_ms_actual > WINDOW_MS + WINDOW_SLACK_HIGH) {
  const first = out.window_ms_actual, firstBusy = busiest(out, 3);
  out = await dumpProcesses();
  retried = true;
  const msg = `spinner_e2e window retry: first ${first} ms (busiest others: ${firstBusy}); ` +
              `second ${out.window_ms_actual} ms (busiest others: ${busiest(out, 3)})`;
  // Printed on every machine, and shown in build-all.ps1's summary (it reads the kept
  // reading), so it is seen if it ever becomes frequent (owner, 2026-12-07).
  console.error("warning: " + msg);
  try {
    appendFileSync(RETRY_LOG, msg + "\n");
  } catch (e) {
    console.error(`warning: could not record the retry in ${RETRY_LOG}: ${e.message}`);
  }
}

const p = out.processes?.find((x) => x.pid === spinner.pid);
check(out.logical_processors === logical,
      `logical_processors ${out.logical_processors} equals the OS count ${logical}`);
check(out.rates_valid === true, "rates_valid");
check(out.window_ms_actual >= WINDOW_MS - WINDOW_SLACK_LOW && out.window_ms_actual <= WINDOW_MS + WINDOW_SLACK_HIGH,
      `window_ms_actual ${out.window_ms_actual} within [${WINDOW_MS - WINDOW_SLACK_LOW}, ${WINDOW_MS + WINDOW_SLACK_HIGH}]` +
      (retried ? " (second measurement)" : ""));
check(p?.pid === spinner.pid, `spinner pid ${spinner.pid} found`);
check(p?.window_status === "steady", `window_status ${p?.window_status}`);
check(p?.cpu_pct_of_one_core >= ONE_CORE_MIN && p?.cpu_pct_of_one_core <= ONE_CORE_MAX,
      `cpu_pct_of_one_core ${p?.cpu_pct_of_one_core} within [${ONE_CORE_MIN}, ${ONE_CORE_MAX}]`);
check(p?.hottest_thread_pct >= ONE_CORE_MIN && p?.hottest_thread_pct <= ONE_CORE_MAX,
      `hottest_thread_pct ${p?.hottest_thread_pct} within [${ONE_CORE_MIN}, ${ONE_CORE_MAX}]`);
check(Math.abs(p?.cpu_pct_total - expectedTotal) <= expectedTotal * TOTAL_REL,
      `cpu_pct_total ${p?.cpu_pct_total} within +/-${TOTAL_REL * 100}% of 100/${logical} = ${expectedTotal.toFixed(3)}`);
// The spinner's load is one thread: nearly all of its CPU is in its hottest thread. (The
// thread count itself is not 1: Windows adds idle thread-pool workers to every process.)
check(Math.abs(p?.hottest_thread_pct - p?.cpu_pct_of_one_core) <= 3,
      `hottest thread carries the load (${p?.hottest_thread_pct} vs ${p?.cpu_pct_of_one_core})`);
// Phase 3 additions to every row: services, foreground, suspended (COLLECTOR_NOTES section 8).
const hosts = (out.processes ?? []).filter((x) => Array.isArray(x.services) && x.services.length > 0);
check(hosts.length > 0 && hosts.some((x) => /svchost/i.test(x.name)),
      `services: ${hosts.length} processes host services, svchost.exe among them`);
check(Array.isArray(p?.services) && p.services.length === 0 && p?.is_foreground === false && p?.suspended === false,
      `spinner: no services, not foreground, not suspended`);
check((out.processes ?? []).filter((x) => x.is_foreground).length <= 1, "at most one foreground process");

// A process created suspended: every thread must be waiting with reason Suspended.
// The helper ends its child itself after 4 s; killing the helper instead would leave the
// suspended child behind.
const helper = spawn(spinnerExe, ["suspended-child", "4"], { stdio: ["ignore", "pipe", "ignore"] });
// "exit", not "close": "close" also waits for the helper's stdout pipe to close.
const helperDone = new Promise((resolve) => helper.on("exit", () => resolve("exited")));
const childPid = await new Promise((resolve) => {
  let buf = "";
  const t = setTimeout(() => resolve(0), 5000);
  helper.stdout.on("data", (d) => {
    buf += d.toString();
    const m = /child (\d+)/.exec(buf);
    if (m) { clearTimeout(t); resolve(Number(m[1])); }
  });
});
check(childPid > 0, `suspended child started (pid ${childPid})`);
if (childPid > 0) {
  const one = await new Promise((resolve) => {
    execFile(exe, ["--dump", "processes", "window_ms=500", `pid=${childPid}`], { timeout: 30000, maxBuffer: 4 << 20 },
             (error, stdout, stderr) => resolve({ error, stdout, stderr }));
  });
  let c = null;
  try { c = JSON.parse(one.stdout).processes?.[0]; } catch { /* reported below */ }
  // The raw values, so COLLECTOR_NOTES can record what Windows actually reports.
  console.error(`suspended child thread_states: ${JSON.stringify(c?.thread_states ?? null)}`);
  check(c?.pid === childPid && c?.suspended === true, `suspended child reported as suspended (${c?.suspended})`);
}
const waitStart = Date.now();
let raceTimer;
const how = await Promise.race([helperDone, new Promise((r) => { raceTimer = setTimeout(() => r("timed out"), 10000); })]);
clearTimeout(raceTimer); // a pending timer would keep Node running for its full 10 s
console.error(`suspended-child helper ${how} after ${Date.now() - waitStart} ms`);

// Phase 3: the same spinner found through MCP, the way a model would ask.
const META = {
  "io.modelcontextprotocol/protocolVersion": "2026-07-28",
  "io.modelcontextprotocol/clientCapabilities": {},
  "io.modelcontextprotocol/clientInfo": { name: "spinner-e2e", version: "1" },
};
const mcp = await new Promise((resolve) => {
  // --no-service: test the build under test, never an installed service (D17, FINDINGS 2e).
  const child = spawn(exe, ["--stdio", "--no-service", "--no-log-file"], { stdio: ["pipe", "pipe", "ignore"] });
  const chunks = [];
  // When each reply line arrived, so a slow call shows its length (run 47823825954: the child
  // was killed at 30 s with one reply in, and nothing said how long the next was taking).
  const started = Date.now();
  const arrivals = [];
  const t = setTimeout(() => {
    console.error(`MCP child killed after 30 s with ${arrivals.length} of 4 replies in`);
    child.kill();
  }, 30000);
  child.stdout.on("data", (d) => {
    chunks.push(d);
    for (const byte of d) if (byte === 10) arrivals.push(Date.now() - started);
  });
  child.on("exit", () => {
    clearTimeout(t);
    console.error(`MCP replies arrived after: ${arrivals.join(", ") || "none"} ms`);
    resolve(Buffer.concat(chunks).toString("utf8"));
  });
  child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id: 1, method: "tools/list", params: { _meta: META } }) + "\n");
  child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id: 2, method: "tools/call", params: {
    name: "top_processes", arguments: { sort_by: "core_peg", window_seconds: 3, top_n: 5 }, _meta: META } }) + "\n");
  // The model's next step: explain that row. Opt-in modules: we own the spinner, so the
  // extra rights are ours to ask for.
  child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id: 4, method: "tools/call", params: {
    name: "system_snapshot", arguments: { window_seconds: 2 }, _meta: META } }) + "\n");
  child.stdin.write(JSON.stringify({ jsonrpc: "2.0", id: 3, method: "tools/call", params: {
    name: "process_detail", arguments: { pid: spinner.pid, window_seconds: 3, top_threads: 3,
    include_thread_modules: true }, _meta: META } }) + "\n");
  child.stdin.end();
});
const replies = mcp.split("\n").filter((l) => l.trim() !== "").map((l) => { try { return JSON.parse(l); } catch { return null; } });
check(replies.length > 0 && replies.every((r) => r?.result?.structuredContent?.via_service !== true),
      "no result came from the service (--no-service)");
const schema = replies[0]?.result?.tools?.find((x) => x.name === "top_processes")?.outputSchema;
const sc = replies[1]?.result?.structuredContent;
const rows = sc?.data?.processes ?? [];
const rank = rows.findIndex((x) => x.pid === spinner.pid);
console.error(`top_processes core_peg: spinner at rank ${rank + 1} of ${rows.length}; top: ` +
              rows.map((x) => `${x.name}(${x.hottest_thread_pct})`).join(", "));
check(replies[1]?.result?.isError === false && schema !== undefined, "top_processes answered over MCP");
const problems = schema ? validate(schema, sc) : ["no outputSchema"];
check(problems.length === 0, `top_processes result matches its outputSchema (${problems.slice(0, 3).join("; ")})`);
check(rank >= 0 && rank < 3, `spinner within the top 3 by core_peg (rank ${rank + 1})`);
const row = rows[rank];
check(row?.hottest_thread_pct >= ONE_CORE_MIN && row?.hottest_thread_pct <= ONE_CORE_MAX,
      `spinner hottest_thread_pct ${row?.hottest_thread_pct} within [${ONE_CORE_MIN}, ${ONE_CORE_MAX}]`);
check(Math.abs(row?.cpu_pct_total - expectedTotal) <= expectedTotal * TOTAL_REL,
      `spinner cpu_pct_total ${row?.cpu_pct_total} within +/-${TOTAL_REL * 100}% of ${expectedTotal.toFixed(3)}`);
const detailSchema = replies[0]?.result?.tools?.find((x) => x.name === "process_detail")?.outputSchema;
const dsc = replies.find((r) => r?.id === 3)?.result?.structuredContent;
const hot = dsc?.data?.threads?.[0];
console.error(`process_detail spinner: ${dsc?.data?.image_path}; parents ` +
              (dsc?.data?.parent_chain ?? []).map((p) => p.name).join(" < ") + ` (${dsc?.data?.parent_chain_end}); ` +
              `top thread ${hot?.tid} ${hot?.cpu_pct_of_one_core}% ${hot?.state} start_module ${hot?.start_module}; ` +
              `degraded ${JSON.stringify(dsc?.degraded ?? [])}`);
const dproblems = detailSchema && dsc ? validate(detailSchema, dsc) : ["no outputSchema or result"];
check(replies.find((r) => r?.id === 3)?.result?.isError === false && dproblems.length === 0,
      `process_detail result matches its outputSchema (${dproblems.slice(0, 3).join("; ")})`);
check(/spinner(\.exe)?$/i.test(dsc?.data?.image_path ?? "") && dsc?.data?.parent_chain?.[0]?.pid === process.pid,
      "process_detail: spinner image_path, and its parent is this node process");
check(hot?.cpu_pct_of_one_core >= ONE_CORE_MIN && hot?.cpu_pct_of_one_core <= ONE_CORE_MAX,
      `process_detail: busiest spinner thread ${hot?.cpu_pct_of_one_core} within [${ONE_CORE_MIN}, ${ONE_CORE_MAX}]`);
check(/spinner(\.exe)?$/i.test(hot?.start_module ?? ""), `process_detail: spinning thread started in ${hot?.start_module}`);
// The first call a model makes: does the overview already point at the spinner?
const snapSchema = replies[0]?.result?.tools?.find((x) => x.name === "system_snapshot")?.outputSchema;
const ssc = replies.find((r) => r?.id === 4)?.result?.structuredContent;
const peg = ssc?.data?.top?.core_peg ?? [];
console.error(`system_snapshot: max core ${ssc?.data?.cpu?.max_core_pct}% on ${ssc?.data?.cpu?.max_core_group},` +
              `${ssc?.data?.cpu?.max_core_number}; core_peg top ${peg.map((e) => `${e.name}(${e.hottest_thread_pct})`).join(", ")}`);
const sproblems = snapSchema && ssc ? validate(snapSchema, ssc) : ["no outputSchema or result"];
check(sproblems.length === 0, `system_snapshot result matches its outputSchema (${sproblems.slice(0, 3).join("; ")})`);
check(peg[0]?.pid === spinner.pid && peg[0]?.hottest_thread_pct >= ONE_CORE_MIN, `system_snapshot: spinner first in top.core_peg`);
// max_core_pct is logged, not checked: the scheduler may move the spinning thread between
// logical processors during the window, which spreads its 100% over several of them.
spinner.kill();

console.error(`collector cost: ${out.cost_ms} ms CPU (${out.cost_us} us) for ` +
              `${out.process_count} processes / ${out.thread_count} threads, elevated=${out.elevated}`);

if (failures) {
  // Who else was busy in the same window? (Idle shows how much capacity was left.)
  const idle = out.processes?.find((x) => x.pid === 0);
  console.error(`idle share of the machine: ${idle?.cpu_pct_total}%`);
  console.error("other processes by CPU in the same window:");
  for (const x of (out.processes ?? []).filter((x) => x.pid !== 0 && x.pid !== spinner.pid).slice(0, 8)) {
    console.error(`  ${String(x.cpu_pct_of_one_core).padStart(7)}% of one core  pid ${x.pid}  ${x.name}`);
  }
  console.error(`${failures} failure(s)`);
  process.exit(1);
}
console.error("spinner e2e: passed");
