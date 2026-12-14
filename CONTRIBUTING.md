# Working agreement

## Branches

- `main` is always buildable and is only changed by pull request.
- One branch per phase: `phase-1-protocol`, `phase-2-collectors`, …
- Fixes outside a phase: `fix/<short-name>`.

## Commits

Small, one idea each, in Conventional Commits form:

```
feat(core): add process sampler
fix(mcp): reject frames over 1 MiB
docs: record protocol notes
test(tools): clamp window_seconds
chore(ci): add asan job
```

## Pull requests

- One PR per phase (large phases may use several).
- The PR description copies the phase's acceptance checklist from `docs/ROADMAP.md`
  and each item is checked with evidence (test name, command output, screenshot).
- CI must be green. Squash-merge, then tag `v0.N.0`.
- **When CI runs** (Phase 13): on a pull request, on a pushed tag `v*`, and by hand
  (`gh workflow run ci --ref main`). Not on a push to `main`. A pull request that changes only
  documents starts no run: `docs/` (but not `docs/schemas/`), a `.md` file in the
  repository's root, `LICENSE`. (A change to `skills/` starts a run since Phase 14: the release
  carries the skill as a zip, which CI packs and checks.) For such a pull request "green" means no run. Anything else,
  `.github/` included, gets the full run. The test `ci_paths` keeps that list and the files
  the build reads in step; change `.github/workflows/ci.yml` and `tests/ci_paths.cmake` together.
- **Before merging, after the last push, check that the branch contains `main`'s head:**

  ```
  gh api "repos/{owner}/{repo}/compare/main...$(git branch --show-current)" --jq .behind_by
  ```

  `0`: the green run tested exactly what the merge produces (a pull request's run tests the
  branch merged with `main`). Any other number: `main` moved; update the branch, push, and wait
  for the new run. `gh` fills in `{owner}` and `{repo}` itself. The branch must be pushed
  first: an unpushed branch answers 404.
- **The tag gets its own full run** from the tagged commit. Wait for it to be green before
  using its files.

## Definition of done for a phase

1. Acceptance checklist complete.
2. Tests added for new behaviour; all tests pass, including the ASan preset.
3. No new compiler or `/analyze` warnings.
4. `CHANGELOG.md` and `docs/STATUS.md` updated.
5. Any change to a tool's inputs or outputs is reflected in `docs/TOOLS.md`.
6. Any change to a locked decision edits `DESIGN.md` in the same PR, with the reason.

**What the changelog's section for a version may say.** That section becomes the release's
notes, word for word, so it says what was done and seen. What no run has shown yet belongs in
`docs/STATUS.md` and in a phase's summary, never in the current version's section of
`CHANGELOG.md`: such a sentence is true while a release is tested and untrue on the day it is
published. `installer\ci\draft-release.ps1` refuses to make a release's notes while the section
holds the words "Not yet shown by any run", and every full CI run makes those notes as a dry
run, so a pull request that leaves the words there fails.

## Issues

Bugs and ideas found mid-phase go into GitHub Issues with a `phase-N` label rather
than being fixed on the spot, unless they block the phase.

## Code rules

See `DESIGN.md` §9. In short: bounded buffers, checked return values, arena memory,
nothing but JSON-RPC on stdout, no runtime PowerShell or WMI.

## Security rules

- No tool may execute commands or accept free-form query strings.
- New inputs need a default, a cap and a test for the cap.
- Text originating from other software is truncated and sanitised before output.
- Anything that changes system state requires an explicit opt-in flag and its own tool.

## Before each push, and before going public

The tracked files must hold nothing personal from the owner's PC (Phase 12a; ROADMAP, "Going
public: the history"). `scripts\privacy-scan.ps1` checks it locally. It stores no names: each run
reads them from Windows and git (the computer name, the account and profile folder names, the
account's full name, git's `user.name` and `user.email`). It reports file names and counts only,
never the text found.

- **Before each push**, from the repository root:
  `powershell -ExecutionPolicy Bypass -File scripts\privacy-scan.ps1`
  It must end with `nothing found` (exit code 0). It searches every tracked file for those names,
  for e-mail addresses (invented and noreply ones kept; third-party licence notices reported
  apart), and for `\Users\<name>\` paths in docs and tests (the tests' invented names kept).
- **Not in CI, and no list of names in the repository:** a check that knew the names would store
  them. Tests and docs use invented names: the PC `FAKEPC`, the people `alice` and `bob`, the
  domains `CONTOSO` and `example.com`, and `<user>` in paths.
- **Before going public**, on the cleaned tree of the new public repository: the scan clean, with
  `-History` reporting no author or committer e-mail that is not a GitHub noreply address; git's
  `user.email` set to the noreply address first; `build\` not tracked.
