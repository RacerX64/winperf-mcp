# installer

The Windows installer for winperf-mcp (Phase 13; DESIGN.md D22 to D25, build\p13-screens.md).
It is an Inno Setup program used only as a shell: it shows the screens, unpacks one file and
runs that file's own commands. Every change to a PC is made by the program, not by the shell.

- `winperf-mcp.iss`, with `code_common.pas`, `code_setup.pas` and `code_uninstall.pas`: the
  installer's script. The screens' text was reviewed before it was written
  (build\p13-screens.md in the owner's working folder; the decisions are in DESIGN.md).
- `..\scripts\build-installer.ps1` builds it into `out\`. It downloads nothing.
- `ci/get-inno.ps1`: CI only. Removes the runner image's own Inno Setup, downloads the pinned
  one and checks it three ways before it is run.
- `ci/sign.ps1`, `ci/check-signed.ps1`, `ci/get-dlib.ps1`, `ci/tag-on-main.ps1`: CI only, for
  signing a release on a tag's run (docs\BUILDING.md, "Signing a release"). Nothing is signed
  on a PC, and no password or key exists.
- `ci/audit.ps1`: CI only. Reads Windows' own record of network connections on the runner, so
  the job can fail if the compiler, a setup or an uninstaller made or attempted one.

The compiler is Inno Setup 6.7.4, pinned. Nothing here downloads it: CI's `installer` job does
that and verifies the file three ways before running it.

Switches that exist only in a test build (`build-installer.ps1 -Test`, which packs the debug
build): `/CLIENTFILE=`, `/ALLOWELEVATEDFORTEST=yes`, `/COPYTEST=yes`, `/LAYOUTCHECK=<file>`,
`/TESTCHOICE=keep` or `remove`, and `/TESTFAIL=` with
`elevated-no`, `elevated-fail`, `afterremoval` or `unpack-afterremoval` for Setup, and `elevated-no`,
`elevated-fail-service-gone` or `elevated-fail-service-stays` for the uninstaller. Each is written between `#ifdef TestBuild` and
`#endif`; CI's `installer_release` job fails if one is found outside, and shows that the real
setup and the release program refuse them.

A script that runs the installer silently reads the first line of the `/RESULT=` file: it is
the answer. Since Phase 14 the exit code of a silent run summarises it: 0 only for a finished
result, 20 for every other first line, and Setup's own codes (1, 3, 7) where it stops before
the end (`GetCustomSetupExitCode` in `code_setup.pas`; the table of every first line and its
code is in `docs\BUILDING.md`; the test `installer_results` keeps the lists in step). In a run
with windows the exit code is not a result. The uninstaller's exit code does not tell a clean
removal from one with something left: read its result to the end. A silent run shows none of the installer's own three message
boxes, with or without `/SUPPRESSMSGBOXES`. Inno Setup's own error box, on a real file error
during the unpack, is suppressed only by `/SUPPRESSMSGBOXES`, so a script passes both
switches: `/VERYSILENT /SUPPRESSMSGBOXES` (corrected 2026-12-12). Started as administrator it refuses: the text goes to the
`/RESULT` file and the log, nothing else is written, and the exit code is 1, for Setup and for
the uninstaller alike.

**How a release is kept free of the test switches.** Their code is between `#ifdef TestBuild`
and `#endif`, and only `build-installer.ps1 -Test` (or `-SelfTest`) defines `TestBuild`, so a
release build does not contain it: `/TESTCHOICE=keep` given to a real setup is an unknown
switch that nothing reads. CI's `installer_release` job proves the first half on every run
(the scan named above) and runs the real setup with `/VERYSILENT /TESTCHOICE=keep
/TESTFAIL=elevated-no`: it must end by itself. On a runner that run is refused as
administrator, as every real setup there is, so the state the switch would act in cannot be
reached in CI with a release build; the laptop reaches it.
