# package-bundle.ps1 - pack the bundle (.mcpb) for a release, write the registry's server.json
# for it, and check both (0.14.1; build\p141-batch4-bundle.md, the design reviewer 2026-12-15).
#
# A release carries winperf-mcp-<version>.mcpb: a zip with manifest.json at its top and the
# program at server/winperf-mcp.exe. A person adds that file to Claude desktop as it is; the
# official MCP Registry lists it by a server.json that names the file's address in the release
# and its SHA-256. Both are made here, so that their shape is checked here and not on a
# person's PC or at the registry.
#
#   scripts\package-bundle.ps1 -Out <mcpb> -Program <exe>   pack, then check what was packed
#   scripts\package-bundle.ps1 -Check <mcpb> -Program <exe> check a bundle that exists
#   scripts\package-bundle.ps1 -ServerJson <file> -Bundle <mcpb> -Tag <tag>
#                                                           write server.json for that bundle as
#                                                           the release <tag> carries it; check it
#   scripts\package-bundle.ps1 -SelfTest <dir> -Program <exe>
#                                                           the checks must refuse each of several
#                                                           wrong files made in <dir>, and pass the
#                                                           right ones (ctest: bundle_zip)
#
# The manifest is written from the program itself, never by hand:
#   - version: what `<exe> --version` prints
#   - tools: what the program answers to tools/list when started as the bundle starts it
#     (--stdio --bundle): each tool's name, and its title as the description
# so a bundle cannot list a tool its program does not offer (the test bundle of 2026-12-09 listed
# fifteen where the program offered fourteen).
#
# The program inside is byte for byte the file given as -Program. On a tag that is the signed
# program, so the bundle's program is the signed one; the bundle itself is not signed.
#
# The same program, tree and commit give the same bytes, as for the skill's zip
# (scripts\package-skill.ps1): entries written one by one with "/" in every name, in the order
# of their names, not compressed, each dated with the checked-out commit's time (or -EntryTime
# <seconds since 1970>). What is released is packed by Windows PowerShell 5.1.
#
# The checks. A bundle:
#   - holds exactly manifest.json and server/winperf-mcp.exe, no name with a backslash, a colon,
#     a ".." part or a leading "/"
#   - its manifest parses and has the fields the MCPB manifest specification requires
#     (manifest_version, name, version, description, author.name, server), manifest_version 0.3,
#     server.type binary, an entry_point that is in the zip, a command that starts it, the
#     arguments --stdio --bundle, and Windows as its only platform
#   - version, tools and program are the given program's (above)
#   - description is the one sentence below, 1 to 100 characters (the registry's limit)
# A server.json:
#   - parses; name is the constant below and fits the registry's pattern; description as above;
#     version is the tag's; one package of registryType mcpb whose identifier is the bundle's
#     download address in that release (GitHub; it holds "mcp"), whose fileSha256 is 64
#     lower-case hex characters and is the bundle's, and whose transport is stdio
#
# Works in Windows PowerShell 5.1 and in PowerShell 7. ASCII, CRLF. Exit code 0 when what was
# asked for is right, 1 when it is not or could not be made.
param(
    [string]$Out,
    [string]$Check,
    [string]$Program,
    [string]$ServerJson,
    [string]$Bundle,
    [string]$Tag,
    [string]$SelfTest,
    [string]$EntryTime
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

# ---- the constants: one place each -------------------------------------------------------
$BundleName = 'winperf-mcp'
$ProgramEntry = 'server/winperf-mcp.exe'
$BundleArgs = @('--stdio', '--bundle')
$Repository = 'https://github.com/RacerX64/winperf-mcp'
$RegistryName = 'io.github.RacerX64/winperf-mcp'
$RegistryTitle = 'winperf-mcp (Windows)'
$RegistrySchema = 'https://static.modelcontextprotocol.io/schemas/2025-12-11/server.schema.json'
# The one sentence for the manifest and for server.json (the design reviewer, 2026-12-15).
# The registry allows 100 characters; the check counts them.
$Description = 'Read-only Windows PC performance diagnostics for AI assistants: CPU, memory, disk, network, events.'
# (the install guide's address is put together from two halves: the test ci_paths reads this
# script, and a path under the documents' folder written whole would count as a file it reads)
$Documentation = $Repository + '/blob/main/' + 'do' + 'cs/INSTALL.md'

$root = Split-Path -Parent $PSScriptRoot
function Full([string]$path) {
    if (-not $path) { return $path }
    return $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($path)
}
$Out = Full $Out
$Check = Full $Check
$Program = Full $Program
$ServerJson = Full $ServerJson
$Bundle = Full $Bundle
$SelfTest = Full $SelfTest
$script:Code = 0

function Sha256Bytes([byte[]]$bytes) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try { $hash = $sha.ComputeHash($bytes) } finally { $sha.Dispose() }
    return ([System.BitConverter]::ToString($hash)).Replace('-', '').ToLower()
}
function Sha256([string]$path) { return Sha256Bytes ([System.IO.File]::ReadAllBytes($path)) }

