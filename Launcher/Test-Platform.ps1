# Test-Platform.ps1: the host platform tests that GitHub's Recompilation test job runs (recomp-test.yml),
# built and run locally before a push. They caught a broken test link on Dec 6, 2026 that the game checks
# missed. No game needed.
#
#   .\Launcher\Test-Platform.ps1                       # this checkout
#   .\Launcher\Test-Platform.ps1 -Source <worktree>    # another tree (own build cache per tree)
#
# Moved here from the conductor's scratchpad (platform_tests.ps1) on Dec 9, 2026 (doc 40, Q1).
param(
    [string]$Source = '',
    [string]$Toolkit = (Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\Toolkit'),
    [string]$BuildRoot = 'D:\mariokart_8_player'
)
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $Source) { $Source = $repo }
$env:PATH = "$Toolkit\llvm-mingw\bin;$Toolkit\CMake\bin;$Toolkit\Ninja;$env:PATH"
$B = if ($Source -eq $repo) { Join-Path $BuildRoot 'platform-tests-build' } else { Join-Path $BuildRoot ('platform-tests-build-' + (Split-Path $Source -Leaf)) }
cmake -S "$Source\runtime" -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DMKW_BUILD_PRODUCTS=OFF -DMKW_PLATFORM_TESTS_ONLY=ON *> "$B-configure.log"
if ($LASTEXITCODE -ne 0) { "PLATFORM CONFIGURE FAILED (see $B-configure.log)"; exit 1 }
cmake --build $B --parallel 6 *> "$B-build.log"
if ($LASTEXITCODE -ne 0) {
    'PLATFORM BUILD FAILED'
    Get-Content "$B-build.log" | Select-String 'error|FAILED' | Select-Object -First 10 | ForEach-Object { $_.Line }
    exit 1
}
ctest --test-dir $B --output-on-failure *> "$B-ctest.log"
$code = $LASTEXITCODE
Get-Content "$B-ctest.log" | Select-String 'tests passed|tests failed|Failed|\*\*\*' | Select-Object -First 12 | ForEach-Object { $_.Line }
if ($code -ne 0) { 'PLATFORM TESTS FAILED'; exit 1 }
'PLATFORM TESTS PASS'
