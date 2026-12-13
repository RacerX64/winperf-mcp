# package-skill.ps1 - pack the skill for a release, and check the packed file (Phase 14, item 2;
# build\p14-batch5.md, decision 8).
#
# A release carries winperf-diagnostics-skill.zip: one folder, winperf-diagnostics, holding
# what skills\winperf-diagnostics holds in the tree. A person adds that zip to their assistant
# as it is, so its shape is checked here and not on their PC.
#
#   scripts\package-skill.ps1 -Out <zip>      pack, then check what was packed
#   scripts\package-skill.ps1 -Check <zip>    check a zip that exists
#   scripts\package-skill.ps1 -SelfTest <dir> the check must refuse each of several wrong
#                                             zips made in <dir>, and pass a right one (ctest)
#   -ShowCompressArchive                      with -Out: also say what Compress-Archive would
#                                             have written on this PowerShell (it is not used)
#
# The zip is written entry by entry, with "/" in every entry name. Compress-Archive is not
# used: the zip's shape should not depend on which PowerShell packs it.
#
# The same tree gives the same bytes (the design reviewer, 2026-12-13), so that anyone can
# rebuild the zip from a tag and compare its SHA-256 with the release's:
#   - each entry's time is the time of the commit that is checked out (git's committer time,
#     as UTC), or -EntryTime <seconds since 1970> when given. Not the time of packing;
#   - the files are not compressed (the "no compression" level): compressed bytes depend on
#     which version of .NET does the compressing. The skill is a few kilobytes of text;
#   - the entries are in the order of their names, compared byte by byte.
# What is released is packed by Windows PowerShell 5.1 (CI, and docs\BUILDING.md's line for
# rebuilding it). PowerShell 7 may write other bytes around the same files; CI prints
# whether it does.
#
# The check (the design reviewer, 2026-12-13):
#   - every entry is under the one top-level folder winperf-diagnostics/
#   - no entry name holds a backslash, a colon, a ".." part or a leading "/"
#   - winperf-diagnostics/SKILL.md is there, begins with front matter, and that front matter
#     has "name: winperf-diagnostics" and a description that is not empty
#   - name is at most 64 characters and description at most 1024. These are Claude's limits
#     for a skill, as given by the design reviewer on 2026-12-13 (the skill then had a name of
#     19 and a description of 195). The proof is the upload of the released zip on the
#     second laptop, at the gate
#   - each file in the zip is byte for byte the file in the tree, and no file is missing
#
# Works in Windows PowerShell 5.1 and in PowerShell 7. ASCII, CRLF. Exit code 0 when the zip
# is right, 1 when it is not or could not be made.
param(
    [string]$Out,
    [string]$Check,
    [string]$SelfTest,
    [string]$Source,
    [string]$EntryTime,
    [switch]$ShowCompressArchive
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$FolderName = 'winperf-diagnostics'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Source) { $Source = Join-Path (Join-Path $root 'skills') $FolderName }

# .NET reads a relative path from the process's folder, PowerShell from its own location, and
# the two can differ. Every path given to this script is made a full path first.
function Full([string]$path) {
    if (-not $path) { return $path }
    return $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($path)
}
$Out = Full $Out
$Check = Full $Check
$SelfTest = Full $SelfTest
$Source = Full $Source
if (-not (Test-Path $Source)) { "the skill's folder is not there: $Source"; exit 1 }
$script:Code = 0

