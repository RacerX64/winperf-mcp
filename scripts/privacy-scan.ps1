# privacy-scan.ps1 - a local check that the tracked files hold nothing personal (Phase 12a; the owner's
# rule of 2026-12-06: run before each push, and on the cleaned tree before the repository goes public;
# CONTRIBUTING.md "Before going public").
#
# It holds no names. Each run reads them from this PC: the computer name ($env:COMPUTERNAME and the
# DNS host name), the account name ($env:USERNAME and the profile folder's name), the account's full
# name as Windows knows it, and git's user.name and user.email. It then searches every file git tracks
# (git ls-files; build\ is not tracked), and every new file git does not ignore yet, so a file not yet
# added is searched too (Phase 12a item 5: a new test reached main unsearched in #67), and reports FILE
# NAMES AND COUNTS ONLY, never the text found:
#   names        any of the names above (a full name also word by word, words of 3 letters or more),
#                any case
#   emails       any e-mail address, except: noreply@anthropic.com, noreply@github.com and
#                *@users.noreply.github.com; the
#                invented domains of the tests and docs (example.com/.org/.net, contoso.*, a@b.co,
#                domain.tld, label.label); and file names that look like one (icon@2x.png: the last
#                part a file extension, the list the A4 mask uses). Addresses in third_party\ are
#                licence and copyright notices the licences require: reported apart, not counted.
#   user_paths   an absolute path under \Users\<name>\ (or /Users/<name>/) in docs, tests and *.md,
#                except Public, Default, Default User, All Users, placeholders (<...>, *, %USERNAME%,
#                $env:), and the invented names of the tests (alice, bob, john, the test account
#                wptest...; a name is its first run of letters; runs under 3 letters, and a kept
#                folder's name cut short, are kept)
# and, with -History, the number of commits whose author or committer e-mail is not a GitHub noreply
# address (all branches).
#
# Read-only. Exit code: 0 nothing found, 1 something found, 2 not a git repository.
#
#   powershell -ExecutionPolicy Bypass -File scripts\privacy-scan.ps1
#   powershell -ExecutionPolicy Bypass -File scripts\privacy-scan.ps1 -History
#
# This file is ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark as ANSI.
param([switch]$History)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Continue' # native tools (git) report by exit code; with Stop, 5.1 throws on stderr
Set-Location (Join-Path $PSScriptRoot '..')
# Not $I: PowerShell variable names ignore case, so $I would be a loop counter $i.
$IgnoreCase = [System.Text.RegularExpressions.RegexOptions]::IgnoreCase

& git rev-parse --is-inside-work-tree 2>$null | Out-Null
if ($LASTEXITCODE -ne 0) { Write-Host 'not a git repository'; exit 2 }

