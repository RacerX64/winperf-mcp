# Phase 1 toolchain check. Read-only: it only reports what is installed.
# Run from any PowerShell window:  powershell -ExecutionPolicy Bypass -File scripts\check-toolchain.ps1

function Show($label, $value) { "{0,-26} {1}" -f $label, $value }

function Ver($exe, $arg) {
    $cmd = Get-Command $exe -ErrorAction SilentlyContinue
    if (-not $cmd) { return "MISSING" }
    try { ((& $exe $arg 2>&1) | Select-Object -First 1).ToString().Trim() + "   [" + $cmd.Source + "]" }
    catch { "found at " + $cmd.Source + " (version query failed)" }
}

"=== Tools on PATH ==="
Show "git"    (Ver git --version)
Show "gh"     (Ver gh --version)
Show "cmake"  (Ver cmake --version)
Show "ninja"  (Ver ninja --version)
Show "node"   (Ver node --version)
Show "npx"    (Ver npx --version)
Show "code"   (Ver code --version)

"=== MSVC (via vswhere) ==="
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
    $inst = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json | ConvertFrom-Json
    if ($inst) {
        Show "VS install"     $inst.installationPath
        Show "VS version"     $inst.installationVersion
        Show "Product"        $inst.displayName
        $vcver = Join-Path $inst.installationPath "VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt"
        if (Test-Path $vcver) { Show "MSVC tools" (Get-Content $vcver) }
        $asan = Get-ChildItem -Path (Join-Path $inst.installationPath "VC\Tools\MSVC") -Recurse -Filter "clang_rt.asan_dynamic-x86_64.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
        Show "ASan runtime"   ($(if ($asan) { "present" } else { "MISSING (install 'C++ AddressSanitizer' component)" }))
        $cmk = Join-Path $inst.installationPath "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
        if (Test-Path $cmk) { Show "VS bundled cmake" "present (on PATH only inside the Developer PowerShell / prompt)" }
    } else { Show "MSVC" "MISSING (no VS install with the x64 C++ tools)" }
    $sdk = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\Include" -Directory -ErrorAction SilentlyContinue | Sort-Object Name | Select-Object -Last 1
    Show "Windows SDK" ($(if ($sdk) { $sdk.Name } else { "MISSING" }))
} else { Show "vswhere" "MISSING (Visual Studio / Build Tools not installed)" }

"=== VS Code extensions ==="
if (Get-Command code -ErrorAction SilentlyContinue) {
    $ext = & code --list-extensions 2>$null
    foreach ($id in "ms-vscode.cpptools", "ms-vscode.cmake-tools") {
        Show $id ($(if ($ext -contains $id) { "installed" } else { "MISSING" }))
    }
}

"=== Machine ==="
Show "OS"             ((Get-CimInstance Win32_OperatingSystem).Caption + " " + [Environment]::OSVersion.Version)
Show "Logical cores"  ([Environment]::ProcessorCount)
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
Show "CPU"            ($cpu.Name.Trim() + "  (" + $cpu.NumberOfCores + " physical cores)")
foreach ($g in Get-CimInstance Win32_VideoController) { Show "GPU" ($g.Name + "  driver " + $g.DriverVersion) }
Show "nvml.dll (System32)" ($(if (Test-Path "$env:WINDIR\System32\nvml.dll") { "present" } else { "absent" }))
Show "Elevated"       (([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator))
