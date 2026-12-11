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
    [string]$BuildRoot = 'D:\mariokart_8_player',
    # A built workspace (LocalBuild / Build-Playtest) for the GX performance-path tests GitHub's "Test GX performance
    # paths" step runs (recomp-test.yml); default: Merge-Branch's. Skipped when it has no native-build.
    [string]$GxWorkspace = 'D:\mariokart_8_player\mkw-merge-ws',
    [switch]$NoGx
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

# GX performance paths (recomp-test.yml "Test GX performance paths"): the workspace's native build configured with the
# aurora tests, then the same five targets and ctest filter as GitHub. Dec 11, 2026: the texture-detail merge broke
# their link (command_processor.cpp called a gx.cpp function the test stubs lacked) and only GitHub saw it.
# LocalBuild configures workspaces with MKW_BUILD_PLATFORM_TESTS=OFF (it sets that again on its next run); the
# runtime's GX test targets need it ON, as in GitHub's build.
$nb = Join-Path $GxWorkspace 'native-build'
if ($NoGx) { 'GX TESTS SKIPPED (-NoGx)'; exit 0 }
if (-not (Test-Path (Join-Path $nb 'CMakeCache.txt'))) { "GX TESTS SKIPPED (no built workspace at $GxWorkspace)"; exit 0 }
$env:PATH = "$nb;$env:PATH"
cmake -S (Join-Path $GxWorkspace 'runtime') -B $nb -DMKW_BUILD_AURORA_TESTS=ON -DMKW_BUILD_PLATFORM_TESTS=ON -DFETCHCONTENT_FULLY_DISCONNECTED=OFF *> "$nb-gxtests-configure.log"
if ($LASTEXITCODE -ne 0) { "GX TESTS CONFIGURE FAILED (see $nb-gxtests-configure.log)"; exit 1 }
cmake --build $nb --parallel 6 --target gx_fifo_tests shader_module_cache_tests mkw_gx_texture_binding_tests mkw_gx_sync_tests mkw_gx_dl_cache_tests *> "$nb-gxtests-build.log"
if ($LASTEXITCODE -ne 0) {
    'GX TESTS BUILD FAILED'
    Get-Content "$nb-gxtests-build.log" | Select-String 'error|FAILED|undefined' | Select-Object -First 10 | ForEach-Object { $_.Line }
    exit 1
}
ctest --test-dir $nb --output-on-failure --no-tests=error -R '^(GXFifoTest|RuntimeDirectDrawTest|ShaderModuleCacheTest|mkw_gx_(texture_binding|sync|dl_cache)_tests)' *> "$nb-gxtests-ctest.log"
$gx = $LASTEXITCODE
Get-Content "$nb-gxtests-ctest.log" | Select-String 'tests passed|tests failed|\*\*\*' | Select-Object -First 8 | ForEach-Object { $_.Line }
if ($gx -ne 0) { 'GX TESTS FAILED'; exit 1 }
'GX TESTS PASS'
