# winperf-mcp Phase 11 summary

Phase 11 (v0.11.0), as of Dec 4, 2026

## At a glance

Phase 11 shipped as v0.11.0 on 2026-12-04: a routing hint for driver questions, and `network_latency`, the first tool that sends traffic. `schema_version` stays 6: the new tool is gated, and `server_info` gains one field.

The scope was tier 2 of ROADMAP Phase 11, latency and loss. Tier 3, throughput, was not designed or built. The ping tool followed a fixed order: measure first, bring the D7 exception and the contract for approval, then build.

The work ran as three pull requests, #53 to #55, then a wrap-up. Every contract and design change went to the owner and the engineering team before it was built. CI was green on every PR before it merged.

## What shipped

| PR | Change |
| --- | --- |
| #53 | The Phase 10 summary, which had been committed to a branch only, reached `main` |
| #54 | Item 0: `recent_events`' description says driver installs show there only as far back as the log reaches, and points to `disk_net_activity`'s `driver.installed_utc` (239 characters); one prompt line |
| #55 | Item 1: `network_latency`, behind `--enable-ping` (DESIGN D21); `--ping-public`; `server_info.active_tests`; `--dump ping`; a lint rule and an import-table test |

## The ping tool

- **What it sends:** ICMP echo, IPv4, 32 bytes, from each interface's own address, so each request leaves through that interface. Targets are the interface's default gateway and, if the owner configured one, one public address.
- **Off unless enabled:** without `--enable-ping` in the client's server configuration, the tool is absent from `tools/list` and refused like an unknown name. `server_info` reports the state either way.
- **Public address:** configured by the owner with `--ping-public`, no default. Names are refused, and so are 0/8, 127/8, and 224/4 and above. TOOLS.md lists Cloudflare, Google and Quad9 as examples with their terms quoted; none of them mentions ICMP.
- **Caps:** 1-5 requests per target, at most 4 interfaces, a 1 s timeout per request, round-robin, and a 10 s deadline for the whole call.
- **Status:** `ok` only when every request was answered; otherwise `partial_loss`, `no_reply`, `no_gateway` or `no_route`. Lost requests are counted by reason.
- **Never an address** in any answer. The only place the configured address shows is the server's own command line, through `process_detail`'s opt-in `include_command_line`. This case is known and accepted.
- **The front-end sends, never the service.** The route table and the service's dispatcher both refuse the tool.
- **The gate is reusable:** a `gate` bit on the tool definition, with one test (`tool_listed`) shared by `tools/list`, `tools/call`, `server_info` and the service.

## What the measurement found

Measured on the owner's PC with `--dump ping`, unelevated, in the front-end only, before any design (COLLECTOR_NOTES 35).

- **Unelevated works,** and Norton showed nothing.
- **Binding works.** pktmon's adapter counters showed each bound request leaving through its own interface. That decided whether per-link testing could be offered at all.
- **Unbound requests can't be attributed.** With the two routes tied, they went through either adapter, with no pattern over three runs, so the tool never sends them.
- **The source lookup sends nothing:** 1 200 `GetBestRoute2` calls left zero counters.
- **Windows waits at least about 500 ms.** A 300 ms timeout still waited 390-510 ms, which shaped the caps.

## The 100 Mbit/s link, continued

FINDINGS 2o: the degraded Ethernet link has no loss and lower, steadier latency than Wi-Fi, both to the gateway (0 vs 1 ms) and to 1.1.1.1 (11 vs 12-14 ms). The 2026-11-29 fault limits its speed, not its latency or loss. Speed is tier 3 and wasn't measured.

## Verification

| Area | Oracle or method | Result |
| --- | --- | --- |
| Round-trip and loss | `ping -S` per interface, between two tool calls | Every minimum and median within 1 ms; 0 % loss everywhere |
| Caps and statuses | Fake ICMP calls and a fake clock | Clamping, round-robin, the deadline (every series sent at least once), 3 of 4 lost reads `partial_loss`, no interface is an answer |
| The flag | `stdio_e2e` with the real exe | Off: absent and "Unknown tool". On: listed and reported. 13 bad command lines exit 2 |
| Size | The real answer | 1 099 characters on the owner's PC; 3 280 worst case |
| Nothing else sends | Lint, import table, pktmon ICMP-only against a baseline | No echo request from any other tool; no DNS, HTTP or socket import |
| Build | MSVC `/W4 /WX /sdl`, three presets | 84 / 84 / 83 passed before each push |

## Client re-checks

Claude desktop answered both re-check questions by the intended route. Antigravity is out of quota until 2026-12-10.

| Item | Question | Outcome |
| --- | --- | --- |
| Item 0 | Did Windows Update change my Ethernet driver? | 2 calls, `disk_net_activity` first; cited the 22 August install date. Phase 10 never called that tool |
| Item 1 | Is the lag my Wi-Fi, my wired connection, or my provider? | 2 calls, `network_latency` first; provider fine, wired link at 100 Mbit/s the likely cause; called it "a single test". One unsupported claim: that the tied routes alone could explain lag that comes and goes |

## Not built, and why

- **Tier 3 (throughput):** needs its own exception, an endpoint whose terms allow automated use, byte caps and a metered-connection check.
- **Unbound pings:** they can't be credited to a link when routes tie.
- **IPv6:** there's no IPv6 default route on the owner's PC, so nothing could be measured or checked.
- **A default public address:** no operator offers ICMP echo as a service, and the project shouldn't pick one for every user.
- **Sub-millisecond times:** they include call overhead and have no oracle.
- **Pings from the service:** the engineering team ruled it out, and the front-end needs no help.
- **Background latency in `history`:** it would send traffic with no call asking for it, and `history` is at 6 029 of 6 100 tokens.
- **Traceroute:** more traffic to more third parties, to answer a question one gateway and one public target already answer.
- **More than 5 requests:** the deadline holds; the description says to repeat the call instead.
- **A DNS capture by process:** it would change the installed system's logging, and the import table already rules DNS out.

## Lessons

- **Measure the claim that decides the feature.** Only adapter counters could show that binding worked, and that unbound didn't.
- **One filter per capture.** Two filters' counts added together couldn't attribute either; an ICMP-only rerun against a baseline could.
- **Ask what the platform floors.** The 500 ms timeout floor changed the caps' arithmetic.
- **No placeholders in commands.** One slipped through and failed; every command after it was written out in full.

## Open items

- **Antigravity checks** of Phases 10 and 11, and the owed iCUE re-ask, after 2026-12-10. Not a release gate.
- **The owner's Claude desktop configuration** keeps `--enable-ping --ping-public 1.1.1.1`. BUILDING.md has the undo.
- **Next phase: not scheduled.** Tier 3 stays in ROADMAP with its decisions open; the optional extensions stay unscheduled.

Detailed records in the repository: STATUS.md (Phase 11 summary and decisions log), CHANGELOG.md (v0.11.0), DESIGN.md (D21), TOOLS.md (section 14), COLLECTOR_NOTES.md (35), FINDINGS.md (2o), CLIENTS.md and BUILDING.md.
