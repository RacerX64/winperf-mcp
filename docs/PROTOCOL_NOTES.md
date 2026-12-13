# Protocol notes

The exact MCP wire shapes this server implements. Written from the published spec on
2026-11-26; nothing here is from memory. If something is not covered, read the spec and
add it here before writing code for it.

Sources (read in full for this file):

- 2025-11-25: `basic/lifecycle`, `basic/transports` (stdio section), `basic/utilities/ping`, `server/tools`
- 2026-07-28: `basic/index`, `basic/versioning`, `basic/transports/stdio`, `server/discover`,
  `server/tools`, `server/utilities/caching`, `changelog`, `schema` (error types, `_meta` objects)
- Added 2026-11-27 (Phase 3, §9 and §10): 2025-11-25 `basic/lifecycle` (Timeouts),
  `basic/utilities/progress`, `basic/utilities/cancellation`, `server/prompts`; 2026-07-28
  `basic/patterns/progress`, `basic/patterns/cancellation`, `basic/transports/stdio`
  (again), `basic/index` (`_meta` reserved keys), `server/prompts`.

All under `https://modelcontextprotocol.io/specification/<version>/...`.

## 1. Eras

The 2026-07-28 spec defines three terms we use throughout the code:

| Term | Meaning |
|---|---|
| **legacy** | Versions that open with an `initialize` handshake (`2025-11-25` and earlier). |
| **modern** | Versions that put version + capabilities in every request's `_meta` (`2026-07-28`+). |
| **dual-era** | Supports both. **This server is dual-era** (DESIGN.md §6). |

