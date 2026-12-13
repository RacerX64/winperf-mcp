; winperf-mcp.iss - the installer (Phase 13; DESIGN.md D22 to D24; the screens' text was
; reviewed in build\p13-screens.md before this was written).
;
; Inno Setup is used only as a shell. It shows the screens, unpacks one file and runs that
; file's own commands. Every change to the PC other than unpacking is made by winperf-mcp.exe:
;   --list-clients, --register-client, --verify-install, --uninstall-user   as the person
;   --install-service, --uninstall-service                                  as administrator,
;                                                                           one prompt each
; The shell itself never runs with administrator rights and stops if it has them.
; It downloads nothing and contacts no server: it uses none of Inno Setup's download features.
;
; Built by scripts\build-installer.ps1 (or CI's `installer` job), which passes:
;   /DAppVer=0.14.0            the program's version, from src\version.h
;   /DExePath=<full path>      the winperf-mcp.exe to pack
;   /DTestBuild                only for CI's tests: the packed exe is a debug build, and the
;                              setup accepts /CLIENTFILE= (a planted settings file). A release
;                              build of the program refuses that option, and a released setup
;                              does not have the switch at all.
;   /DBigFont=<points>         only with /DTestBuild, for CI's layout check: larger dialog text.
;   /DSigned                   only in CI's signing job (a tag's run): the compiler signs Setup,
;                              the uninstaller and Setup's temporary copies with the Sign Tool
;                              named wpsign, which the build script defines on its command line
;                              (installer\ci\sign.ps1). Never together with /DTestBuild, except
;                              /DSelfTest: CI's proof of the mechanics with a throwaway
;                              certificate made on the runner.
;
; Pascal notes for a reader new to it: the [Code] section is Pascal Script. "procedure" is a
; function that returns nothing; "var" lists variables before "begin"; strings are in single
; quotes ('' is one quote inside a string); #13#10 is a line break; ":=" assigns, "=" compares.

#ifndef AppVer
  #error Pass /DAppVer=<version> (scripts\build-installer.ps1 does)
#endif
#ifndef ExePath
  #error Pass /DExePath=<full path of winperf-mcp.exe> (scripts\build-installer.ps1 does)
#endif
#ifdef BigFont
  #ifndef TestBuild
    #error /DBigFont is for the layout check of a test build only
  #endif
#endif
#ifdef Signed
  #ifdef TestBuild
    #ifndef SelfTest
      #error A test build is never signed
    #endif
  #endif
#endif

[Setup]
AppId=winperf-mcp
AppName=winperf-mcp
AppVersion={#AppVer}
AppPublisher=RacerX64
AppPublisherURL=https://github.com/RacerX64/winperf-mcp
#ifdef Signed
; Signed by the compiler itself: only then are the uninstaller and the temporary copies of
; Setup signed too (Inno Setup's help, "SignTool"); signing the finished file by hand afterwards
; would leave them unsigned, and Smart App Control blocks an unsigned program outright.
SignTool=wpsign
SignedUninstaller=yes
#endif
; The shell never asks for administrator rights; with them it refuses (InitializeSetup).
PrivilegesRequired=lowest
DefaultDirName={localappdata}\Programs\winperf-mcp
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableWelcomePage=yes
DisableReadyPage=yes
DisableFinishedPage=yes
; No Start menu or desktop entry (screens, decision C): only the "Installed apps" entry.
UninstallDisplayName=winperf-mcp
; The file's properties. (The comment "This installation was built with Inno Setup" and the
; About entry in the title bar's menu are Inno Setup's own and stay, as its licence asks.)
VersionInfoVersion={#AppVer}
VersionInfoProductVersion={#AppVer}
VersionInfoCopyright=RacerX64
VersionInfoDescription=winperf-mcp Setup
UninstallFilesDir={app}
WizardStyle=modern
; A fifth more room than the standard wizard: screen 4 holds a sentence, two apps with a note
; each, and a text box, and it lays itself out from the real height of each text.
; Phase 14: the height gets more than the width (135). With screen 2's longer texts the page
; had 4 units to spare at the normal text size (305 of 309, CI run 49127031778), too little to
; rely on across PCs. A screen too low for the window gets screen 2's second layout.
WizardSizePercent=120,135
Compression=lzma2
SolidCompression=yes
OutputDir=out
#ifdef TestBuild
OutputBaseFilename=winperf-mcp-setup-{#AppVer}-test
#else
OutputBaseFilename=winperf-mcp-setup-{#AppVer}
#endif

#ifdef BigFont
; CI's layout check: the same pages with larger text, as a display set to 150% or 200% gives.
[LangOptions]
DialogFontSize={#BigFont}
#endif

[Files]
Source: "{#ExePath}"; DestDir: "{app}"; DestName: "winperf-mcp.exe"; Flags: ignoreversion

[Messages]
; The uninstaller shows its own list (screen U1) and result (U2); these two are Inno Setup's
; own short messages around them.
ConfirmUninstall=Finish removing %1? This removes the uninstaller itself and its entry in Installed apps.
UninstalledAll=%1's uninstaller has finished.

[Code]
#include "code_common.pas"
#include "code_setup.pas"
#include "code_uninstall.pas"
