# probe_phase5.ps1 - read-only probes that settle the open points of the Phase 5 design
# (build\p5-design.md) before any tool code: the StartupApproved value layout, the
# WMI-Activity channel (readable unelevated? which fields?), the disks, and smartctl.
# Test-only PowerShell (DESIGN.md D6). It changes nothing: every command here reads.
#
#   powershell -ExecutionPolicy Bypass -File tests\oracle\probe_phase5.ps1 -Out build\p5-probe-user.txt
# Run once unelevated and once elevated (-Out build\p5-probe-admin.txt).
# The report holds program names and paths from your startup entries and services; it is
# written under build\, which is not committed.

param([string]$Out = 'build\p5-probe.txt')

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Continue'
$lines = New-Object System.Collections.Generic.List[string]
function Say([string]$t) { Write-Host $t; $lines.Add($t) }
function Hex([byte[]]$b) { if ($null -eq $b) { return '(null)' } ($b | ForEach-Object { $_.ToString('X2') }) -join ' ' }

$id = [Security.Principal.WindowsIdentity]::GetCurrent()
$admin = (New-Object Security.Principal.WindowsPrincipal $id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
Say ("probe_phase5 " + (Get-Date).ToUniversalTime().ToString('o') + " elevated=" + $admin)
Say ("windows " + [Environment]::OSVersion.Version.ToString())

# ---- 1. StartupApproved: layout of the values (undocumented by Microsoft) --------------
$sa = 'Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved'
foreach ($hive in 'HKCU:', 'HKLM:') {
    foreach ($sub in 'Run', 'Run32', 'StartupFolder') {
        $p = "$hive\$sa\$sub"
        if (-not (Test-Path $p)) { Say "[startupapproved] $p : absent"; continue }
        $k = Get-Item $p
        foreach ($n in $k.GetValueNames()) {
            $v = $k.GetValue($n)
            $kind = $k.GetValueKind($n)
            if ($v -is [byte[]]) { Say ("[startupapproved] $p | $n | $kind | len=" + $v.Length + " | " + (Hex $v)) }
            else { Say "[startupapproved] $p | $n | $kind | $v" }
        }
    }
}

# ---- 2. Run / RunOnce keys and the Startup folders (names only, command lengths) -------
$runKeys = @('HKCU:\Software\Microsoft\Windows\CurrentVersion\Run',
             'HKCU:\Software\Microsoft\Windows\CurrentVersion\RunOnce',
             'HKLM:\Software\Microsoft\Windows\CurrentVersion\Run',
             'HKLM:\Software\Microsoft\Windows\CurrentVersion\RunOnce',
             'HKLM:\Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Run',
             'HKLM:\Software\WOW6432Node\Microsoft\Windows\CurrentVersion\RunOnce')
foreach ($p in $runKeys) {
    if (-not (Test-Path $p)) { Say "[run] $p : absent"; continue }
    $k = Get-Item $p
    foreach ($n in $k.GetValueNames()) {
        $v = [string]$k.GetValue($n, '', 'DoNotExpandEnvironmentNames')
        Say ("[run] $p | $n | " + $k.GetValueKind($n) + " | command length " + $v.Length)
    }
}
foreach ($f in [Environment]::GetFolderPath('Startup'), [Environment]::GetFolderPath('CommonStartup')) {
    Say "[folder] $f"
    if (Test-Path $f) { Get-ChildItem -LiteralPath $f -Force | ForEach-Object { Say ("[folder]   " + $_.Name + " | " + $_.Attributes) } }
}
Say "[cim] Win32_StartupCommand (oracle only):"
Get-CimInstance Win32_StartupCommand | ForEach-Object { Say ("[cim]   " + $_.Name + " | " + $_.Location + " | " + $_.User) }

# ---- 3. Packaged apps' startup tasks (shown by Task Manager, not in Run keys) ----------
$appdata = 'HKCU:\Software\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppModel\SystemAppData'
if (Test-Path $appdata) {
    Get-ChildItem $appdata -ErrorAction SilentlyContinue | ForEach-Object {
        Get-ChildItem $_.PSPath -ErrorAction SilentlyContinue | ForEach-Object {
            $st = (Get-ItemProperty $_.PSPath -Name State -ErrorAction SilentlyContinue)
            if ($null -ne $st) { Say ("[appx-startup] " + $_.PSParentPath.Split('\')[-1] + " | " + $_.PSChildName + " | State=" + $st.State) }
        }
    }
} else { Say "[appx-startup] $appdata : absent" }

# ---- 4. Scheduled tasks with logon or boot triggers (oracle; and its cost) -------------
$sw = [Diagnostics.Stopwatch]::StartNew()
$tasks = @(Get-ScheduledTask -ErrorAction SilentlyContinue)
$sw.Stop()
# A trigger's type is in its CIM type name (...#Root/Microsoft/Windows/TaskScheduler/MSFT_TaskLogonTrigger);
# some triggers have no CimClass property under StrictMode, so the type names are used.
$boot = @($tasks | Where-Object { @($_.Triggers) | Where-Object { $null -ne $_ -and (($_.PSObject.TypeNames -join ' ') -match 'Logon|Boot') } })
Say ("[tasks] " + $tasks.Count + " tasks visible, " + $boot.Count + " with a logon or boot trigger, Get-ScheduledTask " + $sw.ElapsedMilliseconds + " ms")
$boot | Where-Object { $_.TaskPath -notlike '\Microsoft\*' } | ForEach-Object { Say ("[tasks]   " + $_.TaskPath + $_.TaskName + " | " + $_.State) }

# ---- 5. WMI-Activity/Operational: readable? which event ids? which XML fields? ---------
$log = 'Microsoft-Windows-WMI-Activity/Operational'
try {
    $info = Get-WinEvent -ListLog $log -ErrorAction Stop
    Say ("[wmi] enabled=" + $info.IsEnabled + " mode=" + $info.LogMode + " records=" + $info.RecordCount + " max_bytes=" + $info.MaximumSizeInBytes)
    Say ("[wmi] sddl=" + $info.SecurityDescriptor)
} catch { Say ("[wmi] ListLog failed: " + $_.Exception.Message) }
try {
    $ev = @(Get-WinEvent -LogName $log -MaxEvents 2000 -ErrorAction Stop)
    Say ("[wmi] read " + $ev.Count + " events, newest " + $ev[0].TimeCreated.ToUniversalTime().ToString('o') + ", oldest " + $ev[-1].TimeCreated.ToUniversalTime().ToString('o'))
    $ev | Group-Object Id | Sort-Object Count -Descending | ForEach-Object { Say ("[wmi]   id " + $_.Name + " x " + $_.Count) }
    foreach ($i in 5857, 5858, 5859, 5860, 5861) {
        $one = $ev | Where-Object { $_.Id -eq $i } | Select-Object -First 1
        if ($null -ne $one) {
            $x = [xml]$one.ToXml()
            $ud = $x.Event.UserData
            if ($null -ne $ud) {
                $node = $ud.FirstChild
                Say ("[wmi] id $i UserData element " + $node.LocalName + ": " + (($node.ChildNodes | ForEach-Object { $_.LocalName }) -join ', '))
            } else {
                Say ("[wmi] id $i EventData: " + (($x.Event.EventData.Data | ForEach-Object { $_.Name }) -join ', '))
            }
        }
    }
} catch { Say ("[wmi] read failed: " + $_.Exception.Message) }

# ---- 6. Disks: what Windows reports, for drive_health's oracle --------------------------
Get-PhysicalDisk | ForEach-Object { Say ("[disk] " + $_.DeviceId + " | " + $_.FriendlyName + " | " + $_.MediaType + " | " + $_.BusType + " | health " + $_.HealthStatus) }
try {
    Get-PhysicalDisk | Get-StorageReliabilityCounter -ErrorAction Stop | ForEach-Object { Say ("[disk-reliability] " + $_.DeviceId + " | temp " + $_.Temperature + " | wear " + $_.Wear + " | power-on h " + $_.PowerOnHours + " | read errors " + $_.ReadErrorsTotal) }
} catch { Say ("[disk-reliability] failed: " + $_.Exception.Message) }
$sc = Get-Command smartctl -ErrorAction SilentlyContinue
if ($null -ne $sc) { Say ("[smartctl] " + $sc.Source) } else { Say "[smartctl] not on PATH" }

# ---- 7. Processor Information: is there a throttling counter? (cpu_core_activity) -----
$set = Get-Counter -ListSet 'Processor Information'
$set.Counter | Where-Object { $_ -match 'Limit|Throttl|Privileged Utility' } | ForEach-Object { Say "[cpu-counter] $_" }
try {
    $pl = Get-Counter -Counter '\Processor Information(*)\% Performance Limit', '\Processor Information(*)\Performance Limit Flags' -SampleInterval 1 -MaxSamples 2 -ErrorAction Stop
    $pl[-1].CounterSamples | Where-Object { $_.InstanceName -match '^0,(0|1|16)$|_total' } | ForEach-Object { Say ("[cpu-limit] " + $_.Path + " = " + $_.CookedValue) }
} catch { Say ("[cpu-limit] read failed: " + $_.Exception.Message) }
foreach ($n in '% Performance Limit', 'Performance Limit Flags') {
    try { Say ("[cpu-help] $n : " + (New-Object Diagnostics.PerformanceCounter 'Processor Information', $n, '_Total', $true).CounterHelp) } catch { Say "[cpu-help] $n : not found" }
}

$dir = Split-Path -Parent $Out
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
Set-Content -Path $Out -Value $lines -Encoding UTF8
Write-Host "written to $Out"
