# Course-Sweep.ps1: run check cases on every course, with the heap check on, and list the courses that misbehave
# (doc 40 B35 follow-up: Moonview passed M8 for weeks while silently corrupting the race heap).
#
#   .\Launcher\Course-Sweep.ps1 -ExeDir <test copy> -Cases M8,M12            # all 32 VS courses
#   .\Launcher\Course-Sweep.ps1 -ExeDir <test copy> -Cases B8 -Arenas        # the 10 battle arenas
#   .\Launcher\Remote-Build.ps1 -Name w-sweep -Script Course-Sweep.ps1 -Fetch C:\mkw\test\course-sweep -FetchTo <dir>
#       (on the second PC with the defaults: M12 on all VS courses)
#
# Courses run in two streams at once (even / odd ids), each through Pre-Playtest-Check (one pass/fail slot each).
# Every case's game log is scanned: heap-check ERROR lines, crashes, and lines about grown allocations or MEM2
# fallbacks. Output in -OutDir: sweep.csv (one row per course and case) and the problem table on screen.
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string[]]$Cases = @('M12'),
    [switch]$Arenas,
    [string[]]$Courses = @(),
    [string]$OutDir = $(if (Test-Path 'C:\mkw\test') { 'C:\mkw\test\course-sweep' } else { Join-Path $env:TEMP 'course-sweep' })
)
$ErrorActionPreference = 'Continue'
if (-not $Courses) {
    $ids = if ($Arenas) { 0x20..0x29 } else { 0x00..0x1F }
    $Courses = $ids | ForEach-Object { '0x{0:X2}' -f $_ }
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
$check = Join-Path $PSScriptRoot 'Pre-Playtest-Check.ps1'
$streams = @(
    @($Courses | Where-Object { ([Convert]::ToInt32(($_ -replace '^0x', ''), 16) % 2) -eq 0 }),
    @($Courses | Where-Object { ([Convert]::ToInt32(($_ -replace '^0x', ''), 16) % 2) -eq 1 })
)
$jobs = foreach ($list in $streams) {
    if (-not $list) { continue }
    Start-Job -ArgumentList $check, $ExeDir, ($Cases -join ','), $list -ScriptBlock {
        param($check, $exeDir, $cases, $list)
        foreach ($c in $list) {
            $out = & $check -ExeDir $exeDir -Only ($cases -split ',') -Course $c 2>&1 | ForEach-Object { "$_" }
            $runDir = ($out | Where-Object { $_ -match 'copies and logs: (.*)$' } | Select-Object -First 1) -replace '.*copies and logs: ', ''
            foreach ($case in ($cases -split ',')) {
                $line = $out | Where-Object { $_ -cmatch "^(PASS|FAIL) +$case " } | Select-Object -First 1
                $log = if ($runDir) { Get-ChildItem (Join-Path $runDir.Trim() "$case\UserData\Logs") -Recurse -Filter console.log -ErrorAction SilentlyContinue | Select-Object -First 1 } else { $null }
                $heap = 0; $notes = ''
                if ($log) {
                    $heap = @(Select-String -Path $log.FullName -Pattern 'heap-check: ERROR').Count
                    $notes = (@(Select-String -Path $log.FullName -Pattern 'grown|MEM2|none for screens|fallback|guard: .* written past' |
                        ForEach-Object { ($_.Line -replace '^\[[^\]]*\] ', '').Substring(0, [Math]::Min(90, ($_.Line -replace '^\[[^\]]*\] ', '').Length)) } |
                        Select-Object -Unique) -join ' | ')
                }
                [pscustomobject]@{
                    course = $c; case = $case
                    result = if ($line) { ($line -split ' ')[0] } else { 'NONE' }
                    reason = if ($line -match ':\s*(.*)$') { $Matches[1].Substring(0, [Math]::Min(140, $Matches[1].Length)) } else { '' }
                    heap_errors = $heap; notes = $notes; log = if ($log) { $log.FullName } else { '' }
                }
            }
        }
    }
}
$rows = @($jobs | Wait-Job | Receive-Job | Select-Object course, case, result, reason, heap_errors, notes, log)
$jobs | Remove-Job
$csv = Join-Path $OutDir ("sweep-{0}.csv" -f ($Cases -join '-'))
$rows | Sort-Object course, case | Export-Csv -NoTypeInformation -Path $csv
$bad = @($rows | Where-Object { $_.result -ne 'PASS' -or $_.heap_errors -gt 0 })
"Course sweep: $($rows.Count) runs, $($bad.Count) with problems; $csv"
$bad | Sort-Object course, case | Format-Table course, case, result, heap_errors, reason -AutoSize -Wrap | Out-String -Width 220
"Notes (grown / MEM2 / fallback lines), per course:"
$rows | Where-Object { $_.notes } | Sort-Object course, case | Format-Table course, case, notes -AutoSize -Wrap | Out-String -Width 220
if ($bad.Count) { exit 1 }
