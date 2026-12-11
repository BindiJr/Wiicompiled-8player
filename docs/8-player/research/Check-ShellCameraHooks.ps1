<#
Read-only evidence check for 89-shell-camera-hooks.md.
Needs an NTSC-U generated workspace. Reads generated data, never starts a game
or modifies a build. This verifies static tables and address mapping, NOT
runtime call order, object lifetimes, camera safety or cross-region layouts.
#>
[CmdletBinding()]
param([Parameter(Mandatory = $true)][string]$GeneratedDir)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
$init = Get-Content -LiteralPath (Join-Path $GeneratedDir 'data_sections_init.cpp') -Raw
if ($init -notmatch 'Data section initializer for Mario Kart Wii NTSC-U' -or
    $init -notmatch 'REL section: StaticR @ 0x8050BF60') {
    throw 'Expected the inspected NTSC-U StaticR mapping; this checker is not a generic region decoder.'
}
$blobPath = Join-Path $GeneratedDir 'data_sections_init_blobs/StaticR.bin'
$blob = [IO.File]::ReadAllBytes($blobPath)
$baseAddress = [Convert]::ToInt64('8050BF60', 16)
function Read-BigEndian32([long]$Address) {
    $offset = $Address - $baseAddress
    if ($offset -lt 0 -or $offset + 4 -gt $blob.Length) { throw 'Read outside StaticR blob.' }
    [uint32](([uint32]$blob[$offset] * 16777216) +
        ([uint32]$blob[$offset + 1] * 65536) + ([uint32]$blob[$offset + 2] * 256) + $blob[$offset + 3])
}
function Assert-Word([long]$Address, [string]$Expected) {
    $actual = '{0:X8}' -f (Read-BigEndian32 $Address)
    if ($actual -ne $Expected) { throw ('At {0:X8}: expected {1}, got {2}' -f $Address, $Expected, $actual) }
}

# Addresses come from the inspected RaceCamera and blue-shell constructors.
$cameraVtable = [Convert]::ToInt64('808B2108', 16)
Assert-Word ($cameraVtable + 0x14) '802146D0'
Assert-Word ($cameraVtable + 0x0C) '80596BE4'
Assert-Word ($cameraVtable + 0x20) '80596BC8'
$stateTable = [Convert]::ToInt64('808CD958', 16)
$updates = @('807A28FC', '807A2944', '807A2B7C', '807A2CB0', '807A2FB4', '807A32FC', '807A36A4')
for ($state = 0; $state -lt $updates.Count; $state++) {
    $entry = $stateTable + 28 * $state
    Assert-Word $entry ('{0:X4}0000' -f $state)
    Assert-Word ($entry + 16) '00000000'
    Assert-Word ($entry + 20) 'FFFFFFFF'
    Assert-Word ($entry + 24) $updates[$state]
}
$redTable = [Convert]::ToInt64('808CD798', 16)
$redUpdates = @('8079FEE0', '8079FEE0', '807A00D0', '807A01D0', '807A037C', '807A0590', '807A06D4')
for ($state = 0; $state -lt $redUpdates.Count; $state++) {
    $entry = $redTable + 28 * $state
    Assert-Word $entry ('{0:X4}0000' -f $state)
    Assert-Word ($entry + 16) '00000000'
    Assert-Word ($entry + 20) 'FFFFFFFF'
    Assert-Word ($entry + 24) $redUpdates[$state]
}

$symbolMaps = @{}
foreach ($region in @('mkwii', 'mkwii-ntsc-u', 'mkwii-ntsc-j')) {
    $symbols = @{}
    foreach ($line in Get-Content -LiteralPath (Join-Path $repoRoot "projects/$region/MAP.txt")) {
        if ($line -match '^([0-9a-fA-F]{8}) (.+)$') {
            $symbols[$Matches[2]] = [Convert]::ToInt64($Matches[1], 16)
        }
    }
    $symbolMaps[$region] = $symbols
}
$ranges = @()
foreach ($line in Get-Content -LiteralPath (Join-Path $repoRoot 'runtime/include/guest_abi/guest_versions.inc')) {
    if ($line -match '^MKW_REGION_RANGE\((NtscU|NtscJ), ([0-9A-Fa-f]+), ([0-9A-Fa-f]+), ([+-])0x([0-9A-Fa-f]+)\)') {
        $delta = [Convert]::ToInt64($Matches[5], 16)
        if ($Matches[4] -eq '-') { $delta = -$delta }
        $ranges += [pscustomobject]@{ Region = $Matches[1]; First = [Convert]::ToInt64($Matches[2], 16);
            Last = [Convert]::ToInt64($Matches[3], 16); Delta = $delta }
    }
}
$hookNames = @('EGG::LookAtCamera::DoUpdateMatrix', 'RaceCamera::Update',
    'Item::ObjKouraTogezo::SetInitialPosition', 'Item::ObjKouraTogezo::Update',
    'Item::ObjKouraTogezo::OnKill', 'Item::ObjKouraTogezo::OnFinishKill',
    'Item::ObjKouraTogezo::Reset', 'Item::ObjKouraTogezo::GetTargetedPlayerId',
    'Item::ObjKouraRed::SetInitialPosition', 'Item::ObjKouraRed::Update',
    'Item::ObjKouraRed::OnKill', 'Item::ObjKouraRed::OnFinishKill',
    'Item::ObjKouraRed::GetTargetedPlayerId', 'Item::ObjHolder::OnFinishThrow')
foreach ($name in $hookNames) {
    foreach ($region in $symbolMaps.Keys) {
        if (-not $symbolMaps[$region].ContainsKey($name)) { throw "Missing $name in $region" }
    }
    $pal = $symbolMaps['mkwii'][$name]
    foreach ($pair in @(@('NtscU', 'mkwii-ntsc-u'), @('NtscJ', 'mkwii-ntsc-j'))) {
        $matching = @($ranges | Where-Object { $_.Region -eq $pair[0] -and $pal -ge $_.First -and $pal -le $_.Last })
        if ($matching.Count -ne 1 -or $pal + $matching[0].Delta -ne $symbolMaps[$pair[1]][$name]) {
            throw "Region mapping mismatch for $name in $($pair[0])"
        }
    }
    '{0}: PAL {1:X8}, USA {2:X8}, JPN {3:X8}' -f $name, $pal,
        $symbolMaps['mkwii-ntsc-u'][$name], $symbolMaps['mkwii-ntsc-j'][$name]
}
'PASS: camera vtable, 14 shell update records, and 14 hook symbols across region maps.'
'StaticR SHA256: ' + (Get-FileHash -LiteralPath $blobPath -Algorithm SHA256).Hash
