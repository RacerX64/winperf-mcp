// call_tool.mjs - call one tool of winperf-mcp over stdio and print its structuredContent
// (pretty JSON) on stdout. Test-only, for the oracle scripts (docs/ORACLE.md).
//
//   node tests/oracle/call_tool.mjs build\release\winperf-mcp.exe drive_health
//   node tests/oracle/call_tool.mjs build\release\winperf-mcp.exe services_overview filter=all top_n=200
//   node tests/oracle/call_tool.mjs build\release\winperf-mcp.exe --no-service disk_net_activity window_seconds=1
//
// Arguments are key=value pairs (PowerShell 5.1 strips double quotes from JSON passed to a
// program): a value that is a number, true or false is sent as that, anything else as text.
// Exit code 0 on success, 1 on a tool or protocol error (written to stderr).
import { spawn } from "node:child_process";
import { createInterface } from "node:readline";

const argv = process.argv.slice(2);
// Leading options for the server itself (e.g. --no-service, Phase 9) go before the tool name.
const exeArgs = [];
while (argv.length > 1 && argv[1].startsWith("--")) exeArgs.push(argv.splice(1, 1)[0]);
// A test call keeps no log file of its own (the front-end's default log is the user's, and a
// test run should not add to it). "--default-log", for the test of that log, leaves it on.
const keepLog = exeArgs.indexOf("--default-log");
if (keepLog >= 0) exeArgs.splice(keepLog, 1);
else if (!exeArgs.includes("--log-file")) exeArgs.push("--no-log-file");
const [exe, tool, ...pairs] = argv;
if (!exe || !tool) {
  console.error("usage: node call_tool.mjs <winperf-mcp.exe> <tool> [key=value ...]");
  process.exit(1);
}
const args = {};
for (const p of pairs) {
  const i = p.indexOf("=");
  if (i <= 0) { console.error(`not key=value: ${p}`); process.exit(1); }
  const k = p.slice(0, i), v = p.slice(i + 1);
  args[k] = v === "true" ? true : v === "false" ? false : /^-?\d+(\.\d+)?$/.test(v) ? Number(v) : v;
}

const child = spawn(exe, ["--stdio", ...exeArgs], { stdio: ["pipe", "pipe", "ignore"] });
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

try {
  await request("initialize", { protocolVersion: "2025-11-25", capabilities: {}, clientInfo: { name: "oracle", version: "1" } });
  child.stdin.write(JSON.stringify({ jsonrpc: "2.0", method: "notifications/initialized" }) + "\n");
  const r = await request("tools/call", { name: tool, arguments: args });
  if (r.error || r.result?.isError) {
    console.error(JSON.stringify(r.error ?? r.result.content));
    process.exitCode = 1;
  } else {
    console.log(JSON.stringify(r.result.structuredContent, null, 2));
    // Phase 9: the result's size as the model receives it (compact JSON), on stderr.
    console.error(`size: ${JSON.stringify(r.result.structuredContent).length} characters`);
  }
} catch (e) {
  console.error(e.message);
  process.exitCode = 1;
}
child.stdin.end();
