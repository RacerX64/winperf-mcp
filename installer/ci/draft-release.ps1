# draft-release.ps1 - what a release holds besides the signed setup, and the one command that
# creates the draft (Phase 14, item 2; build\p14-batch5.md, decisions 3 to 6).
#
# Given a tag and the files other jobs made and verified, this script:
#   1. reads the version from the tag (vX.Y.Z or vX.Y.Z-rcN; anything else is refused);
#   2. proves each file is the one that was verified: its SHA-256 equals the one the job that
#      made it gave. A mismatch stops everything before anything is created;
#   3. checks that the version agrees: the setup's file name, the program's own --version
#      (when -Exe is given), and a section "## vX.Y.Z" in the changelog that is not empty.
#      For a release that is not an rc, that section may not hold the words "Not yet shown by
#      any run": a sentence that is true while a release is tested and untrue on the day it
#      is published (the design reviewer, 2026-12-13). An rc's notes carry it as it is;
#   4. writes server.json, the entry for the official MCP Registry, for the bundle and this tag
#      (scripts\package-bundle.ps1, which also checks it), then SHA256SUMS.txt from the four
#      files, and checks that against them;
#   5. writes the release notes (below);
#   6. creates the draft with gh, then reads it back and compares each attached file's name
#      and size. With -DryRun it prints the exact command and creates nothing.
#
# It never publishes: the owner does, by hand, after the gate. And it never talks to the MCP
# Registry: server.json is a file of the release, which the owner publishes there by hand,
# later, and never for an rc (0.14.1; the design reviewer, 2026-12-15).
#
# What it takes from outside the repository: the tag's name, the repository's name and two
# SHA-256 values. Each is matched against a fixed shape before it is used, and none of them is
# ever put into a command line as text: gh gets its arguments as a list. gh is the only
# program here that talks to GitHub.
#
# SHA256SUMS.txt: one line per file, 64 lowercase hex digits, two spaces, the file's name;
# ASCII, LF line ends, sorted by name. The form "sha256sum -c" reads.
#
# The notes: a line for the publisher that the owner writes by hand (a placeholder in capitals
# until then; nothing in the repository or in CI holds that name), what this is, the files,
# how to check a download, then the changelog's section as it is in the file. For an -rc tag:
# marked as a pre-release, a first line saying it is a test and not for installing, and no
# publisher line.
#
#   installer\ci\draft-release.ps1 -Tag v0.14.0 -Repo owner/name -Setup <exe> -SetupSha256 <hex>
#       -SkillZip <zip> -SkillSha256 <hex> -Bundle <mcpb> -BundleSha256 <hex>
#       [-Exe <winperf-mcp.exe>] [-Changelog <file>]
#       -OutDir <dir> [-DryRun]
#   installer\ci\draft-release.ps1 -SelfTest <dir>      (ctest: release_files)
#
# Works in Windows PowerShell 5.1 and in PowerShell 7. ASCII, CRLF. Exit code 0, or 1 with the
# reason on the last line.
param(
    [string]$Tag,
    [string]$Repo,
    [string]$Setup,
    [string]$SetupSha256,
    [string]$SkillZip,
    [string]$SkillSha256,
    [string]$Bundle,
    [string]$BundleSha256,
    [string]$Exe,
    [string]$Changelog,
    [string]$OutDir,
    [switch]$DryRun,
    [string]$SelfTest
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Placeholder = '**PUBLISHER: [THE OWNER WRITES THIS LINE BY HAND BEFORE PUBLISHING. A RELEASE THAT STILL SHOWS THIS SENTENCE IS NOT FINISHED.]**'
$RcLine = '**A test of the release pipeline. Not for installing. This draft is deleted after the test.**'

function Full([string]$path) {
    if (-not $path) { return $path }
    return $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($path)
}

# The SHA-256 of a file, in lowercase hex. Not Get-FileHash: in CI run 49135683789 Windows
# PowerShell 5.1, started by ctest, said that command "is not recognized", in all three build
# jobs, while the same command worked in a step that started 5.1 directly. The likely reason
# (not proven): ctest was started by PowerShell 7, and 5.1 then inherits a module path under
# which it cannot load the script functions of its own utility module, of which Get-FileHash
# is one. The .NET class needs no module.
function Sha256([string]$path) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $stream = [System.IO.File]::OpenRead($path)
    try { $bytes = $sha.ComputeHash($stream) } finally { $stream.Dispose(); $sha.Dispose() }
    return ([System.BitConverter]::ToString($bytes)).Replace('-', '').ToLower()
}

