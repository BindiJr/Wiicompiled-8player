# Tells whether a benchmark ran on a quiet machine (docs/8-player/17-performance.md).
#
# Watches, while a benchmark runs:
#   - CPU used by every other program (Defender scans, Windows Update, indexing, browsers, other sessions'
#     builds or games), in % of one logical CPU, averaged over the run;
#   - the CPU's speed against its base clock ("% Processor Performance": above 100 = boosting, below = throttled
#     by heat or the power plan);
#   - builds (ninja, clang, lld, cmake) and other WiiCompiled processes, and the shared build lock.
# and ends with a verdict: QUIET, or DISTURBED with the reasons.
#
# Standalone:
#   .\Launcher\Bench-Guard.ps1                          # 10-second check: is the machine quiet right now?
#   .\Launcher\Bench-Guard.ps1 -Seconds 120             # watch for two minutes (start your benchmark alongside)
#   .\Launcher\Bench-Guard.ps1 -WhileProcess WiiCompiled
#       # waits for a WiiCompiled to start, watches until it exits, leaves that game out of "other programs"
# From another script (Bench-Race.ps1 does this):
#   Import-Module .\Launcher\BenchGuard.psm1
#   $g = New-BenchGuard -IgnorePid $proc.Id; ...; Step-BenchGuard $g (every second or two) ...; Get-BenchGuardVerdict $g
[CmdletBinding()]
param(
    [int]$Seconds = 10,
    # watch until a process of this name exits instead of for -Seconds (it is left out of "other programs")
    [string]$WhileProcess = '',
    # other programs may use this much CPU on average, in % of one logical CPU (100 = one full core)
    [double]$OtherCpuLimit = 50,
    # a single other program may use this much on average
    [double]$SingleCpuLimit = 25,
    # the median CPU speed must stay at least this % of base clock
    [double]$MinPerformance = 95,
    [double]$IntervalSeconds = 1
)

Import-Module (Join-Path $PSScriptRoot 'BenchGuard.psm1') -Force

if ($WhileProcess) {
    Write-Host "Waiting for $WhileProcess to start..."
    $proc = $null
    while (-not $proc) { $proc = Get-Process -Name $WhileProcess -ErrorAction SilentlyContinue | Select-Object -First 1; if (-not $proc) { Start-Sleep -Milliseconds 500 } }
    Write-Host "Watching $WhileProcess (pid $($proc.Id)) until it exits."
    $g = New-BenchGuard -IgnorePid $proc.Id -OtherCpuLimit $OtherCpuLimit -SingleCpuLimit $SingleCpuLimit -MinPerformance $MinPerformance
    # the watched game itself is not "another game"
    while (-not $proc.HasExited) { Start-Sleep -Seconds $IntervalSeconds; Step-BenchGuard $g; $g.Builds.Remove("${WhileProcess}:$($proc.Id)") }
} else {
    $g = New-BenchGuard -OtherCpuLimit $OtherCpuLimit -SingleCpuLimit $SingleCpuLimit -MinPerformance $MinPerformance
    $end = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $end) { Start-Sleep -Seconds $IntervalSeconds; Step-BenchGuard $g }
}
$v = Get-BenchGuardVerdict $g
Write-Host (Format-BenchGuardVerdict $v)
if ($v.Disturbed) { exit 1 }

