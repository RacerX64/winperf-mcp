# diagnostics-check.ps1 - searches a diagnostics file (winperf-mcp --diagnostics FILE) for personal
# details before it is posted anywhere. Prints counts only, never what it found.
#
#   powershell -ExecutionPolicy Bypass -File scripts\diagnostics-check.ps1 -File C:\path\diag.txt
#
# It holds no names. Each run reads them from this PC, as scripts\privacy-scan.ps1 does: the
# computer name and DNS host name, the account name, the profile folder's name, and the
# account's full name with each of its words. A name counts where it stands as a whole word, in
# any letter case.
#
# Also counted, whatever this PC is called:
#   - a full SID (S-1-5-21- with its three long numbers; the masked form S-1-5-21-*-1001 is fine)
#   - an e-mail address (the masked form *@* is fine)
#   - an IPv4 address (four numbers of at most 255; the masked form *.*.*.* is fine)
#   - a hardware address (aa:bb:cc:dd:ee:ff or aa-bb-cc-dd-ee-ff)
#   - a user folder that is not masked (\Users\<name>\ other than *, Public, Default)
# And the file's shape: its first line, its size (at most 256 KiB), a whole last line.
#
# Exit code 0: every count is 0 and the shape is right. 1: something was found. 2: bad arguments.
param([Parameter(Mandatory = $true)][string]$File)
$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath $File -PathType Leaf)) { Write-Output 'diagnostics-check: that file was not found'; exit 2 }

$names = New-Object System.Collections.Generic.List[string]
function AddName([string]$s) {
    if ($null -eq $s) { return }
    $s = $s.Trim()
    if ($s.Length -ge 2 -and -not ($names | Where-Object { $_ -ieq $s })) { $names.Add($s) }
}
AddName $env:COMPUTERNAME
try { AddName ([string](Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\Tcpip\Parameters').Hostname) } catch { }
AddName $env:USERNAME
AddName (Split-Path -Leaf ([string]$env:USERPROFILE))
try {
    $acct = Get-CimInstance Win32_UserAccount -Filter ("Name='{0}'" -f ($env:USERNAME -replace "'", "''")) -ErrorAction Stop
    if ($acct -and $acct.FullName) {
        AddName ([string]$acct.FullName)
        foreach ($w in ([string]$acct.FullName -split '[^\p{L}\p{Nd}]+')) { if ($w.Length -ge 3) { AddName $w } }
    }
} catch { }

$bytes = [System.IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $File).Path)
$text = [System.Text.Encoding]::UTF8.GetString($bytes)
function CountOf([string]$pattern) {
    return [regex]::Matches($text, $pattern, [System.Text.RegularExpressions.RegexOptions]::IgnoreCase).Count
}

$nameCount = 0
foreach ($n in $names) { $nameCount += CountOf ('(?<![\p{L}\p{Nd}])' + [regex]::Escape($n) + '(?![\p{L}\p{Nd}])') }
$counts = [ordered]@{
    'names of this PC and account' = $nameCount
    'full SIDs'                    = CountOf 'S-1-5-21-\d+-\d+-\d+'
    'e-mail addresses'             = CountOf '[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)+'
    'IPv4 addresses'               = CountOf '(?<!\d)(25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}(?!\d)'
    'hardware addresses'           = CountOf '(?<![0-9A-Fa-f])([0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f])'
    'user folders not masked'      = CountOf '[\\/]Users[\\/](?!\*|Public[\\/]|Default[\\/]|Default User[\\/]|All Users[\\/])[^\\/\s]+'
}
$first = 'winperf-mcp diagnostics file. '
$shape = [ordered]@{
    'first line says what the file is and to read it first' = ($text.StartsWith($first) -and ($text -split "`n")[0].Contains('Read it before you attach it'))
    'at most 256 KiB'                                       = ($bytes.Length -le 262144)
    'ends on a whole line'                                  = ($bytes.Length -gt 0 -and $bytes[$bytes.Length - 1] -eq 10)
}

Write-Output ("diagnostics-check: {0} bytes, {1} lines, {2} names read from this PC (not shown)" -f $bytes.Length, ($text -split "`n").Count, $names.Count)
$bad = 0
foreach ($k in $counts.Keys) {
    Write-Output ("  {0}: {1}" -f $k, $counts[$k])
    if ($counts[$k] -gt 0) { $bad++ }
}
foreach ($k in $shape.Keys) {
    Write-Output ("  {0}: {1}" -f $k, $(if ($shape[$k]) { 'yes' } else { 'NO' }))
    if (-not $shape[$k]) { $bad++ }
}
if ($bad -gt 0) { Write-Output 'found something: do not post this file; report the counts above'; exit 1 }
Write-Output 'nothing found'
exit 0
