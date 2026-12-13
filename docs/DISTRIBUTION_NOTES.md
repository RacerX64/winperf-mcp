# Getting a local Windows MCP server to other people: distribution report

Dec 5, 2026 · @RacerX64

## Summary

A compiled, local-only Windows server reaches people most easily as a GitHub release, with a `.mcpb` bundle added for one-click install in Claude Desktop. MCP (Model Context Protocol) is the standard that lets an AI assistant call outside tools, and a local server is one that runs on the user's own PC.

- **Distribution.** Claude Desktop is the only client with a no-typing install for a file you send someone. VS Code, Antigravity, Cursor and ChatGPT desktop all need a command or config snippet.
- **The directory.** Anthropic's directory no longer takes `.mcpb` files. Local servers enter it inside plugins, whose automated checks hold compiled executables for human review, and whose local servers do not run in ordinary Claude chat.
- **The service.** Projects with an administrator component install it separately, with its own installer or command, and explain it in a Requirements or Security section. None ships it inside a bundle.
- **Signing.** An unsigned exe triggers a SmartScreen warning and may trip antivirus. Signing costs from nothing (open-source programmes) to about $10 a month or $130 and up a year, and no longer removes the warning on day one.
- **Ten testers.** One release, two files, an honest README. Signing and wider listings can wait for feedback.

## 1. How local MCP servers are distributed today

Five routes exist, and they differ mainly in how the AI app learns which program to start. A local MCP server is a program the AI app launches on your PC and talks to over "stdio" (standard input and output: the app writes requests to the program and reads its replies, with no network involved). Each route below is a way of getting the program onto the PC and telling the app the command to run.

| Route | What the user does | What the developer does | Clients that support it |
| --- | --- | --- | --- |
| MCP Bundle (.mcpb) | Double-clicks the file, or drags it into Claude Desktop, reviews the details and clicks Install. No config editing. | Writes a `manifest.json` describing the server, runs `mcpb pack`, and attaches the file to a release. | Claude Desktop on macOS and Windows. Sources disagree on Claude Code. Windows 11's preview agent registry has limited, test-only support. |
| Official MCP Registry | Nothing directly. They find the server in a marketplace that copies from the Registry. | Writes a `server.json`, proves ownership with a GitHub login, publishes with the `mcp-publisher` tool. | None directly. It feeds downstream catalogues. |
| Package managers (npx, uvx, Docker, winget) | Installs Node, uv, Docker or uses winget, then pastes a config snippet into the client. | Publishes to npm, PyPI, a container registry or the winget repository. | Any client that accepts a command. |
| Claude plugin | Installs from Customize > Plugins, or `/plugin` in Claude Code. | Keeps a plugin folder in a public GitHub repository. Optional directory submission. | Claude Code, and Cowork tasks running on the user's computer. Not ordinary Claude chat. |
| Plain GitHub release | Downloads a zip, unzips it, pastes a config snippet into the client. | Uploads the files. | Any client that accepts a command. |

### MCP Bundles (.mcpb)

