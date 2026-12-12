# Right-trigger check (docs/8-player/41-controller-layout.md): a half-pulled right trigger must not reach the
# game as R (= B: brake, or a hop when pressed while A is held).
#
#   .\Launcher\Test-TriggerStop.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\<test folder>"
#
# Three headless 1-player races (--race-players=1), port 1 a scripted pad holding A all race
# (MKW_TEST_PADS + MKW_TEST_HOLD, runtime/src/hle/input/trigger_feel.cpp; MKW_TEST_TRIGGER_LOG=1 logs, every
# 30 PAD reads, port 1's status as the game gets it and racer 0's race completion):
#   1. control: A only. Gives the read at which the race starts (stage 2) and the progress made after it.
#   2. new:     A, plus the right trigger ramped 0 -> 200 of 255 (78%, short of the click) and held there,
#               starting 1 s after GO (low speed). Passes when the game never sees R and the kart keeps
#               at least -MinShare of the control's progress.
#   3. old:     the same with MKW_TRIGGER_CLICK=0 (the trigger's travel 1:1, R from 150): the reproduction.
#               Reported, not judged.
# Exit 0 on PASS. Waits while any WiiCompiled, ninja or cmake process runs.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ExeDir,
    [int]$Window = 420,       # PAD reads after GO that are compared (~7 s)
    [int]$RampAt = 60,        # reads after GO when the trigger starts moving
    [int]$RampLength = 60,
    [int]$Level = 200,
    [double]$MinShare = 0.9,
    [int]$Timeout = 180
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$exe = (Resolve-Path -LiteralPath (Join-Path $ExeDir 'WiiCompiled.exe')).Path
if ($exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }

function Invoke-Race([string]$Name, [string]$Hold, [hashtable]$Extra, [int]$StopAfterGo) {
    while ($true) {
        $busy = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -in @('WiiCompiled', 'ninja', 'cmake') })
        if ($busy.Count -eq 0) { break }
        Write-Host ("  waiting: {0} running" -f (($busy | ForEach-Object { "$($_.ProcessName) ($($_.Id))" }) -join ', '))
        Start-Sleep -Seconds 15
    }
    $envs = @{ MKW_TEST_PADS = '1:1:A'; MKW_TEST_HOLD = $Hold; MKW_TEST_TRIGGER_LOG = '1'; MKW_EIGHT_VIEW = '0' }
    foreach ($k in $Extra.Keys) { $envs[$k] = $Extra[$k] }
    $saved = @{}
    foreach ($k in @($envs.Keys) + @('MKW_TRIGGER_CLICK')) {
        $saved[$k] = [Environment]::GetEnvironmentVariable($k, 'Process')
        [Environment]::SetEnvironmentVariable($k, $(if ($envs.ContainsKey($k)) { [string]$envs[$k] } else { $null }), 'Process')
    }
    $t0 = Get-Date
    try {
        $proc = Start-Process -FilePath $exe -ArgumentList @('--headless', '--race-players=1') -PassThru -WorkingDirectory $ExeDir -WindowStyle Hidden
    } finally {
        foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') }
    }
    Write-Host "$Name run: pid $($proc.Id)"
    $roots = @((Join-Path $ExeDir 'UserData\Logs'), (Join-Path $env:LOCALAPPDATA 'WiiCompiled12P\Logs'), (Join-Path $env:LOCALAPPDATA 'WiiCompiled8P\Logs'), (Join-Path $env:LOCALAPPDATA 'WiiCompiled\Logs'))
    $since = ([DateTimeOffset]$t0).ToUnixTimeSeconds() - 5
    $log = $null
    $deadline = $t0.AddSeconds($Timeout)
    while ((Get-Date) -lt $deadline -and -not $proc.HasExited) {
        Start-Sleep -Seconds 2
        if (-not $log) {
            foreach ($root in $roots) {
                if (-not (Test-Path -LiteralPath $root)) { continue }
                $hit = Get-ChildItem -LiteralPath $root -Directory -Filter "*_pid$($proc.Id)" -ErrorAction SilentlyContinue |
                    Where-Object { $_.Name -match "_(\d+)_pid$($proc.Id)$" -and [long]$Matches[1] -ge $since } | Select-Object -First 1
                if ($hit) { $log = Join-Path $hit.FullName 'console.log'; break }
            }
        }
        if ($log -and (Test-Path -LiteralPath $log)) {
            $rows = @(Read-Rows $log)
            $go = @($rows | Where-Object { $_.Stage -eq 2 } | Select-Object -First 1)
            if ($go.Count -gt 0 -and ($rows[-1].Read - $go[0].Read) -ge $StopAfterGo) { break }
        }
    }
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force; $proc.WaitForExit(15000) | Out-Null }
    Start-Sleep -Seconds 2
    if (-not $log) { throw "$Name run: no console.log found" }
    return $log
}

