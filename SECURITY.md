# Security

winperf-mcp is one person's project. It reads a PC's performance data for an AI assistant, and
part of it can run as a Windows service, so a mistake in it matters. If you have found one,
thank you for telling me before telling everyone.

## Report it privately

**Do not open an issue**: issues are public.

On GitHub, use **[Report a vulnerability](../../security/advisories/new)**. The same form is
reached from the repository's Security tab (GitHub has also labelled it "Security and
quality"), with the button "Report a vulnerability". You need to be signed in to GitHub. What you write
there is seen only by you and the maintainer until a fix is published.

If that button is not there, open an issue that says only "I have a security report" and
nothing about the problem, and you will be told where to send it.

This is a one-person project. Every report is read and answered as soon as possible; no time
is guaranteed.

## What counts

Anything that breaks one of the promises in [PRIVACY.md](PRIVACY.md) or in the installer's
screens, for example:

- a tool, or anything an assistant can send to the program, that makes it change something on
  the PC, run a command, or read with more rights than the person who started it;
- the program, the service or the installer sending anything over the network, other than the
  one optional test a person switches on;
- a tool's answer or a log showing what PRIVACY.md says is masked or never shown;
- another account on the PC, or anything from the network, being able to use the background
  service, or the service doing something its cut-down rights should prevent;
- the installer or the uninstaller changing another program's settings beyond its one entry,
  removing an entry it did not write, or being made to run something with an administrator's
  rights that the person did not see named in Windows' prompt;
- a file in a release that is not the one built and signed by this repository's workflow.

Not a security report, but welcome as an ordinary issue: an assistant giving wrong advice from
correct measurements; and the gaps PRIVACY.md already lists under "What the masks do not
catch", unless you have found a new one.

## What to include

- the version, and whether the background service is installed;
- what you did, step by step, and what happened;
- what someone could do with it, as far as you can tell;
- a diagnostics file if it helps (`winperf-mcp.exe --diagnostics` and a new file's name): it
  leaves out names, folders and addresses, and in a private report it is seen only by the
  maintainer.

Please do not test against a PC that is not yours.

## Which versions

Only the latest release is fixed. There is no update check in the program (it contacts no
server), so a fix reaches people only when they install the newer release: the release's notes
will say when one fixes a security problem.