A bundle is a zip file holding the server and a manifest, which Claude Desktop installs the way a browser installs an extension ([Anthropic docs](https://claude.com/docs/connectors/building/mcpb)). The format used to be called Desktop Extensions (.dxt).

- The manifest supports four server types: `node`, `python`, `binary` and `uv`. The `binary` type is the one for a compiled exe, and a `compatibility.platforms` field can limit it to `win32` ([manifest spec](https://github.com/modelcontextprotocol/mcpb/blob/main/MANIFEST.md)).
- Installation is per user. The install screen shows the extension's details and any settings it asks for.
- Privately shared bundles do not update themselves. The user installs the newer file by hand ([Claude help centre, 23 Oct 2026](https://support.claude.com/en/articles/10949351-getting-started-with-local-mcp-servers-on-claude-desktop)).
- The packing tool needs Node.js on the developer's machine only, not on the user's.
- Anthropic's directory stopped accepting bundles. Listings for desktop extensions are deprecated, and local servers now enter the directory inside a plugin.
- Windows 11 is also building its own on-device registry of MCP servers, in preview for Insider builds. It expects servers to be packaged as MSIX with a signed identity, and bundles registered there do not run in its contained agent session by default ([Microsoft docs, late 2025](https://learn.microsoft.com/en-us/windows/ai/mcp/servers/mcp-mcpb)). It does not affect the five clients in this report today, but it is a reason signing may matter more later.

### The official MCP Registry

The Registry is a public catalogue of metadata, still labelled preview, and it holds no code ([Registry docs](https://modelcontextprotocol.io/registry/about)). Its docs say it is meant for marketplaces to copy from, not for AI apps to read directly.

- Names are tied to a verified GitHub account or domain, for example `io.github.yourname/yourserver`.
- It accepts npm, PyPI, NuGet, Cargo, Docker/OCI and MCPB package types ([package types](https://modelcontextprotocol.io/registry/package-types)).
- For a compiled server, the fitting type is MCPB: the entry points at a `.mcpb` file on a GitHub or GitLab release and must include its SHA-256 checksum (a fingerprint that proves the file is unchanged).
- The Registry does no security scanning itself. It leaves that to package hosts and marketplaces.

### Package managers

- **npx and uvx** are launchers that download and run a package from npm (JavaScript) or PyPI (Python). They suit servers written in those languages. Some compiled projects publish a thin npm or PyPI wrapper that downloads their binary.
- **Docker** runs the server in a container, an isolated mini-system. A container is walled off from the host PC, so in my judgement it does not suit a tool whose job is to read the host.
- **winget** is Windows' built-in package manager. Compiled MCP servers do ship this way, for example [GoReleaser's MCP server](https://winget.tech/app/mcp) and a [GitLab MCP server](https://winstall.app/apps/jmrplens.gitlab-mcp-server). The developer submits a manifest to Microsoft's community repository, where it is validated and scanned ([Microsoft docs](https://learn.microsoft.com/windows/package-manager/package/repository)). winget only installs the program. The user still has to add it to their AI client.

### Claude plugins

A plugin is a folder of skills, commands and MCP server references kept in a GitHub repository. Where its local servers run is the catch: they load in Claude Code and in Cowork tasks on the user's computer, and are ignored in ordinary chat ([platform support table](https://claude.com/docs/plugins/platform-support)). Section 6 covers the directory review.

### Plain GitHub releases

This is the baseline every compiled project in section 2 uses. It works with every client, and its cost is that each user edits a config file and needs the exact path to the exe.

## 2. Local MCP servers that ship as compiled programs

Compiled servers almost all ship from GitHub releases, and most add one convenience layer on top: a bundle, an install script or an installer. None of the five below updates itself silently.

| Project | Written in | Install | Update | Uninstall |
| --- | --- | --- | --- | --- |
| [codebase-memory-mcp](https://github.com/DeusData/codebase-memory-mcp) | C | PowerShell or shell script, or a manual zip download. Its own `install` command then finds the AI clients on the PC and writes their config. Also wrapped for npm, PyPI and Scoop. | The `update` command prints the install command to run again. The program never checks for new versions. | An `uninstall` command removes its config entries and the binary, and keeps data unless told otherwise. |
| [libgen-mcp](https://docs.jmrp.io/libgen-mcp/install/claude-desktop/) | Appears to be Go | One `.mcpb` per operating system, double-clicked into Claude Desktop. | Download the newer bundle and open it. Claude Desktop replaces the old version. | Settings > Extensions > uninstall. |
| [Azure MCP Server](https://devblogs.microsoft.com/azure-sdk/azure-mcp-server-mcpb-support/) | Self-contained binary | One `.mcpb` per platform from GitHub releases. Also offered through npm, pip, Docker and a VS Code extension. | Not described. Reinstall the bundle. | Settings > Extensions. |
| [GitHub MCP Server](https://github.com/github/github-mcp-server) | Go | Docker image is the main local route, with one-click buttons for VS Code. A release binary or a build from source is the alternative. | Pull the new image or download the new binary. | Remove the config entry and the file. |
| [RustWTM](https://github.com/RustWTM/RustWTM) | Rust | MSI installer, or a PowerShell script that checks a SHA-256 checksum. A portable no-admin download also exists. | The app offers a one-click update that downloads and verifies the installer. | Settings > Apps, or an uninstall script that keeps history unless asked. |

Three habits recur and are worth copying:

- **A self-configuring command.** codebase-memory-mcp's `install` subcommand spares users from editing config files in each client. This matters more than the packaging format.
- **Verification without a certificate.** Projects publish SHA-256 checksums, and some add GitHub build attestations (a free, signed record that a file was built from the public repository). libgen-mcp and Windows Sandbox MCP both do this.
- **Honesty about warnings.** codebase-memory-mcp's README says its Windows binaries are unsigned, tells users which SmartScreen buttons to click, and documents a known Microsoft Defender false positive.

The last point is the most relevant precedent. A popular C project with tens of thousands of GitHub stars still ships unsigned on Windows and still gets flagged by Defender at times.

## 3. Servers with a Windows service or administrator component

A few exist, and all of them install the privileged part with a separate installer or script, never through a bundle or plugin. I found no example of a `.mcpb` or plugin that installs a Windows service. A Windows service is a background program that Windows starts itself, often under the powerful SYSTEM account. Installing one triggers a UAC prompt, the "Do you want to allow this app to make changes?" dialog.

| Project | Privileged part | How it is presented to users |
| --- | --- | --- |
| [RustWTM](https://github.com/RustWTM/RustWTM) | A background service running as SYSTEM. The MCP server is a separate command, `wtm mcp`, run as the user over stdio. | A Requirements section says administrator rights are needed to install the service. The MCP server is read-only unless started with an explicit `--allow-control` flag. The service starts in a dry-run mode. |
| [Vestigo](https://github.com/nefarius/Vestigo) | The whole server runs as a Windows service, installed by MSI, and is reached over local HTTP with a generated token instead of stdio. | A linked limitations page lists which calls need elevation. A Security section explains token handling. |
| [Windows Sandbox MCP](https://github.com/fmuecke/windows-sandbox-mcp) | Administrator rights once, to switch on a Windows feature. Its broker deliberately runs as the user, not as a service. | The README explains why the install folder matters: if another account could replace the exe, it could run code as you. The program refuses to start from an unsafe location. |
| [Windows-MCP](https://github.com/CursorTouch/Windows-MCP/issues/236) | None today. An open request proposes an optional SYSTEM service with a small user-mode broker. | A proposal only, not shipped. |

RustWTM is the closest match to this project: a Windows performance tool with a SYSTEM service for background work and a read-only stdio MCP server run as the user. It is also unsigned, and small (under 100 GitHub stars when checked).

The shared pattern has three parts:

1. The user-level program works alone. The service is an optional extra with its own install step.
2. The README states plainly what runs as administrator, why, and what it can and cannot do.
3. The two halves talk over a local channel that only the right account can use, and the privileged half checks every request.

One point is my inference, not a documented rule. Claude Desktop installs bundles per user without elevation, so a bundle could carry the service's files but could not install the service by itself.

## 4. Unsigned Windows programs and code-signing options

An unsigned exe works, but a stranger will meet warnings, and signing no longer removes them on day one. Code signing means attaching a certificate to the program that proves who published it and that the file has not been altered.

### What an unsigned program runs into

- **SmartScreen.** This is the Windows filter behind the blue "Windows protected your PC" box. For an unsigned download it shows "Unknown publisher", and the user must click "More info" and then "Run anyway". Microsoft's own guidance calls this a strong block and notes that companies may block unsigned apps entirely ([Microsoft, updated 10 Nov 2026](https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/code-signing-options)).
- **Antivirus false positives.** Small, new, unsigned programs that read system internals look unusual to antivirus tools. codebase-memory-mcp documents a recurring Microsoft Defender false positive on its Windows binary. A tool that lists processes, reads event logs and installs a service is a likely candidate. Microsoft accepts false-positive reports for review.
- **Smart App Control.** On Windows 11 PCs where this feature is on, unsigned programs without reputation can be blocked with no "Run anyway" option. This is from my background knowledge, not a source checked today.
- **Company-managed PCs.** These often refuse unsigned programs by policy. Friendly testers on work laptops may be unable to run it at all.

SmartScreen normally checks files a person downloads and opens. A program that another app starts, as an AI client starts an MCP server, usually skips that prompt. So the warning tends to appear on an installer or a first manual run, not on each launch by the client. I have not tested this for exes unpacked from a `.mcpb`.

### Signing options for an individual

| Option | Rough cost | Who can get it | Effect on SmartScreen |
| --- | --- | --- | --- |
| Microsoft Store, MSIX package | Free | Worldwide | No warnings. The Store signs the package. |
| Azure Artifact Signing (formerly Trusted Signing) | About $9.99 a month | Individuals in the USA and Canada only. Organisations in more countries. | Warnings at first. Reputation builds over time. |
| SignPath Foundation | Free | Qualifying open-source projects | As for any standard certificate. The publisher shown is SignPath Foundation, not you. |
| Certum Open Source certificate | From about €49 a year | Individuals with open-source projects | Warnings at first. Shows "Open Source Developer" with your name. |
| Standard (OV) certificate from a certificate authority | Roughly $130 to $300 a year, some higher | Worldwide, after an identity check | Warnings at first. Reputation builds over time. |
| Extended validation (EV) certificate | $400 or more a year | Registered organisations, not individuals | Same as OV since 2024. |
| Self-signed certificate | Free | Anyone | Not trusted on other people's PCs. Testing only. |

Prices come from [Microsoft's comparison](https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/code-signing-options), the [Certum shop](https://shop.certum.eu/code-signing.html), [SignPath Foundation](https://signpath.org/) and a [reseller price survey dated 18 Oct 2026](https://my-ssl.com/learn/code-signing-certificate-price).

Four points shape the choice:

- **Paying for EV to skip the warning no longer works.** Microsoft removed the instant pass in 2024, and DigiCert confirms EV-signed apps can still show warnings ([DigiCert notice](https://knowledge.digicert.com/alerts/ev-signed-application-showing-microsoft-defender-smartscreen-warnings)).
- **Signing still helps.** The warning then shows a verified publisher name, antivirus tools treat the file more kindly, and reputation carries across releases signed with the same identity.
- **Keys now live on hardware.** Since June 2023 a certificate's private key must sit on a USB token or a cloud signing service. Azure Artifact Signing and SignPath avoid the token.
- **The Microsoft Store is a poor fit here.** MSIX packages run in a restricted way that suits apps, not a command-line server with a Windows service. That is my judgement, and I have not tested it.

Free steps that build trust without a certificate: publish SHA-256 checksums, turn on GitHub build attestations, and link a VirusTotal scan for each release.

## 5. How each client connects to a local server

All five clients can start a local stdio server, but only Claude Desktop offers a no-typing install for a file you hand someone. The others need a command pasted into a form or a JSON file (JSON is a plain-text settings format with strict punctuation).

| Client | Where a local server is added | Easiest route for a non-technical user | Difficulty |
| --- | --- | --- | --- |
| Claude Desktop | A `.mcpb` bundle, or the file `%APPDATA%\Claude\claude_desktop_config.json` under `mcpServers`, followed by a full restart. | Double-click the `.mcpb`. | Easy with a bundle. Moderate by config file. |
| ChatGPT desktop | Settings > MCP servers > Add server, choose STDIO, enter the command, then Restart. Stored in `~/.codex/config.toml`, shared with Codex. | Fill in the form. | Moderate, with a caveat below. |
| VS Code | The "MCP: Add Server" command, an `mcp.json` file, the built-in gallery (search `@mcp` in Extensions), or an install link on a web page. | Click an install link, or run the guided command. | Easy to moderate. |
| Antigravity | The MCP Store for listed servers. For others: Manage MCP Servers > View raw config, then edit `mcp_config.json`. | Paste a snippet into the raw config. | Moderate. |
| Cursor | Customize > MCPs, the file `~/.cursor/mcp.json`, or an "Add to Cursor" link that carries the config. | Click an install link. | Easy to moderate. |

Sources: [OpenAI MCP docs](https://learn.chatgpt.com/docs/extend/mcp), [VS Code docs](https://code.visualstudio.com/docs/copilot/customization/mcp-servers), [Antigravity docs](https://antigravity.google/docs/mcp), [Cursor docs](https://cursor.com/docs/mcp) and [Cursor install links](https://cursor.com/docs/mcp/install-links).

Notes on each:

- **ChatGPT desktop.** OpenAI documents local STDIO servers for the desktop app as part of its Codex setup. The page does not say whether ordinary chats can use them. ChatGPT on the web connects only to remote servers. Many 2026 articles still say ChatGPT cannot run local servers at all, which is out of date for the desktop app.
- **VS Code.** Its own config format uses a top-level `servers` key, where most other clients use `mcpServers`. VS Code asks the user to trust a server before starting it. MCP tools are used through Copilot's agent mode.
- **Antigravity.** The global file is `~/.gemini/config/mcp_config.json`. Older guides show slightly different menus, because version 2 moved the config to one shared file.
- **Cursor.** A forum thread reports that install links stopped showing their install card in one version 3.15 build. The settings page and the config file still worked.

One obstacle is common to every route except the bundle: the config needs the full path to the exe on that PC. Two fixes are used in practice. Install to a fixed, predictable folder so the snippet can be copied unchanged. Or give the exe its own `install` command that writes the entries for each client it finds.

## 6. Claude's directory: what review looks for

The directory now lists plugins and remote connectors only, and its automated checks work against a compiled exe. The written policy says nothing specific about administrator rights or Windows services.

### How submission works

- Anyone on a paid Claude plan can submit through a developer portal. There is no partner programme ([Anthropic docs](https://claude.com/docs/directory/publish)). One secondary source dates the portal's opening to 25 September 2026.
- A listing is either a plugin bundle, taken from a public GitHub repository, or a remote MCP server given by its web address.
- Local servers packaged as `.mcpb` are no longer accepted. A local server enters the directory only inside a plugin.
- Every plugin version gets automated validation and a security scan. A person reviews a new listing before it goes live.

### What the automated checks do with a compiled server

The [plugin pre-submission checklist](https://claude.com/docs/plugins/pre-submission-checklist) is the detailed source. Four of its rules bear directly on this project:

- **Compiled executables are held for a human reviewer.** Only text files, common image types and fonts pass automatically.
- **Files over 256 KiB are held** unless they are images or fonts. Even a small exe is likely to exceed that.
- **The scan wants readable source.** The checklist asks for source code in place of compiled or packed code, and holds what it cannot read.
- **A plugin may not point at a `.mcpb` file.** One fetched from a web address blocks submission outright.

A hold is not a rejection. It means a person looks before the version can go live. The security scan also looks for undisclosed behaviour: sending data elsewhere, running hidden code, or changing Claude's permission settings. The checklist advises describing in the README everything the plugin runs, sends or fetches.

### What the policy says

The [Software Directory Policy](https://support.claude.com/en/articles/13145358-anthropic-software-directory-policy) (dated 27 October 2026 when read) covers safety, privacy, accurate tool descriptions and developer duties. The parts that touch this project:

- Tool descriptions must match what the tools do, with no hidden or surprising features.
- Software may collect only the data it needs, and none of the conversation beyond that.
- MCP servers should label their tools with annotations such as `readOnlyHint`. A read-only diagnostics server benefits from this.
- A privacy policy link is required when software collects user data or connects to a remote service.
- Developers must provide contact details, documentation and at least three example prompts.
- The only clause naming local servers requires reasonably current dependencies.

The policy has no clause on binaries, elevated privileges, services or system changes. Silence is not permission. A plugin that installs a SYSTEM service would be a reviewer's judgement call, and I found no listed example to compare with.

### What a listing would reach

A plugin's local server runs in Claude Code and in Cowork tasks on the user's computer. Ordinary chat in Claude Desktop ignores it. A directory listing therefore would not replace the `.mcpb` for Claude Desktop users.

## 7. README files and install instructions worth learning from

Six projects show the patterns that matter for a compiled, local, Windows-facing server.

| Project | What to copy |
| --- | --- |
| [microsoft/playwright-mcp](https://github.com/microsoft/playwright-mcp) | One "standard config" block near the top, then a short section per client that refers back to it. One-click install buttons for the clients that support links. Covers about 20 clients without repeating itself. |
| [github/github-mcp-server](https://github.com/github/github-mcp-server) | Prerequisites first, then install. A short pointer per client to a separate guide file, which keeps the README readable. A dedicated security section. A full tool list grouped by area. |
| [DeusData/codebase-memory-mcp](https://github.com/DeusData/codebase-memory-mcp) | The closest technical match: a single C binary. Shows how to word the unsigned-binary and antivirus notes, how to offer a script the user can inspect before running, and how `install`, `update` and `uninstall` commands read. |
| [RustWTM/RustWTM](https://github.com/RustWTM/RustWTM) | The closest product match. Shows how to explain a SYSTEM service beside a read-only MCP server: a Requirements section, a Security section and safe defaults. |
| [libgen-mcp install page](https://docs.jmrp.io/libgen-mcp/install/claude-desktop/) | A complete page for one client: which file to download, each setting, how to update, how to remove, and where the logs are. A good model for a Claude Desktop page. |
| [fmuecke/windows-sandbox-mcp](https://github.com/fmuecke/windows-sandbox-mcp) | Plain explanations of security choices: what runs as whom, why the install location matters, and how to verify a download. |

For a non-developer audience, the order that works is: what it does in two sentences, what it can and cannot touch, a download link, steps per client, how to check it works, how to update, how to remove it, and where to report problems.

## Comparison of distribution routes

Rated for this project: a single unsigned C exe for Windows with an optional administrator-installed service.

| Route | Effort for you | Effort for a tester | Reaches | Fit for this project |
| --- | --- | --- | --- | --- |
| GitHub release (zip) | Low | Medium: unzip, paste a config snippet | Every client | Needed in any case. The base for everything else. |
| `.mcpb` bundle | Low | Low: double-click | Claude Desktop | Strong for the user-level exe. Cannot install the service. |
| Built-in `install` command | Medium: you write it | Low: run one command | Every client you teach it about | Strong. Can also offer the service step. |
| winget | Medium: manifest and review | Low to medium: one command, then config | Any Windows PC, then any client | Good later. Review delay and scanning make it slow for a first test. |
| MCP Registry | Low once a `.mcpb` release exists | None directly | Marketplaces that copy from it | Optional. Helps discovery, not installation. |
| Claude plugin and directory | High: plugin folder, review, likely holds for the exe | Low in Claude Code | Claude Code and Cowork, not chat | Weak for now. |
| npx or uvx wrapper | Medium | Medium: needs Node or uv | Every client | Weak. Adds a runtime your exe does not need. |
| Docker | Medium | High | Every client | Unsuitable. A container cannot see the host PC properly. |

## The simplest path to ten friendly testers

My view: ship one GitHub release holding a zip and a `.mcpb`, write one clear README, and leave signing, winget, the Registry and the directory until testers have reported back. Ten people who know you will click through one warning if you tell them it is coming.

1. **Publish a GitHub release with two files.** A zip with the exe for VS Code and Antigravity users, and a `.mcpb` (binary type, Windows only) for Claude Desktop users. Both wrap the same exe.
2. **Keep the service out of the first run.** Let the user-level exe work alone. Offer the service as a clearly labelled second step, such as an `install-service` command that triggers the Windows administrator prompt. Say what the service stores and how to remove it.
3. **Write the README for a non-developer.** Use the order from section 7. Include copy-and-paste config for Claude Desktop, VS Code and Antigravity, the three clients you have tested. Recommend one fixed install folder so the snippets work unchanged.
4. **Warn about SmartScreen and antivirus up front.** State that the exe is unsigned, show the "More info" then "Run anyway" steps, and explain what the tool reads. Publish SHA-256 checksums and a VirusTotal link with each release.
5. **Give testers a first prompt and a feedback route.** For example "Why is my PC slow right now?", plus a GitHub issue template asking for Windows version, client and any warning seen.
6. **Ask two testers to try a work laptop.** That shows early whether company policies block the exe.

What I would add after that round, in order:

- **An `install` command in the exe** that writes the config for each client it finds. This removes the most error-prone step.
- **Signing.** If the project is open source, apply to SignPath Foundation, which is free. If you are in the USA or Canada, Azure Artifact Signing at about $10 a month is the alternative. Either becomes more valuable once the service is in testers' hands, because a signed service installer is easier to trust.
- **winget and the MCP Registry** once releases are stable, for people who do not know you.
- **The Claude directory last**, and only if Claude Code users become a real audience.

## Where I am unsure and where sources disagree

- **ChatGPT desktop and local servers.** OpenAI's documentation describes STDIO servers in the desktop app. Many third-party articles from 2026 say ChatGPT supports remote servers only. The difference is web versus desktop, and it is unclear whether ordinary desktop chats, as opposed to Codex sessions, can use them. I could not test this.
- **`.mcpb` in Claude Code.** Several guides say Claude Code installs bundles. A Microsoft author's comment on the Azure post says bundles do not work in Claude Code's terminal. I would not promise it to testers.
- **Desktop extension submissions.** Anthropic's developer docs say the directory no longer accepts `.mcpb`. A help-centre article dated 23 October 2026 still mentions a desktop extension submission form. I have followed the developer docs.
- **Directory policy date.** A search snapshot showed the policy dated 15 April 2026, and the page read today showed 27 October 2026. The clauses quoted are from today's reading.
- **Windows Sandbox MCP install methods.** A third-party listing mentions winget and a Claude plugin marketplace for it. Its GitHub README, as read, mentions neither. I relied on the README.
- **SmartScreen and exes started by a client.** My statement that a client-launched exe usually avoids the prompt is from general Windows knowledge, not a test with these clients.
- **Service installation from a bundle.** No source states that a `.mcpb` cannot install a Windows service. I inferred it from per-user installation and found no counter-example.
- **Prices.** Certificate prices vary by reseller and change often. Check before buying. Azure Artifact Signing's country list for individuals may widen.
- **Pages only partly read.** The GitHub MCP Server and codebase-memory-mcp pages were long, and I read the first part of each. Details further down may differ.
- **Not checked.** I did not look at your code or run your server for this report, and I did not test any install flow myself.

## Sources

All pages were read on 5 December 2026. Dates in brackets are the page's own date where it shows one.

- [Build a desktop extension with MCPB](https://claude.com/docs/connectors/building/mcpb), Anthropic
- [MCPB manifest specification](https://github.com/modelcontextprotocol/mcpb/blob/main/MANIFEST.md) (manifest version 0.3, updated 2 Dec 2025)
- [Getting started with local MCP servers on Claude Desktop](https://support.claude.com/en/articles/10949351-getting-started-with-local-mcp-servers-on-claude-desktop) (23 Oct 2026)
- [Publish to the directory](https://claude.com/docs/directory/publish), [plugin pre-submission checklist](https://claude.com/docs/plugins/pre-submission-checklist) and [plugin platform support](https://claude.com/docs/plugins/platform-support), Anthropic
- [Anthropic Software Directory Policy](https://support.claude.com/en/articles/13145358-anthropic-software-directory-policy) (27 Oct 2026)
- [The MCP Registry](https://modelcontextprotocol.io/registry/about) and [supported package types](https://modelcontextprotocol.io/registry/package-types)
- [Code signing options for Windows app developers](https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/code-signing-options), Microsoft (10 Nov 2026)
- [EV-signed applications and SmartScreen warnings](https://knowledge.digicert.com/alerts/ev-signed-application-showing-microsoft-defender-smartscreen-warnings), DigiCert
- [Securely containing MCP servers on Windows](https://learn.microsoft.com/en-us/windows/ai/mcp/servers/mcp-containment), Microsoft
- [Model Context Protocol in ChatGPT and Codex](https://learn.chatgpt.com/docs/extend/mcp), OpenAI
- [Add and manage MCP servers in VS Code](https://code.visualstudio.com/docs/copilot/customization/mcp-servers), Microsoft
- [Antigravity MCP documentation](https://antigravity.google/docs/mcp), Google
- [Cursor MCP documentation](https://cursor.com/docs/mcp)
- [Azure MCP Server as an MCP Bundle](https://devblogs.microsoft.com/azure-sdk/azure-mcp-server-mcpb-support/), Microsoft (24 Apr 2026)
- Project pages linked in sections 2, 3 and 7

---

# Phase 13 research: installer and packaging (2026-12-07)

Step 1 of Phase 13 (ROADMAP). It checks the report above and adds what the installer design
needs. No decision is taken here; decisions are in `build\p13-batch1.md`.

**How to read the sources.** Every page was read on 2026-12-07. Where the copy served was an
earlier capture, its date is given as "(copy of ...)". "Vendor" means the product's own
documentation. "Third party" means an issue, forum or article by someone else: it is evidence
that something was seen, not a statement of how the product is meant to work. "Background"
means not read today.

## What changed against the report above

| The report said | Now |
| --- | --- |
| Claude Desktop reads `%APPDATA%\Claude\claude_desktop_config.json` | True for the installer from claude.ai as documented. A Microsoft Store (MSIX) install has been seen reading two other places (section B). The installer must handle all three |
| ChatGPT desktop: unclear whether it runs local servers | OpenAI documents local STDIO servers for the desktop app as a Codex host. Whether an ordinary chat uses them is still not stated (section B) |
| Smart App Control: from background knowledge | Sourced (section E). In enforcement mode an unsigned, unknown program is blocked with no "Run anyway" |
| A client-launched exe usually skips SmartScreen: not tested | Still not tested. Microsoft's page speaks of downloaded files and does not name the mark a download carries; Smart App Control checks every executable, downloaded or not |
| A bundle cannot install a service: inferred | Still inferred. Vendor: a bundle installs per user |
| Azure Artifact Signing about $9.99 a month, individuals in the USA and Canada | Confirmed on Microsoft's comparison page. Azure's own pricing page showed no figures when read (section D) |
| Ship unsigned first, sign later | Superseded by the owner's decision of 2026-12-06 to sign from the start if sign-up is practical |
| `.mcpb` signing | The bundle tool signs with a certificate and private key held in files. That cannot be the Microsoft service, whose key never leaves it (sections C and D) |

## A. Installer technology

The program is one static exe. Today it installs itself: `--install-service` and
`--uninstall-service` print every change, undo a failed run, and are covered by CI's `service`
job. The question is what goes around that.

| Option | Per-user and elevated in one package | The service | On the owner's PC and in CI | Upgrade and uninstall | Signing | Licence |
| --- | --- | --- | --- | --- | --- | --- |
| **MSI built with WiX** | One MSI can install per user or per machine (a "dual-purpose" package), but such a package must not install a service and must not run an elevated custom action. So the two choices would be two MSIs, or one bundle exe that chains them | An MSI's own service table, per machine only | WiX 7 (a .NET tool or MSBuild SDK; needs the .NET SDK). GitHub's Windows image carries WiX 3.14 only, so CI would fetch WiX 7 | Windows Installer does both, with an entry in Settings > Apps; upgrade rules are strict and need care | signtool on the MSI | Source is open; the binaries carry a fee agreement. WiX 7 exempts users whose projects earn under US$10 000 a year, and requires the agreement to be accepted explicitly |
| **Inno Setup** | Yes: `PrivilegesRequired=lowest` with `PrivilegesRequiredOverridesAllowed=dialog` asks the user to choose. Unelevated, its folders and registry root are the user's; elevated, the machine's | Its script runs a command; the service would be installed by our own `--install-service` | Inno Setup 7.1.1 is current (2026-10-28). GitHub's Windows image carries 6.7.1. One small installer on the PC | Its own uninstaller and Settings > Apps entry; a new version installs over the old | Its `SignTool` setting signs the setup program and the uninstaller; files inside can be signed at build | Free for non-commercial use; commercial users are asked, not forced, to buy a licence |
| **NSIS** | Its MultiUser header offers per-user or all-users, but only what the current rights allow; the page does not describe raising rights when "all users" is chosen | By a command or a plug-in | Not on GitHub's Windows image | Hand-written uninstaller | signtool on the exe | zlib-style (background) |
| **MSIX** | No: a package that contains a service needs administrator rights to install | Declared in the package manifest; Windows 10 2004 or later | Windows SDK tools | Windows does both | Must always be signed (background) | - |
| **The program's own commands, with a thin wrapper** | Yes by construction: the per-user steps run as the user, and only the service step is elevated | `--install-service`, as today | Nothing new | Our code: an install command, an uninstall command, and an entry in Settings > Apps written by us | signtool on the exe (and on the wrapper, if it is an exe) | - |

Points that bear on the design:

- **An elevated installer is the wrong place for per-user work.** Inno Setup's own help says
  that in administrative mode user-level files and settings should be left to the application.
  When a standard user's prompt is answered with an administrator's password, the elevated
  part runs as the administrator: it would write the administrator's client configuration and
  allow the administrator on the pipe (ROADMAP item 7). So whatever the technology, client
  registration and the allowed user have to be settled in the unelevated part.
- **MSIX is a poor fit**, and Claude Desktop's own MSIX packaging shows why (section B): a
  packaged program sees redirected folders. The service design needs a real, administrators-only
  folder under Program Files (DESIGN section 7).
- **MSI's strength (a system-managed install) costs the most here**: two packages or a chained
  bundle for the two choices, and a second toolchain.
- **CI can build any of them**, but only Inno Setup 6 and WiX 3 are already on the image.
  Fetching a tool in CI is a download by CI, not by the installer.

Sources: Microsoft, "Single package authoring"
(https://learn.microsoft.com/en-us/windows/win32/msi/single-package-authoring, copy of
2026-11-19). Inno Setup help, "Admin vs. non administrative install mode", 
"PrivilegesRequiredOverridesAllowed" and "SignTool"
(https://jrsoftware.org/ishelp/topic_admininstallmode.htm,
https://jrsoftware.org/ishelp/topic_setup_privilegesrequiredoverridesallowed.htm,
https://jrsoftware.org/ishelp/topic_setup_signtool.htm, copies of 2026-12-06); downloads and
licence pages (https://jrsoftware.org/isdl.php, https://jrsoftware.org/isorder.php). WiX: the
fee (https://docs.firegiant.com/wix/osmf/), "What's new" for v7
(https://docs.firegiant.com/wix/fivefour/), the agreement text in the 7.0.0 NuGet package.
NSIS MultiUser (https://nsis.sourceforge.io/Docs/MultiUser/Readme.html). MSIX with services
(https://learn.microsoft.com/en-us/windows/msix/packaging-tool/convert-an-installer-with-services,
copy of 2026-11-26). GitHub's Windows 2025 image
(https://github.com/actions/runner-images/blob/main/images/windows/Windows2025-Readme.md, copy
of 2026-09-09).

Not confirmed: how Inno Setup starts one elevated step from an unelevated install (its help
says only that it "might" use administrative rights when they are available); whether the
runner image has since moved to Inno Setup 7; NSIS's licence and plug-ins (not read).

## B. Where each launch client keeps its local servers

| Client | File | Format | How the vendor says to add a server | Can a program write it |
| --- | --- | --- | --- | --- |
| **Claude Desktop**, installer from claude.ai | `%APPDATA%\Claude\claude_desktop_config.json` (vendor) | JSON, `mcpServers` > name > `command`, `args`, `env` | Settings > Developer > Edit Config, then quit and start again | Yes, as JSON. It can hold other servers' keys and tokens, so everything but our own entry must be left byte for byte |
| **Claude Desktop**, Microsoft Store | Not documented by the vendor. Seen: `%LOCALAPPDATA%\Packages\Claude_pzs8sxrjxfjjc\LocalCache\Roaming\Claude\` (third party, February to December 2026) and `%LOCALAPPDATA%\Claude-Data\claude_<package id>\` (third party, 2026-10-21; this is where the owner's PC keeps it, STATUS.md) | the same | the same; several reports say "Edit Config" opened a file the app did not read | Yes, if the right file is found. A report of 2026-12-02 (version 18.19841.1.0) says an entry written to the `Packages` path was ignored |
| **Antigravity** | `~/.gemini/config/mcp_config.json` (vendor; `%USERPROFILE%` on Windows is our reading). A workspace can add `.agents/mcp_config.json` | JSON, `mcpServers` > name > `command`, `args`, `env`, `cwd`, `disabled`, ... | In the app: Customizations > Installed > MCP Servers, with "Copy Config File Path". In the IDE: Manage MCP Servers > View raw config. `agy mcp add` | Yes, but Antigravity rewrites the file itself (its own commands edit it; on the owner's PC it sorted keys and dropped arguments, STATUS.md). Write only while it is closed, and check afterwards |
| **ChatGPT desktop** | `~/.codex/config.toml`, shared with the Codex CLI and IDE extension (vendor) | TOML: `[mcp_servers.<name>]` with `command`, `args`, `env`, `cwd` | Settings > MCP servers > Add server > STDIO > the command > Restart. `/mcp` in the composer lists connected servers | Yes, as text: a new table can be added at the end. The program has no TOML parser, so an exact undo needs our block to be recognisable |

- **The Store build of Claude Desktop has moved its data at least once.** The reports agree on
  three generations: `%APPDATA%\Claude` (the installer), the `Packages` path, then
  `Claude-Data`. The October report says the data "migrated" and the old folder kept only the
  config file and a marker. An installer cannot assume one path: it has to find which exist,
  and say which it wrote.
- **ChatGPT desktop is documented as a Codex host.** OpenAI's page says the desktop app
  supports MCP servers, lists local STDIO servers as supported, and describes the settings
  screen. It does not say that an ordinary chat, as opposed to a Codex session, can call them.
  This is not confirmed and can only be settled on a PC with the app (owner: not connected yet).
- **Logs disagree between two vendor pages** for Claude Desktop: `%APPDATA%\Claude\logs` (MCP
  documentation) and `%LOCALAPPDATA%\Claude\logs` (help centre). Not needed by the installer.
- **`docs\CLIENTS.md` line 744 prints the whole `mcpServers` object**, which can show other
  servers' secrets (owner's rule, 2026-12-07). To be replaced at the wrap-up by a command that
  shows our entry alone.

Sources: MCP documentation, "Connect to local MCP servers"
(https://modelcontextprotocol.io/docs/develop/connect-local-servers, copy of 2026-10-28).
Claude help centre, "Getting started with local MCP servers on Claude Desktop"
(https://support.claude.com/en/articles/10949351-getting-started-with-local-mcp-servers-on-claude-desktop).
Third party on the Store paths: https://github.com/anthropics/claude-code/issues/26073,
https://github.com/anthropics/claude-code/issues/25579,
https://github.com/jacob-bd/gemini-notebook-mcp-cli/issues/378 (2026-10-21),
https://github.com/nintenxu/fmlibre-mcp/issues/1 (2026-12-02). Antigravity
(https://antigravity.google/docs/mcp, copy of 2026-12-07). OpenAI
(https://learn.chatgpt.com/docs/extend/mcp, copy of 2026-12-06).

Confirmed on the owner's PC: see "On the owner's PC" below.

## C. The `.mcpb` bundle and D17

- **The format** (vendor): a zip with `manifest.json`. A `binary` server has `entry_point` and
  `mcp_config` (`command`, `args`, `env`, with per-platform overrides). Substituted in
  `mcp_config`: `${__dirname}` (where the bundle was unpacked), `${HOME}`, `${DESKTOP}`,
  `${DOCUMENTS}`, `${DOWNLOADS}`, `${user_config.KEY}`. Installation is per user. A bundle
  shared privately is not updated by the app; the user installs the newer file.
- **Must the program be inside the bundle?** The specification does not say. Its examples
  point inside (`server/my-server`).
- **It has been seen pointing outside.** A report of 2026-12-02 (third party, Store build
  18.19841.1.0) installed a bundle whose `command` was an absolute path to an exe outside the
  bundle, and it ran. Another (third party, 2026-10) read the app's launcher and says the
  existence check is made on the resolved `command`, not on `entry_point`. Neither is the
  vendor's word.
- **A copy inside the bundle may not start on a Store build.** The same December report
  avoided `${__dirname}` because of a report that it resolves to a redirected path a child
  process cannot see (anthropics/claude-code#47977, as cited there; not read). Not tested.
- **The bundle tool's signing** takes a certificate and a private key as files. The Microsoft
  service never hands out its key, so a bundle cannot be signed with it. The exe the bundle
  points at can be. Whether Claude Desktop checks a bundle's signature is not stated.

**What it means for D17.** The front-end and the service must be the same build, or every call
runs in the front-end and `history` is unavailable.

| Bundle | Copies of the program | D17 |
| --- | --- | --- |
| Carries its own exe | Two: the bundle's and the installed one | They match only until the next upgrade. The installer updates its copy; the bundle's copy stays until the user installs a new bundle by hand. Then `version_mismatch` |
| Points at the installed exe | One | Always the installed build. The bundle is only a registration: a second way of writing Claude Desktop's entry, done by Claude Desktop itself |

So a bundle can "share the installed program" (the owner's condition) only in the second form,
and only if the installed path is fixed: an absolute path that is the same on every PC, or one
built from `${HOME}`. That form rests on behaviour seen by third parties, not documented.

Sources: manifest specification
(https://github.com/modelcontextprotocol/mcpb/blob/main/MANIFEST.md, copy of 2026-10-27; it
calls itself version 0.3 and has an example with 0.4), the tool's commands
(https://github.com/modelcontextprotocol/mcpb/blob/main/CLI.md, copy of 2026-10-16), Anthropic,
"Build a desktop extension with MCPB" (https://claude.com/docs/connectors/building/mcpb, copy
of 2026-10-10), https://github.com/nintenxu/fmlibre-mcp/issues/1,
https://github.com/laconicman/elsewhere/issues/18.

To test on the owner's PC before the bundle is offered: a bundle with no exe inside, whose
`command` is the installed path, installs and answers `server_info`; whether `entry_point`
must name a file that exists; what the install screen shows; what uninstalling the extension
leaves.

## D. Microsoft's signing service for an individual

Its name is now Azure Artifact Signing (formerly Trusted Signing).

**Who may sign up.** Individual developers must be in the United States or Canada.

**Sign-up, in order** (the owner does every step; nothing here is done or seen by Claude):

1. An Azure account with a **paid** subscription (pay-as-you-go). Free, trial and sponsored
   subscriptions are not accepted.
2. The billing account must be of type **Individual**, and its legal name and sold-to address
   must match the government-issued ID used later.
3. Register the resource provider `Microsoft.CodeSigning` on the subscription.
4. Create an Artifact Signing account: a region and a name, and a pricing tier.
5. Give yourself the role **Artifact Signing Identity Verifier**, then make an identity
   validation request in the portal. For an individual it uses a Verified ID in Microsoft
   Authenticator with a face check, and a government-issued ID **that shows an address**. The
   e-mail on the request must be the sign-in e-mail. Requests cannot be hurried.
6. Create a **Public Trust** certificate profile from the validated identity. The portal
   shows a preview of the certificate's subject before it is created.
7. Give the signing identity the role **Artifact Signing Certificate Profile Signer**.

**Cost.** About $9.99 a month (Microsoft's comparison page). The Basic tier includes 5 000
signatures a month and one profile of each type; the invoice is for the whole month, not
pro-rated. Azure's pricing page showed no dollar figures when read: the portal shows the price
at step 4.

**What a signed program displays.** The certificate's common name is always the validated
legal name; a custom name is not possible. For an individual that is the owner's own name, as
accepted on 2026-12-06. The street address or postal code can be left out of the subject.
For the owner's profile the subject preview showed the name (as CN and O), the city, the state and the country, and no street address or postal code (2026-12-10). Before that preview this was a reading of three sources and not a sentence from Microsoft: the command-line reference marks the city, state and country switches as for private-trust profiles only; the quickstart says the remaining fields are filled from the validated identity; a third-party guide says city, state and country appear. The preview is the check, before anything is signed.

**Where the key lives.** In the service. Microsoft's FAQ says the certificate used for signing
is never given to the customer and is reachable only at the moment of signing, and gives the
compliance level as FIPS 140-3 Level 3. There is no file or token to keep, lose or leak.

**Signing a release on the PC.** `signtool.exe` from the Windows SDK, with Microsoft's signing
library (the "Artifact Signing Client Tools", also on winget) and a small `metadata.json`
naming the endpoint, the account and the profile: none of the three is a secret. The .NET 8
runtime is needed. Sign-in is the owner's own Azure sign-in (`az login`); the library uses it.
Each signature is timestamped by `http://timestamp.acs.microsoft.com`. So signing contacts
Microsoft at build time. The installer and the program still contact nothing (the program with its one
optional network test off, as installed).

**Signing in CI.** Microsoft's GitHub action (`azure/artifact-signing-action`), after
`azure/login` with OpenID Connect: GitHub proves which repository and ref is running, and
Azure trusts that. No password or key is stored in GitHub; only three identifiers (client,
tenant, subscription), which are not secrets. Windows runners only.

**Learned while setting it up** (the owner, 2026-12-10):

- The billing account's Properties page shows the agreement type (Microsoft Customer Agreement), not Individual or Organization. The account type is read from the Azure Billing REST API (`billingAccounts`, `properties.accountType`). Microsoft documents that it is set when the account is created and cannot be changed.
- The Identity validations page defaults to Organization; the Individual form is chosen from a dropdown at the top of that page.
- The form's fields come from the billing account and cannot be edited on the form. The legal name there must match the government ID exactly: correct the billing account first, then start the validation.
- The verification link was refused once ("The request is blocked") and worked on a later attempt. Validation completed about ten minutes after the ID verification. It is valid for one year (until 2027-12-10) and must be renewed.
- The certificate profile's Program type is "None" for an ordinary application. The first certificate under it was active at once and expires after three days: the service's short-lived, automatically renewed certificates.

**Signing in CI as built** (pull request 7; the approved plan: `build\p13-signing-plan.md`):

- **The compiler signs, not a step after it.** Inno Setup's help (topic "SignTool", copy of 2026-12-09): with a Sign Tool set, the compiler signs Setup, the uninstaller and the temporary copies of itself that Setup uses; a Setup signed by hand afterwards has those unsigned, and security software can then block them so that Setup fails to start. `SignedUninstaller` defaults to yes when a Sign Tool is set, and Setup then keeps the uninstaller's messages in a separate `unins???.msg` file. Seen in CI (run 48592394250): a signed install's folder holds `unins000.exe`, `unins000.dat`, `unins000.msg` and `winperf-mcp.exe`; the compiler signs the uninstaller first, then Setup; the installed uninstaller carries the signature and uninstalls completely. So Microsoft's GitHub action alone is not used: one script, `installer\ci\sign.ps1`, runs Microsoft's documented `signtool` command with its library, and the compiler calls it (`/S` on the compiler's command line).
- **The library** is the NuGet package `Microsoft.ArtifactSigning.Client` (named on Microsoft's "Set up signing integrations" page, dated 2026-05-16, with its needs: SignTool at least 10.0.2261.755 and not the 20348 SDK, the .NET 8 runtime). CI pins version 1.0.128 (14,653,224 bytes, SHA-256 `74bd7d27…61e40b`, as CI's own download gave it on 2026-12-10) and checks the library's own signature (Microsoft Corporation). On the runner: `signtool` from the Windows SDK 10.0.26100.0, and the .NET 8 runtime is present.
- **The sign-in** uses no password, no key and no third-party action: the job asks GitHub for a token that states the repository and the tag, and the Azure CLI on the runner exchanges it (`az login --service-principal --federated-token`). Only the Azure CLI's sign-in is offered to the library (`ExcludeCredentials` in the metadata file, the names as on Microsoft's page).
- **The trust** is one federated credential per exact tag. Microsoft ("Configure an app to trust an external identity provider", read 2026-12-10): for the entity type Tag the value must match exactly; pattern matching is not supported. The portal now asks for the organization's and the repository's numeric IDs (the "immutable" subject, `repo:<owner>@<id>/<repo>@<id>:ref:refs/tags/<tag>`); GitHub's documentation says repositories created after 2026-07-15 present that form, and this one was created on 2026-11-26. The credential is deleted after its tag has signed; an app registration holds at most 20.
  **Changed in Phase 14 (2026-12-13; the text above is what was run for 0.13.0's rc tags and stays as that record).** From 0.14.0 the signing job names a GitHub environment, `signing`. GitHub's documentation ("OpenID Connect", read 2026-12-12) says a job in an environment presents a subject that names the environment (`repo:...:environment:signing`) and no longer the tag, so a credential of entity type Tag would never match; the credential's entity type becomes Environment. What is given up: Azure itself refusing every tag but the one entered that day. What replaces it: the environment's required approval by the owner for each run, its rule that only `v*` tags may use it, a rule that only the owner creates such tags, and the job's own refusal of a tag whose commit is not on `main`. The credential is still created before a signing and deleted after it, so between releases nothing can sign. Not seen yet: the exact subject for an environment's job in a repository with the numeric-ID form, which no page read shows; the first signing run in the new repository prints it (numbers masked).
- **The role** "Artifact Signing Certificate Profile Signer" is assigned on the signing account, not on the one profile: the portal shows a profile as a list of its certificates, with no access control of its own. With one profile in the account the effect is the same today (ROADMAP records when to revisit it).
- **RSA.** Microsoft's Smart App Control page (read 2026-12-10) says its signature check does not support ECC signatures and requires RSA. No Microsoft page read says which key type the service issues, so the job reads it from each signed file and fails unless it is RSA.
- **Timestamps.** The same integrations page: the certificates have a three-day validity, "so time stamping is critical"; the server is `http://timestamp.acs.microsoft.com`.
- **Not assumed:** that Smart App Control and SmartScreen accept the signed files. Microsoft's "SmartScreen reputation" page says a new file can still be warned about, even when signed, until it has reputation; forum answers disagree for Smart App Control. It is tested on a PC with Smart App Control on before anything is published.
- **What is signed:** `winperf-mcp.exe` first; then the uninstaller, Setup's temporary copies and Setup, by the compiler. The copy in Program Files and the copy inside a bundle are that same file. No test build is signed.

Design consequences, for batch 1:

- A CI run that can sign can sign anything it builds. The trust in Azure should be limited to
  tag runs (`v*`), not pull requests.
- Signing from the PC needs three installs there (client tools, .NET 8, Azure CLI) and an
  Azure sign-in at each release. Signing in CI needs none of that and leaves a record.
- The exe, the installer and the uninstaller all need signing (section E).

Sources: Microsoft, "Code signing options" (updated 2026-11-10;
https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/code-signing-options), the
quickstart (https://learn.microsoft.com/en-us/azure/artifact-signing/quickstart, copy of
2026-12-06), the FAQ (https://learn.microsoft.com/en-us/azure/artifact-signing/faq, copy of
2026-12-06), "Signing integrations"
(https://learn.microsoft.com/en-us/azure/artifact-signing/how-to-signing-integrations, copy of
2026-12-06), the action (https://github.com/azure/artifact-signing-action, copy of 2026-11-02),
pricing (https://azure.microsoft.com/pricing/details/artifact-signing/).

Not confirmed: the exact price; how long an individual's validation takes (the comparison page
says a few business days; the quickstart gives 1 to 30 business days for organizations); the
certificate's lifetime (three days is stated only for one special profile), which is why the
timestamp matters; whether the subject shows the city and state.

## E. What an unsigned and a signed build meet on a clean Windows 11 PC

| | Unsigned | Signed with a new identity |
| --- | --- | --- |
| **SmartScreen**, on a downloaded file | "Windows protected your PC"; the user must choose Run anyway. A company policy can remove that choice | Still flagged as unrecognized until reputation builds, but the verified publisher's name is shown |
| **Reputation** | Starts from nothing with every release | Kept by the file and by the publisher: releases signed with the same identity can inherit it. Microsoft gives no threshold: weeks, and hundreds of clean installs. Consumers' files cannot be submitted by hand |
| **Smart App Control**, enforcement mode | Blocked when Microsoft's cloud cannot say it is safe. No override is documented | Allowed when the cloud cannot decide, if the signature chains to a certificate authority in Microsoft's Trusted Root Program |
| **Norton** (the owner's antivirus) | Third party only: its reputation feature has removed new files with few users ("WS.Reputation.1"); BUILDING.md records what it may do to an unsigned service | Third party only: a signature from a trusted authority is said to help; Norton has had a whitelist submission for developers |

- **Smart App Control is the hard case.** It applies to every executable, not only
  downloads, so on a PC where it is on, an unsigned front-end or service would not run at
  all. Microsoft's guidance is to sign every binary: the exe, the installer, temporary
  installer files and the uninstaller. It starts in evaluation mode on a clean install and
  can now be turned on later without reinstalling.
- **Signing does not remove the SmartScreen prompt on day one.** That has been true for every
  certificate type since 2024. The tester guide (Phase 14) must still say what will appear.
- **Nothing here needs, or may suggest, an exclusion** (fixed rule).

Sources: Microsoft, "SmartScreen reputation for Windows app developers" (updated 2026-05-06;
https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/smartscreen-reputation),
Smart App Control overview for developers
(https://learn.microsoft.com/en-us/windows/apps/develop/smart-app-control/overview), the
Smart App Control FAQ
(https://support.microsoft.com/windows/smart-app-control-faq-285ea03d-fa88-4d56-882e-6698afdb7003),
App Control for Business
(https://learn.microsoft.com/en-us/windows/security/application-security/application-control/app-control-for-business/appcontrol,
copy of 2026-11-30). The advice to sign every binary: Windows security book
(https://learn.microsoft.com/en-us/windows/security/book/application-security-application-and-driver-control). Norton: community forum threads only
(https://community.norton.com/t/clarification-on-ws-reputation-1-detection/173983 and others).

Not confirmed: anything about Norton from Norton's own documentation; what Norton does with a
build signed by this service; whether a program started by an AI client meets SmartScreen at
all. All three can only be seen on a PC.

## F. Testing on a machine that has never had the build tools

**First: the owner's PC runs Windows 11 Home** (confirmed 2026-12-07, below). Neither tool
asked about runs on Home:

- Windows Sandbox: Pro, Enterprise or Education only.
- Hyper-V: Pro or Enterprise only.

What each could show on a Pro edition:

| | Windows Sandbox | Hyper-V virtual machine |
| --- | --- | --- |
| What it is | A fresh, disposable Windows that starts in seconds; one at a time | A complete second PC in a window, with its own disk |
| Starts clean | Always: everything is deleted when it closes | Once; a checkpoint returns it to clean |
| Administrator rights inside | Yes: its user is an administrator | Yes, and a standard user can be added (for ROADMAP item 7) |
| Installer run, both choices | Yes | Yes |
| A service install | Yes | Yes |
| A restart, and the service starting by itself afterwards | Yes since Windows 11 22H2: a restart from inside keeps its state | Yes |
| Uninstall leaves nothing | Yes | Yes |
| An AI client | Not confirmed. Claude Desktop is a Store app and needs a sign-in each time; the page does not say whether the Store is present | Yes: a full Windows with the Store |
| SmartScreen, Smart App Control, antivirus as a tester has them | Not representative (a stripped-down Windows; not confirmed what is on) | Yes for Microsoft's own; Smart App Control starts in evaluation on a clean install. Norton only if installed there |
| Getting the installer in | A host folder mapped read-only, set in a `.wsb` file | A shared folder or a download |
| Cost | Part of Windows Pro | Part of Windows Pro, plus a Windows to install in it (not researched: licence or evaluation image) |

Sources: Windows Sandbox overview and configuration
(https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/,
https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-configure-using-wsb-file,
copies of 2026-12-06), "Install Hyper-V"
(https://learn.microsoft.com/en-us/windows-server/virtualization/hyper-v/get-started/install-hyper-v,
copy of 2026-11-15).

Not researched, and needed if the PC is Home: the price and steps of an upgrade to Pro; a
hypervisor that runs on Home; a Windows evaluation image. What already exists and needs
nothing: CI's `service` job installs, restarts nothing, and uninstalls on a fresh runner (it
has the build tools, though the release exe is static and imports no compiler runtime: the
import tables of 2026-12-07 show none). It cannot show a restart or an AI client.

## On the owner's PC

Read on 2026-12-07 with `build\p13-clients.ps1`, which reports structure only (owner's rule):
whether a file exists, its path with the user folder masked, size and date, top-level key names
and server names; for our own entry also the exe path and the names of its options. Never a
value, an argument's value, an environment variable or a token.

| | Found |
| --- | --- |
| Windows | Windows 11 Home, build 26300. Smart App Control off. So neither Windows Sandbox nor Hyper-V is available (section F) |
| Claude Desktop | Store package `Claude` 18.35363.2.0. `%APPDATA%\Claude\` and the `Packages` path: no config file. `%LOCALAPPDATA%\Claude-Data\claude_pzs8sxrjxfjjc\claude_desktop_config.json` exists: 33 312 bytes, last written the same morning, top-level keys `mcpServers`, `coworkUserFilesPath`, `preferences`; one server, `winperf` |
| Antigravity | `%USERPROFILE%\.gemini\config\mcp_config.json` exists (301 bytes), top-level key `mcpServers`, one server, `winperf`, whose keys are `command`, `args` and `disabled` (the last added by Antigravity). No file at the older `.gemini\antigravity\` path |
| OpenAI | No package named ChatGPT. A Store package `OpenAI.Codex` 26.1201.5006.0 with two runtime packages. `%USERPROFILE%\.codex\config.toml` exists (2 965 bytes, written minutes before the reading), with one server of its own (`mcp_servers.node_repl`) and 14 other tables. No `codex` command on PATH. winperf is not registered there |
| winperf-mcp | Two copies of the same size and date: `%LOCALAPPDATA%\winperf-mcp\` (both clients point here) and `C:\Program Files\winperf-mcp\` (the service) |

What this settles, and what it does not:

- **The Store build's file is confirmed on one PC**: the third generation, `Claude-Data`, and
  only that one. The package id is part of the folder name.
- **Claude Desktop's file is not only a server list.** It holds the app's preferences and is
  rewritten by the app (33 KiB, written that morning). A program that edits it while Claude
  Desktop runs can have its change overwritten, or overwrite the app's. It must be edited only
  while the app is closed, and only our entry.
- **Antigravity adds keys to an entry** (`disabled`). So "the entry we wrote" cannot be
  recognised by comparing the whole entry; the comparison has to be on the fields we wrote.
- **The OpenAI app on this PC is packaged as Codex.** Whether it is what OpenAI's page calls
  the ChatGPT desktop app is not settled by the file listing.
- **The OpenAI app did not connect to winperf-mcp 0.12.1** (owner's test, 2026-12-07). Its
  settings have a page Plugins > MCPs with a form for a local server (the command, arguments,
  environment variables, a working directory); the entry was saved with the installed exe and
  `--stdio`. The page then showed "Startup failed after 66ms - No tools" for it, while the
  app's own server on the same page started. In a session ("Work with Codex") a plain question
  was answered without the tools; with the server mentioned, the app said it exposed no tools;
  an ordinary ChatGPT chat could not find it. So the app starts the program and the first
  exchange fails within 66 ms: not a registration problem, and not yet understood (issue
  drafted: `build\issue-openai-startup-failed.md`). Until it connects, the installer shows
  the steps for this client and writes nothing (decision 5).

## Not confirmed, in one place

- Whether an ordinary ChatGPT desktop chat can use a local server (B).
- Where a Store build of Claude Desktop reads its configuration, from the vendor (B).
- That a bundle may point outside itself, from the vendor; that `${__dirname}` fails on a
  Store build (C).
- The signing service's exact price, the time validation takes for an individual, and what
  the subject shows beyond the name (D).
- Norton's behaviour, from Norton; SmartScreen for a client-started program (E).
- How Inno Setup raises rights for a single step (A).
- Whether the OpenAI app installed on the owner's PC (package `OpenAI.Codex`) is the "ChatGPT
  desktop app" of OpenAI's page (B).

## G. Inno Setup: the version used, checking a download, and its licence

Read on 2026-12-09, for pull request 5 (the installer). Decisions: the owner's, same day
(build\p13-inno-findings.md).

**Version.** Inno Setup 6.7.4 (released 2026-10-28), pinned, for 0.13.0. The publisher's site
recommends 7.1.1, a major version first released in July 2026; nothing this installer needs is
new in it. Revisit with the next phase that touches the installer.

**Source and checks.** The publisher's downloads page (jrsoftware.org/isdl.php) points at the
GitHub releases of `jrsoftware/issrc`. Before the file is run, by the publisher's own
instructions (jrsoftware.org/inno-setup/downloads/verify):

1. File properties, Digital Signatures: the signature is valid and the publisher is
   `Pyrsys B.V.`
2. `gh release verify-asset is-6_7_4 innosetup-6.7.4.exe --repo jrsoftware/issrc`
3. CI also compares the file's SHA-256 with the value written in the workflow, taken from the
   release's own asset list: `a549929319f9120716677c685535ca4671e4b937b5fdc87e2585f32d8eb30e8c`
   (10,604,576 bytes). The publisher says a hash alone detects a damaged or changed file and
   does not replace the two checks above.

CI's `installer` job applies all three and stops if any fails. The build script on a
developer's PC downloads nothing: without the compiler, or with another version, it stops with
one sentence saying which version is needed.

**Licence.** Two things, on two pages:

- The licence file (jrsoftware.org/files/is/license.txt) permits use "for any purpose,
  including commercial applications", with four conditions: source and binary copies keep the
  copyright notices and web addresses, nobody claims to have written the original, and a
  changed version is marked as changed. It gives no warranty.
- The purchase page (jrsoftware.org/inno-setup/purchase) asks commercial users to buy a
  commercial licence. It counts as commercial a for-profit organisation, or an individual
  doing for-profit work, with yearly revenue above USD 5,000, and counts donations to an
  open-source or freeware project toward that figure. It describes the purchase as requested
  and not strictly enforced. A licence is a single payment and does not expire.

The compiler says the same in its own output: every build prints "Non-commercial use only"
in its banner (seen in CI, 2026-12-09).

**For this project today** (personal, MIT-licensed, no revenue): nothing is asked. **To
revisit if the project is ever sold, or earns more than that threshold in a year, donations
included:** the publisher then asks for a commercial licence. This note is a record of what
the pages said on the day, not legal advice.

**What installing it adds to a PC, and whether it contacts anything:** recorded from CI's
`installer` job, which installs it for the current account with no desktop icon and no file
association, lists what was added, and reads Windows' record of network connections.

## H. The bundle test on the owner's PC (pull request 6)

Run on 2026-12-09 with winperf-mcp 0.12.1 (build `539f7b0cdcc69848`) and Claude desktop from the Microsoft Store, on the owner's PC, which already had a hand-made `winperf` entry, the program in Program Files and the service. The owner's decision for 0.13.0 stands: a bundle is tested and recorded, not shipped. The manifests used are in `installer\bundle-test\`; the `.mcpb` files are not in the repository and CI does not build them. Seen once, on one PC and one Claude desktop version.

Only structure was read from Claude desktop's folders (names, sizes, dates, one fingerprint), never a value from a settings file. No developer tool was used beyond the "Install extension" button.

### What was done

- **Kind A**: a bundle that carries `winperf-mcp.exe` (`server.type` `binary`, command `${__dirname}/server/winperf-mcp.exe`, argument `--stdio`).
- **Kind B**: a bundle with no program, whose command names `C:\Program Files\winperf-mcp\winperf-mcp.exe`. Two forms: b1 without `entry_point`, b2 with an `entry_point` naming a one-line text file. b2 was allowed once by the design reviewer, as a test of what Claude desktop permits and not as a design.

### Conclusion 1: could a kind A bundle be the front-end-only install for Claude desktop users? From what was seen, yes

Seen:

- It installed without elevation. Claude desktop unpacked it to `Claude Extensions\local.mcpb.racerx64.winperf-bundle-test-a\` in its own data folder, with a 23-byte settings file under `Claude Extensions Settings`.
- The tools appeared at once; no restart was asked for. A call is labelled with the extension's name ("Winperf bundle test A: Server info"), so it can be told apart from a call through the hand-made entry.
- The file that ran was the bundle's own copy, started by Claude desktop (two processes, as for the hand-made entry).
- The service served it: `server_info` reported the service running on the same build, and `--diagnostics` from the bundle's copy shows eleven tools "answered by the service". D17 as built serves a front-end of the same build from any folder. With the service stopped, the same process answered alone and reported the service absent.
- "Uninstall" removed it at once, with no confirmation, and its processes ended.
- With no service on a PC there is no version to keep in step, which is why this conclusion is about the front-end-only install.

The work a shipped bundle would need:

- **The manifest's tool list kept in step with the program, by a test.** Claude desktop's install page shows the manifest's `tools`, not what the server reports. The test manifest listed fifteen; the server, started with `--stdio` alone, offered fourteen (`network_latency` needs `--enable-ping`).
- **The log folder outlives removal, and the user must be told.** The bundle's copy created `%LOCALAPPDATA%\winperf-mcp\logs\frontend.log`; removing the extension leaves it. Nothing else was left in that folder.
- **`--verify-install` from a bundle's copy.** With the service installed it fails one line ("this command is running from another copy"), which is true and reads as a fault. A bundle's copy needs its own wording.
- **Double-click does not work on the Store install; dragging does.** Double-clicking the `.mcpb` made Windows ask which app to open it with. Dragging it onto the Extensions page opened the install page, without passing through "Advanced settings". The "Install extension" button, the route used to install kind A, sits under a heading "Extension developer" and a "Developer tools warning" that the tools are for extension developers only and may compromise system security.
- **Claude desktop's own warning on the install page**, which the instructions must prepare a tester for: "Installing will grant this extension access to everything on your computer. Any developer information shown has not been verified by Anthropic. Ensure you trust the source of this extension before installation." It does not use the word "unsigned", and nothing was refused.
- **What Claude desktop itself leaves** after the last extension is removed: two empty folders (`Claude Extensions`, `Claude Extensions Settings`), a folder `dxt-staging` and a 22-byte `extensions-installations.json`. Not looked inside.

Not tested: updating a bundle over an older one; a PC with no service and no other install (the second laptop); a standard-user account; a managed PC where extensions are disabled; Claude desktop installed from claude.ai instead of the Store; any other client.

### Conclusion 2: could a kind B bundle sit beside the service? Not in a form that may ship

Seen:

- b1, with no entry point, was refused before any install page: "Couldn't preview extension: Invalid manifest: server: Required". The message names `server` and neither `entry_point` nor the command, so b1 alone does not establish the cause.
- b2, identical except for a placeholder `entry_point`, installed. All four front-ends then ran from `C:\Program Files\winperf-mcp\winperf-mcp.exe`, two for the hand-made entry and two for the bundle; `server_info` through the bundle came from one of them, on the installed build, with the service running. Its tools appeared beside the hand-made entry's under the bundle's own name.
- Taken together: Claude desktop requires `server.entry_point` for a binary bundle, and does not refuse a command outside the bundle.

**The only form Claude desktop accepted names a placeholder entry point that nobody runs. That must not ship. So a bundle is not a way to install beside the service**: the installer is. This replaces batch 1's decision 7 (a bundle with no program inside, naming the installed copy).

Not tested: a bundle of another build than the installed service. D17 would then run every call without the service; that drift between a hand-updated bundle and an installed service is the standing reason not to pair the two.

### Also recorded

- **"Enable auto-updates for extensions"** is a switch on Claude desktop's Advanced settings page, on by default on the owner's PC. Not documented in what was read, and not tested. Anthropic's help centre says extensions from the directory update automatically by default and privately distributed `.mcpb` files do not: the newer file is installed by hand ([Getting started with local MCP servers on Claude Desktop](https://support.claude.com/en/articles/10949351-getting-started-with-local-mcp-servers-on-claude-desktop), marked "Updated this week", read 2026-12-09). The page does not name the switch.
- **Install routes as documented**: double-click, drag into the window, or the Advanced settings button, each said to open the same install page ([Build a desktop extension with MCPB](https://claude.com/docs/connectors/building/mcpb), a copy dated 2026-10-10). On the owner's PC the first did not work.
- **The manifest** follows the [MCPB manifest specification](https://github.com/modelcontextprotocol/mcpb/blob/main/MANIFEST.md), version 0.3 (a copy dated 2026-10-27). The specification says nothing about a command outside the bundle and does not say whether `entry_point` is required for a binary server.
- **`claude_desktop_config.json` was unchanged through both installs** (same size, date and SHA-256 before the test, with kind A installed, after its removal, and with b2 installed), and listed only `winperf` throughout. It changed once, at 15:27:00, by 124 bytes, at about the time the owner switched user in the app; that is neither an install nor a removal time. Its top-level keys and its one listed server were the same afterwards. Its contents were not read.
- **Lost**: the owner's typed notes for b2 (an accident in the app). The third `server_info` of kind A, after the service was started again, was not taken. b2's install page and removal are recorded from the owner's memory as the same as kind A's.
