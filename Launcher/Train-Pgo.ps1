# Retrains the profile that LocalBuild.ps1 uses for profile-guided optimisation (docs/8-player/30-pgo.md).
#
# LocalBuild uses runtime\pgo\<project>.profdata.gz automatically when it exists. This script refreshes it:
#   1. instrumented build of the BuildWorkspace's sources, in its own folder (BuildWorkspace\pgo-gen-all),
#      configured like LocalBuild (Get-MkwNativeConfigureArguments); never touches native-build
#   2. training: headless boot races in a scratch copy (Programs\WiiCompiled\PgoTrain), the counts merged
#      with llvm-profdata
#   3. the merged profile and a provenance file written to BuildWorkspace\runtime\pgo, and with
#      -SourceTree also to <SourceTree>\runtime\pgo (the repository copy that ships with Setup)
#
# When to run it: only after bigger changes: a translator update, a large runtime rework, or when a
# benchmark shows the PGO build losing ground. Not routinely: every retrain adds ~2.4 MB to git history,
# and a stale profile is harmless (functions whose code changed are just compiled without profile data).
# Takes ~15 minutes on a 12-core machine; take BUILD_LOCK.txt first when other sessions share the
# workspace, and run it while no game or benchmark is running.
#
# Another region: generate the BuildWorkspace from that disc (Setup or LocalBuild with it), then run this
# with -Project mkwii (PAL) or -Project mkwii-ntsc-j (Japan). Each project has its own profile; without
# one, LocalBuild builds that region plain.
#
# What a profile holds: function names (the game's translated functions are named by address, as in
# projects\<project>\MAP.txt), a hash of each function's control flow, and execution counts. No game code,
# data or assets.
[CmdletBinding()]
param(
    [string]$Root = (Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled'),
    # the translation project the BuildWorkspace was generated for; names the profile file
    [string]$Project = 'mkwii-ntsc-u',
    # repository checkout to update as well (its runtime\pgo folder)
    [string]$SourceTree = '',
    [int]$Jobs = 8,
    [int]$TrainSeconds = 110,
    [switch]$SkipGenerate,
    # stop after the instrumented build (train later with -SkipGenerate, when no game is running)
    [switch]$GenerateOnly,
    # Another workspace and toolkit (default: $Root\BuildWorkspace, $Root\Toolkit), e.g. Nightly-Pgo.ps1's own.
    [string]$Workspace = '',
    [string]$Toolkit = '',
    # Where the game is trained (default $Root\PgoTrain).
    [string]$TrainDir = '',
    # Write the profile only here, never into the workspace or -SourceTree (a candidate, Nightly-Pgo.ps1).
    [string]$OutDir = '',
    # Only these training races (names below; default all), e.g. one for a dry run.
    [string[]]$Scenarios = @()
)
$ErrorActionPreference = 'Stop'
$ws = if ($Workspace) { $Workspace } else { Join-Path $Root 'BuildWorkspace' }
$toolkit = if ($Toolkit) { $Toolkit } else { Join-Path $Root 'Toolkit' }
. (Join-Path $ws 'NativeBuildFlags.ps1')
$cmake = Join-Path $toolkit 'CMake\bin\cmake.exe'
$bin = Join-Path $toolkit 'llvm-mingw\bin'
$profdata = Join-Path $bin 'llvm-profdata.exe'
$ninja = Join-Path $toolkit 'Ninja\ninja.exe'
$env:PATH = "$bin;$env:PATH"
$deps = Join-Path $ws 'Dependencies'
$genBuild = Join-Path $ws 'pgo-gen-all'

if (-not (Test-Path -LiteralPath (Join-Path $ws "projects\$Project"))) {
    throw "No translation project '$Project' in $ws\projects"
}

if (-not $SkipGenerate) {
    Write-Host 'PGO: instrumented build'
    $prebuilt = Resolve-MkwNativePrebuiltDirectory $deps $bin (Join-Path $ws 'aurora-main') (Join-Path $ws 'runtime\third_party')
    $f = '-fprofile-instr-generate'
    $extra = @("-DMKW_TRANSLATED_COMPILE_JOBS=$Jobs", '-DMKW_X86_CPU_PROFILE=v3',
        '-DMKW_TRANSLATED_PGO_GENERATE=ON', '-DMKW_TRANSLATED_PGO_USE=',
        "-DCMAKE_C_FLAGS=$f", "-DCMAKE_CXX_FLAGS=$f", "-DCMAKE_EXE_LINKER_FLAGS=$f", "-DCMAKE_SHARED_LINKER_FLAGS=$f")
    $configure = Get-MkwNativeConfigureArguments -SourceDirectory (Join-Path $ws 'runtime') -BuildDirectory $genBuild `
        -Ninja $ninja -CCompiler (Join-Path $bin 'x86_64-w64-mingw32-clang.exe') `
        -CxxCompiler (Join-Path $bin 'x86_64-w64-mingw32-clang++.exe') `
        -ResourceCompiler (Join-Path $bin 'x86_64-w64-mingw32-windres.exe') `
        -DependenciesDirectory $deps -NativePrebuiltDirectory $prebuilt -AdditionalArguments $extra
    # CMake writes progress to stderr, which Windows PowerShell turns into errors under 'Stop'.
    $ErrorActionPreference = 'Continue'
    # Keep CMake's output in a file: a failed configure used to leave only "configure failed: 1" (Dec 11).
    $configureLog = "$genBuild-configure.log"
    & $cmake @configure 2>&1 | ForEach-Object { "$_" } | Set-Content -LiteralPath $configureLog -Encoding UTF8
    if ($LASTEXITCODE -ne 0) {
        # Once more from an empty folder (the Dec 11 05:15 failure didn't repeat by hand on the same folder).
        Copy-Item -LiteralPath $configureLog "$configureLog.first" -Force
        Write-Host "PGO: configure failed (first log: $configureLog.first); retrying in an empty $genBuild"
        Remove-Item -LiteralPath $genBuild -Recurse -Force -ErrorAction SilentlyContinue
        & $cmake @configure 2>&1 | ForEach-Object { "$_" } | Set-Content -LiteralPath $configureLog -Encoding UTF8
    }
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath $configureLog | Where-Object { $_ -notmatch 'Performing Test|Looking for' } |
            Select-Object -Last 30 | ForEach-Object { Write-Host $_ }
        throw "configure (instrumented) failed: $LASTEXITCODE (log: $configureLog)"
    }
    & $cmake --build $genBuild --target WiiCompiled --parallel $Jobs 2>&1 | ForEach-Object { "$_" } |
        Where-Object { $_ -match 'error|FAILED' } | ForEach-Object { Write-Host $_ }
    if ($LASTEXITCODE -ne 0) { throw "build (instrumented) failed: $LASTEXITCODE" }
    $ErrorActionPreference = 'Stop'
}

