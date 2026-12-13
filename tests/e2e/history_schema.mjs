// history_schema.mjs - every `history` result the unit test builds, checked against the
// published outputSchema (docs/schemas/history.output.json).
//
// Usage: node tests/e2e/history_schema.mjs <test_history_tool_dump.exe> <history.output.json>
//
// Why (2026-12-03): seen_samples 0 (a process only the session saw) broke the schema's
// minimum 1; Claude desktop checks results against outputSchema and refused them. The check
// against the schema had been done by hand; this makes it part of ctest.
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, readdirSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { validate } from "./schema_check.mjs";

const [dumpExe, schemaPath] = process.argv.slice(2);
if (!dumpExe || !schemaPath) {
  console.error("usage: node history_schema.mjs <test_history_tool_dump.exe> <history.output.json>");
  process.exit(2);
}
const schema = JSON.parse(readFileSync(schemaPath, "utf8"));
const dir = mkdtempSync(join(tmpdir(), "wp-history-"));
try {
  execFileSync(dumpExe, [], { cwd: dir, stdio: ["ignore", "ignore", "inherit"] });
} catch (e) {
  console.error(`FAIL: ${dumpExe} failed: ${e.message}`);
  process.exit(1);
}
const files = readdirSync(dir).filter((f) => f.endsWith(".json")).sort();
let failures = 0;
if (files.length < 4) {
  console.error(`FAIL: expected at least 4 results, found ${files.length} in ${dir}`);
  failures++;
}
for (const f of files) {
  const problems = validate(schema, JSON.parse(readFileSync(join(dir, f), "utf8")));
  if (problems.length > 0) {
    failures++;
    console.error(`FAIL: ${f}:\n  ${problems.slice(0, 10).join("\n  ")}`);
  } else {
    console.error(`ok:   ${f} matches history.output.json`);
  }
}
process.exit(failures > 0 ? 1 : 0);
