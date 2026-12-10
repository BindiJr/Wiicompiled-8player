# Build-Playtest.ps1: the conductor's combined playtest build (CLAUDE.md, merge cycle step 4).
# Takes a snapshot of this checkout's working tree (committed plus uncommitted), builds it in its own
# workspace (never the shared BuildWorkspace), and copies the program files into a play folder whose
# UserData stays (MergePlay by default).
#
#   .\Launcher\Build-Playtest.ps1                  # ninja only when no hook was added since the last full build
#   .\Launcher\Build-Playtest.ps1 -Full            # full LocalBuild (needed after a new REGISTER_NATIVE_* hook)
#   .\Launcher\Build-Playtest.ps1 -Target PushCheck -Exclude runtime/src/foo.cpp
#   .\Launcher\Build-Playtest.ps1 -Release        # PGO + thin LTO: for timing runs, or MergePlay when the conductor asks
#
# Builds are dev builds by default (LocalBuild -Dev: PGO, no thin LTO), so a one-line change rebuilds in
# seconds instead of waiting on the ~72 s ThinLTO link (doc 40, T4). Switching mode in a workspace runs a
# full LocalBuild once (new compile flags; the compiler cache keeps both modes' objects).
#
# Moved here from the conductor's scratchpad (combined_build.ps1) on Dec 9, 2026 (doc 40, Q1).
param(
    [switch]$Full,
    [switch]$Release,                                  # PGO + thin LTO instead of the default dev build
    [string]$Target = 'MergePlay',                     # folder under %LOCALAPPDATA%\Programs\WiiCompiled
    [string]$Workspace = 'D:\mariokart_8_player\mkw-merge-ws',
    [string]$OutDir = 'D:\mariokart_8_player\mkw-playtest-out',
    [string]$Toolkit = '',                             # default: $env:COMBINED_TOOLKIT, else the installed Toolkit
    [string]$RuntimeSource = '',                       # default: this checkout (e.g. a clean worktree instead)
    [string]$AuroraSource = '',                        # default: this checkout's aurora-main
    [string[]]$Exclude = @(),                          # files built from their committed version
    [hashtable]$Override = @{}                         # repo path -> file to build instead
)
$ErrorActionPreference = 'Stop'
$P = Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled'
$R = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Ws = $Workspace; $Out = $OutDir; $M = Join-Path $P $Target
if (-not $RuntimeSource) { $RuntimeSource = $R }
if (-not $AuroraSource) { $AuroraSource = Join-Path $R 'aurora-main' }
if (-not $Toolkit) { $Toolkit = if ($env:COMBINED_TOOLKIT) { $env:COMBINED_TOOLKIT } else { Join-Path $P 'Toolkit' } }
New-Item -ItemType Directory -Force $Ws, $Out | Out-Null
[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'BelowNormal'

# robocopy keeps the source timestamps: a file edited before the last build's objects were written would
# then look older than its object and ninja would skip it (a stale build, Dec 6, 2026). So every file
# robocopy copies gets "now" as its time (/FP lists the full paths of the files it copied).
# Files whose bytes already match get their source time back first, so robocopy skips them: every copy
# carries "now", which differs from the source, and robocopy then recopied and touched (so recompiled) the
# whole tree on every run. A matching file keeps a time no newer than its build, so ninja leaves it alone.
function Copy-Touched([string]$from, [string]$to, [string[]]$extra) {
    $listed = & robocopy $from $to /MIR @extra /L /FP /NS /NC /NDL /NJH /NJS /NP
    foreach ($l in $listed) {
        $p = $l.Trim()
        if (-not $p -or -not (Test-Path -LiteralPath $p -PathType Leaf)) { continue }
        if (-not $p.StartsWith($from, [StringComparison]::OrdinalIgnoreCase)) { continue }   # /MIR also lists workspace-only files it deletes
        $src = Get-Item -LiteralPath $p
        $dest = $to + $p.Substring($from.Length)
        if (-not (Test-Path -LiteralPath $dest -PathType Leaf)) { continue }
        $d = Get-Item -LiteralPath $dest
        if ($d.Length -eq $src.Length -and
            (Get-FileHash -LiteralPath $dest).Hash -eq (Get-FileHash -LiteralPath $p).Hash) {
            $d.LastWriteTimeUtc = $src.LastWriteTimeUtc
        }
    }
    $lines = & robocopy $from $to /MIR @extra /FP /NS /NC /NDL /NJH /NJS /NP
    $now = Get-Date; $n = 0
    foreach ($l in $lines) {
        $p = $l.Trim()
        if ($p -and $p.StartsWith($from, [StringComparison]::OrdinalIgnoreCase) -and (Test-Path -LiteralPath $p -PathType Leaf)) {
            $dest = $to + $p.Substring($from.Length)
            if (Test-Path -LiteralPath $dest -PathType Leaf) { (Get-Item -LiteralPath $dest).LastWriteTime = $now; $n++ }
        }
    }
    "copied and touched $n files into $to"
}
"runtime source: $RuntimeSource"; Copy-Touched "$RuntimeSource\runtime" "$Ws\runtime" @('/XF', 'native-index.json')
"aurora source: $AuroraSource"; Copy-Touched $AuroraSource "$Ws\aurora-main" @('/XD', '.git', '/XF', '.git')
Copy-Touched "$R\projects" "$Ws\projects" @()
# The translator source: LocalBuild publishes Translator.Cli.exe from it (cached by a hash of the source; doc 40, U1).
robocopy "$R\translator" "$Ws\translator" /MIR /XD bin obj TestResults /NFL /NDL /NJH /NJS /NP | Out-Null
robocopy "$R\Launcher\WiiCompiled.Setup.Common" "$Ws\Launcher\WiiCompiled.Setup.Common" /MIR /XD bin obj /NFL /NDL /NJH /NJS /NP | Out-Null
Copy-Item "$R\Launcher\LocalBuild.ps1", "$R\Launcher\NativeBuildFlags.ps1" $Ws -Force
"snapshot of the working tree taken $(Get-Date -Format HH:mm)"
git -C $R rev-parse --short HEAD
"uncommitted files: $(@(git -C $R status --short).Count)"

foreach ($f in $Exclude) {
    if ($f.StartsWith('aurora-main/')) { $repo = "$R\aurora-main"; $rel = $f.Substring(12); $dest = "$Ws\aurora-main\" + $rel.Replace('/', '\') }
    else { $repo = $R; $rel = $f; $dest = "$Ws\" + $f.Replace('/', '\') }
    cmd /c "git -C `"$repo`" show HEAD:$rel > `"$dest`""
    "left out (committed version): $f ($LASTEXITCODE)"
}
foreach ($k in $Override.Keys) { Copy-Item $Override[$k] ("$Ws\" + $k.Replace('/', '\')) -Force; "override: $k" }

$start = Get-Date
# Fast path: a ninja build is enough when no hook was added or moved since the last full build (the
# translator only needs rerunning for a new REGISTER_NATIVE_* address). -Full forces a full build.
$hooks = (Get-ChildItem "$Ws\runtime\src" -Recurse -Include *.cpp, *.h | Select-String -Pattern 'REGISTER_NATIVE_\w+\(0x[0-9A-Fa-f]+' -AllMatches |
          ForEach-Object { $_.Matches } | ForEach-Object { $_.Value } | Sort-Object -Unique) -join "`n"
$hookFile = "$Ws\last-full-build-hooks.txt"
$mode = if ($Release) { 'release' } else { 'dev' }
$modeFile = "$Ws\last-full-build-mode.txt"
$lastMode = if (Test-Path $modeFile) { (Get-Content $modeFile -Raw).Trim() } else { 'release' }   # older workspaces were release
"build mode: $mode"
$fast = (-not $Full) -and ($lastMode -eq $mode) -and (Test-Path $hookFile) -and (Test-Path "$Ws\native-build\build.ninja") -and ((Get-Content $hookFile -Raw).Trim() -eq $hooks.Trim())
$ErrorActionPreference = 'Continue'
if ($fast) {
    $cacheEnvFile = "$Ws\native-build\compiler-cache-env.json"
    if (Test-Path $cacheEnvFile) {
        (Get-Content $cacheEnvFile -Raw | ConvertFrom-Json).PSObject.Properties |
            ForEach-Object { [Environment]::SetEnvironmentVariable($_.Name, $_.Value, 'Process') }
    }
    & (Join-Path $Toolkit 'Ninja\ninja.exe') -C "$Ws\native-build" WiiCompiled.exe *> "$Ws\playtest-ninja.log"
    $code = $LASTEXITCODE
    "fast build (no new hooks): ninja exit $code after $([int]((Get-Date) - $start).TotalSeconds) s"
    Get-Content "$Ws\playtest-ninja.log" | Select-String 'error:|FAILED' | Select-Object -First 12 | ForEach-Object { $_.Line }
    if ($code -eq 0) {
        Copy-Item "$Ws\native-build\WiiCompiled.exe" $Out -Force
        if (Test-Path "$Ws\native-build\SDL3.dll") { Copy-Item "$Ws\native-build\SDL3.dll" $Out -Force }
    }
} else {
    "toolkit: $Toolkit"
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$Ws\LocalBuild.ps1" -Workspace $Ws -Toolkit $Toolkit -Profile base -OutputDirectory $Out $(if ($Release) { '-Release' } else { '-Dev' }) *> "$Ws\playtest-localbuild.log"
    $code = $LASTEXITCODE
    "full LocalBuild exit $code after $([int]((Get-Date) - $start).TotalMinutes) min"
    Get-Content "$Ws\playtest-localbuild.log" | Select-String 'error:|FAILED' | Select-Object -First 12 | ForEach-Object { $_.Line }
    if ($code -eq 0) { Set-Content $hookFile $hooks; Set-Content $modeFile $mode }
}
if ($code -ne 0) { exit 1 }

# Never replace the program files while someone plays from that folder.
$deadline = (Get-Date).AddMinutes(60)
while (Get-Process WiiCompiled -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$M*" }) {
    if ((Get-Date) -gt $deadline) { "$Target in use"; exit 1 }
    Start-Sleep 15
}
# The folder must exist first: copying a directory to a missing destination makes the destination
# that directory (wii_bootstrap's files landed at the top of a new target, and the game found no bootstrap).
New-Item -ItemType Directory -Force $M | Out-Null
# A fast (ninja) build's output only has the exe; a new target folder then lacked the game's DLLs and Windows
# showed "libpng16.dll was not found" popups (Dec 10). Seed a target without them from MergePlay's program files.
if (-not (Test-Path (Join-Path $M 'libpng16.dll'))) {
    $seed = Join-Path $P 'MergePlay'
    if (Test-Path (Join-Path $seed 'libpng16.dll')) {
        robocopy $seed $M /E /XD UserData Logs /XF portable.txt WiiCompiled.exe /NFL /NDL /NJH /NJS /NP | Out-Null
        "seeded $Target's program files from MergePlay"
    }
}
Get-ChildItem $Out | Copy-Item -Destination $M -Recurse -Force
"$Target updated"
