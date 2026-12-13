# get-inno.ps1 - CI only: get the pinned Inno Setup and prove it is the genuine file.
# (Phase 13; docs\DISTRIBUTION_NOTES.md, section G.)
#
# The version, the address and the expected SHA-256 come from the workflow (INNO_VERSION,
# INNO_URL, INNO_SHA256, INNO_PUBLISHER). Nothing is run unless all three checks hold:
#   1. the file's SHA-256 is the one written in the workflow;
#   2. its signature is valid and the signer is named exactly as the publisher;
#   3. GitHub's record says the file was published in that release (gh release verify-asset).
# The runner image's own Inno Setup, whatever its version, is removed first.
#
# -Install also installs it, silently, for the current account, with no desktop icon and no
# file association, and tells later steps where the compiler is (ISCC, INNO_DIR). Without it
# the caller installs the checked file itself (the `installer` job does, inside its audit).
#
# This is the only download in the repository's CI for the installer, and no script that a
# person runs on their own PC downloads anything.
param([switch]$Install)

$ErrorActionPreference = 'Stop'
$sw = [System.Diagnostics.Stopwatch]::StartNew()

foreach ($key in 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1',
                 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1',
                 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1') {
    if (-not (Test-Path $key)) { continue }
    $old = Get-ItemProperty $key
    "the image has Inno Setup $($old.DisplayVersion) in $($old.InstallLocation)"
    $proc = Start-Process -FilePath (Join-Path $old.InstallLocation 'unins000.exe') -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART' -Wait -PassThru
    "its uninstaller exited with $($proc.ExitCode)"
    Start-Sleep -Seconds 3
    if (Test-Path $key) { throw "the image's Inno Setup is still registered at $key" }
}
'no Inno Setup is registered on the runner now'

$file = Join-Path $env:RUNNER_TEMP "innosetup-$($env:INNO_VERSION).exe"
Invoke-WebRequest -Uri $env:INNO_URL -OutFile $file
"downloaded $((Get-Item $file).Length) bytes"

$hash = (Get-FileHash $file -Algorithm SHA256).Hash.ToLower()
if ($hash -ne $env:INNO_SHA256) { throw "SHA-256 is $hash, expected $($env:INNO_SHA256): not run" }
'SHA-256: as written in the workflow'

$sig = Get-AuthenticodeSignature $file
$who = if ($sig.SignerCertificate) { $sig.SignerCertificate.GetNameInfo([System.Security.Cryptography.X509Certificates.X509NameType]::SimpleName, $false) } else { '(none)' }
"signature: $($sig.Status); signed by: $who"
if ($sig.Status -ne 'Valid') { throw "the signature is $($sig.Status): not run" }
if ($who -cne $env:INNO_PUBLISHER) { throw "signed by '$who', expected '$($env:INNO_PUBLISHER)': not run" }

gh release verify-asset is-6_7_4 $file --repo jrsoftware/issrc
if ($LASTEXITCODE -ne 0) { throw "gh release verify-asset exited with ${LASTEXITCODE}: not run" }

"INNO_FILE=$file" >> $env:GITHUB_ENV
"Inno Setup $($env:INNO_VERSION): hash, signature ($who) and release attestation all hold ($([int]$sw.Elapsed.TotalSeconds) s)." >> $env:GITHUB_STEP_SUMMARY

if ($Install) {
    $proc = Start-Process -FilePath $file -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', '/CURRENTUSER', '/TASKS=""' -Wait -PassThru
    if ($proc.ExitCode -ne 0) { throw "the Inno Setup installer exited with $($proc.ExitCode)" }
    $p = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1'
    if ($p.DisplayVersion -ne $env:INNO_VERSION) { throw "installed version is $($p.DisplayVersion), expected $($env:INNO_VERSION)" }
    $dir = $p.InstallLocation.TrimEnd('\')
    "ISCC=$(Join-Path $dir 'ISCC.exe')" >> $env:GITHUB_ENV
    "INNO_DIR=$dir" >> $env:GITHUB_ENV
    "Inno Setup $($p.DisplayVersion) installed in $dir"
}