How a dual-era server decides, per incoming message (versioning page, "A dual-era server
selects its behavior from how the client opens"):

1. The request has `params._meta["io.modelcontextprotocol/protocolVersion"]` → serve it
   statelessly as modern.
2. The request is `initialize` → legacy semantics for the rest of this stdio process.
3. The spec allows serving both eras on the same process. We do: rule 1 is checked first,
   on every message, even after a legacy `initialize`.

## 2. stdio framing (identical in both eras)

- One JSON-RPC message per line, UTF-8, delimited by `\n`. Messages **MUST NOT** contain
  embedded newlines. (We accept and strip a trailing `\r` on input, since Windows tools may
  send CRLF; we always write bare `\n`.)
- The server **MUST NOT** write anything to stdout that is not a valid MCP message.
  Logging goes to stderr (UTF-8), which the client **MAY** ignore and **SHOULD NOT** treat
  as errors.
- Shutdown: the client closes our stdin. Servers **SHOULD** exit promptly on EOF.
  On Windows the client may then use `TerminateProcess` or a Job Object.
- 2026-07-28: the server **MUST NOT** write JSON-RPC *requests* to stdout. (We never do,
  in either era: a tools-only server has no reason to.)
- JSON-RPC batches (a top-level array) are not part of either revision's message rules
  ("Each message is a single JSON-RPC request, notification, or response"). We reject an
  array with `-32600 Invalid Request`, `id: null`.

Our own rules (not from the spec, DESIGN.md §7):

- A line longer than **1 MiB** (1 048 576 bytes, excluding the `\n`) is discarded up to
  the next `\n` and answered with `-32600`, `id: null`. The server keeps running.
- Blank lines (only spaces, tabs, CR) are skipped without a reply.
- A final line with no `\n` before EOF is handled like any other line: complete JSON is
  answered normally, a truncated message gets `-32700`, `id: null`. Then we exit.
- Each reply is written with a single write call, so a line is never split by our own
  output code.

## 3. JSON-RPC base rules

From 2026-07-28 `basic/index` (consistent with 2025-11-25):

- Request: `{"jsonrpc":"2.0","id":<string|integer>,"method":"...","params":{...}?}`.
  `id` **MUST NOT** be `null`. `params`, when present, is an object.
- Notification: same without `id`. The receiver **MUST NOT** respond — even with an error.
- Result response: `{"jsonrpc":"2.0","id":<same>,"result":{...}}`.
- Error response: `{"jsonrpc":"2.0","id":<same or null>,"error":{"code":int,"message":str,"data"?:any}}`.
  `id` is `null` only when it could not be read from a malformed request.
- We echo `id` back exactly as received (string stays string, integer stays integer).

Error codes we emit:

| Code | When |
|---|---|
| `-32700` Parse error | Line is not valid JSON. `id: null`. |
| `-32600` Invalid Request | Valid JSON but not a request object (array, missing/invalid `jsonrpc`, `id` null/float/bool/object, `method` missing or not a string). Oversized line. |
| `-32601` Method not found | Unknown method. |
| `-32602` Invalid params | Bad params; unknown tool; modern request missing a required `_meta` field. |
| `-32603` Internal error | Our bug or an out-of-memory arena. |
| `-32022` UnsupportedProtocolVersion | Modern request names a version we don't serve. |

2026-07-28 partitions `-32000..-32099`: `-32000..-32019` legacy/implementation-defined
(new implementations **SHOULD NOT** use them); `-32020..-32099` reserved for the spec and
**MUST** only be used with their defined meaning. So we define **no** codes of our own in
that range. `-32020` HeaderMismatch is HTTP-only; `-32021` MissingRequiredClientCapability
will never apply because no tool needs a client capability.

## 4. Legacy era (2025-11-25 handshake)

### 4.1 `initialize`

Request (client → server):

```json
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{
  "protocolVersion":"2025-11-25",
  "capabilities":{},
  "clientInfo":{"name":"ExampleClient","version":"1.0.0"}}}
```

Response — exact shape we send:

```json
{"jsonrpc":"2.0","id":1,"result":{
  "protocolVersion":"2025-11-25",
  "capabilities":{"tools":{}},
  "serverInfo":{"name":"winperf-mcp","title":"Windows Performance Diagnostics","version":"0.3.0"},
  "instructions":"Read-only Windows performance diagnostics. Start with system_snapshot."}}
```

Version negotiation: if we support the requested version we **MUST** answer with the same
version; otherwise we answer with the latest version we support and the client decides
(it **SHOULD** disconnect if it can't use it). We support for the legacy handshake:
`2025-11-25`, `2025-06-18`, `2025-03-26`. Anything else → reply `2025-11-25`.
(Rationale: for a tools-only server with text + `structuredContent` results these three
differ in nothing we emit; `structuredContent`/`outputSchema` are ignored by older
clients. `2024-11-05` is not echoed back.)

`capabilities.tools` is `{}`: we don't set `listChanged` because our tool list is fixed
for the process lifetime. No `logging` capability (deprecated in 2026-07-28; we log to stderr).

A second `initialize` on the same process: answered again the same way (harmless, and
some clients reconnect by re-sending it).

### 4.2 `notifications/initialized`

```json
{"jsonrpc":"2.0","method":"notifications/initialized"}
```

Notification → no response. Sets "legacy ready".

### 4.3 Ordering

The spec says clients **SHOULD NOT** send requests other than `ping` before the
`initialize` response. It does not tell servers what to do if they do. Our rule: a
`tools/list` or `tools/call` with no modern `_meta` and before any `initialize` is
rejected with `-32602` "missing _meta io.modelcontextprotocol/protocolVersion (or send
initialize first)". This also satisfies the 2026-07-28 rule (§5.1) for that case.
After `initialize` (whether or not `initialized` has arrived) we serve legacy requests.

### 4.4 `ping` (legacy only)

```json
{"jsonrpc":"2.0","id":"123","method":"ping"}
→ {"jsonrpc":"2.0","id":"123","result":{}}
```

Removed in 2026-07-28. We answer it whenever it arrives without modern `_meta`; a `ping`
with modern `_meta` gets `-32601`.

### 4.5 Legacy results

Legacy results have **no** `resultType`, `ttlMs` or `cacheScope`. (Adding them would
probably be ignored, but we emit exactly what the negotiated revision defines.)

## 5. Modern era (2026-07-28, stateless)

### 5.1 Per-request `_meta` (every request)

```json
"params": { ...,
  "_meta": {
    "io.modelcontextprotocol/protocolVersion": "2026-07-28",
    "io.modelcontextprotocol/clientCapabilities": {},
    "io.modelcontextprotocol/clientInfo": {"name":"ExampleClient","version":"1.0.0"}
  } }
```

| Key | Required | Our check |
|---|---|---|
| `io.modelcontextprotocol/protocolVersion` | yes | string (else `-32602`); must be `2026-07-28` else `-32022` — checked **first** |
| `io.modelcontextprotocol/clientCapabilities` | yes | must be an object, else `-32602` |
| `io.modelcontextprotocol/clientInfo` | no | logged to stderr (truncated); never affects behaviour |
| `io.modelcontextprotocol/logLevel` | no (deprecated) | ignored; we never send `notifications/message` |

"A request missing any required field is malformed; the server **MUST** reject it with
`-32602`."

Order of checks (our rule): the version is checked before `clientCapabilities`, so a
version we do not serve always gets `-32022`, even when the client's other `_meta` fields
follow some other revision. A dual-era client relies on recognising `-32022` to fall back
(§5.3); a `-32602` there would hide the real problem. Only a request in a version we serve
is then held to that version's required fields. Servers **MUST NOT** carry version/capabilities from earlier requests.

Unsupported version (exact shape):

```json
{"jsonrpc":"2.0","id":1,"error":{"code":-32022,"message":"Unsupported protocol version",
  "data":{"supported":["2026-07-28"],"requested":"1900-01-01"}}}
```

`supported` lists only modern versions, because legacy versions are not reachable through
per-request `_meta`, only through `initialize`. (Interpretation: the spec's example lists
`["2026-07-28","2025-11-25"]` but does not say whether a dual-era server should; listing a
legacy version could invite a client to put `2025-11-25` in `_meta`, which no legacy
revision defines. Revisit if a client misbehaves.)

### 5.2 Results

Every result **MUST** include `"resultType":"complete"` (we never use `input_required`).
Servers **SHOULD** include `_meta["io.modelcontextprotocol/serverInfo"]` in every result;
we do.

### 5.3 `server/discover` (servers **MUST** implement)

Request:

```json
{"jsonrpc":"2.0","id":"discover-1","method":"server/discover","params":{"_meta":{
  "io.modelcontextprotocol/protocolVersion":"2026-07-28",
  "io.modelcontextprotocol/clientCapabilities":{}}}}
```

Response — exact shape we send:

```json
{"jsonrpc":"2.0","id":"discover-1","result":{
  "resultType":"complete",
  "supportedVersions":["2026-07-28"],
  "capabilities":{"tools":{}},
  "_meta":{"io.modelcontextprotocol/serverInfo":{"name":"winperf-mcp","title":"Windows Performance Diagnostics","version":"0.3.0"}},
  "instructions":"Read-only Windows performance diagnostics. Start with system_snapshot.",
  "ttlMs":3600000,
  "cacheScope":"public"}}
```

Dual-era clients on stdio probe with `server/discover` first: a `DiscoverResult` or a
recognised modern error (`-32022`) means "modern"; anything else means "legacy, fall back
to `initialize`". So a `server/discover` **with** valid `_meta` must always get a
`DiscoverResult` or `-32022`, never a different error.

A `server/discover` with no `_meta` → `-32602` (malformed per §5.1).

### 5.4 Caching fields

`server/discover` and `tools/list` results **MUST** carry `ttlMs` (integer ≥ 0) and
`cacheScope` (`"public"` | `"private"`). Our tool list is identical for everyone and fixed
for the process lifetime: `ttlMs: 3600000`, `cacheScope: "public"` on both.

### 5.5 Removed in 2026-07-28 (we answer `-32601` when they carry modern `_meta`)

`initialize` + `notifications/initialized` (as a modern request), `ping`,
`logging/setLevel`, `notifications/roots/list_changed`. `subscriptions/listen` exists but
we don't implement it (no `listChanged`), so it is also `-32601`.

## 6. Tools (both eras)

### 6.1 `tools/list`

Request params: optional `cursor` (string). We return everything in one page, so any
`cursor` value is invalid → `-32602` "invalid cursor". No `nextCursor` in the result.

Legacy result:

```json
{"tools":[ <Tool>, ... ]}
```

Modern result:

```json
{"resultType":"complete","tools":[ <Tool>, ... ],"ttlMs":3600000,"cacheScope":"public",
 "_meta":{"io.modelcontextprotocol/serverInfo":{...}}}
```

Order is deterministic (registry order) — a **SHOULD** in 2026-07-28.

Tool object fields we use: `name` (1–128 chars, `[A-Za-z0-9_.-]`), `title`, `description`,
`inputSchema` (JSON Schema 2020-12, no `$schema` key → defaults to 2020-12; **MUST** be an
object, not `null`), `outputSchema` (optional), `annotations` (optional hints; clients treat
them as untrusted). No-parameter tools use the recommended
`{"type":"object","additionalProperties":false}`.

Annotations we set on every tool (both eras define `ToolAnnotations` hints):
`{"readOnlyHint":true,"destructiveHint":false,"idempotentHint":true,"openWorldHint":false}`.
Confirmed against the 2026-07-28 schema `ToolAnnotations` interface: `title?`,
`readOnlyHint?` (default false), `destructiveHint?` (default true), `idempotentHint?`
(default false), `openWorldHint?` (default true); the last three are meaningful only when
`readOnlyHint` is false, but setting them explicitly is harmless and clearer.

### 6.2 `tools/call`

```json
{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"server_info","arguments":{}}}
```

`arguments` may be absent; treat as `{}`. If present and not an object → `-32602`.

Result (legacy shape; modern adds `"resultType":"complete"` and `_meta.serverInfo`):

```json
{"content":[{"type":"text","text":"<the same JSON as structuredContent, serialised>"}],
 "structuredContent":{ ... },
 "isError":false}
```

"A tool that returns structured content **SHOULD** also return the serialized JSON in a
TextContent block" — we always do both.

### 6.3 Two kinds of error

| Problem | How it's reported |
|---|---|
| Unknown tool name, `name` missing/not a string, `arguments` not an object | JSON-RPC error `-32602`, e.g. `"Unknown tool: foo"` |
| Bad argument *value*, PID gone, collector failed | Normal result with `"isError":true` and a text explanation, so the model can self-correct |

## 7. Message-routing table (what `src/mcp/server.c` implements)

`handle_parsed()` validates the envelope and `route()` applies this table; the handlers
are in `src/mcp/handlers.c`. Method names are compared by length and bytes, never with
`strcmp`: a JSON string may contain `\u0000`, and `"tools/list\u0000x"` must be
`-32601`, not `tools/list` (enforced by `tests/lint.cmake`).

| Incoming | Has modern `_meta`? | Legacy initialised? | Action |
|---|---|---|---|
| `initialize` request | no | any | legacy init (§4.1) |
| `initialize` request | yes | any | `-32601` |
| `notifications/initialized` | — | any | mark ready, no reply |
| any other notification | — | any | ignore, no reply |
| `ping` | no | any | `{}` |
| `ping` | yes | any | `-32601` |
| `server/discover` | yes | any | §5.3 (or `-32022`) |
| `server/discover` | no | any | `-32602` |
| `tools/list`, `tools/call` | yes | any | modern (§5, §6) |
| `tools/list`, `tools/call` | no | yes | legacy (§4, §6) |
| `tools/list`, `tools/call` | no | no | `-32602` (§4.3) |
| `prompts/list`, `prompts/get` (Phase 5) | as for tools | as for tools | §10, same gating as the tool methods |
| anything else | — | — | `-32601` |

"Has modern `_meta`" means `params._meta` is an object containing the key
`io.modelcontextprotocol/protocolVersion`. If that key is present, the other required key
is then validated and failures are `-32602`/`-32022` as above.

## 8. Open points

- Whether `supportedVersions` should include legacy versions (§5.1).
- Observed so far: MCP Inspector CLI 2.13.0 → legacy `initialize` with `2025-11-25`
  (no `server/discover` probe), 2026-11-26.
- VS Code 1.148 agent host (`vscode-agent-host`) → modern: `server/discover`, `tools/list`,
  `tools/call`, all with 2026-07-28 `_meta`, 2026-11-26.
- Which revision each other target client actually sends today — recorded in Phase 3 in
  `docs/CLIENTS.md` from real stderr logs (we log `clientInfo` and the era per request).

## 9. Timeouts, progress and cancellation (read 2026-11-27)

Both eras say the same thing about timeouts; the 2026-07-28 text moved from `lifecycle`
to `basic/patterns/cancellation`.

### 9.1 Timeouts (a client-side rule)

- Implementations **SHOULD** set a timeout on every request they send. When it expires the
  sender **SHOULD** cancel (stdio: send `notifications/cancelled`) and stop waiting.
- SDKs **SHOULD** allow per-request timeouts.
- An implementation **MAY** reset its timeout clock when a progress notification for the
  request arrives, but **SHOULD** always enforce a maximum timeout regardless of progress.
- Neither revision gives a number. The common default in practice is the TypeScript SDK's
  60 000 ms (`DEFAULT_REQUEST_TIMEOUT_MSEC`); whether progress resets it depends on the SDK
  version and the client's options. What each client actually does is recorded in
  `docs/CLIENTS.md`, from observation, not from this file.
- 2026-07-28: a timeout raised inside an SDK is a local error with no assigned code; it is
  never something a server sends. (We never emit `-32001`.)

### 9.2 Progress (server → client, optional)

The client opts in by putting `progressToken` (string or integer, unique among its active
requests) in the request's `params._meta`. The key is the bare `progressToken` in both
eras; it is a reserved `_meta` key in 2026-07-28, not `io.modelcontextprotocol/...`.

```json
{"jsonrpc":"2.0","method":"notifications/progress",
 "params":{"progressToken":"abc123","progress":50,"total":100,"message":"Sampling..."}}
```

- The server **MAY** send none at all, at any frequency, and **MAY** omit `total`.
- `progress` **MUST** increase with every notification; `progress`/`total` **MAY** be
  floating point; `message` **SHOULD** be human-readable.
- Notifications **MUST** only reference the token of an active, in-progress request and
  **MUST** stop after completion (so never after the response line).
- 2026-07-28 stdio lists `notifications/progress` among the messages a server writes for
  an in-flight request; the rule "the server **MUST NOT** write requests" is unaffected,
  since this is a notification.
- Both parties **SHOULD** rate-limit.
- Today the server sends no progress (we never read `progressToken`). See the Phase 3
  design note for why that stays so in Phase 3.

### 9.3 Cancellation (client → server)

```json
{"jsonrpc":"2.0","method":"notifications/cancelled",
 "params":{"requestId":"123","reason":"User requested cancellation"}}
```

| Rule | 2025-11-25 | 2026-07-28 |
|---|---|---|
| Who may send | either side | the client; a server sends it **only** to end a `subscriptions/listen` stream (**MUST NOT** otherwise) |
| On stdio | the notification | the client **MUST** send the notification (no stream to close) |
| Receiver **SHOULD** | stop processing, free resources, not send a response | same |
| Receiver **MAY** ignore it when | the request is unknown, already completed, or cannot be cancelled | same |
| stdio transport page | — | servers **SHOULD** stop "as soon as practical" and **MUST NOT** send any further messages for it |
| Late responses | sender **SHOULD** ignore a response arriving after it cancelled | same |
| Races | both sides **MUST** handle a cancellation arriving after the response | same |
| Invalid notifications (unknown id, completed, malformed) | **SHOULD** be ignored | same |
| `initialize` | **MUST NOT** be cancelled | (no `initialize` in this era) |

How this server meets that, today and in Phase 3: it is single-threaded and does not read
stdin during a sampling window (DESIGN.md §7). A cancellation sent during a window is
therefore read only after the response has been written: by then the request is
"already completed", which both revisions allow us to ignore, and the client is told to
ignore the late response. The 2026-07-28 "**MUST NOT** send further messages" applies
from the moment a server has the cancellation; we never have it before replying.

## 10. Prompts (both eras; read 2026-11-27, implemented in Phase 5)

Implemented in `src/mcp/prompts.c` (one fixed prompt, `diagnose_slow_pc`; TOOLS.md):
`capabilities.prompts: {}` in both eras; the list is cacheable (`ttlMs`, `cacheScope`),
`prompts/get` is not (its text depends on the symptom); every error is `-32602`.

- User-controlled: prompts are meant to be picked by the user (typically as slash
  commands), not chosen by the model. Content is the server's.
- Capability: `"prompts": {"listChanged": <bool>}`, in the legacy `initialize` result or
  the modern `DiscoverResult`. A fixed list means we would send `"prompts": {}`.
- `prompts/list` (optional `cursor`, paginated). Legacy result `{"prompts":[...],
  "nextCursor"?}`; modern adds `resultType`, `ttlMs`, `cacheScope` (the spec example shows
  `ttlMs: 600000`, `cacheScope: "public"`). In 2026-07-28 the list **MUST NOT** vary per
  connection or as a side effect of other requests.
- `Prompt`: `name` (required), `title?`, `description?`, `icons?`,
  `arguments?: [{name, description?, required?}]`.
- `prompts/get` `{"name": ..., "arguments": {<string values>}}` → `{"description"?,
  "messages":[{"role":"user"|"assistant","content":{...}}]}`; modern adds `resultType`.
  Content types: `text`, `image`, `audio`, `resource`; 2026-07-28 also lists
  `resource_link`. A modern server **MAY** answer `prompts/get` with an
  `InputRequiredResult` (multi round-trip); we would not.
- Errors: unknown prompt name and missing required arguments → `-32602`; internal → `-32603`.
- Security: implementations **MUST** validate all prompt inputs and outputs to prevent
  injection.
- List-changed: legacy sends `notifications/prompts/list_changed`; modern only on a
  `subscriptions/listen` stream. Not needed for a fixed list.
