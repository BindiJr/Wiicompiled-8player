# Profile-guided build of WiiCompiled (docs/8-player/25-performance-roadmap.md, phase 1b).
#
# Since Dec 3, 2026 LocalBuild.ps1 builds with PGO by default, from the profile kept in runtime\pgo,
# and Train-Pgo.ps1 refreshes that profile (docs/8-player/30-pgo.md). This script remains for
# experiments: a self-contained gen/train/use cycle into separate folders, with thin LTO.
#
# Measured on a Ryzen 9 5900X (Dec 2-3, 2026): with the whole program profiled, +1.5 ms of idle per frame
# at 8 players and +1.0 ms at native 4 players (game thread ~8-9% faster, GX worker ~10-13%); thin LTO
# on top (the default) adds ~+0.55 ms at 8P. Same code and floating-point options; only the compiler's
# layout, inlining and branch choices change.
#
# Separate from LocalBuild.ps1 and never touches native-build. It uses the BuildWorkspace's sources
# as they are, and configures like LocalBuild (Get-MkwNativeConfigureArguments), into its own folders:
#   BuildWorkspace\pgo-gen-all   instrumented build (profile runtime linked, counts dumped every 30 s)
#   BuildWorkspace\pgo-use-all   optimized build
# Steps (each can be skipped once its output exists):
#   1. instrumented build
#   2. training: a few headless boot races in a scratch copy, profiles merged with llvm-profdata
#   3. optimized build, copied with its DLLs to -OutDir
# Takes ~20-25 minutes on a 12-core machine at the default 8 compile jobs. Take BUILD_LOCK.txt first if
# other sessions share the workspace: the builds read its sources.
[CmdletBinding()]
param(
    [string]$Root = (Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled'),
    [int]$Jobs = 8,
    [int]$TrainSeconds = 110,
    [string]$OutDir = '',
    [switch]$SkipGenerate,
    [switch]$SkipTrain,
    # leave out thin LTO in the optimized build (it adds ~+0.55 ms idle at 8P on top of PGO; folder pgo-use-all-lto)
    [switch]$NoLto
)
$ErrorActionPreference = 'Stop'
$ws = Join-Path $Root 'BuildWorkspace'
$toolkit = Join-Path $Root 'Toolkit'
if ([string]::IsNullOrWhiteSpace($OutDir)) { $OutDir = Join-Path $Root 'PgoBuild' }
. (Join-Path $ws 'NativeBuildFlags.ps1')
$cmake = Join-Path $toolkit 'CMake\bin\cmake.exe'
$ninja = Join-Path $toolkit 'Ninja\ninja.exe'
$bin = Join-Path $toolkit 'llvm-mingw\bin'
$profdata = Join-Path $bin 'llvm-profdata.exe'
$env:PATH = "$bin;$env:PATH"
$deps = Join-Path $ws 'Dependencies'
$profileFile = Join-Path $ws 'pgo-all.profdata'

function Invoke-PgoBuild([string]$Mode) {
    $build = Join-Path $ws ("pgo-$Mode-all" + $(if (-not $NoLto -and $Mode -eq 'use') { '-lto' } else { '' }))
    $prebuilt = Resolve-MkwNativePrebuiltDirectory $deps $bin (Join-Path $ws 'aurora-main') (Join-Path $ws 'runtime\third_party')
    $extra = @("-DMKW_TRANSLATED_COMPILE_JOBS=$Jobs", '-DMKW_X86_CPU_PROFILE=v3')
    if ($Mode -eq 'gen') {
        $f = '-fprofile-instr-generate'
        $extra += @('-DMKW_TRANSLATED_PGO_GENERATE=ON', '-DMKW_TRANSLATED_PGO_USE=',
            "-DCMAKE_C_FLAGS=$f", "-DCMAKE_CXX_FLAGS=$f", "-DCMAKE_EXE_LINKER_FLAGS=$f", "-DCMAKE_SHARED_LINKER_FLAGS=$f")
    } else {
        # Ninja doesn't see the profile as an input: after a new training run, only changed sources
        # would be recompiled with it, and thin LTO refuses objects built from different profiles.
        # So the folder records the profile it was built with and starts over when that changes.
        $stamp = Join-Path $build 'pgo-profile.sha256'
        $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $profileFile).Hash
        if ((Test-Path -LiteralPath $build) -and
            (-not (Test-Path -LiteralPath $stamp) -or (Get-Content -LiteralPath $stamp -Raw).Trim() -ne $hash)) {
            Write-Host "PGO: profile changed; rebuilding $build from scratch"
            Remove-Item -LiteralPath $build -Recurse -Force
        }
        $p = ConvertTo-MkwCMakePath $profileFile
        $f = "-fprofile-instr-use=$p -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date -Wno-profile-instr-missing"
        $link = ''
        if (-not $NoLto) {
            $f += ' -flto=thin'
            # The ThinLTO cache keeps each module's optimised code between links, so a rebuild after a
            # small change redoes only the changed modules' code generation instead of the whole program.
            $cache = ConvertTo-MkwCMakePath (Join-Path $build 'thinlto-cache')
            $link = "-flto=thin -Wl,--thinlto-cache-dir=$cache -Wl,--thinlto-cache-policy=cache_size_bytes=8g:prune_after=168h"
        }
        $extra += @('-DMKW_TRANSLATED_PGO_GENERATE=OFF', "-DMKW_TRANSLATED_PGO_USE=$p",
            "-DCMAKE_C_FLAGS=$f", "-DCMAKE_CXX_FLAGS=$f", "-DCMAKE_EXE_LINKER_FLAGS=$link", "-DCMAKE_SHARED_LINKER_FLAGS=$link")
    }
    $configure = Get-MkwNativeConfigureArguments -SourceDirectory (Join-Path $ws 'runtime') -BuildDirectory $build `
        -Ninja $ninja -CCompiler (Join-Path $bin 'x86_64-w64-mingw32-clang.exe') `
        -CxxCompiler (Join-Path $bin 'x86_64-w64-mingw32-clang++.exe') `
        -ResourceCompiler (Join-Path $bin 'x86_64-w64-mingw32-windres.exe') `
        -DependenciesDirectory $deps -NativePrebuiltDirectory $prebuilt -AdditionalArguments $extra
    # CMake writes progress to stderr, which Windows PowerShell turns into errors under 'Stop'.
    $ErrorActionPreference = 'Continue'
    # Keep CMake's output in a file: a failed configure used to leave only "configure failed: 1" (Dec 11).
    $configureLog = "$build-configure.log"
    & $cmake @configure 2>&1 | ForEach-Object { "$_" } | Set-Content -LiteralPath $configureLog -Encoding UTF8
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath $configureLog | Where-Object { $_ -notmatch 'Performing Test|Looking for' } |
            Select-Object -Last 30 | ForEach-Object { Write-Host $_ }
        throw "configure ($Mode) failed: $LASTEXITCODE (log: $configureLog)"
    }
    & $cmake --build $build --target WiiCompiled --parallel $Jobs 2>&1 | ForEach-Object { "$_" } |
        Where-Object { $_ -match 'error|FAILED' } | ForEach-Object { Write-Host $_ }
    if ($LASTEXITCODE -ne 0) { throw "build ($Mode) failed: $LASTEXITCODE" }
    $ErrorActionPreference = 'Stop'
    if ($Mode -ne 'gen') {
        Set-Content -LiteralPath (Join-Path $build 'pgo-profile.sha256') -Value (Get-FileHash -Algorithm SHA256 -LiteralPath $profileFile).Hash
    }
    return $build
}

