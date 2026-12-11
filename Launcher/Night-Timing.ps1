# Night-Timing.ps1: the night's A/B timing pairs, run without any Claude session (a Windows scheduled task starts
# it at 01:00, the quiet window). Holds the timing slot (Test-Slot.ps1, -Kind Timing: no other test game, no build)
# for the whole night and runs each job through Bench-Race.ps1 (alternating A/B runs, quiet-machine guard), short
# runs per the keep-benchmarks-short rule. Output in -OutRoot: one folder per job (Bench-Race's runs.csv and
# summary.csv), all-runs.csv (every run of every job), and pairs.txt (one line per A/B pair: game busy and the
# GX / render workers, B minus A).
#
#   .\Launcher\Night-Timing.ps1 -Dry                 # one pair, one short race each, now (no hour check, keeps disturbed runs)
#   .\Launcher\Night-Timing.ps1                      # the night's jobs (refuses to start outside 00:55-05:00)
#
# Jobs (Dec 11, 2026 night; doc 40 P15, P16, U2):
#   p16-8   MKW_EIGHT_VIEW_CULL_VIEW off / 1 at 8 screens (B28; build with it: -B28Exe)
#   p16-12  the same at 12 screens (MKW_TWELVE_VIEW=1)
#   p15-8   MKW_VIEW_MATRIX_BATCH off / 1 at 8 screens
#   u2-8    main vs the U2 build at 8 screens, only if a U2 build folder exists by 00:30 (-U2Exe, else found by name)
param(
    [switch]$Dry,
    [string]$OutRoot = 'D:\mariokart_8_player\session-notes\timing-dec11',
    [string]$B28Exe = "$env:LOCALAPPDATA\Programs\WiiCompiled\CullView\WiiCompiled.exe",
    [string]$MainExe = "$env:LOCALAPPDATA\Programs\WiiCompiled\CullView\WiiCompiled.exe",
    [string]$U2Exe = '',
    [int]$Pairs = 4,
    [int]$Seconds = 75
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')
$now = Get-Date
if (-not $Dry -and -not (($now.Hour -eq 0 -and $now.Minute -ge 55) -or ($now.Hour -ge 1 -and $now.Hour -lt 5))) {
    Write-Host "Night-Timing: $($now.ToString('HH:mm')) is outside the quiet window; not starting."; exit 2
}
if ($Dry) { $OutRoot = Join-Path $OutRoot 'dry-run'; $Pairs = 1; $Seconds = 45 }
New-Item -ItemType Directory -Force $OutRoot | Out-Null
$transcript = Join-Path $OutRoot 'night-timing.log'
Start-Transcript -Path $transcript -Append | Out-Null

$twelve = @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1'; MKW_FRAMERATE = '60'
             MKW_BOOT_SECTION = '27'; MKW_TWELVE_VIEW = '1' }
$jobs = @(
    @{ Name = 'p16-8'; Exe = $B28Exe; Configs = [ordered]@{ off = @{}; cullview = @{ MKW_EIGHT_VIEW_CULL_VIEW = '1' } } }
    @{ Name = 'p16-12'; Exe = $B28Exe; Base = $twelve; Configs = [ordered]@{ off = @{}; cullview = @{ MKW_EIGHT_VIEW_CULL_VIEW = '1' } } }
    @{ Name = 'p15-8'; Exe = $MainExe; Configs = [ordered]@{ off = @{}; vmbatch = @{ MKW_VIEW_MATRIX_BATCH = '1' } } }
)
if (-not $U2Exe) {
    # The translator worker's U2 build: a folder under Programs\WiiCompiled with U2 in its name, its exe written
    # before 00:30 tonight (not an older one).
    $cutoff = (Get-Date).Date.AddMinutes(30)
    if ((Get-Date).Hour -ge 12) { $cutoff = $cutoff.AddDays(1) }
    $u2 = Get-ChildItem "$env:LOCALAPPDATA\Programs\WiiCompiled" -Directory -Filter '*U2*' -ErrorAction SilentlyContinue |
        # Only bootable copies: portable.txt + UserData\Config.toml (Dec 11: U2Upstream had the exe and DLLs only,
        # so every u2 run exited at boot with "No DVD root").
        Where-Object { (Test-Path (Join-Path $_.FullName 'portable.txt')) -and (Test-Path (Join-Path $_.FullName 'UserData\Config.toml')) } |
        ForEach-Object { Join-Path $_.FullName 'WiiCompiled.exe' } | Where-Object { Test-Path $_ } |
        Where-Object { $t = (Get-Item $_).LastWriteTime; $t -le $cutoff -and $t -ge $cutoff.AddHours(-30) } |
        Sort-Object { (Get-Item $_).LastWriteTime } | Select-Object -Last 1
    if ($u2) { $U2Exe = $u2 }
}
if ($U2Exe -and (Test-Path $U2Exe)) {
    $jobs += @{ Name = 'u2-8'; Exe = $MainExe; Configs = [ordered]@{ main = @{}; u2 = @{ EXE = $U2Exe } } }
} else {
    Write-Host 'Night-Timing: no U2 build found by 00:30; u2-8 skipped.'
}
if ($Dry) { $jobs = @($jobs[0]) }