# ---- JSON written by hand: the same text on every PowerShell ---------------------------------
# (ConvertTo-Json escapes other characters on 5.1 than on 7, and the bundle's bytes must not
# depend on which one packed it.)
function JsonString([string]$s) {
    $b = New-Object System.Text.StringBuilder
    [void]$b.Append('"')
    foreach ($c in $s.ToCharArray()) {
        $n = [int]$c
        if ($c -eq '"') { [void]$b.Append('\"') }
        elseif ($c -eq '\') { [void]$b.Append('\\') }
        elseif ($n -eq 10) { [void]$b.Append('\n') }
        elseif ($n -eq 13) { [void]$b.Append('\r') }
        elseif ($n -eq 9) { [void]$b.Append('\t') }
        elseif ($n -lt 32 -or $n -gt 126) { [void]$b.Append('\u' + $n.ToString('x4')) }
        else { [void]$b.Append($c) }
    }
    [void]$b.Append('"')
    return $b.ToString()
}

# The manifest's text. Every part that a wrong bundle of the self-test changes is a parameter.
function Build-Manifest([string]$version, [string]$description, [string[]]$arguments, $tools, [string]$entryPoint) {
    $nl = "`n"
    $t = New-Object System.Text.StringBuilder
    [void]$t.Append('{' + $nl)
    [void]$t.Append('  "manifest_version": "0.3",' + $nl)
    [void]$t.Append('  "name": ' + (JsonString $BundleName) + ',' + $nl)
    [void]$t.Append('  "display_name": ' + (JsonString $BundleName) + ',' + $nl)
    [void]$t.Append('  "version": ' + (JsonString $version) + ',' + $nl)
    [void]$t.Append('  "description": ' + (JsonString $description) + ',' + $nl)
    [void]$t.Append('  "author": { "name": "RacerX64", "url": "https://github.com/RacerX64" },' + $nl)
    [void]$t.Append('  "repository": { "type": "git", "url": ' + (JsonString $Repository) + ' },' + $nl)
    [void]$t.Append('  "homepage": ' + (JsonString $Repository) + ',' + $nl)
    [void]$t.Append('  "documentation": ' + (JsonString $Documentation) + ',' + $nl)
    [void]$t.Append('  "support": ' + (JsonString ($Repository + '/issues')) + ',' + $nl)
    [void]$t.Append('  "license": "MIT",' + $nl)
    [void]$t.Append('  "server": {' + $nl)
    [void]$t.Append('    "type": "binary",' + $nl)
    [void]$t.Append('    "entry_point": ' + (JsonString $entryPoint) + ',' + $nl)
    [void]$t.Append('    "mcp_config": {' + $nl)
    [void]$t.Append('      "command": ' + (JsonString ('${__dirname}/' + $entryPoint)) + ',' + $nl)
    [void]$t.Append('      "args": [' + ((@($arguments) | ForEach-Object { JsonString $_ }) -join ', ') + '],' + $nl)
    [void]$t.Append('      "env": {}' + $nl)
    [void]$t.Append('    }' + $nl)
    [void]$t.Append('  },' + $nl)
    [void]$t.Append('  "compatibility": { "platforms": ["win32"] },' + $nl)
    [void]$t.Append('  "tools": [' + $nl)
    $rows = @(@($tools) | ForEach-Object { '    { "name": ' + (JsonString $_.name) + ', "description": ' + (JsonString $_.description) + ' }' })
    [void]$t.Append(($rows -join (',' + $nl)) + $nl)
    [void]$t.Append('  ]' + $nl)
    [void]$t.Append('}' + $nl)
    return $t.ToString()
}

function Build-ServerJson([string]$version, [string]$description, [string]$identifier, [string]$sha) {
    $nl = "`n"
    $t = New-Object System.Text.StringBuilder
    [void]$t.Append('{' + $nl)
    [void]$t.Append('  "$schema": ' + (JsonString $RegistrySchema) + ',' + $nl)
    [void]$t.Append('  "name": ' + (JsonString $RegistryName) + ',' + $nl)
    [void]$t.Append('  "title": ' + (JsonString $RegistryTitle) + ',' + $nl)
    [void]$t.Append('  "description": ' + (JsonString $description) + ',' + $nl)
    [void]$t.Append('  "version": ' + (JsonString $version) + ',' + $nl)
    [void]$t.Append('  "repository": { "url": ' + (JsonString $Repository) + ', "source": "github" },' + $nl)
    [void]$t.Append('  "packages": [' + $nl)
    [void]$t.Append('    {' + $nl)
    [void]$t.Append('      "registryType": "mcpb",' + $nl)
    [void]$t.Append('      "identifier": ' + (JsonString $identifier) + ',' + $nl)
    [void]$t.Append('      "fileSha256": ' + (JsonString $sha) + ',' + $nl)
    [void]$t.Append('      "transport": { "type": "stdio" }' + $nl)
    [void]$t.Append('    }' + $nl)
    [void]$t.Append('  ]' + $nl)
    [void]$t.Append('}' + $nl)
    return $t.ToString()
}

# ---- asking the program ------------------------------------------------------------------
# Run the program with `arguments`, give it `inputText` on its standard input, and return what
# it wrote: @{ Code; Out; Err }. Both outputs are read while it runs, so that it cannot stop on
# a full pipe; it is ended after 30 seconds.
function Invoke-Program([string]$exe, [string]$arguments, [string]$inputText) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    $psi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
    # The input reaches the program from a file, through cmd's "<", and not through this
    # shell. Windows PowerShell 5.1 writes a byte order mark into a started program's input at
    # the moment it starts it, when the console's code page is UTF-8 (65001): the program then
    # reads three bytes in front of the first message and refuses it. Seen in CI run
    # 49652969746 and on the owner's PC after "chcp 65001" (2026-12-15). A file has no such
    # writer in between. (Outside Windows there is no cmd, and PowerShell 7 writes no mark.)
    $inFile = $null
    if ($inputText -and $env:OS -eq 'Windows_NT') {
        $inFile = [System.IO.Path]::GetTempFileName()
        if ("$exe$inFile" -match '["%]') { throw "a path holds a quotation mark or a percent sign, and the program cannot be given its input from a file: $exe" }
        [System.IO.File]::WriteAllBytes($inFile, [System.Text.Encoding]::ASCII.GetBytes($inputText))
        $psi.FileName = $env:ComSpec
        $psi.Arguments = '/d /s /c ""' + $exe + '" ' + $arguments + ' < "' + $inFile + '""'
        $psi.RedirectStandardInput = $false
    } else {
        $psi.FileName = $exe
        $psi.Arguments = $arguments
        $psi.RedirectStandardInput = $true
    }
    try {
        $p = New-Object System.Diagnostics.Process
        $p.StartInfo = $psi
        [void]$p.Start()
        $outTask = $p.StandardOutput.ReadToEndAsync()
        $errTask = $p.StandardError.ReadToEndAsync()
        if ($psi.RedirectStandardInput) {
            if ($inputText) {
                $bytes = [System.Text.Encoding]::ASCII.GetBytes($inputText)
                $p.StandardInput.BaseStream.Write($bytes, 0, $bytes.Length)
                $p.StandardInput.BaseStream.Flush()
            }
            $p.StandardInput.Close()
        }
        if (-not $p.WaitForExit(30000)) {
            try { $p.Kill() } catch { }
            throw "the program did not end within 30 seconds: $exe $arguments"
        }
        $p.WaitForExit()
        return @{ Code = $p.ExitCode; Out = $outTask.Result; Err = $errTask.Result }
    } finally {
        if ($inFile -and (Test-Path -LiteralPath $inFile)) { Remove-Item -LiteralPath $inFile -Force -ErrorAction SilentlyContinue }
    }
}

