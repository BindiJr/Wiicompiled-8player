# Visual check: does a build draw the same pictures as another? (docs/8-player/31-visual-check.md)
#
# Plays a deterministic headless boot race (MKW_RACE_DETERMINISTIC=1, native 60 fps), saves the drawn frame
# after chosen race steps (MKW_CAPTURE_STEPS, runtime/src/frame_capture.cpp), and compares them pixel by
# pixel with a baseline folder from an earlier run. Each differing step gets a diff image: unchanged pixels
# dimmed, changed ones red.
#
#   # 1. baseline from the build before a change
#   .\Launcher\Visual-Check.ps1 -Exe "$env:LOCALAPPDATA\Programs\WiiCompiled\TestA\WiiCompiled.exe" -OutDir C:\vc\before
#   # 2. the build after it, compared with the baseline
#   .\Launcher\Visual-Check.ps1 -Exe "$env:LOCALAPPDATA\Programs\WiiCompiled\TestB\WiiCompiled.exe" -OutDir C:\vc\after -Baseline C:\vc\before
#   # compare two existing folders only
#   .\Launcher\Visual-Check.ps1 -OutDir C:\vc\after -Baseline C:\vc\before
#
# Exit code: 0 when every step matches (or no baseline was given), 1 when any differs or is missing.
# The game runs in a fresh copy of -Exe's folder (Test-Slot.ps1 New-TestCopy) with clean settings and a clean
# environment (only this script's switches and -ExtraEnv), in a pass/fail test slot. The user's settings (Auto
# resolution, 4x MSAA, per-pixel lighting) made a build differ from itself by 0.003-0.016% of pixels (Dec 9, 2026);
# -KeepSettings uses -Exe's own Config.toml anyway.
[CmdletBinding()]
param(
    [string]$Exe = '',
    [Parameter(Mandatory = $true)][string]$OutDir,
    [string]$Baseline = '',
    # race steps (60 per second of race, counted from the first RaceScene update) to capture
    [int[]]$Steps = @(300, 900, 1500, 2400, 3300, 4200, 5100),
    # 8p: 8 screens, racers 5-8 local and CPU-driven; 4p: the game's own 4-player split screen
    [ValidateSet('8p', '4p')][string]$Scenario = '8p',
    # course, as the boot shortcut takes it (e.g. 0x0D); empty = the shortcut's default
    [string]$Race = '',
    # extra environment for the game (e.g. @{ MKW_GX_VTX_SHADOW_DL = '0' } to check a switch)
    [hashtable]$ExtraEnv = @{},
    # a pixel counts as changed when a colour channel differs by more than this
    [int]$Tolerance = 0,
    # copy the whole Config.toml of -Exe's folder instead of clean settings
    [switch]$KeepSettings,
    # a warm folder whose UserData\Cache\dawn_cache.db seeds the copy; '' for a cold cache
    [string]$ShaderCacheFrom = (Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\MergePlay')
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')

Add-Type -TypeDefinition @'
using System;
using System.IO;
public static class VisualCheckBmp {
    // 24-bit bottom-up BMPs as aurora_capture_next_frame writes them.
    static byte[] Load(string path, out int w, out int h, out int row) {
        byte[] b = File.ReadAllBytes(path);
        if (b.Length < 54 || b[0] != 'B' || b[1] != 'M' || BitConverter.ToInt16(b, 28) != 24) throw new Exception("not a 24-bit BMP: " + path);
        w = BitConverter.ToInt32(b, 18); h = BitConverter.ToInt32(b, 22);
        row = (w * 3 + 3) & ~3;
        return b;
    }
    // Returns "changed maxDiff x0 y0 x1 y1" (top-down coordinates; -1s when nothing changed); writes diffPath when changed.
    public static string Compare(string a, string b, int tolerance, string diffPath) {
        int wa, ha, ra, wb, hb, rb;
        byte[] A = Load(a, out wa, out ha, out ra);
        byte[] B = Load(b, out wb, out hb, out rb);
        if (wa != wb || ha != hb) return "size " + wa + "x" + ha + " vs " + wb + "x" + hb;
        long changed = 0; int maxDiff = 0, x0 = int.MaxValue, y0 = int.MaxValue, x1 = -1, y1 = -1;
        byte[] D = (byte[])B.Clone();
        for (int y = 0; y < ha; ++y) {
            int o = 54 + y * ra;
            for (int x = 0; x < wa; ++x, o += 3) {
                int d = Math.Max(Math.Abs(A[o] - B[o]), Math.Max(Math.Abs(A[o + 1] - B[o + 1]), Math.Abs(A[o + 2] - B[o + 2])));
                if (d > maxDiff) maxDiff = d;
                if (d > tolerance) {
                    ++changed;
                    int ty = ha - 1 - y;
                    if (x < x0) x0 = x; if (x > x1) x1 = x; if (ty < y0) y0 = ty; if (ty > y1) y1 = ty;
                    D[o] = 0; D[o + 1] = 0; D[o + 2] = 255;
                } else {
                    D[o] = (byte)(B[o] / 3); D[o + 1] = (byte)(B[o + 1] / 3); D[o + 2] = (byte)(B[o + 2] / 3);
                }
            }
        }
        if (changed > 0 && diffPath != null) File.WriteAllBytes(diffPath, D);
        if (changed == 0) { x0 = y0 = x1 = y1 = -1; }
        return changed + " " + maxDiff + " " + x0 + " " + y0 + " " + x1 + " " + y1 + " " + ((long)wa * ha);
    }
}
'@

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path

if ($Exe) {
    if (-not (Test-Path -LiteralPath $Exe)) { throw "No executable at $Exe" }
    $Exe = (Resolve-Path -LiteralPath $Exe).Path
    if ($Exe -match '\\native-build\\') { throw 'Copy the build to a test folder; never run from native-build.' }
    Get-ChildItem -LiteralPath $OutDir -Filter 'step-*.bmp' | Remove-Item -Force
    $gameEnv = @{
        MKW_RACE_DETERMINISTIC = '1'; MKW_FRAMERATE = '60'; MKW_BOOT_SECTION = '27'
        MKW_CAPTURE_STEPS = ($Steps -join ','); MKW_CAPTURE_DIR = $OutDir
    }
    if ($Scenario -eq '8p') {
        $gameEnv += @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1' }
    }
    foreach ($k in $ExtraEnv.Keys) { $gameEnv[$k] = [string]$ExtraEnv[$k] }
    $gameArgs = @('--race-players=4', '--race-cpu', '--headless')
    if ($Race) { $gameArgs += "--race=$Race" }

    $slot = Enter-TestSlot -Kind PassFail
    $proc = $null; $dir = $null; $exitedEarly = $false
    try {
        $dir = New-TestCopy -ExeDir (Split-Path $Exe) -Name 'visual-check' -KeepSettings:$KeepSettings -ShaderCacheFrom $ShaderCacheFrom
        $proc = Start-TestGame -Dir $dir -Arguments $gameArgs -Env $gameEnv
        # Boot and loading take ~20-40 s; the race runs at 60 steps per second (slower if frames are late).
        $last = [int]($Steps | Measure-Object -Maximum).Maximum
        $deadline = (Get-Date).AddSeconds(90 + 2 * $last / 60)
        $lastFile = Join-Path $OutDir ('step-{0:D6}.bmp' -f $last)
        Write-Host "Capturing $($Steps.Count) frames into $OutDir (game pid $($proc.Id), copy $dir)..."
        while ((Get-Date) -lt $deadline -and -not $proc.HasExited -and -not (Test-Path -LiteralPath $lastFile)) {
            Start-Sleep -Seconds 2
        }
        Start-Sleep -Seconds 2 # let the last file finish writing
        $exitedEarly = $proc.HasExited
    } finally {
        Stop-TestGame $proc
        Exit-TestSlot $slot
        Remove-TestCopyFiles $dir
    }
    $got = @(Get-ChildItem -LiteralPath $OutDir -Filter 'step-*.bmp').Count
    Write-Host ("Captured {0} of {1}{2}" -f $got, $Steps.Count, $(if ($exitedEarly) { ' (the game exited early)' } else { '' }))
}

if (-not $Baseline) { exit 0 }
if (-not (Test-Path -LiteralPath $Baseline)) { throw "No baseline folder at $Baseline" }
$Baseline = (Resolve-Path -LiteralPath $Baseline).Path

$failed = $false
$names = @(Get-ChildItem -LiteralPath $Baseline -Filter 'step-*.bmp' | Sort-Object Name | ForEach-Object Name)
if ($names.Count -eq 0) { throw "No step-*.bmp in $Baseline" }
foreach ($name in $names) {
    $b = Join-Path $OutDir $name
    if (-not (Test-Path -LiteralPath $b)) { Write-Host ("{0}: MISSING" -f $name); $failed = $true; continue }
    $diffPath = Join-Path $OutDir ($name -replace '\.bmp$', '-diff.bmp')
    if (Test-Path -LiteralPath $diffPath) { Remove-Item -LiteralPath $diffPath -Force }
    $r = [VisualCheckBmp]::Compare((Join-Path $Baseline $name), $b, $Tolerance, $diffPath)
    $f = $r -split ' '
    if ($f[0] -eq 'size') { Write-Host ("{0}: DIFFERENT SIZE {1}" -f $name, ($f[1..3] -join ' ')); $failed = $true; continue }
    $changed = [long]$f[0]
    if ($changed -eq 0) {
        Write-Host ("{0}: identical (max channel difference {1})" -f $name, $f[1])
    } else {
        $failed = $true
        Write-Host ("{0}: {1} pixels changed ({2:P3}), max channel difference {3}, area x {4}-{5} y {6}-{7}; diff: {8}" -f
            $name, $changed, ($changed / [double]$f[6]), $f[1], $f[2], $f[4], $f[3], $f[5], $diffPath)
    }
}
if ($failed) { Write-Host 'Visual check: DIFFERENCES'; exit 1 }
Write-Host 'Visual check: all identical'
exit 0