function Number([long]$n) { return [string]::Format([System.Globalization.CultureInfo]::InvariantCulture, '{0:N0}', $n) }

# The section of the changelog for one version: the lines after "## v<version>" up to the next
# "## " heading, without the empty lines at its two ends. Throws when it is missing or empty.
function Get-ChangelogSection([string]$path, [string]$version) {
    if (-not (Test-Path $path)) { throw "the changelog is not there: $path" }
    $lines = [System.IO.File]::ReadAllText($path, [System.Text.Encoding]::UTF8) -split "`r?`n"
    $start = -1
    $pattern = '^## v' + [regex]::Escape($version) + '(\s|$)'
    for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match $pattern) { $start = $i; break } }
    if ($start -lt 0) { throw "the changelog has no section for this version (a line beginning ""## v$version"")" }
    $end = $lines.Count
    for ($i = $start + 1; $i -lt $lines.Count; $i++) { if ($lines[$i] -match '^## ') { $end = $i; break } }
    $first = $start + 1
    $last = $end - 1
    while ($first -le $last -and $lines[$first].Trim() -eq '') { $first++ }
    while ($last -ge $first -and $lines[$last].Trim() -eq '') { $last-- }
    if ($last -lt $first) { throw "the changelog's section for v$version is empty" }
    return ($lines[$first..$last] -join "`n")
}