function Copy-Product([string]$Build, [string]$Dest) {
    New-Item -ItemType Directory -Force -Path $Dest | Out-Null
    # Assets and data files the game needs beside it come from Experiment (or Base); the exe and DLLs from the build.
    $source = @('Experiment', 'Base') | ForEach-Object { Join-Path $Root $_ } |
        Where-Object { Test-Path (Join-Path $_ 'dsp_coef.bin') } | Select-Object -First 1
    if ($source) {
        Get-ChildItem $source | Where-Object { $_.Name -notlike '*.exe*' -and -not $_.PSIsContainer } |
            Copy-Item -Destination $Dest -Force
        Get-ChildItem $source -Directory | Where-Object { $_.Name -notlike 'bak*' } |
            ForEach-Object { Copy-Item $_.FullName -Destination $Dest -Recurse -Force }
    }
    Copy-Item (Join-Path $Build 'WiiCompiled.exe') $Dest -Force
    Get-ChildItem $Build -Filter *.dll | Copy-Item -Destination $Dest -Force
}

if (-not $SkipGenerate) {
    Write-Host 'PGO: instrumented build'
    $gen = Invoke-PgoBuild 'gen'
}
if (-not $SkipTrain) {
    Write-Host 'PGO: training'
    $train = Join-Path $Root 'PgoTrain'
    Copy-Product (Join-Path $ws 'pgo-gen-all') $train
    $raw = Join-Path $train 'profraw'
    Remove-Item -Recurse -Force $raw -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $raw | Out-Null
    $exe = Join-Path $train 'WiiCompiled.exe'
    $eight = @{ MKW_EIGHT_VIEW = '1'; MKW_EIGHT_VIEW_PADS = '1'; MKW_EIGHT_VIEW_PADS_CPU = '1'; MKW_BOOT_SECTION = '27' }
    $race = @('--race-players=4', '--race-cpu', '--headless')
    $scenarios = @(
        @{ name = '8p-60'; env = $eight + @{ MKW_FRAMERATE = '60' }; args = $race },
        @{ name = '8p-60i'; env = $eight + @{ MKW_FRAMERATE = '60i' }; args = $race },
        @{ name = '4p'; env = @{ MKW_BOOT_SECTION = '27'; MKW_FRAMERATE = '60' }; args = $race },
        @{ name = '8p-course'; env = $eight + @{ MKW_FRAMERATE = '60' }; args = $race + @('--race=0x0D') }
    )
    foreach ($s in $scenarios) {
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
    $ErrorActionPreference = 'Continue'
    & $profdata merge -o $profileFile @files 2>&1 | ForEach-Object { "$_" }
    if ($LASTEXITCODE -ne 0) { throw "llvm-profdata merge failed: $LASTEXITCODE" }
    $ErrorActionPreference = 'Stop'
}
Write-Host 'PGO: optimized build'
$use = Invoke-PgoBuild 'use'
Copy-Product $use $OutDir
Write-Host "PGO: done. Optimized build in $OutDir"
