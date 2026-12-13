// spinner_run.mjs - what ctest runs for spinner_e2e (Phase 13, step 0, S5 and S6).
//
// Usage: node tests/e2e/spinner_run.mjs <winperf-mcp.exe> <spinner.exe>
//
// 1. Runs spinner_e2e.mjs and passes on everything it prints.
// 2. Keeps that text in spinner_reading.txt beside the exe, so CI can print the reading
//    without running the test a second time (docs/ORACLE.md "Results").
// 3. On CI only (GITHUB_ACTIONS=true), when the run failed and its own first window showed
//    the machine starved, waits for a calm machine and runs it once more. The rule is in
//    spinner_retry.mjs; on the owner's PC nothing is ever run twice.
// 4. Records a retry in spinner_retries.txt (CI turns each line into a warning on the run)
//    and in the run's summary page.
import { spawn, execFile } from "node:child_process";
import { appendFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { IDLE_LINE_PCT, CALM_WAIT_MS, runWithRetry } from "./spinner_retry.mjs";

const [exe, spinnerExe] = process.argv.slice(2);
if (!exe || !spinnerExe) {
  console.error("usage: node spinner_run.mjs <winperf-mcp.exe> <spinner.exe>");
  process.exit(2);
}
const here = dirname(fileURLToPath(import.meta.url));
const READING = join(dirname(exe), "spinner_reading.txt");
const RETRY_LOG = join(dirname(exe), "spinner_retries.txt");
let reading = "";
let runs = 0;

function say(line) {
  console.error(line);
  reading += line + "\n";
}

// One run of the test. Its stderr is where it reports; both streams are passed through.
function attempt() {
  runs++;
  say(`--- spinner_e2e run ${runs} ---`);
  return new Promise((resolve) => {
    const child = spawn(process.execPath, [join(here, "spinner_e2e.mjs"), exe, spinnerExe],
                        { stdio: ["ignore", "pipe", "pipe"] });
    let text = "";
    for (const stream of [child.stdout, child.stderr]) {
      stream.on("data", (d) => { text += d.toString(); process.stderr.write(d); });
    }
    child.on("close", (code) => { reading += text; resolve({ code: code ?? 1, text }); });
  });
}

// The idle share of the machine over one 3 s window, or NaN if it could not be read.
function idleNow() {
  return new Promise((resolve) => {
    execFile(exe, ["--dump", "processes", "window_ms=3000"], { timeout: 30000, maxBuffer: 16 << 20 },
             (error, stdout) => {
               try {
                 resolve(Number(JSON.parse(stdout).processes.find((x) => x.pid === 0).cpu_pct_total));
               } catch {
                 resolve(NaN);
               }
             });
  });
}

// Waits until one window shows the machine calm again, for CALM_WAIT_MS at most.
async function calm() {
  const until = Date.now() + CALM_WAIT_MS;
  let idlePct = NaN;
  while (Date.now() < until) {
    idlePct = await idleNow();
    say(`waiting for a calm machine: idle ${idlePct}% (line ${IDLE_LINE_PCT}%)`);
    if (idlePct >= IDLE_LINE_PCT) return { ok: true, idlePct };
    await new Promise((r) => setTimeout(r, 5000));
  }
  return { ok: false, idlePct };
}

function record(line) {
  say("warning: " + line);
  try {
    appendFileSync(RETRY_LOG, line + "\n");
  } catch (e) {
    say(`warning: could not record the retry in ${RETRY_LOG}: ${e.message}`);
  }
  // The run's summary page on GitHub, so the retry is seen without opening a log.
  const summary = process.env.GITHUB_STEP_SUMMARY;
  if (summary) {
    try {
      appendFileSync(summary, `### spinner_e2e retried\n\n${line}\n\n`);
    } catch (e) {
      say(`warning: could not write the run summary: ${e.message}`);
    }
  }
}

const result = await runWithRetry({ env: process.env, attempt, calm, record, say });
say(`spinner_e2e: ${result.code === 0 ? "passed" : "failed"} after ${result.attempts} run(s)`);
try {
  writeFileSync(READING, reading);
} catch (e) {
  console.error(`warning: could not write ${READING}: ${e.message}`);
}
process.exit(result.code);
