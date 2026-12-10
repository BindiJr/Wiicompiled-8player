<#
.SYNOPSIS
  Headless checks of the controller rules (docs/8-player/39-controller-rules.md) with scripted virtual
  pads (MKW_TEST_PADS): title-screen claims, join orders, a spare taking over a missing player.
.EXAMPLE
  powershell -File Launcher\Test-ControllerRules.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\Live"
.NOTES
  Pad reads run at ~60 a second; a press lasts 6 reads. The connect page of MKW_BOOT_SECTION=54 is up by
  read ~1500 (Pre-Playtest-Check's SOLO case). Real controllers are ignored while MKW_TEST_PADS is set,
  so aurora's own placement (plug order, coming back) is checked with real pads in Live, not here.
#>
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string[]]$Only = @(),
    [int]$CaseTimeout = 150,
    # playtest switches for every case, NAME=VALUE
    [string[]]$Switch = @(),
    # copy the whole Config.toml of -ExeDir instead of clean settings (Test-Slot.ps1 New-TestCopy)
    [switch]$KeepSettings,
    # a warm folder whose UserData\Cache\dawn_cache.db seeds each copy; '' for a cold cache
    [string]$ShaderCacheFrom = (Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\MergePlay')
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
# Each case: a pass/fail test slot, a fresh copy of -ExeDir and a clean environment (Test-Slot.ps1).
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')
# Two cases run windowed (menu checks): test switches such as MKW_TEST_PADS only take effect there with
# MKW_ALLOW_TEST_SWITCHES=1 (runtime env_switches.h; --headless runs don't need it).
$baseEnv = @{ MKW_ALLOW_TEST_SWITCHES = '1' }
$switches = ConvertTo-SwitchTable $Switch

$exe = (Resolve-Path -LiteralPath (Join-Path $ExeDir 'WiiCompiled.exe')).Path
if ($exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }

# Pads pressing A one after another, from read $start, $gap reads apart.
function Presses([int[]]$pads, [int]$start = 1500, [int]$gap = 150) {
    $t = $start
    @($pads | ForEach-Object { "${t}:${_}:A"; $t += $gap }) -join ','
}

# (--headless needs race arguments; with MKW_BOOT_SECTION=54 the boot opens the menus, as Pre-Playtest-Check's SOLO.)
$menuArgs = @('--headless', '--race-players=4', '--race=0x0D')
$joinMenu = @{ MKW_BOOT_SECTION = '54'; MKW_EIGHT_VIEW = '1' }
$cases = @(
    # The user's case (Dec 6, 2026): the controller on port 2 presses A on the title screen. It becomes player 1
    # (moved to port 1), and port 1's controller moves to port 2. A normal boot (a window), to reach the title. Pad 2 presses every 2 s from the boot on; the
    # strap screen takes the first, the title the next.
    @{ Name = 'TITLE2'; Env = @{ MKW_TEST_PADS = ((0..12 | ForEach-Object { "$(300 + $_ * 120):2:A" }) -join ',') }
       Args = @(); Seconds = 50
       Expect = @("port 2's controller pressed on the title screen; it is player 1",
                  'test pads on ports 1-8: 2 1 3 4 5 6 7 8', 'player 1 is on port 1') }
    # A controller on slots 5-8 starts the game (user, Dec 6, 2026: 8BitDo / Xbox pads on ports 5-8 couldn't):
    # pad 6's first press, during the start-up screens or on the title, makes it player 1 on port 1.
    @{ Name = 'TITLE6'; Env = @{ MKW_TEST_PADS = ((0..12 | ForEach-Object { "$(300 + $_ * 120):6:A" }) -join ',') }
       Args = @(); Seconds = 50
       Expect = @("port 6's controller pressed on the title screen; it is player 1",
                  'test pads on ports 1-8: 6 2 3 4 5 1 7 8', 'player 1 is on port 1') }
    # 8 players join in a scrambled order: pad k's press makes it the next player, on that player's port.
    @{ Name = 'JOIN8'; Env = $joinMenu + @{ MKW_TEST_MENU_PLAYERS = '8'; MKW_TEST_PADS = (Presses @(3, 1, 6, 2, 5, 8, 4, 7)) }
       Args = $menuArgs; Seconds = 60
       Expect = @('test pads on ports 1-8: 3 1 6 2 5 8 4 7', 'player 8 joined', 'player 4 is on port 4') }
    # 3 players (pads 2, 5, 1), then player 3's pad goes and spare pad 7 takes over with A.
    @{ Name = 'TAKEOVER'; Env = $joinMenu + @{ MKW_TEST_MENU_PLAYERS = '3'
                                              MKW_TEST_PADS = ((Presses @(2, 5, 1)) + ',2000:1:OFF,2200:7:A') }
       Args = $menuArgs; Seconds = 60
       Expect = @('test pads on ports 1-8: 2 5 1 4 3 6 7 8', "port 7's controller pressed A; it takes over player 3",
                  'test pads on ports 1-8: 2 5 7 4 3 6 1 8') }
)
if ($Only.Count -gt 0) {
    $want = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().ToUpperInvariant() })
    $cases = @($cases | Where-Object { $want -contains $_.Name.ToUpperInvariant() })
    if ($cases.Count -eq 0) { throw "No case named $($Only -join ', ')" }
}

$failed = 0
foreach ($case in $cases) {
    $slot = Enter-TestSlot -Kind PassFail
    $proc = $null; $runDir = $null
    try {
        $dir = New-TestCopy -ExeDir $ExeDir -Name $case.Name -KeepSettings:$KeepSettings -ShaderCacheFrom $ShaderCacheFrom
        $gameEnv = $baseEnv.Clone()
        foreach ($k in $case.Env.Keys) { $gameEnv[$k] = [string]$case.Env[$k] }
        foreach ($k in $switches.Keys) { $gameEnv[$k] = $switches[$k] }
        $logRoots = @(Join-Path $dir 'UserData\Logs')
        $t0 = Get-Date
        $proc = Start-TestGame -Dir $dir -Arguments $case.Args -Env $gameEnv
        while (((Get-Date) - $t0).TotalSeconds -lt [Math]::Min($case.Seconds, $CaseTimeout) -and -not $proc.HasExited) {
            Start-Sleep -Seconds 2
            if (-not $runDir) { $runDir = Find-TestRunFolder $logRoots $proc.Id $t0 }
        }
        Stop-TestGame $proc
        Start-Sleep -Seconds 2
    } finally {
        Stop-TestGame $proc
        Exit-TestSlot $slot
    }
    if (-not $runDir) { $runDir = Find-TestRunFolder $logRoots $proc.Id $t0 }
    $log = if ($runDir) { Join-Path $runDir 'console.log' } else { $null }
    $text = if ($log -and (Test-Path -LiteralPath $log)) { Get-Content -LiteralPath $log -Raw } else { '' }
    Remove-TestCopyFiles $dir
    $why = @()
    if (-not $text) { $why += 'no console.log' }
    foreach ($e in $case.Expect) { if ($text -and -not $text.Contains($e)) { $why += "no line '$e'" } }
    if ($text -match 'OFF RULE') { $why += 'a player is off their port (OFF RULE)' }
    if ($text -match 'unmapped guest touch(?!es)|Runtime error') { $why += 'crash / runtime error' }
    if ($why.Count -eq 0) { Write-Host "PASS $($case.Name)" -ForegroundColor Green }
    else { $failed++; Write-Host "FAIL $($case.Name): $($why -join '; ')`n     log: $log" -ForegroundColor Red }
}
exit $(if ($failed -eq 0) { 0 } else { 1 })
