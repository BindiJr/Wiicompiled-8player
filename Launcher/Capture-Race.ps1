# Capture-Race.ps1: headless boot races at chosen window shapes and switches, one frame each plus the frame times
# (MKW_PERF_STATS), through a pass/fail test slot and a fresh test copy. For layout comparisons on the second PC:
#   .\Launcher\Remote-Build.ps1 -Name w-x -Script Capture-Race.ps1 -Fetch C:\mkw\test\capture-race -FetchTo <dir>
# With no -Runs, the L3 set (doc 40): the game's 2-player race, top/bottom and side by side (MKW_TWO_PLAYER_VERTICAL),
# at 16:9 and 21:9, on Luigi Circuit, DK Summit and Moonview Highway.
# A run: "<name>|<width>x<height>|<course>|<players>|<boot section>|<NAME=value;NAME=value>".
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string[]]$Runs = @(),
    [int]$Step = 1500,
    [int]$ExtraSeconds = 25,
    [string]$OutDir = $(if (Test-Path 'C:\mkw\test') { 'C:\mkw\test\capture-race' } else { Join-Path $env:TEMP 'capture-race' })
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')
if (-not $Runs) {
    # L3 round 2: side by side with its HUD, divider and minimap; the two 21:9 Luigi runs again; and the game's
    # top/bottom race with the per-cell camera rule off, to see whether the 110-degree cap touches it.
    foreach ($course in '0x08', '0x06', '0x0A') {
        foreach ($shape in '1920x1080', '1680x720') {
            $Runs += "r2-$course-$shape-lr|$shape|$course|2|21|MKW_TWO_PLAYER_VERTICAL=1"
        }
    }
    $Runs += 'r2-0x08-1680x720-tb|1680x720|0x08|2|21|'
    $Runs += 'r2-0x06-1920x1080-tb-camoff|1920x1080|0x06|2|21|MKW_EIGHT_VIEW_CAMERA=off'
    $Runs += 'r2-0x06-1920x1080-tb|1920x1080|0x06|2|21|'
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
$summary = Join-Path $OutDir 'runs.txt'
foreach ($run in $Runs) {
    $name, $size, $course, $players, $section, $extra = $run -split '\|'
    $dir = Join-Path $OutDir $name
    if (Test-Path (Join-Path $dir ('step-{0:D6}.bmp' -f $Step))) { continue }
    New-Item -ItemType Directory -Force $dir | Out-Null
    $w, $h = $size -split 'x'
    $slot = Enter-TestSlot -Kind PassFail
    try {
        $copy = New-TestCopy -ExeDir $ExeDir -Name ("cap-" + $name)
        Add-Content -LiteralPath (Join-Path $copy 'UserData\Config.toml') -Encoding UTF8 -Value @"

[video]
display_mode = "windowed"
window_width = $w
window_height = $h
resolution_multiplier = 1
"@
        $envs = @{ MKW_RACE_DETERMINISTIC = '1'; MKW_FRAMERATE = '60'; MKW_CAPTURE_STEPS = "$Step"; MKW_CAPTURE_DIR = $dir
                   MKW_BOOT_SECTION = $section; MKW_PERF_STATS = '1' }
        foreach ($pair in ($extra -split ';' | Where-Object { $_ -match '=' })) { $k, $v = $pair -split '=', 2; $envs[$k.Trim()] = $v.Trim() }
        $proc = Start-TestGame -Dir $copy -Arguments @('--headless', '--race-cpu', "--race-players=$players", "--race=$course") -Env $envs
        $file = Join-Path $dir ('step-{0:D6}.bmp' -f $Step)
        $deadline = (Get-Date).AddSeconds(300 + $Step / 60)
        while ((Get-Date) -lt $deadline -and -not $proc.HasExited -and -not (Test-Path $file)) { Start-Sleep 2 }
        $got = Test-Path $file
        if ($got -and -not $proc.HasExited) { Start-Sleep $ExtraSeconds }
        if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force; $proc.WaitForExit(10000) | Out-Null }
        $log = Get-ChildItem (Join-Path $copy 'UserData\Logs') -Recurse -Filter console.log -ErrorAction SilentlyContinue | Select-Object -First 1
        $busy = @()
        if ($log) {
            Copy-Item $log.FullName (Join-Path $dir 'console.log')
            $busy = @([regex]::Matches((Get-Content $log.FullName -Raw), 'busy ms/frame over 240 frames: avg [\d.]+ median ([\d.]+)') |
                ForEach-Object { [double]$_.Groups[1].Value } | Where-Object { $_ -gt 1 } | Sort-Object)
        }
        $median = if ($busy.Count) { $busy[[int]($busy.Count / 2)] } else { 0 }
        $line = "{0} capture={1} exited={2} windows={3} busy_median={4:N2}" -f $name, $got, $proc.HasExited, $busy.Count, $median
        $line | Add-Content $summary
        Write-Host $line
    } finally {
        Exit-TestSlot $slot
    }
}
Get-Content $summary