# Everything but the call to gh. Returns what was decided and written; throws with the reason.
function New-Draft($p) {
    if ($p.Tag -notmatch '^v(\d{1,3}\.\d{1,3}\.\d{1,3})(-rc\d{1,2})?$') { throw "the tag is not vX.Y.Z or vX.Y.Z-rcN: nothing is done for it" }
    $version = $Matches[1]
    $isRc = [bool]$Matches[2]
    if ($p.Repo -notmatch '^[A-Za-z0-9][A-Za-z0-9-]{0,38}/[A-Za-z0-9._-]{1,100}$') { throw 'the repository is not named as owner/name' }
    foreach ($h in @($p.SetupSha256, $p.SkillSha256, $p.BundleSha256)) { if ($h -notmatch '^[0-9a-f]{64}$') { throw 'a SHA-256 given to this script is not 64 lowercase hex digits' } }
    foreach ($f in @($p.Setup, $p.SkillZip, $p.Bundle)) { if (-not $f -or -not (Test-Path $f)) { throw "a file to attach is not there: $f" } }

    # 2. the files are the ones that were verified
    $setupName = Split-Path -Leaf $p.Setup
    $zipName = Split-Path -Leaf $p.SkillZip
    $got = Sha256 $p.Setup
    if ($got -ne $p.SetupSha256) { throw "$setupName is not the file the signing job verified: SHA-256 $got here, $($p.SetupSha256) there. Nothing was created" }
    $got = Sha256 $p.SkillZip
    if ($got -ne $p.SkillSha256) { throw "$zipName is not the file that was packed and checked: SHA-256 $got here, $($p.SkillSha256) there. Nothing was created" }
    $bundleName = Split-Path -Leaf $p.Bundle
    $got = Sha256 $p.Bundle
    if ($got -ne $p.BundleSha256) { throw "$bundleName is not the bundle that was packed and checked: SHA-256 $got here, $($p.BundleSha256) there. Nothing was created" }

    # 3. the version agrees
    if ($setupName -cne "winperf-mcp-setup-$version.exe") { throw "the setup is named $setupName, and the tag says winperf-mcp-setup-$version.exe" }
    if ($zipName -cne 'winperf-diagnostics-skill.zip') { throw "the skill's zip is named $zipName, expected winperf-diagnostics-skill.zip" }
    if ($bundleName -cne "winperf-mcp-$version.mcpb") { throw "the bundle is named $bundleName, and the tag says winperf-mcp-$version.mcpb" }
    if ($p.Exe) {
        if (-not (Test-Path $p.Exe)) { throw "the program is not there: $($p.Exe)" }
        $said = (& $p.Exe --version | Out-String).Trim()
        if ($said -notmatch ('(^|[^0-9.])' + [regex]::Escape($version) + '($|[^0-9.])')) { throw "the program's --version says [$said], and the tag says $version" }
    }
    $section = Get-ChangelogSection $p.Changelog $version
    if (-not $isRc -and $section -cmatch 'Not yet shown by any run') { throw "the changelog's section for v$version still holds a sentence beginning ""Not yet shown by any run"". It was true while the release was tested and would be untrue in the notes of the release itself: take it out of the changelog before the tag. Nothing was created" }

    # 4. server.json for the bundle and this tag, written and checked by the script that packs
    #    the bundle (one place knows the registry's rules). Then SHA256SUMS.txt, from the four
    #    files, read back and checked.
    if (-not (Test-Path $p.OutDir)) { New-Item -ItemType Directory -Path $p.OutDir -Force | Out-Null }
    $serverJson = Join-Path $p.OutDir 'server.json'
    $packer = Join-Path (Join-Path $root 'scripts') 'package-bundle.ps1'
    $shell = (Get-Process -Id $PID).Path
    $said = (& $shell -NoProfile -ExecutionPolicy Bypass -File $packer -ServerJson $serverJson -Bundle $p.Bundle -Tag $p.Tag | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $serverJson)) { throw "server.json could not be made, or is not right: $said" }
    $files = @($p.Setup, $p.SkillZip, $p.Bundle, $serverJson) | Sort-Object { Split-Path -Leaf $_ }
    $sumsPath = Join-Path $p.OutDir 'SHA256SUMS.txt'
    $text = ''
    foreach ($f in $files) { $text += (Sha256 $f) + '  ' + (Split-Path -Leaf $f) + "`n" }
    [System.IO.File]::WriteAllText($sumsPath, $text, (New-Object System.Text.ASCIIEncoding))
    $problems = @(Test-Sums $sumsPath $files)
    if ($problems.Count -gt 0) { throw "SHA256SUMS.txt is not right: $($problems -join '. ')" }

    # 5. the notes
    $guide = "https://github.com/$($p.Repo)/blob/$($p.Tag)/docs/INSTALL.md"
    $n = New-Object 'System.Collections.Generic.List[string]'
    if ($isRc) { $n.Add($RcLine) } else { $n.Add($Placeholder) }
    $n.Add('')
    $n.Add("winperf-mcp lets your AI assistant measure a Windows PC: what is using the processor, memory, disk, graphics card and network, and what Windows recorded when something went wrong. It only reads, and it sends nothing over the network unless you switch on its one optional test. To install, update or remove it, follow [the guide]($guide).")
    $n.Add('')
    $n.Add('## Files')
    $n.Add('')
    $n.Add('| File | What it is | Size |')
    $n.Add('|---|---|---|')
    $n.Add("| ``$setupName`` | the installer, signed | $(Number (Get-Item $p.Setup).Length) bytes |")
    $n.Add("| ``$zipName`` | an optional skill for your assistant (the guide, section 6) | $(Number (Get-Item $p.SkillZip).Length) bytes |")
    $n.Add("| ``$bundleName`` | the same signed program as a bundle (.mcpb) for AI apps that install bundles; it runs without the background service, so without history | $(Number (Get-Item $p.Bundle).Length) bytes |")
    $n.Add("| ``server.json`` | the description of that bundle for the MCP Registry; nothing to install | $(Number (Get-Item $serverJson).Length) bytes |")
    $n.Add('| `SHA256SUMS.txt` | the SHA-256 of the files above | |')
    $n.Add('')
    $n.Add('## Check your download')
    $n.Add('')
    $n.Add('In PowerShell, in the folder you downloaded to:')
    $n.Add('')
    $n.Add('```')
    $n.Add("Get-FileHash .\$setupName -Algorithm SHA256")
    $n.Add('```')
    $n.Add('')
    if ($isRc) {
        $n.Add('The value it prints must be the one beside that file''s name in `SHA256SUMS.txt`, in capitals or not.')
    } else {
        $n.Add('The value it prints must be the one beside that file''s name in `SHA256SUMS.txt`, in capitals or not. Then check the signature (File Explorer: right-click the installer, Properties, Digital Signatures): the signer must be the publisher named at the top of these notes. If it is another name, or there is no signature, do not run the file.')
    }
    $n.Add('')
    $n.Add('The "Source code" archives listed with this release are added by GitHub itself. They are not in `SHA256SUMS.txt`.')
    $n.Add('')
    $n.Add('## What changed')
    $n.Add('')
    $n.Add($section)
    $notesPath = Join-Path $p.OutDir 'release-notes.md'
    [System.IO.File]::WriteAllText($notesPath, (($n.ToArray() -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))

    # 6. the command, as a list of arguments
    $arguments = New-Object 'System.Collections.Generic.List[string]'
    foreach ($a in @('release', 'create', $p.Tag, '--repo', $p.Repo, '--draft', '--verify-tag', '--title', "winperf-mcp $version$(if ($isRc) { ' (' + $p.Tag + ', a test)' })", '--notes-file', $notesPath)) { $arguments.Add($a) }
    if ($isRc) { $arguments.Add('--prerelease') }
    foreach ($f in $files) { $arguments.Add($f) }
    $arguments.Add($sumsPath)
    return [pscustomobject]@{ Version = $version; IsRc = $isRc; Sums = $sumsPath; Notes = $notesPath; Arguments = $arguments.ToArray(); Attached = @($files) + @($sumsPath) }
}