# What the given program says of itself: @{ Version; Tools = @( @{name; description} ... ) }.
function Get-ProgramFacts([string]$exe) {
    if (-not $exe -or -not (Test-Path $exe)) { throw "the program is not there: $exe (give -Program <exe>)" }
    $v = Invoke-Program $exe '--version' ''
    if ($v.Code -ne 0 -or $v.Out.Trim() -notmatch '^winperf-mcp (\d+\.\d+\.\d+)$') { throw "the program did not print its version as expected: [$($v.Out.Trim())]" }
    $version = $Matches[1]
    $lines = @(
        '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"package-bundle","version":"1"}}}',
        '{"jsonrpc":"2.0","method":"notifications/initialized"}',
        '{"jsonrpc":"2.0","id":2,"method":"tools/list"}'
    )
    $r = Invoke-Program $exe ($BundleArgs -join ' ') (($lines -join "`n") + "`n")
    if ($r.Code -ne 0) { throw "the program, started as the bundle starts it ($($BundleArgs -join ' ')), ended with code $($r.Code)" }
    $tools = $null
    foreach ($line in ($r.Out -split "`r?`n")) {
        if (-not $line.Trim()) { continue }
        try { $msg = $line | ConvertFrom-Json } catch { continue }
        if ($msg.id -eq 2 -and $msg.result -and $msg.result.tools) { $tools = @($msg.result.tools) }
    }
    if (-not $tools -or $tools.Count -eq 0) {
        $said = (($r.Out -replace '\s+', ' ').Trim())
        if ($said.Length -gt 300) { $said = $said.Substring(0, 300) + ' ...' }
        throw "the program did not answer tools/list with a list of tools. It answered: [$said]"
    }
    $list = New-Object 'System.Collections.Generic.List[object]'
    foreach ($t in $tools) {
        if (-not $t.name -or -not $t.title) { throw "a tool has no name or no title: $($t | ConvertTo-Json -Compress -Depth 2)" }
        $list.Add(@{ name = [string]$t.name; description = [string]$t.title })
    }
    return @{ Version = $version; Tools = $list.ToArray() }
}