function Read-Rows([string]$Log) {
    $re = [regex]'\[trigger\] read (\d+) stage (\d+) completion (-?[\d.]+) \| buttons ([0-9a-f]+) trigR (\d+) -> game: accel (\d) brake/drift (\d) \(R (\d)\)'
    # (The game still has the log open for writing: read it with sharing.)
    $fs = [IO.FileStream]::new($Log, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
    $reader = [IO.StreamReader]::new($fs)
    $lines = [System.Collections.Generic.List[string]]::new()
    try { while ($null -ne ($l = $reader.ReadLine())) { $lines.Add($l) } } finally { $reader.Dispose() }
    foreach ($line in $lines) {
        $m = $re.Match($line)
        if ($m.Success) {
            [pscustomobject]@{ Read = [int]$m.Groups[1].Value; Stage = [int]$m.Groups[2].Value; Completion = [double]$m.Groups[3].Value
                               TrigR = [int]$m.Groups[5].Value; Brake = [int]$m.Groups[7].Value; R = [int]$m.Groups[8].Value }
        }
    }
}

function Measure-Run([string]$Log, [int]$Go) {
    $rows = @(Read-Rows $Log | Where-Object { $_.Read -ge $Go -and $_.Read -le $Go + $Window })
    if ($rows.Count -lt 2) { throw "too few [trigger] lines after GO in $Log" }
    [pscustomobject]@{ Progress = $rows[-1].Completion - $rows[0].Completion; RReads = @($rows | Where-Object { $_.R -eq 1 }).Count
                       MaxTrigR = ($rows | Measure-Object TrigR -Maximum).Maximum; Rows = $rows.Count; Log = $Log }
}

# 1. control
$logC = Invoke-Race 'control' '1-999999:1:A' @{} ($Window + 30)
$go = @(Read-Rows $logC | Where-Object { $_.Stage -eq 2 } | Select-Object -First 1)
if ($go.Count -eq 0) { throw "control run never reached the race (stage 2): $logC" }
$goRead = $go[0].Read
$c = Measure-Run $logC $goRead
Write-Host ("  GO at read {0}; control progress {1:N4} laps in {2} reads" -f $goRead, $c.Progress, $Window)

# 2 / 3. the trigger: ramp to $Level, hold it to the end of the window
$from = $goRead + $RampAt; $rampEnd = $from + $RampLength; $end = $goRead + $Window + 60
$hold = "1-999999:1:A;$from-$($rampEnd):1:R=0..$Level;$($rampEnd + 1)-$($end):1:R=$Level"
$results = @{}
foreach ($case in @(@{ Name = 'new'; Env = @{} }, @{ Name = 'old'; Env = @{ MKW_TRIGGER_CLICK = '0' } })) {
    $log = Invoke-Race $case.Name $hold $case.Env ($Window + 30)
    # (A headless boot reaches GO at about the same read; take each run's own.)
    $g = @(Read-Rows $log | Where-Object { $_.Stage -eq 2 } | Select-Object -First 1)
    $r = Measure-Run $log $(if ($g.Count -gt 0) { $g[0].Read } else { $goRead })
    $results[$case.Name] = $r
    Write-Host ("  {0}: progress {1:N4} laps ({2:P0} of control), game saw R in {3} of {4} samples, max analog R {5}" -f `
        $case.Name, $r.Progress, ($r.Progress / [math]::Max($c.Progress, 1e-6)), $r.RReads, $r.Rows, $r.MaxTrigR)
}

$new = $results['new']
$ok = $new.RReads -eq 0 -and $new.Progress -ge $MinShare * $c.Progress
Write-Host ''
if ($ok) {
    Write-Host "PASS: a right trigger held at $Level/255 short of the click never reaches the game as R; the kart keeps going." -ForegroundColor Green
    exit 0
}
Write-Host "FAIL: new feel - R seen $($new.RReads) times, progress $([math]::Round($new.Progress, 4)) vs control $([math]::Round($c.Progress, 4))" -ForegroundColor Red
Write-Host "  logs: control $logC, new $($new.Log)"
exit 1