# ---- the names, read from this PC, held in memory only -----------------------------------------------
function GitConfig([string]$key) {
    $v = & git config --get $key 2>$null
    if ($LASTEXITCODE -ne 0 -or $null -eq $v) { return '' }
    return ([string]$v).Trim()
}
$names = New-Object System.Collections.Generic.List[string]
function AddName([string]$s) {
    if ($null -eq $s) { return }
    $s = $s.Trim()
    if ($s.Length -ge 3 -and -not ($names | Where-Object { $_ -ieq $s })) { $names.Add($s) }
}
AddName $env:COMPUTERNAME
try { AddName ([string](Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\Tcpip\Parameters').Hostname) } catch { }
AddName $env:USERNAME
AddName (Split-Path -Leaf ([string]$env:USERPROFILE))
$fullNames = @()
try {
    $acct = Get-CimInstance Win32_UserAccount -Filter ("Name='{0}'" -f ($env:USERNAME -replace "'", "''")) -ErrorAction Stop
    if ($acct -and $acct.FullName) { $fullNames += [string]$acct.FullName }
} catch { }
$gitName = GitConfig 'user.name'
if ($gitName) { $fullNames += $gitName }
foreach ($f in $fullNames) {
    AddName $f
    foreach ($w in ($f -split '[^\p{L}\p{Nd}]+')) { AddName $w }   # a byline may hold one part
}
$gitMail = GitConfig 'user.email'
if ($gitMail) {
    AddName $gitMail
    AddName ($gitMail -split '@')[0]
}
# The GitHub owner is public in every repository URL (github.com/<owner>/...): not searched on its own.
$owner = ''
$url = & git remote get-url origin 2>$null
if ($LASTEXITCODE -eq 0 -and $url -match 'github\.com[:/]+([^/]+)/') { $owner = $Matches[1] }
$skipped = @($names | Where-Object { $owner -and $_ -ieq $owner }).Count
if ($skipped -gt 0) { $names = New-Object System.Collections.Generic.List[string] -ArgumentList (,[string[]]@($names | Where-Object { $_ -ine $owner })) }
if ($names.Count -eq 0) { Write-Host 'no names could be read on this PC: nothing to search for'; exit 1 }
$rxNames = New-Object System.Text.RegularExpressions.Regex((($names | Sort-Object Length -Descending | ForEach-Object { [regex]::Escape($_) }) -join '|'), $IgnoreCase)

$rxMail = New-Object System.Text.RegularExpressions.Regex('(?<![\w.+-])[\w.+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,24}(?![\w-])')
$rxMailKept = New-Object System.Text.RegularExpressions.Regex('^(noreply@anthropic\.com|noreply@github\.com|[\w.+-]+@users\.noreply\.github\.com|[\w.+-]+@example\.(com|org|net)|[\w.+-]+@([\w-]+\.)*contoso\.[a-z]+|a@b\.co|[\w.+-]+@domain\.tld|[\w.+-]+@label\.label)$', $IgnoreCase)
$rxMailFile = New-Object System.Text.RegularExpressions.Regex('\.(png|jpg|jpeg|gif|bmp|ico|svg|webp|dll|exe|sys|inf|cat|ini|xml|json|txt|log|dat|db|mui|cab|msi|msp|zip|etl|evtx|tmp|bin|cfg|config|manifest|pdb|lnk|task|service|job|ps1)$', $IgnoreCase)
$keptUserNames = @('alice', 'bob', 'john', 'public', 'default', 'all')   # invented by the tests, or kept folders
function UserPathCounts([string]$text) {
    $n = 0
    foreach ($m in $rxUserPath.Matches($text)) {
        $folder = ($m.Value -split '[\\/]+')[-1]
        $letters = [regex]::Match($folder, '^[A-Za-z]+').Value
        if ($letters.Length -lt 3) { continue }
        $low = $letters.ToLowerInvariant()
        if ($keptUserNames -contains $low -or $low.StartsWith('wptest')) { continue }
        # A kept folder cut short ("C:\Users\Defaul::8080", a fuzz-found test string) is kept too.
        if (@('public', 'default', 'allusers') | Where-Object { $_.StartsWith($low) }) { continue }
        $n++
    }
    return $n
}
$rxUserPath = New-Object System.Text.RegularExpressions.Regex('[\\/]Users[\\/]{1,2}(?!(Public|Default|Default User|All Users)[\\/"\s]|[<*%$])[^\\/"\s<>*%$]+', $IgnoreCase)

# ---- search ------------------------------------------------------------------------------------------
$found = [ordered]@{ names = @{}; emails = @{}; user_paths = @{} }
$notices = @{}   # third_party\ e-mail addresses: licence and copyright notices, kept
$files = @(& git ls-files --cached --others --exclude-standard)
$scanned = 0
foreach ($f in $files) {
    if (-not (Test-Path -LiteralPath $f -PathType Leaf)) { continue }
    $bytes = [System.IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $f).Path)
    if ($bytes.Length -gt 4MB) { continue }
    if ([Array]::IndexOf($bytes, [byte]0) -ge 0) { continue }   # binary
    $scanned++
    $text = [System.Text.Encoding]::UTF8.GetString($bytes)
    $n = $rxNames.Matches($text).Count
    if ($n -gt 0) { $found.names[$f] = $n }
    $e = @($rxMail.Matches($text) | Where-Object { -not $rxMailKept.IsMatch($_.Value) -and -not $rxMailFile.IsMatch($_.Value) }).Count
    if ($e -gt 0) { if ($f -like 'third_party/*') { $notices[$f] = $e } else { $found.emails[$f] = $e } }
    if ($f -like 'docs/*' -or $f -like 'tests/*' -or $f -like '*.md') {
        $p = UserPathCounts $text
        if ($p -gt 0) { $found.user_paths[$f] = $p }
    }
}

# ---- report: file names and counts only --------------------------------------------------------------
$total = 0
Write-Host ("privacy-scan: {0} tracked or new files, {1} text files searched, {2} names read from this PC (not shown); {3} skipped as the GitHub owner, public in the repository URL" -f $files.Count, $scanned, $names.Count, $skipped)
foreach ($k in $found.Keys) {
    $h = $found[$k]
    $sum = 0; foreach ($v in $h.Values) { $sum += $v }
    $total += $sum
    Write-Host ("{0}: {1} in {2} file(s)" -f $k, $sum, $h.Count)
    foreach ($e in ($h.GetEnumerator() | Sort-Object Name)) { Write-Host ("  {0}  {1}" -f $e.Name, $e.Value) }
}
if ($notices.Count -gt 0) {
    $sum = 0; foreach ($v in $notices.Values) { $sum += $v }
    Write-Host ("third_party notices (kept, not counted): {0} e-mail address(es) in {1} file(s)" -f $sum, $notices.Count)
}
if ($History) {
    $mails = @(& git log --all --format='%ae%n%ce')
    $personal = @($mails | Where-Object { $_ -and $_ -notmatch '@users\.noreply\.github\.com$' -and $_ -ne 'noreply@github.com' -and $_ -ne 'noreply@anthropic.com' }).Count
    $commits = @(& git rev-list --all).Count
    Write-Host ("history: {0} commits; {1} author or committer e-mail entries are not a GitHub noreply address" -f $commits, $personal)
    if ($personal -gt 0) { $total += $personal }
}
if ($total -eq 0) { Write-Host 'nothing found'; exit 0 }
Write-Host 'found: see above (file names and counts only)'
exit 1