# The files of the skill, as (name inside the zip, full path), sorted by name.
function Get-SkillFiles([string]$dir) {
    $base = (Resolve-Path $dir).Path.TrimEnd('\') + '\'
    $list = New-Object 'System.Collections.Generic.List[object]'
    foreach ($f in (Get-ChildItem -Path $dir -Recurse -File)) {
        $rel = $f.FullName.Substring($base.Length).Replace('\', '/')
        $list.Add([pscustomobject]@{ Name = "$FolderName/$rel"; Path = $f.FullName })
    }
    # by name, byte by byte: the order must not depend on the PC's language
    $names = [string[]]@($list | ForEach-Object { $_.Name })
    [System.Array]::Sort($names, [System.StringComparer]::Ordinal)
    $sorted = New-Object 'System.Collections.Generic.List[object]'
    foreach ($n in $names) { foreach ($item in $list) { if ($item.Name -ceq $n) { $sorted.Add($item) } } }
    return $sorted.ToArray()
}

# The time every entry gets: -EntryTime when given, else the checked-out commit's.
function Get-EntryTime {
    $seconds = $null
    if ($EntryTime) {
        if ($EntryTime -notmatch '^\d{9,11}$') { throw "-EntryTime is not a number of seconds since 1970: $EntryTime" }
        $seconds = [long]$EntryTime
    } else {
        # (git's own complaints, if any, must not end this script before it can say what to do)
        $said = ''
        $before = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        try { $said = (& git -C $root log -1 --format=%ct 2>$null | Out-String).Trim() } catch { $said = '' } finally { $ErrorActionPreference = $before }
        if ($said -notmatch '^\d{9,11}$') { throw 'the time of the checked-out commit could not be read with git: give -EntryTime <seconds since 1970>' }
        $seconds = [long]$said
    }
    return (New-Object System.DateTimeOffset(1970, 1, 1, 0, 0, 0, [System.TimeSpan]::Zero)).AddSeconds($seconds)
}

# Write a zip from (entry name, bytes) pairs. The entry names are written as given: the check
# is what decides whether they are right, so the self-test can write wrong ones.
function Write-Zip([string]$path, $entries, $when) {
    if (Test-Path $path) { Remove-Item $path -Force }
    $dir = Split-Path -Parent $path
    if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    $stream = [System.IO.File]::Open($path, [System.IO.FileMode]::CreateNew)
    try {
        $zip = New-Object System.IO.Compression.ZipArchive($stream, [System.IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($e in $entries) {
                $entry = $zip.CreateEntry($e.Name, [System.IO.Compression.CompressionLevel]::NoCompression)
                $entry.LastWriteTime = $when
                $s = $entry.Open()
                try { $s.Write($e.Bytes, 0, $e.Bytes.Length) } finally { $s.Dispose() }
            }
        } finally { $zip.Dispose() }
    } finally { $stream.Dispose() }
}

# The problems of a zip, as a list of sentences. Empty when it is right.
function Test-SkillZip([string]$path, [string]$sourceDir) {
    $problems = New-Object 'System.Collections.Generic.List[string]'
    if (-not (Test-Path $path)) { $problems.Add("$path is not there"); return $problems.ToArray() }
    $inZip = @{}
    $zip = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $path).Path)
    try {
        if ($zip.Entries.Count -eq 0) { $problems.Add('the zip is empty') }
        foreach ($entry in $zip.Entries) {
            $n = $entry.FullName
            if ($n.Contains('\')) { $problems.Add("an entry name holds a backslash: $n") }
            if ($n.Contains(':')) { $problems.Add("an entry name holds a colon: $n") }
            if ($n.StartsWith('/')) { $problems.Add("an entry name begins with a slash: $n") }
            if (($n -split '[/\\]') -contains '..') { $problems.Add("an entry name holds a .. part: $n") }
            if (-not $n.StartsWith("$FolderName/")) { $problems.Add("an entry is not under the one top-level folder ${FolderName}: $n") }
            if ($n.EndsWith('/')) { continue }   # a folder's own entry
            $ms = New-Object System.IO.MemoryStream
            $s = $entry.Open()
            try { $s.CopyTo($ms) } finally { $s.Dispose() }
            if ($inZip.ContainsKey($n)) { $problems.Add("an entry is there twice: $n") }
            $inZip[$n] = $ms.ToArray()
        }
    } finally { $zip.Dispose() }

    $skill = "$FolderName/SKILL.md"
    if (-not $inZip.ContainsKey($skill)) {
        $problems.Add("$skill is not in the zip")
    } else {
        $text = [System.Text.Encoding]::UTF8.GetString($inZip[$skill])
        if ($text.Length -gt 0 -and $text[0] -eq [char]0xFEFF) { $text = $text.Substring(1) }
        $lines = $text -split "`r?`n"
        if ($lines.Count -lt 3 -or $lines[0] -ne '---') {
            $problems.Add('SKILL.md does not begin with front matter (a first line of three dashes)')
        } else {
            $end = -1
            for ($i = 1; $i -lt $lines.Count; $i++) { if ($lines[$i] -eq '---') { $end = $i; break } }
            if ($end -lt 0) {
                $problems.Add('the front matter of SKILL.md is not closed (no second line of three dashes)')
            } else {
                $name = $null
                $description = $null
                for ($i = 1; $i -lt $end; $i++) {
                    if ($lines[$i] -match '^name:\s*(.*)$') { $name = $Matches[1].Trim() }
                    if ($lines[$i] -match '^description:\s*(.*)$') { $description = $Matches[1].Trim() }
                }
                if ($name -ne $FolderName) { $problems.Add("the front matter's name is [$name], expected [$FolderName]") }
                elseif ($name.Length -gt 64) { $problems.Add("the front matter's name is $($name.Length) characters, at most 64") }
                if (-not $description) { $problems.Add("the front matter has no description, or an empty one") }
                elseif ($description.Length -gt 1024) { $problems.Add("the front matter's description is $($description.Length) characters, at most 1024") }
            }
        }
    }

    # byte for byte what the tree holds, nothing missing and nothing added
    $want = @{}
    foreach ($f in (Get-SkillFiles $sourceDir)) { $want[$f.Name] = [System.IO.File]::ReadAllBytes($f.Path) }
    foreach ($n in $want.Keys) {
        if (-not $inZip.ContainsKey($n)) { $problems.Add("a file of the skill is not in the zip: $n"); continue }
        $a = $want[$n]
        $b = $inZip[$n]
        $same = $a.Length -eq $b.Length
        if ($same) { for ($i = 0; $i -lt $a.Length; $i++) { if ($a[$i] -ne $b[$i]) { $same = $false; break } } }
        if (-not $same) { $problems.Add("a file in the zip is not byte for byte the file in the tree: $n") }
    }
    foreach ($n in $inZip.Keys) {
        if (-not $want.ContainsKey($n) -and $n.StartsWith("$FolderName/") -and -not $n.Contains('\')) { $problems.Add("the zip holds a file the tree does not: $n") }
    }
    return $problems.ToArray()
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

# Says what the check found, and sets the script's exit code.
function Show-Result([string]$path, $problems) {
    if (@($problems).Count -eq 0) {
        $item = Get-Item $path
        $hash = Sha256 $path
        "skill zip: ok  $($item.Name)  $($item.Length) bytes  SHA-256 $hash"
        $script:Code = 0
        return
    }
    "skill zip: PROBLEMS in $path"
    foreach ($p in $problems) { "  $p" }
    $script:Code = 1
}

if ($SelfTest) {
    # The check is shown refusing, not only passing. Each wrong zip has one fault.
    $dir = $SelfTest
    if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    $good = @(Get-SkillFiles $Source | ForEach-Object { [pscustomobject]@{ Name = $_.Name; Bytes = [System.IO.File]::ReadAllBytes($_.Path) } })
    $skillBytes = ($good | Where-Object { $_.Name -eq "$FolderName/SKILL.md" }).Bytes
    if (-not $skillBytes) { "skill zip self-test: $Source has no SKILL.md"; exit 1 }
    $text = [System.Text.Encoding]::UTF8.GetString($skillBytes)
    $ascii = [System.Text.Encoding]::ASCII
    $fixed = New-Object System.DateTimeOffset(2026, 12, 13, 12, 0, 0, [System.TimeSpan]::Zero)
    $cases = [ordered]@{
        'a backslash in an entry name'      = @{ Entries = @($good | ForEach-Object { [pscustomobject]@{ Name = $_.Name.Replace('/', '\'); Bytes = $_.Bytes } }); Want = 'holds a backslash' }
        'no top-level folder'               = @{ Entries = @([pscustomobject]@{ Name = 'SKILL.md'; Bytes = $skillBytes }); Want = 'not under the one top-level folder' }
        'a second top-level folder'         = @{ Entries = @($good) + @([pscustomobject]@{ Name = 'other/notes.txt'; Bytes = $ascii.GetBytes('x') }); Want = 'not under the one top-level folder' }
        'a file the tree does not hold'     = @{ Entries = @($good) + @([pscustomobject]@{ Name = "$FolderName/extra.txt"; Bytes = $ascii.GetBytes('x') }); Want = 'holds a file the tree does not' }
        'a .. part in an entry name'        = @{ Entries = @($good) + @([pscustomobject]@{ Name = "$FolderName/../up.txt"; Bytes = $ascii.GetBytes('x') }); Want = 'holds a \.\. part' }
        'no SKILL.md'                       = @{ Entries = @([pscustomobject]@{ Name = "$FolderName/README.txt"; Bytes = $ascii.GetBytes('x') }); Want = 'SKILL\.md is not in the zip' }
        'SKILL.md changed by one byte'      = @{ Entries = @([pscustomobject]@{ Name = "$FolderName/SKILL.md"; Bytes = [System.Text.Encoding]::UTF8.GetBytes($text + 'x') }); Want = 'not byte for byte' }
        'no description in the front matter' = @{ Entries = @([pscustomobject]@{ Name = "$FolderName/SKILL.md"; Bytes = [System.Text.Encoding]::UTF8.GetBytes(($text -replace '(?m)^description:.*$', 'description:')) }); Want = 'no description' }
        'another name in the front matter'  = @{ Entries = @([pscustomobject]@{ Name = "$FolderName/SKILL.md"; Bytes = [System.Text.Encoding]::UTF8.GetBytes(($text -replace '(?m)^name:.*$', 'name: something-else')) }); Want = "the front matter's name is" }
        'no front matter'                   = @{ Entries = @([pscustomobject]@{ Name = "$FolderName/SKILL.md"; Bytes = $ascii.GetBytes("# a skill`n") }); Want = 'does not begin with front matter' }
    }
    $failed = 0
    $n = 0
    foreach ($label in $cases.Keys) {
        $n++
        $zipPath = Join-Path $dir "wrong-$n.zip"
        Write-Zip $zipPath $cases[$label].Entries $fixed
        $found = @(Test-SkillZip $zipPath $Source)
        $hit = @($found | Where-Object { $_ -match $cases[$label].Want })
        if ($hit.Count -eq 0) {
            $failed++
            "skill zip self-test: NOT REFUSED as expected: $label (the check said: $($found -join ' | '))"
        } else {
            "skill zip self-test: refused, $label -> $($hit[0])"
        }
    }
    $rightPath = Join-Path $dir 'right.zip'
    Write-Zip $rightPath $good $fixed
    $found = @(Test-SkillZip $rightPath $Source)
    if ($found.Count -ne 0) { $failed++; "skill zip self-test: the right zip was refused: $($found -join ' | ')" }
    else { "skill zip self-test: the right zip passes ($(@($good).Count) file(s))" }
    # the same files and the same time give the same bytes. another time gives other bytes
    $againPath = Join-Path $dir 'right-again.zip'
    Start-Sleep -Seconds 3
    Write-Zip $againPath $good $fixed
    if ((Sha256 $againPath) -ne (Sha256 $rightPath)) { $failed++; 'skill zip self-test: packing the same folder twice gave two different files' }
    else { "skill zip self-test: packed twice, three seconds apart: the same SHA-256 ($(Sha256 $rightPath))" }
    $otherPath = Join-Path $dir 'right-other-time.zip'
    Write-Zip $otherPath $good $fixed.AddDays(1)
    if ((Sha256 $otherPath) -eq (Sha256 $rightPath)) { $failed++; 'skill zip self-test: another entry time gave the same file, so the time is not what the zip holds' }
    else { 'skill zip self-test: another entry time gives another SHA-256, as it should' }
    if ($failed -gt 0) { "skill zip self-test: $failed case(s) did not go as expected"; exit 1 }
    "skill zip self-test: ok ($n wrong zips refused, each for its own fault. the right one passes, and is the same file when packed again)"
    exit 0
}

if ($Check) {
    # (an array even when nothing was found: a call that returns nothing would arrive as one empty item)
    $found = @(Test-SkillZip $Check $Source)
    Show-Result $Check $found
    exit $script:Code
}

if (-not $Out) { 'give -Out <zip>, -Check <zip> or -SelfTest <dir>'; exit 1 }
$files = @(Get-SkillFiles $Source)
if ($files.Count -eq 0) { "nothing to pack: $Source holds no file"; exit 1 }
try { $when = Get-EntryTime } catch { "skill zip: $($_.Exception.Message)"; exit 1 }
$entries = @($files | ForEach-Object { [pscustomobject]@{ Name = $_.Name; Bytes = [System.IO.File]::ReadAllBytes($_.Path) } })
Write-Zip $Out $entries $when
if ($PSVersionTable.PSVersion.Major -ge 6) {
    # (the design reviewer, 2026-12-13: a stated rule, not a refusal; seen in CI run 49140314843)
    "NOTE: this zip is valid, but its bytes differ from the one a release carries, which Windows PowerShell 5.1 packs. To compare with a release, pack with ""powershell"", not ""pwsh""."
}
"packed $($files.Count) file(s) from $Source, each entry dated $($when.UtcDateTime.ToString('yyyy-MM-dd HH:mm:ss')) UTC ($($when.ToUnixTimeSeconds()))"
# packed a second time, to another place: the same bytes, or the zip is not repeatable
$second = Join-Path ([System.IO.Path]::GetTempPath()) ("wp-skill-again-" + [guid]::NewGuid().ToString('N') + '.zip')
try {
    Write-Zip $second $entries $when
    if ((Sha256 $second) -ne (Sha256 $Out)) { 'skill zip: PROBLEM: packing the same folder twice gave two different files'; exit 1 }
} finally { if (Test-Path $second) { Remove-Item $second -Force } }
$found = @(Test-SkillZip $Out $Source)
Show-Result $Out $found

if ($ShowCompressArchive) {
    # For the record only: what this PowerShell's Compress-Archive writes as entry names.
    $probe = Join-Path ([System.IO.Path]::GetTempPath()) ("wp-skill-probe-" + [guid]::NewGuid().ToString('N') + '.zip')
    try {
        Compress-Archive -Path $Source -DestinationPath $probe
        $z = [System.IO.Compression.ZipFile]::OpenRead($probe)
        try { $names = @($z.Entries | ForEach-Object { $_.FullName }) } finally { $z.Dispose() }
        "for the record, Compress-Archive on PowerShell $($PSVersionTable.PSVersion) writes these entry names: $($names -join ' , ')"
        "  (a backslash in one of them: $([bool]($names | Where-Object { $_.Contains('\') })))"
    } catch {
        "for the record, Compress-Archive could not be tried here: $($_.Exception.Message)"
    } finally {
        if (Test-Path $probe) { Remove-Item $probe -Force }
    }
}
exit $script:Code