# The problems of a SHA256SUMS.txt against the files it should list. Empty when it is right.
function Test-Sums([string]$sumsPath, $files) {
    $problems = New-Object 'System.Collections.Generic.List[string]'
    $bytes = [System.IO.File]::ReadAllBytes($sumsPath)
    foreach ($b in $bytes) { if ($b -eq 13) { $problems.Add('it has a carriage return (line ends must be LF)'); break } }
    foreach ($b in $bytes) { if ($b -gt 126 -or ($b -lt 32 -and $b -ne 10)) { $problems.Add('it holds a byte that is not plain ASCII'); break } }
    if ($bytes.Length -eq 0 -or $bytes[$bytes.Length - 1] -ne 10) { $problems.Add('its last line does not end with a line feed') }
    $lines = @(([System.Text.Encoding]::ASCII.GetString($bytes)).Split("`n") | Where-Object { $_ -ne '' })
    $names = New-Object 'System.Collections.Generic.List[string]'
    foreach ($line in $lines) {
        if ($line -cnotmatch '^([0-9a-f]{64})  ([A-Za-z0-9._-]+)$') { $problems.Add("a line is not <64 lowercase hex digits><two spaces><file name>: $line"); continue }
        $names.Add($Matches[2])
        $hash = $Matches[1]
        $name = $Matches[2]
        $file = @($files | Where-Object { (Split-Path -Leaf $_) -ceq $name })
        if ($file.Count -ne 1) { $problems.Add("it lists $name, which is not one of the files to attach"); continue }
        if ((Sha256 $file[0]) -ne $hash) { $problems.Add("the SHA-256 it gives for $name is not that file's") }
    }
    foreach ($f in $files) { if (-not $names.Contains((Split-Path -Leaf $f))) { $problems.Add("it does not list $(Split-Path -Leaf $f)") } }
    $sorted = @($names.ToArray() | Sort-Object)
    if (($sorted -join '|') -cne ($names.ToArray() -join '|')) { $problems.Add('its lines are not sorted by file name') }
    return $problems.ToArray()
}

# The command as a person would type it, for the dry run and the log.
function Show-Command($arguments) {
    $shown = foreach ($a in $arguments) { if ($a -match '[\s()]') { '"' + $a + '"' } else { $a } }
    return 'gh ' + ($shown -join ' ')
}