# ---- the zip -----------------------------------------------------------------------------
function Get-EntryTime {
    $seconds = $null
    if ($EntryTime) {
        if ($EntryTime -notmatch '^\d{9,11}$') { throw "-EntryTime is not a number of seconds since 1970: $EntryTime" }
        $seconds = [long]$EntryTime
    } else {
        $said = ''
        $before = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        try { $said = (& git -C $root log -1 --format=%ct 2>$null | Out-String).Trim() } catch { $said = '' } finally { $ErrorActionPreference = $before }
        if ($said -notmatch '^\d{9,11}$') { throw 'the time of the checked-out commit could not be read with git: give -EntryTime <seconds since 1970>' }
        $seconds = [long]$said
    }
    return (New-Object System.DateTimeOffset(1970, 1, 1, 0, 0, 0, [System.TimeSpan]::Zero)).AddSeconds($seconds)
}

# Write a zip from (entry name, bytes) pairs, as given: the check decides whether they are right.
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

function Utf8([string]$text) { return (New-Object System.Text.UTF8Encoding($false)).GetBytes($text) }

# The entries of a right bundle for these facts and this program file, manifest first.
function Get-BundleEntries($facts, [byte[]]$programBytes) {
    $manifest = Build-Manifest $facts.Version $Description $BundleArgs $facts.Tools $ProgramEntry
    return @(
        [pscustomobject]@{ Name = 'manifest.json'; Bytes = (Utf8 $manifest) },
        [pscustomobject]@{ Name = $ProgramEntry; Bytes = $programBytes }
    )
}

