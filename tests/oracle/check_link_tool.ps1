# check_link_tool.ps1 - Phase 9, item 2: disk_net_activity's interfaces as the tool reports them,
# through the service (LocalSystem, session 0) and in the front-end (--no-service), against
# netsh wlan show interfaces and Get-NetAdapter read just before and after each call, and the
# size of each answer.
#
# Usage (Windows PowerShell 5.1, repository root, the service installed from the same build):
#   powershell -ExecutionPolicy Bypass -File tests\oracle\check_link_tool.ps1 -Exe build\release\winperf-mcp.exe
#
# Privacy (owner, 2026-12-04): only netsh lines that START with a field name are kept, so the
# network name and the access point addresses are never stored or printed; every printed line
# goes through Say, which stops the script (exit 3) instead of printing anything shaped like a
# hardware address, and each answer is checked the same way before it is read.
#
# ASCII only: Windows PowerShell 5.1 reads a script without a byte order mark as ANSI.
param([Parameter(Mandatory = $true)][string]$Exe)

$hwaddr = '([0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}'
function Stop([string]$what) {
    [Console]::Error.WriteLine("check_link_tool: STOPPED - $what contained a hardware address; nothing printed")
    exit 3
}
function Say([string]$text) { if ($text -match $hwaddr) { Stop 'a line' }; Write-Host $text }

$fields = '^\s+(State|Radio type|Band|Channel|Receive rate \(Mbps\)|Transmit rate \(Mbps\)|Signal|Rssi)\s+:\s*(.*?)\s*$'
function Read-Netsh {
    $h = @{}
    foreach ($line in (netsh wlan show interfaces)) { if ($line -match $fields) { $h[$Matches[1]] = $Matches[2] } }
    return $h
}

function Call([string[]]$CallArgs) {
    $err = [System.IO.Path]::GetTempFileName()
    $out = & node tests\oracle\call_tool.mjs $Exe @CallArgs 2> $err
    # PowerShell 5.1 can repeat a native program's stderr line in its error record: take the first.
    $size = @(Get-Content $err | ForEach-Object { if ($_ -match "size: (\d+) characters") { $Matches[1] } })[0]
    Remove-Item $err
    if ($LASTEXITCODE -ne 0) { Say "call failed: $($CallArgs -join ' ')"; return $null }
    $text = $out -join "`n"
    if ($text -match $hwaddr) { Stop 'the answer' }
    $r = $text | ConvertFrom-Json
    $r | Add-Member -NotePropertyName size -NotePropertyValue $size
    return $r
}

foreach ($mode in @('service', 'front-end')) {
    $a = @(); if ($mode -eq 'front-end') { $a += '--no-service' }
    $a += 'disk_net_activity', 'window_seconds=1', 'include_endpoints=false', 'top_n=1'
    $before = Read-Netsh
    $r = Call $a
    $after = Read-Netsh
    $na = Get-NetAdapter -Physical
    if ($null -eq $r) { continue }
    Say ("{0}: via_service {1}, elevated {2}, {3} characters, schema_version {4}" -f $mode, $r.via_service, $r.elevated, $r.size, $r.schema_version)
    foreach ($d in $r.degraded) { Say ("  degraded: [{0}] {1}" -f ($d.fields -join ', '), $d.reason) }
    foreach ($i in $r.data.interfaces) {
        $g = $na | Where-Object { $_.InterfaceDescription -eq $i.description }
        $gs = if ($g.Status -eq 'Up') { "rx $($g.ReceiveLinkSpeed) tx $($g.TransmitLinkSpeed)" } else { "($($g.Status))" }
        Say ("  {0} ({1}) connected {2}: link rx {3} tx {4}, utilization {5}; Get-NetAdapter {6}" -f $i.name, $i.medium, $i.connected, $i.link_rx_bits_per_s, $i.link_tx_bits_per_s, $i.utilization_pct, $gs)
        $w = $i.wifi
        if ($null -eq $w) { continue }
        Say ("    wifi: state {0}, radios sw {1} hw {2}, signal {3} %, rssi {4} dBm, {5}, {6}, channel {7}, {8} MHz, width {9}" -f $w.state, $w.software_radio, $w.hardware_radio, $w.signal_quality_pct, $w.rssi_dbm, $w.standard, $w.band, $w.channel, $w.frequency_mhz, $w.channel_width_mhz)
        Say ("    netsh: before state {0}, signal {1}, rssi {2}, {3}, {4}, channel {5}, rx {6} tx {7}; after signal {8}, rssi {9}, rx {10} tx {11}" -f $before['State'], $before['Signal'], $before['Rssi'], $before['Radio type'], $before['Band'], $before['Channel'], $before['Receive rate (Mbps)'], $before['Transmit rate (Mbps)'], $after['Signal'], $after['Rssi'], $after['Receive rate (Mbps)'], $after['Transmit rate (Mbps)'])
    }
}
