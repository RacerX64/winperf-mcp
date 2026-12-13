# audit.ps1 - CI only: what did these programs connect to, by Windows' own record?
# (Phase 13; the installer must download nothing and contact nothing.)
#
# The `installer` job switches on Windows' "Filtering Platform Connection" auditing ON THE CI
# RUNNER ONLY. It is never switched on by the program, the installer or any script a person
# runs on their own PC. With it on, Windows writes one Security-log event for each network
# connection it allows (5156) or blocks (5157), naming the program. These functions read
# those events back and pick the ones made by an Inno Setup compiler, setup or uninstaller.
#
# Which programs count as "ours":
#   - the Inno Setup installer and its compiler, by file name;
#   - winperf-mcp-setup*.exe (what the job builds) and winperf-mcp.exe itself, wherever it
#     runs from: the commands the installer runs must contact nothing either;
#   - any program run from a folder named is-XXXXX.tmp: an Inno Setup setup unpacks itself
#     there and runs from it, so this is the setup proper;
#   - any program named _iu*.tmp: an Inno Setup uninstaller copies itself to that name.
# Loopback connections count too: the rule is "contacts nothing".

function Read-Connections([datetime]$Since) {
    $events = @(Get-WinEvent -FilterHashtable @{ LogName = 'Security'; Id = 5156, 5157; StartTime = $Since } -ErrorAction SilentlyContinue)
    foreach ($e in $events) {
        $x = [xml]$e.ToXml()
        $d = @{}
        foreach ($n in $x.Event.EventData.Data) { $d[$n.Name] = $n.'#text' }
        [pscustomobject]@{
            Time = $e.TimeCreated; Blocked = ($e.Id -eq 5157); Program = [string]$d['Application']
            # Windows writes the direction as a message number: 14592 is inbound, 14593 outbound
            Direction = ([string]$d['Direction']).Replace('%%14592', 'inbound').Replace('%%14593', 'outbound')
            Address = [string]$d['DestAddress']; Port = [string]$d['DestPort']
        }
    }
}

function Select-Ours($Rows) {
    @($Rows | Where-Object {
        $_.Program -match '(?i)\\(innosetup-[0-9.]+\.exe|iscc\.exe|compil32\.exe|issigtool\.exe|winperf-mcp-setup[^\\]*\.exe|unins\d+\.exe|winperf-mcp\.exe|winperf-mcp\.exe\.removed-[0-9a-f]+)$' -or
        $_.Program -match '(?i)\\is-[0-9a-z]+\.tmp\\[^\\]+$' -or
        $_.Program -match '(?i)\\_iu[^\\]*\.tmp$'
    })
}

# Runs the block, waits for the log to catch up, and returns the connections "ours" made
# since. The name is only for the log line.
# PowerShell note: the block runs inside this function and so sees this function's variables
# before the caller's of the same name. They are prefixed "audit" so that none hides a caller's.
function Measure-Connections([string]$auditName, [scriptblock]$auditAction) {
    $auditSince = (Get-Date).AddSeconds(-1)
    & $auditAction | Out-Host
    Start-Sleep -Seconds 4
    $all = @(Read-Connections $auditSince)
    $ours = Select-Ours $all
    Write-Host "audit: $auditName`: Windows recorded $($all.Count) connection event(s) on the runner in this time, $($ours.Count) by an Inno Setup compiler, setup or uninstaller"
    foreach ($r in $ours) { Write-Host "audit:   $($r.Program) -> $($r.Address):$($r.Port) ($($r.Direction)$(if ($r.Blocked) { ', blocked' }))" }
    , $ours
}
