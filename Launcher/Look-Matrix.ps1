# Look-Matrix.ps1: the course matrix for graphics changes (docs/8-player/78-graphics-principles.md). Captures a fixed
# set of courses at 1, 8 and 12 screens with a candidate build (or switches) and with main, writes one side-by-side
# sheet per course (main | candidate | changed pixels in red) and prints a pixel-difference summary.
#
#   # a build against main (MergePlay here), the same switches on both
#   .\Launcher\Look-Matrix.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\MyTask"
#   # a switch or config key against main's default, in one build
#   .\Launcher\Look-Matrix.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\MergePlay" -Switch MKW_GLOW=clean
#   .\Launcher\Look-Matrix.ps1 -ExeDir <dir> -Config video.bloom_strength=50 -BaseSwitch MKW_GLOW=original
#   # on Mark (main built there as C:\mkw\test\main first: Remote-Build -Name main from a main checkout)
#   .\Launcher\Remote-Build.ps1 -Name w-mytask -Script Look-Matrix.ps1 -Env @{ MKW_LOOK_SWITCHES = 'MKW_GLOW=clean' } -Fetch C:\mkw\test\w-mytask-look -FetchTo D:\look
#
# Courses (-Courses): dk (DK Summit, bright snow), moonview (Moonview Highway, night), mall (Coconut Mall, colourful),
# daisy (Daisy Circuit, dusk); also koopa (Koopa Cape), luigi, rainbow, or a course id like 0x0D.
# Screens (-Screens): 1, 4 (the game's split), 8, 12. Each case is a deterministic headless boot race at native 60
# with CPU racers; frames are captured after the race steps in -Steps (60 per second).
#
# Sides: "main" runs -BaseDir (default: MergePlay on this PC, C:\mkw\test\main on Mark, else -ExeDir itself) with
# -BaseSwitch / -BaseConfig; "candidate" runs -ExeDir with -Switch / -Config. MKW_CHECK_SWITCHES (the playtest
# switches the check scripts pass) go to both sides. Over Remote-Build, where only -ExeDir travels, the
# environment variables MKW_LOOK_SWITCHES, MKW_LOOK_BASE_SWITCHES, MKW_LOOK_CONFIG and MKW_LOOK_BASE_CONFIG
# (items separated by ';') stand in for the four parameters; they may also arrive inside MKW_CHECK_SWITCHES.
# Config items are section.key=value lines added to the copy's clean Config.toml (value as TOML: true, 50, "auto").
#
# Games run in fresh test copies in pass/fail slots (Test-Slot.ps1), two at a time by default.
# Exit code: 0 when every frame matches main, 1 when any differs or is missing (so main against itself passes).
[CmdletBinding()]
param(
    [string]$ExeDir = '',
    [string]$BaseDir = '',
    [string]$OutDir = '',
    [string[]]$Switch = @(),
    [string[]]$BaseSwitch = @(),
    [string[]]$Config = @(),
    [string[]]$BaseConfig = @(),
    [string[]]$Courses = @('dk', 'moonview', 'mall', 'daisy'),
    [int[]]$Screens = @(1, 8, 12),
    [int[]]$Steps = @(900, 2400),
    [ValidateRange(1, 2)][int]$Parallel = 2,
    # a pixel counts as changed when a colour channel differs by more than this
    [int]$Tolerance = 0,
    # compare two existing capture folders only (no games): -OutDir with main\ and candidate\ inside each case
    [switch]$CompareOnly,
    [string]$ShaderCacheFrom = (Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\MergePlay')
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
. (Join-Path $PSScriptRoot 'Test-Slot.ps1')
Add-Type -AssemblyName System.Drawing

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
public static class LookMatrixBmp {
    static byte[] Load(string path, out int w, out int h, out int row) {
        byte[] b = File.ReadAllBytes(path);
        if (b.Length < 54 || b[0] != 'B' || b[1] != 'M' || BitConverter.ToInt16(b, 28) != 24) throw new Exception("not a 24-bit BMP: " + path);
        w = BitConverter.ToInt32(b, 18); h = BitConverter.ToInt32(b, 22);
        row = (w * 3 + 3) & ~3;
        return b;
    }
    // "changed maxDiff total lumaA lumaB clippedA clippedB" (luma: mean 0-255; clipped: share of pixels with a
    // channel at 255, in per mille); writes diffPath (changed pixels red, the rest dimmed) when anything changed.
    public static string Compare(string a, string b, int tolerance, string diffPath) {
        int wa, ha, ra, wb, hb, rb;
        byte[] A = Load(a, out wa, out ha, out ra);
        byte[] B = Load(b, out wb, out hb, out rb);
        if (wa != wb || ha != hb) return "size " + wa + "x" + ha + " vs " + wb + "x" + hb;
        long changed = 0, clipA = 0, clipB = 0; int maxDiff = 0; double lumaA = 0, lumaB = 0;
        byte[] D = (byte[])B.Clone();
        for (int y = 0; y < ha; ++y) {
            int o = 54 + y * ra;
            for (int x = 0; x < wa; ++x, o += 3) {
                lumaA += 0.114 * A[o] + 0.587 * A[o + 1] + 0.299 * A[o + 2];
                lumaB += 0.114 * B[o] + 0.587 * B[o + 1] + 0.299 * B[o + 2];
                if (A[o] == 255 || A[o + 1] == 255 || A[o + 2] == 255) ++clipA;
                if (B[o] == 255 || B[o + 1] == 255 || B[o + 2] == 255) ++clipB;
                int d = Math.Max(Math.Abs(A[o] - B[o]), Math.Max(Math.Abs(A[o + 1] - B[o + 1]), Math.Abs(A[o + 2] - B[o + 2])));
                if (d > maxDiff) maxDiff = d;
                if (d > tolerance) { ++changed; D[o] = 0; D[o + 1] = 0; D[o + 2] = 255; }
                else { D[o] = (byte)(B[o] / 3); D[o + 1] = (byte)(B[o + 1] / 3); D[o + 2] = (byte)(B[o + 2] / 3); }
            }
        }
        if (changed > 0 && diffPath != null) File.WriteAllBytes(diffPath, D);
        long total = (long)wa * ha;
        return changed + " " + maxDiff + " " + total + " " + (lumaA / total).ToString("F1") + " " + (lumaB / total).ToString("F1") +
               " " + (1000.0 * clipA / total).ToString("F1") + " " + (1000.0 * clipB / total).ToString("F1");
    }
    // One sheet: rows of (label, main, candidate, diff-or-null) images, each scaled to cellWidth.
    public static void Sheet(string outPath, string title, string[] labels, string[] mains, string[] cands, string[] diffs, int cellWidth) {
        int n = labels.Length, labelH = 22, titleH = 34, gap = 6;
        int[] heights = new int[n];
        int total = titleH;
        for (int i = 0; i < n; ++i) {
            int h = cellWidth * 9 / 16;
            string any = !string.IsNullOrEmpty(mains[i]) ? mains[i] : cands[i];
            if (!string.IsNullOrEmpty(any)) { using (var img = Image.FromFile(any)) h = (int)((long)cellWidth * img.Height / img.Width); }
            heights[i] = h; total += labelH + h + gap;
        }
        using (var sheet = new Bitmap(cellWidth * 3 + gap * 2, total))
        using (var g = Graphics.FromImage(sheet))
        using (var font = new Font("Segoe UI", 11f))
        using (var bold = new Font("Segoe UI", 14f, FontStyle.Bold)) {
            g.Clear(Color.FromArgb(24, 24, 24));
            g.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic;
            g.DrawString(title, bold, Brushes.White, 4, 4);
            int y = titleH;
            for (int i = 0; i < n; ++i) {
                g.DrawString(labels[i], font, Brushes.Gainsboro, 4, y + 2);
                y += labelH;
                string[] cols = { mains[i], cands[i], diffs[i] };
                for (int c = 0; c < 3; ++c) {
                    int x = c * (cellWidth + gap);
                    if (string.IsNullOrEmpty(cols[c])) {
                        string text = c == 2 ? "identical" : "missing";
                        g.DrawString(text, font, c == 2 ? Brushes.LightGreen : Brushes.OrangeRed, x + 8, y + 8);
                        continue;
                    }
                    using (var img = Image.FromFile(cols[c])) g.DrawImage(img, x, y, cellWidth, heights[i]);
                }
                y += heights[i] + gap;
            }
            sheet.Save(outPath, ImageFormat.Png);
        }
    }
}
'@

$courseIds = [ordered]@{
    dk = @('0x06', 'DK Summit'); moonview = @('0x0A', 'Moonview Highway'); mall = @('0x05', 'Coconut Mall')
    daisy = @('0x09', 'Daisy Circuit'); koopa = @('0x0F', 'Koopa Cape'); luigi = @('0x08', 'Luigi Circuit')
    rainbow = @('0x0D', 'Rainbow Road')
}
function Resolve-Course([string]$c) {
    $k = $c.Trim().ToLowerInvariant()
    if ($courseIds.Contains($k)) { return @{ Key = $k; Id = $courseIds[$k][0]; Name = $courseIds[$k][1] } }
    if ($k -match '^0x[0-9a-f]{1,2}$') { return @{ Key = "c$($k.Substring(2))"; Id = $k; Name = "course $k" } }
    throw "Unknown course '$c' (dk, moonview, mall, daisy, koopa, luigi, rainbow or 0xNN)"
}

# Look items from the environment: their own variables, or inside MKW_CHECK_SWITCHES (Remote-Build -Env puts -Env there).
$common = @{}
if ($env:MKW_CHECK_SWITCHES) { $common = ConvertTo-SwitchTable @($env:MKW_CHECK_SWITCHES) }
function Take-Look([string]$name) {
    $v = [Environment]::GetEnvironmentVariable($name)
    if ($common.ContainsKey($name)) { if (-not $v) { $v = $common[$name] }; $common.Remove($name) }
    if (-not $v) { return @() }
    return @($v -split ';' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
}
$lookSwitch = @(Take-Look 'MKW_LOOK_SWITCHES'); $lookBaseSwitch = @(Take-Look 'MKW_LOOK_BASE_SWITCHES')
$lookConfig = @(Take-Look 'MKW_LOOK_CONFIG'); $lookBaseConfig = @(Take-Look 'MKW_LOOK_BASE_CONFIG')
$Switch = @($Switch | Where-Object { $_ }); $BaseSwitch = @($BaseSwitch | Where-Object { $_ })
$Config = @($Config | Where-Object { $_ }); $BaseConfig = @($BaseConfig | Where-Object { $_ })
if ($Switch.Count -eq 0) { $Switch = $lookSwitch }
if ($BaseSwitch.Count -eq 0) { $BaseSwitch = $lookBaseSwitch }
if ($Config.Count -eq 0) { $Config = $lookConfig }
if ($BaseConfig.Count -eq 0) { $BaseConfig = $lookBaseConfig }
# MKW_LOOK_COURSES / MKW_LOOK_SCREENS / MKW_LOOK_STEPS (';'-separated, over Remote-Build where parameters don't travel)
# replace -Courses / -Screens / -Steps; MKW_LOOK_STEPS also takes a range like 2400-2429 (consecutive frames for shimmer).
$lookCourses = @(Take-Look 'MKW_LOOK_COURSES'); if ($lookCourses.Count) { $Courses = $lookCourses }
$lookScreens = @(Take-Look 'MKW_LOOK_SCREENS'); if ($lookScreens.Count) { $Screens = @($lookScreens | ForEach-Object { [int]$_ }) }
$lookSteps = @(Take-Look 'MKW_LOOK_STEPS')
if ($lookSteps.Count) {
    $Steps = @($lookSteps | ForEach-Object { if ($_ -match '^(\d+)-(\d+)$') { [int]$Matches[1]..[int]$Matches[2] } else { [int]$_ } })
}

if (-not $CompareOnly) {
    if (-not $ExeDir) { throw 'Give -ExeDir (the candidate build folder).' }
    $ExeDir = (Resolve-Path -LiteralPath $ExeDir).Path
    # MKW_LOOK_BASE=self (over Remote-Build): the main side is the candidate build itself, with the base switches/config.
    if (-not $BaseDir -and $env:MKW_LOOK_BASE -eq 'self') { $BaseDir = $ExeDir }
    # MKW_LOOK_BASE=<folder>: that build as the main side (e.g. C:\mkw\test\<name> from Remote-Build of a main checkout).
    if (-not $BaseDir -and $env:MKW_LOOK_BASE -and $env:MKW_LOOK_BASE -ne 'self' -and (Test-Path -LiteralPath (Join-Path $env:MKW_LOOK_BASE 'WiiCompiled.exe'))) { $BaseDir = $env:MKW_LOOK_BASE }
    if (-not $BaseDir) {
        $BaseDir = @((Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\MergePlay'), 'C:\mkw\test\main') |
            Where-Object { Test-Path -LiteralPath (Join-Path $_ 'WiiCompiled.exe') } | Select-Object -First 1
        if (-not $BaseDir) { $BaseDir = $ExeDir; Write-Host 'No main build found (MergePlay, C:\mkw\test\main): main side = the candidate build with -BaseSwitch/-BaseConfig.' }
    }
    $BaseDir = (Resolve-Path -LiteralPath $BaseDir).Path
    foreach ($d in @($ExeDir, $BaseDir)) {
        if (-not (Test-Path -LiteralPath (Join-Path $d 'WiiCompiled.exe'))) { throw "No WiiCompiled.exe in $d" }
        if ($d -match '\\native-build(\\|$)') { throw 'Copy the build to a test folder; never run from native-build.' }
    }
    if (-not $ShaderCacheFrom -or -not (Test-Path -LiteralPath $ShaderCacheFrom)) { $ShaderCacheFrom = $BaseDir }
}
if (-not $OutDir) {
    if (-not $ExeDir) { throw 'Give -OutDir.' }
    $OutDir = "$($ExeDir.TrimEnd('\'))-look"
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path

$candEnv = ConvertTo-SwitchTable $Switch
$baseEnv = ConvertTo-SwitchTable $BaseSwitch
function Get-ScreenSetup([int]$n) {
    $e = @{ MKW_RACE_DETERMINISTIC = '1'; MKW_FRAMERATE = '60' }
    $pads = @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1' }
    switch ($n) {
        1 { $e.MKW_BOOT_SECTION = '20'; $players = 1 }
        4 { $e.MKW_BOOT_SECTION = '27'; $players = 4 }
        8 { $e.MKW_BOOT_SECTION = '27'; $e += $pads; $players = 4 }
        12 { $e.MKW_BOOT_SECTION = '23'; $e += $pads; $e.MKW_TWELVE_VIEW = '1'; $players = 4 }
        default { throw "Screens must be 1, 4, 8 or 12 (got $n)" }
    }
    return @{ Env = $e; Args = @('--headless', "--race-players=$players", '--race-cpu') }
}

$cases = @()
foreach ($c in $Courses) {
    $course = Resolve-Course $c
    foreach ($n in $Screens) {
        $setup = Get-ScreenSetup $n
        $caseDir = Join-Path $OutDir "$($course.Key)-$($n)p"
        foreach ($side in @('main', 'candidate')) {
            $cases += [pscustomobject]@{
                Course = $course; Screens = $n; Side = $side; Dir = (Join-Path $caseDir $side); Setup = $setup
                Exe = $(if ($side -eq 'main') { $BaseDir } else { $ExeDir })
                Env = $(if ($side -eq 'main') { $baseEnv } else { $candEnv })
                Config = @(if ($side -eq 'main') { $BaseConfig } else { $Config }); Attempt = 1
            }
        }
    }
}

function Start-LookCase($case, $slot) {
    New-Item -ItemType Directory -Force -Path $case.Dir | Out-Null
    Get-ChildItem -LiteralPath $case.Dir -Filter 'step-*.bmp' | Remove-Item -Force
    $dir = New-TestCopy -ExeDir $case.Exe -Name "look-$($case.Course.Key)-$($case.Screens)p-$($case.Side)" -ShaderCacheFrom $ShaderCacheFrom
    if (@($case.Config).Count -gt 0) {
        $cfg = Join-Path $dir 'UserData\Config.toml'
        $lines = @(Get-Content -LiteralPath $cfg)
        # One header per section: two items in one section under two [video] headers is invalid TOML, and the copy
        # then loses its whole Config.toml, disc folder included (every game exits at boot).
        $sections = [ordered]@{}
        foreach ($item in @($case.Config)) {
            if ($item -notmatch '^\s*([A-Za-z_][A-Za-z0-9_]*)\.([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(.+)$') { throw "Config item '$item' is not section.key=value" }
            if (-not $sections.Contains($Matches[1])) { $sections[$Matches[1]] = @() }
            $sections[$Matches[1]] += "$($Matches[2]) = $($Matches[3].Trim())"
        }
        foreach ($s in $sections.Keys) { $lines += "[$s]"; $lines += $sections[$s] }
        Set-Content -LiteralPath $cfg -Value $lines -Encoding UTF8
    }
    $gameEnv = @{} + $common
    foreach ($k in $case.Setup.Env.Keys) { $gameEnv[$k] = $case.Setup.Env[$k] }
    foreach ($k in $case.Env.Keys) { $gameEnv[$k] = $case.Env[$k] }
    $gameEnv.MKW_CAPTURE_STEPS = ($Steps -join ','); $gameEnv.MKW_CAPTURE_DIR = $case.Dir
    $proc = Start-TestGame -Dir $dir -Arguments ($case.Setup.Args + "--race=$($case.Course.Id)") -Env $gameEnv
    $last = [int]($Steps | Measure-Object -Maximum).Maximum
    # Boot and loading take 20-60 s; 8 and 12 screens run slower than real time on a slow PC with two games at once.
    $deadline = if ($case.Screens -ge 8) { 180 + 4 * $last / 60 } else { 120 + 2 * $last / 60 }
    return [pscustomobject]@{
        Case = $case; Slot = $slot; Proc = $proc; Copy = $dir
        LastFile = (Join-Path $case.Dir ('step-{0:D6}.bmp' -f $last))
        Deadline = (Get-Date).AddSeconds($deadline)
    }
}

if (-not $CompareOnly) {
    Write-Host ("Look matrix: {0} courses x {1} screen counts x 2 sides = {2} games, {3} at a time; frames at steps {4}" -f
        $Courses.Count, $Screens.Count, $cases.Count, $Parallel, ($Steps -join ', '))
    Write-Host "  main: $BaseDir $(($BaseSwitch + $BaseConfig) -join ' ')"
    Write-Host "  candidate: $ExeDir $(($Switch + $Config) -join ' ')"
    $queue = New-Object System.Collections.Queue
    foreach ($c in $cases) { $queue.Enqueue($c) }
    $slots = New-Object System.Collections.ArrayList
    $idle = New-Object System.Collections.Queue
    $running = New-Object System.Collections.ArrayList
    $t0 = Get-Date
    try {
        while ($queue.Count -gt 0 -or $running.Count -gt 0) {
            while ($queue.Count -gt 0) {
                $slot = $null
                if ($idle.Count -gt 0) { $slot = $idle.Dequeue() }
                elseif ($slots.Count -lt $Parallel) {
                    $slot = if ($slots.Count -eq 0) { Enter-TestSlot -Kind PassFail } else { Enter-TestSlot -Kind PassFail -TimeoutSeconds 0 -Quiet }
                    if ($slot) { [void]$slots.Add($slot) }
                }
                if (-not $slot) { break }
                $case = $queue.Dequeue()
                try { [void]$running.Add((Start-LookCase $case $slot)) } catch { $idle.Enqueue($slot); throw }
            }
            Start-Sleep -Seconds 2
            foreach ($r in @($running)) {
                $done = (Test-Path -LiteralPath $r.LastFile) -or $r.Proc.HasExited -or (Get-Date) -gt $r.Deadline
                if (-not $done) { continue }
                Start-Sleep -Seconds 2 # let the last file finish writing
                $early = $r.Proc.HasExited
                Stop-TestGame $r.Proc
                Remove-TestCopyFiles $r.Copy
                $got = @(Get-ChildItem -LiteralPath $r.Case.Dir -Filter 'step-*.bmp').Count
                Write-Host ("  {0,-17} {1,2} screens {2,-9}: {3} of {4} frames{5}" -f $r.Case.Course.Name, $r.Case.Screens, $r.Case.Side,
                    $got, $Steps.Count, $(if ($early) { ' (the game exited early; log: ' + $r.Copy + '\UserData\Logs)' } else { '' }))
                $running.Remove($r)
                $idle.Enqueue($r.Slot)
                # A missed frame (a late step skipped past, or the deadline on a busy PC): run the case once more.
                if ($got -lt $Steps.Count -and $r.Case.Attempt -lt 2) {
                    $r.Case.Attempt = 2
                    Write-Host "    missing frames: running it once more"
                    $queue.Enqueue($r.Case)
                }
            }
        }
    } finally {
        foreach ($r in @($running)) { Stop-TestGame $r.Proc; Remove-TestCopyFiles $r.Copy }
        foreach ($s in @($slots)) { Exit-TestSlot $s }
    }
    Write-Host ("Captured in {0:F1} min" -f ((Get-Date) - $t0).TotalMinutes)
}

# Compare and draw one sheet per course.
$failed = $false; $identical = 0; $compared = 0
$summary = @()
foreach ($c in $Courses) {
    $course = Resolve-Course $c
    $labels = @(); $mains = @(); $cands = @(); $diffs = @()
    foreach ($n in $Screens) {
        $caseDir = Join-Path $OutDir "$($course.Key)-$($n)p"
        foreach ($step in $Steps) {
            $name = 'step-{0:D6}.bmp' -f $step
            $a = Join-Path $caseDir "main\$name"; $b = Join-Path $caseDir "candidate\$name"
            $diff = Join-Path $caseDir ($name -replace '\.bmp$', '-diff.bmp')
            if (Test-Path -LiteralPath $diff) { Remove-Item -LiteralPath $diff -Force }
            $haveA = Test-Path -LiteralPath $a; $haveB = Test-Path -LiteralPath $b
            $label = "$n screen$(if ($n -ne 1) { 's' }), step $step"
            ++$compared
            if (-not $haveA -or -not $haveB) {
                $failed = $true
                $line = "{0,-17} {1,2} screens step {2,5}: MISSING ({3})" -f $course.Name, $n, $step, $(if (-not $haveA) { 'main' } else { 'candidate' })
                $labels += "$label - MISSING"; $mains += $(if ($haveA) { $a } else { $null }); $cands += $(if ($haveB) { $b } else { $null }); $diffs += $null
            } else {
                $f = ([LookMatrixBmp]::Compare($a, $b, $Tolerance, $diff)) -split ' '
                if ($f[0] -eq 'size') {
                    $failed = $true
                    $line = "{0,-17} {1,2} screens step {2,5}: DIFFERENT SIZE {3}" -f $course.Name, $n, $step, ($f[1..3] -join ' ')
                    $labels += "$label - different size"; $mains += $a; $cands += $b; $diffs += $null
                } else {
                    $changed = [long]$f[0]; $share = $changed / [double]$f[2]
                    if ($changed -eq 0) { ++$identical } else { $failed = $true }
                    $line = "{0,-17} {1,2} screens step {2,5}: {3}, brightness {4} -> {5}, clipped {6} -> {7} per mille" -f
                        $course.Name, $n, $step, $(if ($changed -eq 0) { 'identical' } else { '{0:P2} changed (max {1})' -f $share, $f[1] }),
                        $f[3], $f[4], $f[5], $f[6]
                    $labels += ("{0} - {1}; brightness {2} -> {3}; clipped {4} -> {5} per mille" -f $label,
                        $(if ($changed -eq 0) { 'identical' } else { '{0:P2} changed' -f $share }), $f[3], $f[4], $f[5], $f[6])
                    $mains += $a; $cands += $b; $diffs += $(if ($changed -gt 0) { $diff } else { $null })
                }
            }
            $summary += $line
            Write-Host "  $line"
        }
    }
    $sheet = Join-Path $OutDir "sheet-$($course.Key).png"
    [LookMatrixBmp]::Sheet($sheet, "$($course.Name): main | candidate | changed pixels (red)", $labels, $mains, $cands, $diffs, 640)
    Write-Host "  sheet: $sheet"
}
$summary | Set-Content -LiteralPath (Join-Path $OutDir 'summary.txt') -Encoding UTF8
if ($failed) {
    Write-Host ("Look matrix: FAIL, {0} of {1} frames differ from main or are missing (sheets and summary.txt in {2})" -f ($compared - $identical), $compared, $OutDir)
    exit 1
}
Write-Host ("Look matrix: passed, all {0} frames identical to main ({1})" -f $compared, $OutDir)
exit 0
