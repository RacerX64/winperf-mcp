# compare_elevation.ps1 - Phase 2 acceptance: the processes collector gives the same kind
# of output elevated and unelevated (docs/ROADMAP.md).
#
# Usage (Windows PowerShell 5.1), after making the two dumps as shown in docs/BUILDING.md:
#   powershell -ExecutionPolicy Bypass -File tests\oracle\compare_elevation.ps1 build\dump-unelevated.json build\dump-elevated.json
#
# The two dumps are taken at different moments, so CPU numbers differ; this script checks
# what must NOT differ: the elevated flags, an empty degraded[] in both, a similar process
# count, and that no field is missing (null or 0) in one run but present in the other for
# the same steady process.
param(
    [Parameter(Mandatory = $true)][string]$Unelevated,
    [Parameter(Mandatory = $true)][string]$Elevated
)

$u = Get-Content -Raw -Encoding UTF8 $Unelevated | ConvertFrom-Json
$e = Get-Content -Raw -Encoding UTF8 $Elevated | ConvertFrom-Json
$failures = 0

function Check($ok, $what) {
    if ($ok) { Write-Host "ok:   $what" } else { Write-Host "FAIL: $what"; $script:failures++ }
}

Check ($u.elevated -eq $false) "first dump is unelevated (elevated=$($u.elevated))"
Check ($e.elevated -eq $true) "second dump is elevated (elevated=$($e.elevated))"
Check (@($u.degraded).Count -eq 0) "degraded[] empty unelevated ($(@($u.degraded).Count) entries)"
Check (@($e.degraded).Count -eq 0) "degraded[] empty elevated ($(@($e.degraded).Count) entries)"
$ratio = [double]$u.process_count / [double]$e.process_count
Check ($ratio -gt 0.9 -and $ratio -lt 1.1) "process counts similar ($($u.process_count) vs $($e.process_count))"

# Index the elevated run by pid + name (a pid alone can be reused between the two runs).
$byKey = @{}
foreach ($p in $e.processes) { $byKey["$($p.pid)|$($p.name)"] = $p }

$rateFields = 'cpu_pct_total', 'cpu_pct_of_one_core', 'hottest_thread_pct', 'ctx_switches_per_s'
$sizeFields = 'private_ws_bytes', 'commit_bytes', 'handles'
$compared = 0
$mismatches = @()
foreach ($a in $u.processes) {
    $b = $byKey["$($a.pid)|$($a.name)"]
    if ($null -eq $b -or $a.window_status -ne 'steady' -or $b.window_status -ne 'steady') { continue }
    $compared++
    foreach ($f in $rateFields) {
        if (($null -eq $a.$f) -ne ($null -eq $b.$f)) { $mismatches += "$($a.pid) $($a.name): $f null in only one run" }
    }
    foreach ($f in $sizeFields) {
        if (($a.$f -eq 0) -ne ($b.$f -eq 0)) { $mismatches += "$($a.pid) $($a.name): $f is 0 in only one run ($($a.$f) vs $($b.$f))" }
    }
}
Check ($compared -gt 20) "compared $compared processes present and steady in both runs"
Check ($mismatches.Count -eq 0) "no field present in one run and missing in the other ($($mismatches.Count) found)"
$mismatches | Select-Object -First 20 | ForEach-Object { Write-Host "      $_" }

Write-Host "cost: unelevated $($u.cost_ms) ms ($($u.process_count) processes, $($u.thread_count) threads); elevated $($e.cost_ms) ms"
if ($failures -gt 0) { Write-Host "$failures check(s) failed"; exit 1 }
Write-Host "elevation comparison: passed"
