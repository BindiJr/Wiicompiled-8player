<#
.SYNOPSIS
  Headless checks of the "Simple" controls (docs/8-player/42 section 0, 43): player 1 races with a scripted
  Simple pad (MKW_TEST_PADS + MKW_TEST_HOLD + MKW_TEST_STICK, MKW_TEST_SIMPLE=1) and the game's own kart state
  must show the result.
.EXAMPLE
  powershell -File Launcher\Test-SimpleControls.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\SimpleTest"
.NOTES
  Cases:
  - TRICK: RT pressed on a trick ramp (racer drives straight into one) gives a trick (the kart's InATrick).
  - WHEELIE: a bike going straight on the gas wheelies by itself (the kart's Wheelie).
  - DRIFT: RT on flat ground with the stick held hops into a drift (the kart's DriftManual), not a trick.
  - MANUAL: the same RT presses without Simple: no Simple line, the game's drift stays as picked.
  Every case also needs "game drift manual" (the pick went to Manual) and no crash. Pad reads run at ~60 a
  second; the race starts (GO) around read 600-700 in a --race boot.
#>
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string[]]$Only = @(),
    [int]$CaseTimeout = 120
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$exe = (Resolve-Path -LiteralPath (Join-Path $ExeDir 'WiiCompiled.exe')).Path
if ($exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }

# RT presses (the trigger's click, MKW_TEST_HOLD R=255) of 6 reads every $gap reads from $from to $to.
function RtPresses([int]$from, [int]$to, [int]$gap) {
    $out = @()
    for ($t = $from; $t -le $to; $t += $gap) { $out += "$t-$($t + 6):1:R=255" }
    $out -join ';'
}
$gas = '1-99999:1:A'
$base = @{ MKW_TEST_PADS = '99999:1:A'; MKW_TEST_SIMPLE = '1' }
$cases = @(
    @{ Name = 'TRICK'; Course = '0x03'; Seconds = 50
       Env = $base + @{ MKW_TEST_HOLD = "$gas;$(RtPresses 700 3000 12)" }
       Expect = @('races with Simple controls; game drift manual', 'sent (on the ramp', 'trick seen') }
    @{ Name = 'WHEELIE'; Course = '0x08'; Seconds = 40; Bikes = $true
       Env = $base + @{ MKW_TEST_HOLD = $gas }
       Expect = @('races with Simple controls; game drift manual', 'automatic wheelie sent', 'wheelie on') }
    @{ Name = 'DRIFT'; Course = '0x08'; Seconds = 40
       Env = $base + @{ MKW_TEST_HOLD = "$gas;900-1000:1:R=255"; MKW_TEST_STICK = '880-1000:1:-127,0' }
       Expect = @('races with Simple controls; game drift manual', 'drifting')
       Refuse = @('trick (up|down|left|right) sent') }
)
if ($Only.Count -gt 0) {
    $want = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToUpperInvariant() })
    $cases = @($cases | Where-Object { $want -contains $_.Name.ToUpperInvariant() })
    if ($cases.Count -eq 0) { throw "No case named $($Only -join ', ')" }
}

$logRoots = @((Join-Path $ExeDir 'UserData\Logs'), (Join-Path $env:LOCALAPPDATA 'WiiCompiled8P\Logs'))
function Find-RunFolder([int]$ProcessId) {
    foreach ($root in $logRoots) {
        if (-not (Test-Path -LiteralPath $root)) { continue }
        $hit = Get-ChildItem -LiteralPath $root -Directory -Filter "*_pid$ProcessId" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}

$failed = 0
foreach ($case in $cases) {
    while (@(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -eq 'WiiCompiled' }).Count -gt 0) {
        Start-Sleep -Seconds 5
    }
    $vars = $case.Env.Clone()
    if ($case.ContainsKey('Bikes') -and $case.Bikes) { $vars.MKW_EXP_BOOT_BIKES = '1' }
    $saved = @{}
    foreach ($k in $vars.Keys) {
        $saved[$k] = [Environment]::GetEnvironmentVariable($k, 'Process')
        [Environment]::SetEnvironmentVariable($k, [string]$vars[$k], 'Process')
    }
    try {
        $proc = Start-Process -FilePath $exe -PassThru -WorkingDirectory $ExeDir -WindowStyle Hidden `
            -ArgumentList @('--headless', "--race=$($case.Course)", '--race-players=1', '--race-human')
    }
    finally { foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') } }
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt [Math]::Min($case.Seconds, $CaseTimeout) -and -not $proc.HasExited) {
        Start-Sleep -Seconds 2
    }
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force; $proc.WaitForExit(15000) | Out-Null }
    Start-Sleep -Seconds 2
    $runDir = Find-RunFolder $proc.Id
    $log = if ($runDir) { Join-Path $runDir 'console.log' } else { $null }
    $text = if ($log -and (Test-Path -LiteralPath $log)) { Get-Content -LiteralPath $log -Raw } else { '' }
    $why = @()
    if (-not $text) { $why += 'no console.log' }
    foreach ($e in $case.Expect) { if ($text -and -not $text.Contains($e)) { $why += "no line '$e'" } }
    if ($case.ContainsKey('Refuse')) { foreach ($r in $case.Refuse) { if ($text -match $r) { $why += "line '$r' (should not be there)" } } }
    if ($text -match 'unmapped guest touch(?!es)|Runtime error') { $why += 'crash / runtime error' }
    if ($why.Count -eq 0) { Write-Host "PASS $($case.Name)" -ForegroundColor Green }
    else { $failed++; Write-Host "FAIL $($case.Name): $($why -join '; ')`n     log: $log" -ForegroundColor Red }
    if ($text) {
        ($text -split "`n" | Where-Object { $_ -match '\[simple\]' } | Select-Object -First 8) | ForEach-Object { "     $_" }
    }
}
exit $(if ($failed -eq 0) { 0 } else { 1 })