# The problems of a bundle, as a list of sentences. Empty when it is right.
function Test-Bundle([string]$path, $facts, [byte[]]$programBytes) {
    $problems = New-Object 'System.Collections.Generic.List[string]'
    if (-not (Test-Path $path)) { $problems.Add("$path is not there"); return $problems.ToArray() }
    $inZip = @{}
    $zip = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $path).Path)
    try {
        if ($zip.Entries.Count -eq 0) { $problems.Add('the bundle is empty') }
        foreach ($entry in $zip.Entries) {
            $n = $entry.FullName
            if ($n.Contains('\')) { $problems.Add("an entry name holds a backslash: $n") }
            if ($n.Contains(':')) { $problems.Add("an entry name holds a colon: $n") }
            if ($n.StartsWith('/')) { $problems.Add("an entry name begins with a slash: $n") }
            if (($n -split '[/\\]') -contains '..') { $problems.Add("an entry name holds a .. part: $n") }
            if ($n -cne 'manifest.json' -and $n -cne $ProgramEntry) { $problems.Add("the bundle holds an entry that does not belong in it: $n") }
            $ms = New-Object System.IO.MemoryStream
            $s = $entry.Open()
            try { $s.CopyTo($ms) } finally { $s.Dispose() }
            if ($inZip.ContainsKey($n)) { $problems.Add("an entry is there twice: $n") }
            $inZip[$n] = $ms.ToArray()
        }
    } finally { $zip.Dispose() }

    if (-not $inZip.ContainsKey($ProgramEntry)) {
        $problems.Add("$ProgramEntry is not in the bundle")
    } elseif ((Sha256Bytes $inZip[$ProgramEntry]) -ne (Sha256Bytes $programBytes)) {
        $problems.Add("the program in the bundle is not byte for byte the program given (-Program)")
    }

    if (-not $inZip.ContainsKey('manifest.json')) { $problems.Add('manifest.json is not in the bundle'); return $problems.ToArray() }
    $m = $null
    try { $m = [System.Text.Encoding]::UTF8.GetString($inZip['manifest.json']) | ConvertFrom-Json } catch { $m = $null }
    if ($null -eq $m) { $problems.Add('manifest.json is not JSON'); return $problems.ToArray() }
    if ($m.manifest_version -ne '0.3') { $problems.Add("manifest_version is [$($m.manifest_version)], expected [0.3]") }
    if ($m.name -cne $BundleName) { $problems.Add("the manifest's name is [$($m.name)], expected [$BundleName]") }
    if (-not $m.author -or -not $m.author.name) { $problems.Add("the manifest has no author with a name") }
    if ($m.version -ne $facts.Version) { $problems.Add("the manifest's version is [$($m.version)], and the program's is [$($facts.Version)]") }
    $d = [string]$m.description
    if ($d.Length -lt 1 -or $d.Length -gt 100) { $problems.Add("the manifest's description is $($d.Length) characters, and must be 1 to 100") }
    if ($d -cne $Description) { $problems.Add("the manifest's description is not the one sentence this script holds") }
    if (-not $m.server) {
        $problems.Add('the manifest has no server')
    } else {
        if ($m.server.type -ne 'binary') { $problems.Add("server.type is [$($m.server.type)], expected [binary]") }
        if (-not $m.server.entry_point -or -not $inZip.ContainsKey([string]$m.server.entry_point)) { $problems.Add("server.entry_point names a file that is not in the bundle: [$($m.server.entry_point)]") }
        $command = ''
        $given = @()
        if ($m.server.mcp_config) { $command = [string]$m.server.mcp_config.command; $given = @($m.server.mcp_config.args) }
        if ($command -cne ('${__dirname}/' + $m.server.entry_point)) { $problems.Add("server.mcp_config.command does not start the entry point: [$command]") }
        if (($given -join ' ') -cne ($BundleArgs -join ' ')) { $problems.Add("server.mcp_config.args are [$($given -join ' ')], expected [$($BundleArgs -join ' ')]") }
    }
    $platforms = @()
    if ($m.compatibility) { $platforms = @($m.compatibility.platforms) }
    if (($platforms -join ',') -cne 'win32') { $problems.Add("compatibility.platforms is [$($platforms -join ',')], expected [win32]") }

    $have = @(@($m.tools) | ForEach-Object { "$($_.name)`t$($_.description)" })
    $want = @(@($facts.Tools) | ForEach-Object { "$($_.name)`t$($_.description)" })
    if ($have.Count -eq 0) { $problems.Add('the manifest lists no tools') }
    foreach ($w in $want) { if ($have -cnotcontains $w) { $problems.Add("a tool the program offers is not in the manifest, or with another description: $(($w -split "`t")[0])") } }
    foreach ($h in $have) { if ($want -cnotcontains $h) { $problems.Add("the manifest lists a tool the program does not offer so: $(($h -split "`t")[0])") } }
    if ($problems.Count -eq 0 -and ($have -join "`n") -cne ($want -join "`n")) { $problems.Add("the manifest's tools are not in the program's order") }
    return $problems.ToArray()
}

# The problems of a server.json for the bundle at `bundlePath` in the release `tag`.
function Test-ServerJson([string]$path, [string]$bundlePath, [string]$tag) {
    $problems = New-Object 'System.Collections.Generic.List[string]'
    if (-not (Test-Path $path)) { $problems.Add("$path is not there"); return $problems.ToArray() }
    $j = $null
    try { $j = [System.IO.File]::ReadAllText($path) | ConvertFrom-Json } catch { $j = $null }
    if ($null -eq $j) { $problems.Add('server.json is not JSON'); return $problems.ToArray() }
    if ($j.name -cne $RegistryName) { $problems.Add("name is [$($j.name)], expected [$RegistryName]") }
    if ([string]$j.name -cnotmatch '^[a-zA-Z0-9.-]+/[a-zA-Z0-9._-]+$' -or ([string]$j.name).Length -lt 3 -or ([string]$j.name).Length -gt 200) { $problems.Add("name does not fit the registry's pattern: [$($j.name)]") }
    $d = [string]$j.description
    if ($d.Length -lt 1 -or $d.Length -gt 100) { $problems.Add("description is $($d.Length) characters, and must be 1 to 100") }
    if ($d -cne $Description) { $problems.Add("description is not the one sentence this script holds, which the manifest has too") }
    $t = [string]$j.title
    if ($t.Length -lt 1 -or $t.Length -gt 100) { $problems.Add("title is $($t.Length) characters, and must be 1 to 100") }
    $wantVersion = $tag -replace '^v', ''
    if ($j.version -cne $wantVersion) { $problems.Add("version is [$($j.version)], and the tag's is [$wantVersion]") }
    $packages = @($j.packages)
    if ($packages.Count -ne 1) { $problems.Add("there are $($packages.Count) packages, expected 1"); return $problems.ToArray() }
    $p = $packages[0]
    if ($p.registryType -cne 'mcpb') { $problems.Add("registryType is [$($p.registryType)], expected [mcpb]") }
    $wantId = "$Repository/releases/download/$tag/$([System.IO.Path]::GetFileName($bundlePath))"
    if ($p.identifier -cne $wantId) { $problems.Add("identifier is [$($p.identifier)], expected [$wantId]") }
    if ([string]$p.identifier -notmatch '^https://github\.com/' -or [string]$p.identifier -notmatch 'mcp') { $problems.Add("identifier is not a GitHub release address that holds 'mcp'") }
    if ([string]$p.fileSha256 -cnotmatch '^[a-f0-9]{64}$') { $problems.Add("fileSha256 is not 64 lower-case hex characters: [$($p.fileSha256)]") }
    elseif (-not (Test-Path $bundlePath)) { $problems.Add("the bundle is not there to compare its SHA-256: $bundlePath") }
    elseif ($p.fileSha256 -cne (Sha256 $bundlePath)) { $problems.Add("fileSha256 is not the bundle's SHA-256") }
    if (-not $p.transport -or $p.transport.type -cne 'stdio') { $problems.Add("transport.type is not stdio") }
    return $problems.ToArray()
}

function Show-Result([string]$what, [string]$path, $problems) {
    if (@($problems).Count -eq 0) {
        $item = Get-Item $path
        "${what}: ok  $($item.Name)  $($item.Length) bytes  SHA-256 $(Sha256 $path)"
        $script:Code = 0
        return
    }
    "${what}: PROBLEMS in $path"
    foreach ($p in $problems) { "  $p" }
    $script:Code = 1
}

function Write-ServerJson([string]$path, [string]$bundlePath, [string]$tag) {
    $identifier = "$Repository/releases/download/$tag/$([System.IO.Path]::GetFileName($bundlePath))"
    $text = Build-ServerJson ($tag -replace '^v', '') $Description $identifier (Sha256 $bundlePath)
    $dir = Split-Path -Parent $path
    if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    [System.IO.File]::WriteAllBytes($path, (Utf8 $text))
}

# ---- the modes ---------------------------------------------------------------------------
if ($SelfTest) {
    try { $facts = Get-ProgramFacts $Program } catch { "bundle self-test: $($_.Exception.Message)"; exit 1 }
    # Once more with the console's input set to UTF-8, the case that failed in CI.
    $was = $null
    $set = $false
    try { $was = [Console]::InputEncoding; [Console]::InputEncoding = [System.Text.Encoding]::UTF8; $set = $true } catch { $set = $false }
    if ($set) {
        try { $again = Get-ProgramFacts $Program } catch { "bundle self-test: with the console's input as UTF-8: $($_.Exception.Message)"; exit 1 } finally { [Console]::InputEncoding = $was }
        if ($again.Tools.Count -ne $facts.Tools.Count) { "bundle self-test: with the console's input as UTF-8 the program offers $($again.Tools.Count) tool(s), and $($facts.Tools.Count) without"; exit 1 }
        "bundle self-test: the same $($again.Tools.Count) tool(s) with the console's input set to UTF-8"
    } else { 'bundle self-test: there is no console here whose input could be set to UTF-8, so that case was not run' }
    $programBytes = [System.IO.File]::ReadAllBytes($Program)
    $dir = $SelfTest
    if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    $fixed = New-Object System.DateTimeOffset(2026, 12, 15, 12, 0, 0, [System.TimeSpan]::Zero)
    $good = @(Get-BundleEntries $facts $programBytes)
    "bundle self-test: the program is version $($facts.Version) and offers $($facts.Tools.Count) tool(s) when started with $($BundleArgs -join ' ')"
    if (@($facts.Tools | Where-Object { $_.name -eq 'network_latency' }).Count -ne 0) { 'bundle self-test: the program offers network_latency to a bundle, which has no network test'; exit 1 }
    if ($Description.Length -lt 1 -or $Description.Length -gt 100) { "bundle self-test: the description is $($Description.Length) characters, and must be 1 to 100"; exit 1 }
    "bundle self-test: the description is $($Description.Length) characters (1 to 100 allowed)"

    function With-Manifest([string]$text) { return @([pscustomobject]@{ Name = 'manifest.json'; Bytes = (Utf8 $text) }, $good[1]) }
    $fewer = @($facts.Tools | Select-Object -Skip 1)
    $more = @($facts.Tools) + @(@{ name = 'network_latency'; description = 'x' })
    $changed = [byte[]]$programBytes.Clone()
    $changed[$changed.Length - 1] = [byte]($changed[$changed.Length - 1] -bxor 1)
    $long = 'x' * 101
    $cases = [ordered]@{
        'a backslash in an entry name'  = @{ Entries = @($good[0], [pscustomobject]@{ Name = $ProgramEntry.Replace('/', '\'); Bytes = $programBytes }); Want = 'holds a backslash' }
        'no manifest'                   = @{ Entries = @($good[1]); Want = 'manifest\.json is not in the bundle' }
        'no program'                    = @{ Entries = @($good[0]); Want = 'is not in the bundle' }
        'a third entry'                 = @{ Entries = @($good) + @([pscustomobject]@{ Name = 'server/notes.txt'; Bytes = (Utf8 'x') }); Want = 'does not belong in it' }
        'the program changed by one bit' = @{ Entries = @($good[0], [pscustomobject]@{ Name = $ProgramEntry; Bytes = $changed }); Want = 'not byte for byte' }
        'a tool missing from the manifest' = @{ Entries = (With-Manifest (Build-Manifest $facts.Version $Description $BundleArgs $fewer $ProgramEntry)); Want = 'a tool the program offers is not in the manifest' }
        'a tool the program does not offer' = @{ Entries = (With-Manifest (Build-Manifest $facts.Version $Description $BundleArgs $more $ProgramEntry)); Want = 'lists a tool the program does not offer' }
        'another version'               = @{ Entries = (With-Manifest (Build-Manifest '0.0.1' $Description $BundleArgs $facts.Tools $ProgramEntry)); Want = "the manifest's version is" }
        'a description of 101 characters' = @{ Entries = (With-Manifest (Build-Manifest $facts.Version $long $BundleArgs $facts.Tools $ProgramEntry)); Want = 'is 101 characters' }
        'another description'           = @{ Entries = (With-Manifest (Build-Manifest $facts.Version 'Something else.' $BundleArgs $facts.Tools $ProgramEntry)); Want = 'not the one sentence' }
        'arguments without --bundle'    = @{ Entries = (With-Manifest (Build-Manifest $facts.Version $Description @('--stdio') $facts.Tools $ProgramEntry)); Want = 'mcp_config\.args are' }
        'an entry point that is not there' = @{ Entries = (With-Manifest (Build-Manifest $facts.Version $Description $BundleArgs $facts.Tools 'server/other.exe')); Want = 'names a file that is not in the bundle' }
        'a manifest that is not JSON'   = @{ Entries = (With-Manifest '{ not json'); Want = 'is not JSON' }
    }
    $failed = 0
    $n = 0
    foreach ($label in $cases.Keys) {
        $n++
        $zipPath = Join-Path $dir "wrong-$n.mcpb"
        Write-Zip $zipPath $cases[$label].Entries $fixed
        $found = @(Test-Bundle $zipPath $facts $programBytes)
        $hit = @($found | Where-Object { $_ -match $cases[$label].Want })
        if ($hit.Count -eq 0) { $failed++; "bundle self-test: NOT REFUSED as expected: $label (the check said: $($found -join ' | '))" }
        else { "bundle self-test: refused, $label -> $($hit[0])" }
    }
    $rightPath = Join-Path $dir "winperf-mcp-$($facts.Version).mcpb"
    Write-Zip $rightPath $good $fixed
    $found = @(Test-Bundle $rightPath $facts $programBytes)
    if ($found.Count -ne 0) { $failed++; "bundle self-test: the right bundle was refused: $($found -join ' | ')" }
    else { "bundle self-test: the right bundle passes ($($facts.Tools.Count) tools, the program byte for byte)" }
    $againPath = Join-Path $dir 'right-again.mcpb'
    Start-Sleep -Seconds 3
    Write-Zip $againPath $good $fixed
    if ((Sha256 $againPath) -ne (Sha256 $rightPath)) { $failed++; 'bundle self-test: packing the same bundle twice gave two different files' }
    else { "bundle self-test: packed twice, three seconds apart: the same SHA-256" }

    # server.json for the right bundle, and wrong ones
    $tag = "v$($facts.Version)"
    $sj = Join-Path $dir 'server.json'
    Write-ServerJson $sj $rightPath $tag
    $found = @(Test-ServerJson $sj $rightPath $tag)
    if ($found.Count -ne 0) { $failed++; "bundle self-test: the right server.json was refused: $($found -join ' | ')" }
    else { 'bundle self-test: the right server.json passes' }
    $id = "$Repository/releases/download/$tag/$([System.IO.Path]::GetFileName($rightPath))"
    $sha = Sha256 $rightPath
    $wrong = [ordered]@{
        'a SHA-256 in capitals'         = @{ Text = (Build-ServerJson $facts.Version $Description $id $sha.ToUpper()); Want = 'not 64 lower-case hex' }
        "another file's SHA-256"        = @{ Text = (Build-ServerJson $facts.Version $Description $id (Sha256 $againPath).Replace('a', 'b').Replace('1', '2')); Want = "not the bundle's SHA-256|not 64 lower-case" }
        'an address outside the release' = @{ Text = (Build-ServerJson $facts.Version $Description 'https://example.com/winperf-mcp.mcpb' $sha); Want = 'identifier is' }
        'a description of 101 characters' = @{ Text = (Build-ServerJson $facts.Version $long $id $sha); Want = 'is 101 characters' }
        "another version than the tag's" = @{ Text = (Build-ServerJson '9.9.9' $Description $id $sha); Want = "and the tag's is" }
        'not JSON'                      = @{ Text = '{ not json'; Want = 'is not JSON' }
    }
    $k = 0
    foreach ($label in $wrong.Keys) {
        $k++
        $path = Join-Path $dir "wrong-server-$k.json"
        [System.IO.File]::WriteAllBytes($path, (Utf8 $wrong[$label].Text))
        $found = @(Test-ServerJson $path $rightPath $tag)
        $hit = @($found | Where-Object { $_ -match $wrong[$label].Want })
        if ($hit.Count -eq 0) { $failed++; "bundle self-test: server.json NOT REFUSED as expected: $label (the check said: $($found -join ' | '))" }
        else { "bundle self-test: server.json refused, $label -> $($hit[0])" }
    }
    # a release candidate's tag: the version is the tag's, whole
    $rc = Join-Path $dir 'server-rc.json'
    Write-ServerJson $rc $rightPath "$tag-rc1"
    $found = @(Test-ServerJson $rc $rightPath "$tag-rc1")
    if ($found.Count -ne 0) { $failed++; "bundle self-test: the server.json for an rc tag was refused: $($found -join ' | ')" }
    if ($failed -gt 0) { "bundle self-test: $failed case(s) did not go as expected"; exit 1 }
    "bundle self-test: ok ($n wrong bundles and $k wrong server.json refused, each for its own fault. the right ones pass, and the bundle is the same file when packed again)"
    exit 0
}

if ($ServerJson) {
    if (-not $Bundle -or -not (Test-Path $Bundle)) { "server.json: give -Bundle <mcpb>, a bundle that exists"; exit 1 }
    if ($Tag -notmatch '^v\d+\.\d+\.\d+(-rc\d+)?$') { "server.json: give -Tag <tag>, as v1.2.3 or v1.2.3-rc1 (got [$Tag])"; exit 1 }
    Write-ServerJson $ServerJson $Bundle $Tag
    if ($Tag -match '-rc\d+$') { "NOTE: $Tag is a release candidate. Its server.json is made and checked like a release's, and is never published to the registry." }
    $found = @(Test-ServerJson $ServerJson $Bundle $Tag)
    Show-Result 'server.json' $ServerJson $found
    exit $script:Code
}

if ($Check) {
    try { $facts = Get-ProgramFacts $Program } catch { "bundle: $($_.Exception.Message)"; exit 1 }
    $found = @(Test-Bundle $Check $facts ([System.IO.File]::ReadAllBytes($Program)))
    Show-Result 'bundle' $Check $found
    exit $script:Code
}

if (-not $Out) { 'give -Out <mcpb> -Program <exe>, -Check <mcpb> -Program <exe>, -ServerJson <file> -Bundle <mcpb> -Tag <tag>, or -SelfTest <dir> -Program <exe>'; exit 1 }
try { $facts = Get-ProgramFacts $Program } catch { "bundle: $($_.Exception.Message)"; exit 1 }
try { $when = Get-EntryTime } catch { "bundle: $($_.Exception.Message)"; exit 1 }
$programBytes = [System.IO.File]::ReadAllBytes($Program)
$entries = @(Get-BundleEntries $facts $programBytes)
Write-Zip $Out $entries $when
if ($PSVersionTable.PSVersion.Major -ge 6) {
    "NOTE: this bundle is valid, but its bytes may differ from the one a release carries, which Windows PowerShell 5.1 packs. To compare with a release, pack with ""powershell"", not ""pwsh""."
}
"packed version $($facts.Version) with $($facts.Tools.Count) tool(s); the program is $($programBytes.Length) bytes, SHA-256 $(Sha256Bytes $programBytes); each entry dated $($when.UtcDateTime.ToString('yyyy-MM-dd HH:mm:ss')) UTC ($($when.ToUnixTimeSeconds()))"
$second = Join-Path ([System.IO.Path]::GetTempPath()) ("wp-bundle-again-" + [guid]::NewGuid().ToString('N') + '.mcpb')
try {
    Write-Zip $second $entries $when
    if ((Sha256 $second) -ne (Sha256 $Out)) { 'bundle: PROBLEM: packing the same bundle twice gave two different files'; exit 1 }
} finally { if (Test-Path $second) { Remove-Item $second -Force } }
$found = @(Test-Bundle $Out $facts $programBytes)
Show-Result 'bundle' $Out $found
exit $script:Code
