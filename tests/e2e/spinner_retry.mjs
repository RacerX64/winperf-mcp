// spinner_retry.mjs - when spinner_e2e may be run a second time (Phase 13, step 0, S6;
// docs/ORACLE.md "A starved CI runner").
//
// Six CI failures of spinner_e2e in about 306 jobs were a 2-processor runner whose second
// processor was taken by Windows servicing or an antivirus update. So, on CI only, a failed
// run whose own first window showed the machine starved is run once more after the machine
// has calmed down. Everywhere else, and whenever the reading does not show starvation, a
// failure is a failure: the owner's three-preset build is the gate and it never retries.
//
// Kept apart from the runner so the rule can be tested with no process started
// (spinner_retry_test.mjs).

// Under this idle share of the whole machine, in the test's first window, the machine counts
// as starved. The five failures with a reading had 0 to 24.2 %; a 2-processor runner with
// only the spinner has about 37 to 50 %. Reviewed after about 30 CI readings (owner, 2026-12-07).
export const IDLE_LINE_PCT = 30;
// The wait for a calm machine before the second run.
export const CALM_WAIT_MS = 120000;

// GitHub Actions sets GITHUB_ACTIONS=true in every step of every job.
export function isCi(env) {
  return env.GITHUB_ACTIONS === "true";
}

// The only place the decision is made. A retry needs all three: CI, a failed first run, and a
// first-window reading under the line. A missing or unreadable reading never allows one.
export function retryAllowed(env, failed, idlePct) {
  return isCi(env) && failed === true && typeof idlePct === "number" &&
         Number.isFinite(idlePct) && idlePct < IDLE_LINE_PCT;
}

// What one run printed: its first-window idle share, the busiest other processes then, and
// the checks that failed.
export function readAttempt(text) {
  const idle = /^idle share of the machine \(first window\): ([0-9.]+)%/m.exec(text);
  const busy = /^busiest others \(first window\): (.*)$/m.exec(text);
  const failed = [...text.matchAll(/^FAIL: (.*)$/gm)].map((m) => m[1].trim());
  return { idlePct: idle ? Number(idle[1]) : NaN, busiest: busy ? busy[1].trim() : "", failed };
}

// Runs the test, and once more when retryAllowed says so. `attempt()` runs it and resolves to
// { code, text }; `calm()` waits for a calm machine and resolves to { ok, idlePct };
// `record(line)` notes a retry where a person will see it. Resolves to { code, attempts }.
export async function runWithRetry({ env, attempt, calm, record, say }) {
  const first = await attempt();
  const a = readAttempt(first.text);
  const failed = first.code !== 0;
  say(`retry rule: ci=${isCi(env)}, failed=${failed}, first-window idle ${a.idlePct}% ` +
      `(line ${IDLE_LINE_PCT}%)`);
  if (!retryAllowed(env, failed, a.idlePct)) {
    if (failed) say(isCi(env) ? "no retry: the machine was not starved" : "no retry: not a CI run");
    return { code: first.code, attempts: 1 };
  }
  const what = `first run failed with the machine starved: idle ${a.idlePct}% of the machine ` +
               `(line ${IDLE_LINE_PCT}%), busiest others: ${a.busiest || "none"}; ` +
               `failed checks: ${a.failed.slice(0, 4).join(" | ") || "none printed"}` +
               (a.failed.length > 4 ? ` (+${a.failed.length - 4} more)` : "");
  const c = await calm();
  if (!c.ok) {
    record(`spinner_e2e not retried: ${what}; the machine stayed starved for ` +
           `${CALM_WAIT_MS / 1000} s (last idle ${c.idlePct}%)`);
    return { code: first.code, attempts: 1 };
  }
  const second = await attempt();
  record(`spinner_e2e whole-test retry: ${what}; second run ` +
         (second.code === 0 ? "passed" : "failed too") +
         ` (idle ${readAttempt(second.text).idlePct}%)`);
  return { code: second.code, attempts: 2 };
}