if ($GenerateOnly) { Write-Host 'PGO: instrumented build done (-GenerateOnly)'; return }
Write-Host 'PGO: training'
$train = if ($TrainDir) { $TrainDir } else { Join-Path $Root 'PgoTrain' }
New-Item -ItemType Directory -Force -Path $train | Out-Null
# Data files the game needs beside it come from Experiment (or Base); the exe and DLLs from the build.
$source = @('Experiment', 'Base') | ForEach-Object { Join-Path $Root $_ } |
    Where-Object { Test-Path (Join-Path $_ 'dsp_coef.bin') } | Select-Object -First 1
if ($source) {
    Get-ChildItem $source | Where-Object { $_.Name -notlike '*.exe*' -and -not $_.PSIsContainer } |
        Copy-Item -Destination $train -Force
    Get-ChildItem $source -Directory | Where-Object { $_.Name -notlike 'bak*' } |
        ForEach-Object { Copy-Item $_.FullName -Destination $train -Recurse -Force }
}
Copy-Item (Join-Path $genBuild 'WiiCompiled.exe') $train -Force
Get-ChildItem $genBuild -Filter *.dll | Copy-Item -Destination $train -Force
$raw = Join-Path $train 'profraw'
Remove-Item -Recurse -Force $raw -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $raw | Out-Null
$exe = Join-Path $train 'WiiCompiled.exe'
# The opt-in switches the playtest launchers turn on (Play-8View-Merge.cmd, Dec 9): without them the
# profile never sees the geometry cache, display-list digest and draw replay paths the players run.
$play = @{ AURORA_GEOMETRY_REUSE = '1'; MKW_GX_DL_DIGEST = 'generation'; MKW_DRAW_REPLAY = '1'; MKW_CORE_PLACEMENT = 'flat' }
$eight = $play + @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1'; MKW_BOOT_SECTION = '27' }
$race = @('--race-players=4', '--race-cpu', '--headless')
# The same races Build-Pgo.ps1 trained with: 8 screens at 60 fps (plain and interpolated), native 4
# players, and 8 screens on another course.
$races = @(
    @{ name = '8p-60'; env = $eight + @{ MKW_FRAMERATE = '60' }; args = $race },
    @{ name = '8p-60i'; env = $eight + @{ MKW_FRAMERATE = '60i' }; args = $race },
    @{ name = '4p'; env = $play + @{ MKW_BOOT_SECTION = '27'; MKW_FRAMERATE = '60' }; args = $race },
    @{ name = '8p-course'; env = $eight + @{ MKW_FRAMERATE = '60' }; args = $race + @('--race=0x0D') }
)
if ($Scenarios.Count -gt 0) {
    # (Not $scenarios: PowerShell names ignore case, so it would be the -Scenarios parameter.)
    $races = @($races | Where-Object { $Scenarios -contains $_.name })
    if ($races.Count -eq 0) { throw "No training race named $($Scenarios -join ', ')" }
}
foreach ($s in $races) {
    $vars = $s.env.Clone()
    $vars['LLVM_PROFILE_FILE'] = (Join-Path $raw "$($s.name)-%p-%m.profraw")
    $saved = @{}
    foreach ($k in $vars.Keys) { $saved[$k] = [Environment]::GetEnvironmentVariable($k); [Environment]::SetEnvironmentVariable($k, $vars[$k]) }
    $p = Start-Process -FilePath $exe -ArgumentList $s.args -PassThru -WorkingDirectory $train
    foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k]) }
    Start-Sleep -Seconds $TrainSeconds
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
    Write-Host "PGO: trained $($s.name)"
}
$files = @(Get-ChildItem $raw -Filter *.profraw | Where-Object Length -gt 0 | ForEach-Object FullName)
if ($files.Count -eq 0) { throw 'No profiles were written' }
$merged = Join-Path $train "$Project.profdata"
$ErrorActionPreference = 'Continue'
& $profdata merge -o $merged @files 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { throw "llvm-profdata merge failed: $LASTEXITCODE" }
# A game that crashed at start-up leaves an all-zero profile; never ship that (Dec 7 retrain).
$summary = & $profdata show $merged 2>&1 | ForEach-Object { "$_" }
$total = $summary | Where-Object { $_ -match 'Total functions:\s*(\d+)' } | ForEach-Object { [int64]$Matches[1] }
$maxCount = $summary | Where-Object { $_ -match 'Maximum function count:\s*(\d+)' } | ForEach-Object { [int64]$Matches[1] }
$summary | ForEach-Object { Write-Host "PGO: $_" }
if (-not $maxCount) { throw "The merged profile has no counts (functions $total); did the game run? Not written." }
$ErrorActionPreference = 'Stop'

