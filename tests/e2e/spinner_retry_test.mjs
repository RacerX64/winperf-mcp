// spinner_retry_test.mjs - the retry rule of spinner_e2e (spinner_retry.mjs), with no process
// started. The point of the test: off the CI, nothing is ever run twice.
//
// Usage: node tests/e2e/spinner_retry_test.mjs
import { IDLE_LINE_PCT, isCi, retryAllowed, readAttempt, runWithRetry } from "./spinner_retry.mjs";

let failures = 0;
function check(cond, what) {
  if (!cond) { failures++; console.error("FAIL: " + what); } else { console.error("ok:   " + what); }
}

const CI = { GITHUB_ACTIONS: "true" };
const failedText = (idle) => `idle share of the machine (first window): ${idle}%\n` +
  "busiest others (first window): TiWorker.exe 43.65%\nFAIL: window_ms_actual 4510 within [2990, 3100]\n1 failure(s)\n";
const passedText = (idle) => `idle share of the machine (first window): ${idle}%\nspinner e2e: passed\n`;

check(isCi(CI) && !isCi({}) && !isCi({ GITHUB_ACTIONS: "false" }) && !isCi({ CI: "true" }),
      "CI means GITHUB_ACTIONS=true and nothing else");
// The rule, case by case.
check(retryAllowed(CI, true, 10) === true, "CI, failed, idle 10%: allowed");
check(retryAllowed({}, true, 0) === false, "not CI, failed, idle 0%: never");
check(retryAllowed({ CI: "true" }, true, 0) === false, "another CI variable alone: never");
check(retryAllowed(CI, true, IDLE_LINE_PCT) === false, "CI, failed, idle exactly on the line: no");
check(retryAllowed(CI, true, 45) === false, "CI, failed, idle 45%: no (the failure stands)");
check(retryAllowed(CI, false, 5) === false, "CI, passed: no");
check(retryAllowed(CI, true, NaN) === false && retryAllowed(CI, true, undefined) === false,
      "CI, failed, no reading: no");
const r = readAttempt(failedText(17.916));
check(r.idlePct === 17.916 && r.failed.length === 1 && /TiWorker/.test(r.busiest), "a run's output is read");
check(Number.isNaN(readAttempt("FAIL: x\n").idlePct), "no reading printed gives no number");

// The whole path, with counted stand-ins for the test, the wait and the record.
async function path(env, texts, calmOk = true) {
  let runs = 0, waits = 0;
  const notes = [];
  const out = await runWithRetry({
    env,
    attempt: async () => { const t = texts[Math.min(runs, texts.length - 1)]; runs++; return { code: /FAIL:/.test(t) ? 1 : 0, text: t }; },
    calm: async () => { waits++; return { ok: calmOk, idlePct: calmOk ? 41 : 3 }; },
    record: (l) => notes.push(l),
    say: () => {},
  });
  return { ...out, runs, waits, notes };
}
let p = await path({}, [failedText(0), passedText(45)]);
check(p.runs === 1 && p.waits === 0 && p.code === 1 && p.notes.length === 0,
      "off CI a starved failure runs once, waits for nothing, records nothing and fails");
p = await path(CI, [failedText(12.5), passedText(44)]);
check(p.runs === 2 && p.waits === 1 && p.code === 0 && p.notes.length === 1 &&
      /12\.5%/.test(p.notes[0]) && /window_ms_actual 4510/.test(p.notes[0]) && /passed/.test(p.notes[0]),
      "on CI a starved failure runs twice; the note names the reading and the failed check");
p = await path(CI, [failedText(12.5), failedText(40)]);
check(p.runs === 2 && p.code === 1 && /failed too/.test(p.notes[0]), "on CI a second failure fails the test");
p = await path(CI, [failedText(48)]);
check(p.runs === 1 && p.waits === 0 && p.code === 1 && p.notes.length === 0,
      "on CI a failure on a machine that was not starved runs once and fails");
p = await path(CI, [failedText(5)], false);
check(p.runs === 1 && p.waits === 1 && p.code === 1 && /stayed starved/.test(p.notes[0]),
      "on CI a machine that stays starved is not retried, and that is recorded");
p = await path(CI, [passedText(8)]);
check(p.runs === 1 && p.code === 0 && p.notes.length === 0, "a pass is never run again, starved or not");

if (failures) { console.error(`${failures} failure(s)`); process.exit(1); }
console.error("spinner retry rule: passed");
