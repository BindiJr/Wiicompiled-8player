# Capture-MenuPages.ps1: reference pictures of the multiplayer menus (doc 92, two-screen menu study). Each case is one
# headless menu boot (MKW_MENU_BOOT=race, boot_menu.cpp) in its own test copy (Test-Slot.ps1) at a forced window size;
# port 1 walks the pages, the stand-ins join and pick, and every -Every-th drawn frame is saved
# (MKW_CAPTURE_FRAMES / MKW_CAPTURE_DIR) so each page shows up at least once. Frames are the game's internal picture
# (892 x 456 at -Scale 1 for a 1920 x 1080 window), so -Scale 3 (MKW_TEST_RESOLUTION) gives 2675 x 1368 pictures:
#   4t   the game's own 4-player pages in Team VS: connect, character, vehicle, drift, team select, course
#   8t   our 8-player pages in Team VS
#   12t  our 12-player pages in Team VS
#
#   .\Launcher\Capture-MenuPages.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\MergePlay" -OutDir D:\caps\menus
#   .\Launcher\Capture-MenuPages.ps1 -ExeDir ... -Only 4t -Every 10
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [string[]]$Only = @(),
    [int]$Width = 1920,
    [int]$Height = 1080,
    [int]$Scale = 3,                                   # MKW_TEST_RESOLUTION: frames are the game's internal picture (892 x 456 at 1)
    [int]$First = 300,
    [int]$Last = 3000,                                 # the menus end at about frame 1800 (4 players) to 2600 (12)
    [int]$Every = 20,
    [int]$RunTimeout = 420,
    [string[]]$Switch = @()                            # extra switches for every case, NAME=VALUE
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')

$frames = (($First / $Every)..($Last / $Every) | ForEach-Object { $_ * $Every }) -join ','
$menu = @{ MKW_MENU_BOOT = 'race'; MKW_MENU_RULES = 'mode=teams'; MKW_TEST_END_RACE = '5'; MKW_TEST_SKIP_INTRO = '1'
           MKW_CAPTURE_FRAMES = $frames }
$cases = [ordered]@{
    '4t'  = $menu + @{ MKW_TEST_MENU_PLAYERS = '4' }
    '8t'  = $menu + @{ MKW_EIGHT_VIEW = '1'; MKW_TEST_MENU_PLAYERS = '8' }
    '12t' = $menu + @{ MKW_EIGHT_VIEW = '1'; MKW_TEST_MENU_PLAYERS = '12' }
}
$args4 = @('--headless', '--race-players=4', '--race=0x0D')
New-Item -ItemType Directory -Force $OutDir | Out-Null
foreach ($name in $cases.Keys) {
    if ($Only.Count -gt 0 -and -not ($Only -split ',' -contains $name)) { continue }
    $caps = Join-Path $OutDir $name
    if (Test-Path $caps) { Remove-Item $caps -Recurse -Force }
    New-Item -ItemType Directory -Force $caps | Out-Null
    $slot = Enter-TestSlot -Kind PassFail
    try {
        $dir = New-TestCopy -ExeDir $ExeDir -Name "menupages-$name"
        $cfg = Join-Path $dir 'UserData\Config.toml'
        Add-Content -LiteralPath $cfg -Value "`n[video]`nwindow_width = $Width`nwindow_height = $Height`ndisplay_mode = `"windowed`"`n" -Encoding UTF8
        $vars = @{}; foreach ($k in $cases[$name].Keys) { $vars[$k] = [string]$cases[$name][$k] }
        $vars['MKW_CAPTURE_DIR'] = $caps
        $vars['MKW_TEST_RESOLUTION'] = "$Scale"
        foreach ($s in $Switch) { $kv = $s -split '=', 2; if ($kv.Count -eq 2) { $vars[$kv[0]] = $kv[1] } }
        $t0 = Get-Date
        $proc = Start-TestGame -Dir $dir -Arguments $args4 -Env $vars
        $want = Join-Path $caps ('frame-{0:D6}.bmp' -f $Last)
        while (-not $proc.HasExited -and -not (Test-Path $want) -and ((Get-Date) - $t0).TotalSeconds -lt $RunTimeout) { Start-Sleep 2 }
        Start-Sleep 2
        Stop-TestGame $proc
        $n = @(Get-ChildItem $caps -Filter *.bmp).Count
        $run = Find-TestRunFolder @(Join-Path $dir 'UserData\Logs') $proc.Id $t0
        if ($run) { Copy-Item (Join-Path $run 'console.log') (Join-Path $caps 'console.log') -ErrorAction SilentlyContinue }
        "$name ($Width x $Height): $n frames in $([int]((Get-Date) - $t0).TotalSeconds) s"
        Remove-TestCopyFiles $dir
    } finally { Exit-TestSlot $slot }
}