$pairsFile = Join-Path $OutRoot 'pairs.txt'
$all = @()
$slot = Enter-TestSlot -Kind Timing
try {
    Write-Host "Night-Timing: timing slot held at $(Get-Date -Format HH:mm); $($jobs.Count) job(s), $Pairs pair(s) each, $Seconds s per run"
    foreach ($job in $jobs) {
        if (-not $Dry -and (Get-Date).Hour -ge 5) { Write-Host "Night-Timing: 05:00 reached; $($job.Name) and later skipped."; break }
        if (-not (Test-Path $job.Exe)) { Write-Host "Night-Timing: $($job.Name): no exe at $($job.Exe); skipped."; continue }
        $dir = Join-Path $OutRoot $job.Name
        $bench = @{ Exe = $job.Exe; Configs = $job.Configs; Runs = $Pairs; Seconds = $Seconds; OutDir = $dir }
        if ($job.Base) { $bench.BaseEnv = $job.Base }
        if ($Dry) { $bench.KeepDisturbed = $true } # a plumbing check in the daytime: don't wait for a quiet machine
        & (Join-Path $PSScriptRoot 'Bench-Race.ps1') @bench
        $runsCsv = Join-Path $dir 'runs.csv'
        if (-not (Test-Path $runsCsv)) { "$($job.Name): no results" | Add-Content $pairsFile; continue }
        $runs = @(Import-Csv $runsCsv)
        $all += $runs | Select-Object @{ n = 'job'; e = { $job.Name } }, *
        $names = @($job.Configs.Keys)
        $a = @($runs | Where-Object { $_.config -eq $names[0] }); $b = @($runs | Where-Object { $_.config -eq $names[1] })
        for ($i = 0; $i -lt [Math]::Min($a.Count, $b.Count); $i++) {
            $ra = $a[$i]; $rb = $b[$i]
            $num = { param($v) if ("$v" -match '^-?[0-9.]+$') { [double]$v } else { [double]::NaN } }
            $line = '{0} pair {1}: game busy {2} -> {3} ms ({4:+0.00;-0.00} ms, {5} minus {6}); gx worker {7} -> {8}; render {9} -> {10}{11}' -f `
                $job.Name, ($i + 1), $ra.busymed, $rb.busymed, ((& $num $rb.busymed) - (& $num $ra.busymed)), $names[1], $names[0],
                $ra.gxw, $rb.gxw, $ra.rw, $rb.rw, $(if ($ra.disturbed -eq 'True' -or $rb.disturbed -eq 'True') { '  DISTURBED' } else { '' })
            $line | Add-Content $pairsFile
            Write-Host $line
        }
    }
} finally {
    Exit-TestSlot $slot
    if ($all.Count) { $all | Export-Csv -NoTypeInformation -Path (Join-Path $OutRoot 'all-runs.csv') }
    Write-Host "Night-Timing: done at $(Get-Date -Format HH:mm); $pairsFile"
    Stop-Transcript | Out-Null
}
