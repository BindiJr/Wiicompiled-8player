# Stale-view check (docs/8-player/40-backlog.md B9): a model drawn on a screen with a view made for another
# screen. Two headless M8 races (8 screens, boot route) through Pre-Playtest-Check.ps1:
#
#   rings5  MKW_EIGHT_VIEW_DRIVER_RINGS=0: the drivers keep the 5-view ring the game gives them while
#           DriverController::Load runs with the screen count at 4. Expect "view ring wraps in a frame" lines:
#           the condition behind B9 (screen k's view slot rewritten by screen k + 5 before the GX worker drew k).
#   fixed   the default build: driver rings grown to 9 views. Expect "driver view rings grown", no ring wraps.
#           Also MKW_TEST_STALE_VIEW=8:3 (racer 8's driver drawn on screen 3 without its view computed): the
#           check must catch it and give it screen 3's view.
#
#   .\Launcher\Test-StaleView.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\B9Test"
#   .\Launcher\Test-StaleView.ps1 -ExeDir ... -Only fixed
#
# Exit code 0 when both cases pass. About 1.5 minutes per case (plus waiting for other games to close).
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [ValidateSet('rings5', 'fixed', '')][string]$Only = ''
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$check = Join-Path $PSScriptRoot 'Pre-Playtest-Check.ps1'
$logRoot = Join-Path $ExeDir 'UserData\Logs'

$cases = @(
    @{ Name = 'rings5'; Env = @{ MKW_EIGHT_VIEW_DRIVER_RINGS = '0'; MKW_VIEW_CHECK = 'log' }
       Expect = @('view rings of the drivers .*5/5', 'view ring wraps in a frame: .*driver')
       Forbid = @('driver view rings grown') }
    @{ Name = 'fixed'; Env = @{ MKW_TEST_STALE_VIEW = '8:3' }
       Expect = @('driver view rings grown from 5 to 9 views', 'view rings of the drivers .*9/9',
                  'screen 3: model .*racer 8 driver A.*given this screen''s view')
       Forbid = @('view ring wraps in a frame', '\([1-9]\d* not grown') }
)
if ($Only) { $cases = @($cases | Where-Object { $_.Name -eq $Only }) }

$failed = 0
foreach ($case in $cases) {
    $saved = @{}
    foreach ($k in $case.Env.Keys) {
        $saved[$k] = [Environment]::GetEnvironmentVariable($k, 'Process')
        [Environment]::SetEnvironmentVariable($k, $case.Env[$k], 'Process')
    }
    $t0 = Get-Date
    try {
        & powershell -NoProfile -ExecutionPolicy Bypass -File $check -ExeDir $ExeDir -Only M8 | Out-Host
        $m8 = $LASTEXITCODE
    } finally {
        foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') }
    }
    $run = Get-ChildItem -LiteralPath $logRoot -Directory | Where-Object { $_.CreationTime -ge $t0 } |
        Sort-Object CreationTime -Descending | Select-Object -First 1
    $why = @()
    if ($m8 -ne 0) { $why += 'M8 case failed' }
    if (-not $run) { $why += 'no run folder' }
    else {
        $log = Join-Path $run.FullName 'console.log'
        $text = if (Test-Path -LiteralPath $log) { Get-Content -LiteralPath $log -Raw } else { '' }
        foreach ($e in $case.Expect) { if ($text -notmatch $e) { $why += "no line matching '$e'" } }
        foreach ($f in $case.Forbid) { if ($text -match $f) { $why += "matched '$f'" } }
        ($text -split "`n" | Where-Object { $_ -match '\[view-check\]' } | Select-Object -First 6) | ForEach-Object { Write-Host "    $_" }
    }
    if ($why.Count -eq 0) { Write-Host "PASS stale-view $($case.Name)" -ForegroundColor Green }
    else { $failed++; Write-Host "FAIL stale-view $($case.Name): $($why -join '; ')" -ForegroundColor Red }
}
exit $(if ($failed -eq 0) { 0 } else { 1 })