if ($SelfTest) {
    $dir = Full $SelfTest
    if (Test-Path $dir) { Get-ChildItem $dir -Recurse -File | Remove-Item -Force }
    New-Item -ItemType Directory -Path $dir -Force | Out-Null
    $sample = Join-Path (Join-Path (Join-Path $root 'tests') 'release') 'CHANGELOG-sample.md'
    $setupPath = Join-Path $dir 'winperf-mcp-setup-9.9.9.exe'
    $zipPath = Join-Path $dir 'winperf-diagnostics-skill.zip'
    $bundlePath = Join-Path $dir 'winperf-mcp-9.9.9.mcpb'
    [System.IO.File]::WriteAllBytes($setupPath, [System.Text.Encoding]::ASCII.GetBytes('not a real setup, only bytes to hash'))
    [System.IO.File]::WriteAllBytes($zipPath, [System.Text.Encoding]::ASCII.GetBytes('not a real zip, only bytes to hash'))
    [System.IO.File]::WriteAllBytes($bundlePath, [System.Text.Encoding]::ASCII.GetBytes('not a real bundle, only bytes to hash'))
    $base = @{ Tag = 'v9.9.9'; Repo = 'someone/winperf-mcp'; Setup = $setupPath; SetupSha256 = (Sha256 $setupPath); SkillZip = $zipPath; SkillSha256 = (Sha256 $zipPath); Bundle = $bundlePath; BundleSha256 = (Sha256 $bundlePath); Exe = ''; Changelog = $sample; OutDir = (Join-Path $dir 'out') }
    # A setup and a bundle named for another version, so that a later check is what stops the run.
    function Use-Version($try, [string]$v) {
        $try.Setup = Join-Path $dir "winperf-mcp-setup-$v.exe"
        [System.IO.File]::WriteAllBytes($try.Setup, [System.Text.Encoding]::ASCII.GetBytes("the setup of $v"))
        $try.SetupSha256 = Sha256 $try.Setup
        $try.Bundle = Join-Path $dir "winperf-mcp-$v.mcpb"
        [System.IO.File]::WriteAllBytes($try.Bundle, [System.Text.Encoding]::ASCII.GetBytes("the bundle of $v"))
        $try.BundleSha256 = Sha256 $try.Bundle
    }
    function Expect([string]$label, [bool]$ok, [string]$detail) {
        if ($ok) { "release files self-test: ok, $label" } else { $script:failedCount++; "release files self-test: WRONG, $label $detail" }
    }
    $script:failedCount = 0

    # a release
    $d = New-Draft $base
    $sums = [System.IO.File]::ReadAllText($d.Sums)
    $madeJson = Join-Path $base.OutDir 'server.json'
    $want = (Sha256 $madeJson) + "  server.json`n" + (Sha256 $zipPath) + "  winperf-diagnostics-skill.zip`n" + (Sha256 $bundlePath) + "  winperf-mcp-9.9.9.mcpb`n" + (Sha256 $setupPath) + "  winperf-mcp-setup-9.9.9.exe`n"
    Expect 'SHA256SUMS.txt is four lines in sha256sum form, sorted by name, LF' ($sums -ceq $want) "[$sums]"
    $json = [System.IO.File]::ReadAllText($madeJson) | ConvertFrom-Json
    Expect 'server.json names the bundle at its address in this release, with its SHA-256, and the tag''s version' ($json.version -ceq '9.9.9' -and $json.packages[0].identifier -ceq 'https://github.com/RacerX64/winperf-mcp/releases/download/v9.9.9/winperf-mcp-9.9.9.mcpb' -and $json.packages[0].fileSha256 -ceq (Sha256 $bundlePath)) "[$($json.packages[0].identifier)]"
    $notes = [System.IO.File]::ReadAllText($d.Notes, [System.Text.Encoding]::UTF8)
    $noteLines = $notes -split "`n"
    Expect 'the notes begin with the publisher placeholder, in capitals' ($noteLines[0] -ceq $Placeholder) "[$($noteLines[0])]"
    Expect 'the notes link the guide at the tag' ($notes.Contains('https://github.com/someone/winperf-mcp/blob/v9.9.9/docs/INSTALL.md')) ''
    Expect 'the notes name the four files and the checksums file' ($notes.Contains('`winperf-mcp-setup-9.9.9.exe`') -and $notes.Contains('`winperf-diagnostics-skill.zip`') -and $notes.Contains('`winperf-mcp-9.9.9.mcpb`') -and $notes.Contains('`server.json`') -and $notes.Contains('`SHA256SUMS.txt`')) ''
    Expect 'the notes hold the section of 9.9.9, whole' ($notes.Contains("For people installing it: nothing changes for you.") -and $notes.Contains('- The second line, with `code` and a | bar.') -and $notes.Contains("It belongs to 9.9.9.`n")) ''
    Expect 'the notes say that it only reads, and name the one optional network test' ($notes.Contains('It only reads, and it sends nothing over the network unless you switch on its one optional test.') -and -not $notes.Contains('sends nothing anywhere')) ''
    Expect 'the notes hold nothing of another version' (-not $notes.Contains('9.9.8') -and -not $notes.Contains('## v9.9.9')) ''
    Expect 'the notes have no carriage return and no byte order mark' (-not $notes.Contains("`r") -and [System.IO.File]::ReadAllBytes($d.Notes)[0] -ne 0xEF) ''
    $gotArguments = $d.Arguments -join ' | '
    $wantArguments = @('release', 'create', 'v9.9.9', '--repo', 'someone/winperf-mcp', '--draft', '--verify-tag', '--title', 'winperf-mcp 9.9.9', '--notes-file', $d.Notes, $madeJson, $zipPath, $bundlePath, $setupPath, $d.Sums) -join ' | '
    Expect 'the command is a draft, verifies the tag, and attaches server.json, the zip, the bundle, the setup and the sums' ($gotArguments -ceq $wantArguments) "`n   got  $gotArguments`n   want $wantArguments"
    $command = Show-Command $d.Arguments
    Expect 'the command as printed begins: gh release create v9.9.9 ... --title "winperf-mcp 9.9.9"' ($command.StartsWith('gh release create v9.9.9 --repo someone/winperf-mcp --draft --verify-tag --title "winperf-mcp 9.9.9" --notes-file ')) "[$command]"
    Expect 'the command never publishes' (-not ($d.Arguments -contains '--latest') -and ($d.Arguments -contains '--draft') -and -not ($d.Arguments -contains '--prerelease')) ''

    # an rc
    $rc = $base.Clone(); $rc.Tag = 'v9.9.9-rc1'; $rc.OutDir = Join-Path $dir 'out-rc'
    $d = New-Draft $rc
    $notes = [System.IO.File]::ReadAllText($d.Notes, [System.Text.Encoding]::UTF8)
    Expect 'an rc: the notes begin by saying it is a test and not for installing' (($notes -split "`n")[0] -ceq $RcLine) ''
    Expect 'an rc: no publisher line' (-not $notes.Contains('PUBLISHER')) ''
    Expect 'an rc: marked as a pre-release, still a draft' (($d.Arguments -contains '--prerelease') -and ($d.Arguments -contains '--draft')) ''
    Expect 'an rc: the title says it is a test' (($d.Arguments -contains 'winperf-mcp 9.9.9 (v9.9.9-rc1, a test)')) ''
    $json = [System.IO.File]::ReadAllText((Join-Path $rc.OutDir 'server.json')) | ConvertFrom-Json
    Expect 'an rc: server.json carries the rc''s own version and address (it is never published to the registry)' ($json.version -ceq '9.9.9-rc1' -and $json.packages[0].identifier.Contains('/download/v9.9.9-rc1/')) "[$($json.version)]"

    # an rc of a version whose section still says what no run has shown: the notes carry it
    $rc = $base.Clone(); $rc.Tag = 'v9.9.4-rc1'; $rc.OutDir = Join-Path $dir 'out-rc-not-yet'
    Use-Version $rc '9.9.4'
    $d = New-Draft $rc
    $notes = [System.IO.File]::ReadAllText($d.Notes, [System.Text.Encoding]::UTF8)
    Expect 'an rc: a section that says "Not yet shown by any run" is carried as it is' ($notes.Contains('**Not yet shown by any run** when this was written: the gate.')) ''

    # refusals: each must stop with its own reason, before the next step
    $refusals = [ordered]@{
        'a tag that is not a version'             = @{ Change = @{ Tag = 'main' }; Want = 'the tag is not vX\.Y\.Z' }
        'a tag with two parts'                    = @{ Change = @{ Tag = 'v9.9' }; Want = 'the tag is not vX\.Y\.Z' }
        'a tag with something after the version'  = @{ Change = @{ Tag = 'v9.9.9; echo x' }; Want = 'the tag is not vX\.Y\.Z' }
        'a tag with a quote'                      = @{ Change = @{ Tag = 'v9.9.9"' }; Want = 'the tag is not vX\.Y\.Z' }
        'a repository that is not owner/name'     = @{ Change = @{ Repo = 'someone/winperf-mcp --latest' }; Want = 'not named as owner/name' }
        'the setup is not the verified file'      = @{ Change = @{ SetupSha256 = ('0' * 64) }; Want = 'is not the file the signing job verified' }
        'the zip is not the checked file'         = @{ Change = @{ SkillSha256 = ('f' * 64) }; Want = 'is not the file that was packed and checked' }
        'the bundle is not the checked file'      = @{ Change = @{ BundleSha256 = ('e' * 64) }; Want = 'is not the bundle that was packed and checked' }
        'the bundle is missing'                   = @{ Change = @{ Bundle = (Join-Path $dir 'nothing-here.mcpb') }; Want = 'a file to attach is not there' }
        'the bundle is named for another version' = @{ Change = @{ Bundle = 'other-name' }; Want = 'the bundle is named winperf-mcp-9\.9\.8\.mcpb, and the tag says winperf-mcp-9\.9\.9\.mcpb' }
        'a SHA-256 in capitals or too short'      = @{ Change = @{ SetupSha256 = 'ABC' }; Want = 'not 64 lowercase hex digits' }
        'the tag names another version'           = @{ Change = @{ Tag = 'v9.9.8' }; Want = 'the tag says winperf-mcp-setup-9\.9\.8\.exe' }
        'the changelog has no such section'       = @{ Change = @{ Tag = 'v9.9.5'; Setup = '9.9.5' }; Want = 'has no section for this version' }
        'the changelog''s section is empty'        = @{ Change = @{ Tag = 'v9.9.7'; Setup = '9.9.7' }; Want = 'section for v9\.9\.7 is empty' }
        'a release whose section still says what no run has shown' = @{ Change = @{ Tag = 'v9.9.4'; Setup = '9.9.4' }; Want = 'section for v9\.9\.4 still holds a sentence beginning "Not yet shown by any run"' }
        'the setup is missing'                    = @{ Change = @{ Setup = (Join-Path $dir 'nothing-here.exe') }; Want = 'a file to attach is not there' }
    }
    foreach ($label in $refusals.Keys) {
        $try = $base.Clone()
        $try.OutDir = Join-Path $dir 'out-refused'
        foreach ($k in $refusals[$label].Change.Keys) { $try[$k] = $refusals[$label].Change[$k] }
        # a version given as Setup: a setup of that name is made, so that the changelog is what stops it
        if ($try.Setup -match '^\d+\.\d+\.\d+$') { Use-Version $try $try.Setup }
        if ($try.Bundle -eq 'other-name') {
            $try.Bundle = Join-Path $dir 'winperf-mcp-9.9.8.mcpb'
            [System.IO.File]::WriteAllBytes($try.Bundle, [System.Text.Encoding]::ASCII.GetBytes('a bundle of another version'))
            $try.BundleSha256 = Sha256 $try.Bundle
        }
        $said = ''
        try { $null = New-Draft $try; $said = '(it was not refused)' } catch { $said = $_.Exception.Message }
        Expect "refused: $label" ($said -match $refusals[$label].Want) "-> $said"
        if ($label -match 'verified|checked|no run has shown|another version') { Expect "  and nothing was written for it" (-not (Test-Path (Join-Path $dir 'out-refused'))) '' }
    }
    # the last section of a file, with no heading after it
    $last = Get-ChangelogSection $sample '9.9.6'
    Expect 'the last section of the changelog is read to the end of the file' ($last -ceq '- The last section, with no heading after it.') "[$last]"
    # a wrong SHA256SUMS.txt is seen
    $bad = Join-Path $dir 'bad-sums.txt'
    [System.IO.File]::WriteAllText($bad, ((Sha256 $setupPath).ToUpper() + "  winperf-mcp-setup-9.9.9.exe`r`n"), (New-Object System.Text.ASCIIEncoding))
    $found = @(Test-Sums $bad @($setupPath, $zipPath))
    Expect 'a checksums file in capitals, with CRLF and a file missing is refused for each' (($found -join '|') -match 'carriage return' -and ($found -join '|') -match 'not <64 lowercase' -and ($found -join '|') -match 'does not list winperf-diagnostics-skill\.zip') "-> $($found -join ' | ')"

    if ($script:failedCount -gt 0) { "release files self-test: $($script:failedCount) check(s) WRONG"; exit 1 }
    'release files self-test: ok (a release with its server.json, two rcs, 16 refusals, the changelog''s last section, a wrong checksums file)'
    exit 0
}

