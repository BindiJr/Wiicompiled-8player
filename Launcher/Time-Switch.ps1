# Time-Switch.ps1: alternating off/on timing pairs for one switch, alone on the machine (the timing slot of
# Test-Slot.ps1: no other test game, no build), through Bench-Race.ps1 (8 screens, MKW_PERF_STATS, quiet-machine
# guard). Made to run on the second PC through Remote-Build:
#
#   .\Launcher\Remote-Build.ps1 -Name w-mytask -Script Time-Switch.ps1 -EnvPairs 'MKW_TIME_SWITCH=MKW_X=1' `
#       -Fetch C:\mkw\test\time-switch -FetchTo D:\somewhere
#
# The switch comes from -Switch or MKW_TIME_SWITCH (NAME=VALUE; it may arrive inside MKW_CHECK_SWITCHES, as
# Remote-Build -Env sends it); MKW_TIME_PAIRS / MKW_TIME_SECONDS likewise. Every other switch in
# MKW_CHECK_SWITCHES (the playtest switches) goes to both sides. Output in -OutDir: Bench-Race's runs.csv and
# summary.csv, and pairs.txt (one line per pair: game-thread busy ms off, on, on minus off).
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string]$Switch = '',
    [int]$Pairs = 4,
    [int]$Seconds = 75,
    [string]$OutDir = $(if (Test-Path 'C:\mkw\test') { 'C:\mkw\test\time-switch' } else { Join-Path $env:TEMP 'time-switch' })
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')
$both = @{}
foreach ($pair in (@($env:MKW_CHECK_SWITCHES) -join ',') -split ',' | Where-Object { $_ -match '=' }) {
    $k, $v = $pair -split '=', 2
    switch ($k.Trim()) {
        'MKW_TIME_SWITCH' { if (-not $Switch) { $Switch = $v.Trim() } }
        'MKW_TIME_PAIRS' { $Pairs = [int]$v }
        'MKW_TIME_SECONDS' { $Seconds = [int]$v }
        default { $both[$k.Trim()] = $v.Trim() }
    }
}
if ($env:MKW_TIME_SWITCH -and -not $Switch) { $Switch = $env:MKW_TIME_SWITCH }
if ($env:MKW_TIME_PAIRS) { $Pairs = [int]$env:MKW_TIME_PAIRS }
if ($env:MKW_TIME_SECONDS) { $Seconds = [int]$env:MKW_TIME_SECONDS }
if ($Switch -notmatch '^([A-Z0-9_]+)=(.+)$') { throw 'Give the switch as -Switch NAME=VALUE or MKW_TIME_SWITCH' }
$name = $Matches[1]; $value = $Matches[2]
$both.Remove($name)
if (Test-Path $OutDir) { Remove-Item $OutDir -Recurse -Force }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$slot = Enter-TestSlot -Kind Timing
try {
    # a warm shader cache: MergePlay's, else the newest one Pre-Playtest-Check left (the second PC has no MergePlay)
    $seed = Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\MergePlay'
    if (-not (Test-Path (Join-Path $seed 'UserData\Cache\dawn_cache.db'))) {
        $warm = Get-ChildItem (Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\CheckShaderCache') -Directory -ErrorAction SilentlyContinue |
            Where-Object { Test-Path (Join-Path $_.FullName 'complete') } | Sort-Object Name | Select-Object -Last 1
        if ($warm) { $seed = $warm.FullName }
    }
    $copy = New-TestCopy -ExeDir $ExeDir -Name 'TIME' -ShaderCacheFrom $seed
    $base = @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1'; MKW_FRAMERATE = '60'; MKW_BOOT_SECTION = '27' }
    foreach ($k in $both.Keys) { $base[$k] = $both[$k] }
    & (Join-Path $PSScriptRoot 'Bench-Race.ps1') -Exe (Join-Path $copy 'WiiCompiled.exe') -BaseEnv $base `
        -Configs ([ordered]@{ off = @{}; on = @{ $name = $value } }) -Runs $Pairs -Seconds $Seconds -OutDir $OutDir *>&1 |
        Out-File -FilePath (Join-Path $OutDir 'bench.log') -Encoding utf8 -Width 400
    $runs = @(Import-Csv (Join-Path $OutDir 'runs.csv'))
    $lines = @("$name=$value against off; base switches: $(($both.Keys | Sort-Object | ForEach-Object { "$_=$($both[$_])" }) -join ',')")
    foreach ($r in ($runs | Select-Object -ExpandProperty run -Unique)) {
        $a = $runs | Where-Object { $_.run -eq $r -and $_.config -eq 'off' } | Select-Object -Last 1
        $b = $runs | Where-Object { $_.run -eq $r -and $_.config -eq 'on' } | Select-Object -Last 1
        if (-not $a -or -not $b) { continue }
        $lines += ('pair {0}: busy off {1} on {2} diff {3:N3} | median off {4} on {5} diff {6:N3} | disturbed {7}/{8}' -f $r, $a.busy, $b.busy,
            ([double]$b.busy - [double]$a.busy), $a.busymed, $b.busymed, ([double]$b.busymed - [double]$a.busymed), $a.disturbed, $b.disturbed)
    }
    $lines | Set-Content (Join-Path $OutDir 'pairs.txt') -Encoding UTF8
    $lines | ForEach-Object { Write-Host $_ }
} finally {
    Exit-TestSlot $slot
}
