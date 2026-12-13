// log_kinds.mjs - every log message in the source has a decided kind (DESIGN.md D23).
//
// The diagnostics file (`--diagnostics`) shows a log line only when it is of a kind listed in
// src/setup/diag_logkinds.h. This check keeps that list and the source in step, so a log
// message cannot be added or reworded without deciding what the diagnostics file does with it:
//   - every log_msg(...) format in src/ is a string literal, and is in the list word for word;
//   - every entry of the list is a format still in the source;
//   - no format is listed twice;
//   - the order holds: entries that drop a caller's text or leave the line out come first,
//     entries that begin with a conversion come last (the first match decides at run time).
//
//   node tests/log_kinds.mjs <repository root>
// Exit code 0: in step. 1: not in step (each problem is printed). 2: bad arguments.
import { readFileSync, readdirSync, statSync } from 'node:fs';
import { join, relative } from 'node:path';

const root = process.argv[2];
if (!root) {
  console.error('usage: node tests/log_kinds.mjs <repository root>');
  process.exit(2);
}
const problems = [];

// C source with comments blanked out (strings and character constants are kept as they are).
function withoutComments(text) {
  let out = '';
  let i = 0;
  while (i < text.length) {
    const c = text[i];
    const d = text[i + 1];
    if (c === '"' || c === "'") {
      let j = i + 1;
      while (j < text.length && text[j] !== c) j += text[j] === '\\' ? 2 : 1;
      out += text.slice(i, j + 1);
      i = j + 1;
    } else if (c === '/' && d === '/') {
      while (i < text.length && text[i] !== '\n') i++;
    } else if (c === '/' && d === '*') {
      const end = text.indexOf('*/', i + 2);
      const stop = end < 0 ? text.length : end + 2;
      out += text.slice(i, stop).replace(/[^\n]/g, ' ');
      i = stop;
    } else {
      out += c;
      i++;
    }
  }
  return out;
}

// The top-level arguments of a call whose '(' is at text[open].
function callArguments(text, open) {
  const args = [];
  let depth = 0;
  let cur = '';
  for (let i = open; i < text.length; i++) {
    const c = text[i];
    if (c === '"' || c === "'") {
      let j = i + 1;
      while (j < text.length && text[j] !== c) j += text[j] === '\\' ? 2 : 1;
      cur += text.slice(i, j + 1);
      i = j;
      continue;
    }
    if (c === '(' || c === '[' || c === '{') {
      depth++;
      if (depth > 1) cur += c;
    } else if (c === ')' || c === ']' || c === '}') {
      depth--;
      if (depth === 0) {
        args.push(cur.trim());
        return args;
      }
      cur += c;
    } else if (c === ',' && depth === 1) {
      args.push(cur.trim());
      cur = '';
    } else {
      cur += c;
    }
  }
  return args;
}

// The text of adjacent string literals ("a" "b" -> ab), escapes kept as written; null when the
// expression is anything else.
function literalText(expr) {
  const pieces = expr.match(/"(?:[^"\\]|\\.)*"/g);
  if (!pieces || expr.replace(/"(?:[^"\\]|\\.)*"/g, '').trim() !== '') return null;
  return pieces.map((p) => p.slice(1, -1)).join('');
}

function cFiles(dir) {
  let found = [];
  for (const name of readdirSync(dir)) {
    const path = join(dir, name);
    if (statSync(path).isDirectory()) found = found.concat(cFiles(path));
    else if (name.endsWith('.c')) found.push(path);
  }
  return found;
}

// ---- the formats in the source ------------------------------------------------------------
const inSource = new Map(); // format -> where
for (const file of cFiles(join(root, 'src')).sort()) {
  const where = relative(root, file).replace(/\\/g, '/');
  if (where === 'src/core/log.c') continue; // log_msg's own definition
  const text = withoutComments(readFileSync(file, 'utf8'));
  const call = /\blog_msg\s*\(/g;
  let m;
  while ((m = call.exec(text)) !== null) {
    const line = text.slice(0, m.index).split('\n').length;
    const args = callArguments(text, m.index + m[0].length - 1);
    const format = args.length >= 3 ? literalText(args[2]) : null;
    if (format === null) {
      problems.push(`${where}:${line}: the format of this log_msg is not a string literal, so its kind cannot be decided`);
      continue;
    }
    if (format === '%s') {
      problems.push(`${where}:${line}: a log_msg whose whole format is "%s" has no kind: put the message's fixed beginning in the format`);
      continue;
    }
    if (!inSource.has(format)) inSource.set(format, `${where}:${line}`);
  }
}

// ---- the list -----------------------------------------------------------------------------
const listPath = 'src/setup/diag_logkinds.h';
const list = withoutComments(readFileSync(join(root, listPath), 'utf8'));
const strings = '((?:\\s*"(?:[^"\\\\]|\\\\.)*")+)';
const entry = new RegExp(`\\{\\s*(DIAG_LOG_[A-Z0-9]+)\\s*,${strings}\\s*,${strings}\\s*,${strings}\\s*\\}`, 'g');
const entries = [];
let e;
while ((e = entry.exec(list)) !== null) {
  const [head, drop, rest] = [e[2], e[3], e[4]].map((x) => literalText(x.trim()));
  entries.push({ kind: e[1], head, drop, rest, format: head + drop + rest });
}
if (entries.length === 0) problems.push(`${listPath}: no entries could be read`);

const listed = new Set();
let stage = 0; // 0: drops and left-out lines, 1: plain, 2: begins with a conversion
for (const x of entries) {
  if (!['DIAG_LOG_KEEP', 'DIAG_LOG_LAST2', 'DIAG_LOG_OUT'].includes(x.kind)) problems.push(`${listPath}: unknown kind ${x.kind}`);
  if (listed.has(x.format)) problems.push(`${listPath}: listed twice: "${x.format}"`);
  listed.add(x.format);
  if (!inSource.has(x.format)) problems.push(`${listPath}: no log_msg in src/ has this format any more: "${x.format}"`);
  if (x.kind === 'DIAG_LOG_OUT' && (x.drop !== '' || x.rest !== '')) problems.push(`${listPath}: a left-out entry has only a head: "${x.format}"`);
  const mine = x.kind === 'DIAG_LOG_OUT' || x.drop !== '' ? 0 : x.format.startsWith('%') ? 2 : 1;
  if (mine < stage) problems.push(`${listPath}: out of order (drops and left-out first, formats that begin with % last): "${x.format}"`);
  stage = Math.max(stage, mine);
}
for (const [format, where] of inSource) {
  if (!listed.has(format)) problems.push(`${where}: this log message has no kind in ${listPath}: "${format}"`);
}

if (problems.length > 0) {
  for (const p of problems) console.error(p);
  console.error(`log_kinds: ${problems.length} problem(s). Decide each message's kind in ${listPath} (DESIGN.md D23).`);
  process.exit(1);
}
console.log(`log_kinds: ${inSource.size} log messages in src/, ${entries.length} entries in ${listPath}, in step`);