try {
    if (-not $Changelog) { $Changelog = Join-Path $root 'CHANGELOG.md' }
    $p = @{ Tag = $Tag; Repo = $Repo; Setup = (Full $Setup); SetupSha256 = $SetupSha256; SkillZip = (Full $SkillZip); SkillSha256 = $SkillSha256; Bundle = (Full $Bundle); BundleSha256 = $BundleSha256; Exe = (Full $Exe); Changelog = (Full $Changelog); OutDir = (Full $OutDir) }
    if (-not $p.OutDir) { throw 'give -OutDir <dir>' }
    $d = New-Draft $p
    "the tag $Tag is version $($d.Version)$(if ($d.IsRc) { ', a test of the pipeline (pre-release)' })"
    'each file is the one that was verified (SHA-256 equal); the version agrees in the tag, the setup''s name' + $(if ($p.Exe) { ', the program''s --version' }) + ' and the changelog'
    '--- SHA256SUMS.txt ---'
    Get-Content $d.Sums
    '--- the notes ---'
    Get-Content $d.Notes -Encoding UTF8
    '--- the command ---'
    Show-Command $d.Arguments
    if ($DryRun) {
        'DRY RUN: nothing was created. The command above is what a tag''s run would run.'
        exit 0
    }
    & gh @($d.Arguments)
    if ($LASTEXITCODE -ne 0) { throw "gh release create exited with $LASTEXITCODE" }
    # read the draft back: every file attached, by name and size
    $json = (& gh release view $Tag --repo $Repo --json 'assets,isDraft,url' | Out-String)
    if ($LASTEXITCODE -ne 0) { throw "gh release view exited with $LASTEXITCODE" }
    $view = $json | ConvertFrom-Json
    if (-not $view.isDraft) { throw 'the release is not a draft' }
    foreach ($f in $d.Attached) {
        $name = Split-Path -Leaf $f
        $asset = @($view.assets | Where-Object { $_.name -ceq $name })
        if ($asset.Count -ne 1) { throw "the draft does not hold $name" }
        if ([long]$asset[0].size -ne (Get-Item $f).Length) { throw "the draft's $name is $($asset[0].size) bytes, the file here is $((Get-Item $f).Length)" }
    }
    if (@($view.assets).Count -ne @($d.Attached).Count) { throw "the draft holds $(@($view.assets).Count) files, $(@($d.Attached).Count) were attached" }
    "the draft holds the $(@($d.Attached).Count) files, each by name and size: $($view.url)"
    'It is a draft. The owner publishes it by hand after the gate.'
    exit 0
} catch {
    "draft-release: $($_.Exception.Message)"
    exit 1
}