$commit = ''
if (-not [string]::IsNullOrWhiteSpace($SourceTree)) {
    $commit = (& git -C $SourceTree rev-parse --short HEAD 2>$null)
}
$clangVersion = (& (Join-Path $bin 'clang.exe') --version 2>$null | Select-Object -First 1)
# Stored gzipped (~2.4 MB instead of ~13 MB in git history); LocalBuild unpacks it with GZipStream.
$gz = "$merged.gz"
$in = [IO.File]::OpenRead($merged)
try {
    $out = [IO.File]::Create($gz)
    try {
        $zip = New-Object IO.Compression.GZipStream($out, [IO.Compression.CompressionLevel]::Optimal)
        try { $in.CopyTo($zip) } finally { $zip.Dispose() }
    } finally { $out.Dispose() }
} finally { $in.Dispose() }
$info = [ordered]@{
    SchemaVersion = 1
    Project = $Project
    TrainedUtc = [DateTime]::UtcNow.ToString('o')
    SourceCommit = "$commit"
    Compiler = "$clangVersion"
    Scenarios = @($races | ForEach-Object { $_.name })
    TrainSecondsEach = $TrainSeconds
    Switches = @($play.Keys | Sort-Object | ForEach-Object { "$_=$($play[$_])" })
    Sha256 = (Get-MkwFileSha256 $merged)
    GzipSha256 = (Get-MkwFileSha256 $gz)
}
$targets = @(Join-Path $ws 'runtime\pgo')
if (-not [string]::IsNullOrWhiteSpace($SourceTree)) { $targets += (Join-Path $SourceTree 'runtime\pgo') }
if ($OutDir) { $targets = @($OutDir) } # a candidate: the workspace and the source tree keep their profile
foreach ($dir in $targets) {
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    Copy-Item -LiteralPath $gz -Destination (Join-Path $dir "$Project.profdata.gz") -Force
    Remove-Item -LiteralPath (Join-Path $dir "$Project.profdata") -Force -ErrorAction SilentlyContinue
    $info | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $dir "$Project.json") -Encoding UTF8
    Write-Host "PGO: profile written to $dir"
}
Write-Host 'PGO: done. The next LocalBuild recompiles everything once with the new profile.'
exit 0  # clang --version | Select-Object -First 1 leaves $LASTEXITCODE at -1
