# Capture-ItemHud.ps1: race captures of the item HUD (item window with an item, incoming-item alerts, the POW) at
# 4, 8, 10 and 12 screens (16:9) and 12 at 21:9, for B37 (docs/8-player/40-backlog.md). Each layout is one headless
# race in its own test copy (Test-Slot.ps1) at a forced window size; items come from test switches, not menus:
#   MKW_EXP_GIVE=7,1,9,2   a blue shell, a red shell, a star, a banana to every racer from update 900, every 300
#                          (the CPUs fire them, so alerts come up on the screens they head for)
#   MKW_TEST_POW=1450,1    one POW from racer 1 at POW update 1450; the 240 race steps after it are captured every
#                          6th as pow-step-NNNNNN.bmp
#   MKW_TEST_ALERT_MEASURE=1  one line per alert per screen in console.log: size and place against the cell, PASS/FAIL
# Frames: MKW_CAPTURE_STEPS from 1050 every 75 to 2700, into <OutDir>\<layout>\step-NNNNNN.bmp.
#
#   .\Launcher\Capture-ItemHud.ps1 -ExeDir C:\mkw\test\w-item-hud-12 -OutDir C:\mkw\test\itemhud-caps
#   .\Launcher\Capture-ItemHud.ps1 -ExeDir ... -Only 12,12w           # some layouts
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string]$OutDir = '',                              # default: itemhud-caps beside -ExeDir
    [string[]]$Only = @(),
    [int]$Width = 1280,
    [int]$RunTimeout = 240,
    [string[]]$Switch = @(),                          # extra switches for every layout, NAME=VALUE
    [string]$Steps = ((0..22 | ForEach-Object { 1050 + 75 * $_ }) -join ',')
)
$ErrorActionPreference = 'Stop'
if (-not $OutDir) { $OutDir = Join-Path (Split-Path $ExeDir -Parent) 'itemhud-caps' }
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')

$base = @{ MKW_BOOT_SECTION = '23'; MKW_RACE_DETERMINISTIC = '1'; MKW_TEST_END_RACE = '90'
           MKW_EXP_GIVE = '7,1,9,2'; MKW_TEST_POW = '1450,1'; MKW_TEST_ALERT_MEASURE = '1'
           MKW_CAPTURE_STEPS = $Steps }
$race = $base + @{ MKW_EIGHT_VIEW = '1' }
$pads = @{ MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1' }
$layouts = [ordered]@{
    '4'   = @{ Env = $base; Aspect = 16.0 / 9 }   # the game's own 4-player split (no screens past 4)
    '8'   = @{ Env = $race + $pads; Aspect = 16.0 / 9 }
    '10'  = @{ Env = $race + $pads + @{ MKW_TEST_MENU_PLAYERS = '10' }; Aspect = 16.0 / 9 }
    '12'  = @{ Env = $race + $pads + @{ MKW_TWELVE_VIEW = '1' }; Aspect = 16.0 / 9 }
    '12w' = @{ Env = $race + $pads + @{ MKW_TWELVE_VIEW = '1' }; Aspect = 21.0 / 9 }
}
$args4 = @('--headless', '--race-players=4', '--race-cpu')
$last = [int](($Steps -split ',')[-1])
New-Item -ItemType Directory -Force $OutDir | Out-Null
foreach ($name in $layouts.Keys) {
    if ($Only.Count -gt 0 -and -not ($Only -split ',' -contains $name)) { continue }
    $l = $layouts[$name]
    $w = $Width; $h = [int][Math]::Round($w / $l.Aspect / 2) * 2
    $caps = Join-Path $OutDir $name
    if (Test-Path $caps) { Remove-Item $caps -Recurse -Force }
    New-Item -ItemType Directory -Force $caps | Out-Null
    $slot = Enter-TestSlot -Kind PassFail
    try {
        $dir = New-TestCopy -ExeDir $ExeDir -Name "itemhud-$name"
        $cfg = Join-Path $dir 'UserData\Config.toml'
        Add-Content -LiteralPath $cfg -Value "`n[video]`nwindow_width = $w`nwindow_height = $h`nresolution_multiplier = 1`ndisplay_mode = `"windowed`"`n" -Encoding UTF8
        $vars = @{}; foreach ($k in $l.Env.Keys) { $vars[$k] = [string]$l.Env[$k] }
        $vars['MKW_CAPTURE_DIR'] = $caps
        foreach ($s in $Switch) { $kv = $s -split '=', 2; if ($kv.Count -eq 2) { $vars[$kv[0]] = $kv[1] } }
        $t0 = Get-Date
        $proc = Start-TestGame -Dir $dir -Arguments $args4 -Env $vars
        $want = Join-Path $caps ('step-{0:D6}.bmp' -f $last)
        while (-not $proc.HasExited -and -not (Test-Path $want) -and ((Get-Date) - $t0).TotalSeconds -lt $RunTimeout) { Start-Sleep 2 }
        Start-Sleep 2
        Stop-TestGame $proc
        $n = @(Get-ChildItem $caps -Filter *.bmp).Count
        $run = Find-TestRunFolder @(Join-Path $dir 'UserData\Logs') $proc.Id $t0
        if ($run) { Copy-Item (Join-Path $run 'console.log') (Join-Path $caps 'console.log') -ErrorAction SilentlyContinue }
        "$name ($w x $h): $n frames in $([int]((Get-Date) - $t0).TotalSeconds) s"
        Remove-TestCopyFiles $dir
    } finally { Exit-TestSlot $slot }
}
