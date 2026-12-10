# Remote-Check.ps1: run pass/fail checks for a local test copy on the second PC ("Mark", doc 75 / memory
# second-pc-mark), so test games don't queue for this PC's game slot. No build on Mark: the program folder is
# zipped (no UserData), copied over SSH, unpacked into C:\mkw\test\<Name>, and Launcher/Pre-Playtest-Check.ps1
# (Mark's clone) runs it in Mark's desktop session through the "MkwCheck" scheduled task (games can't open a
# window from an SSH session). portable.txt is left out so the copy uses Mark's own settings and game files. Two jobs at a time on Mark (MkwCheck1/MkwCheck2); a third caller waits. Pass/fail only, never timing.
#
#   .\Launcher\Remote-Check.ps1 -ExeDir "$env:LOCALAPPDATA\Programs\WiiCompiled\MyTest" -Only M8,B8
#   .\Launcher\Remote-Check.ps1 -ExeDir ... -Only M12 -Env @{ MKW_CAPTURE_STEPS = '1800'; MKW_CAPTURE_DIR = 'C:\mkw\test\cap' } -Fetch C:\mkw\test\cap -FetchTo D:\caps
#
# Mark's clone must have the check cases you need (the conductor syncs it). The user must be logged in on Mark.
param(
    [Parameter(Mandatory = $true)][string]$ExeDir,
    [string[]]$Only = @('M8'),
    [hashtable]$Env = @{},
    [string]$EnvPairs = '',                           # the same as text, 'NAME=value,NAME2=value' (survives powershell -File)
    [string]$Script = '',                             # run this Launcher script (e.g. Test-SimDiff.ps1) with -ExeDir instead of Pre-Playtest-Check
    [string]$Name = '',                                # test folder name on Mark (default: the local folder's name)
    [string]$Fetch = '',                               # a folder on Mark to copy back afterwards (e.g. captures)
    [string]$FetchTo = '',
    [string]$HostAddr = 'mason@Mark',                 # by name: its DHCP address changes (.81 -> .59, Dec 10)
    [string]$Key = (Join-Path $env:USERPROFILE '.ssh\id_ed25519_testpc'),
    [int]$TimeoutMinutes = 30
)
foreach ($pair in ($EnvPairs -split ',' | Where-Object { $_ -match '=' })) { $kv = $pair -split '=', 2; $Env[$kv[0].Trim()] = $kv[1].Trim() }
$ErrorActionPreference = 'Continue'
$ExeDir = (Resolve-Path $ExeDir).Path
if (-not (Test-Path (Join-Path $ExeDir 'WiiCompiled.exe'))) { "RESULT: FAILED (no WiiCompiled.exe in $ExeDir)"; exit 1 }
if ($ExeDir -match '\\native-build\\') { "RESULT: FAILED (copy the build to a test folder first)"; exit 1 }
if (-not $Name) { $Name = Split-Path $ExeDir -Leaf }
$Name = $Name -replace '[^A-Za-z0-9_.-]', '_'
# OpenSSH doesn't always resolve the LAN name; Windows does. Look the name up here and connect by address.
if ($HostAddr -match '^([^@]+)@([^.:]+)$') { try { $ip = ([Net.Dns]::GetHostAddresses($Matches[2]) | Where-Object { $_.AddressFamily -eq 'InterNetwork' -and $_.IPAddressToString -notlike '169.254.*' } | Sort-Object { if ($_.IPAddressToString -like '192.168.*') { 0 } else { 1 } } | Select-Object -First 1).IPAddressToString; if ($ip) { $HostAddr = "$($Matches[1])@$ip" } } catch { } }
$ssh = @('-i', $Key, '-o', 'BatchMode=yes', '-o', 'StrictHostKeyChecking=accept-new', '-o', 'ServerAliveInterval=30')
function Remote([string]$script) {
    $enc = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($script))
    & ssh @ssh $HostAddr "powershell -NoProfile -EncodedCommand $enc 2>`$null"
}
$start = Get-Date

# 1. zip and copy (no UserData, no logs)
$zip = Join-Path $env:TEMP "remote-check-$Name-$PID.zip"
$stage = Join-Path $env:TEMP "remote-check-$Name-$PID"
robocopy $ExeDir $stage /MIR /XD UserData Logs /XF portable.txt /NFL /NDL /NJH /NJS /NP | Out-Null
# The caller's own check scripts go along, so cases that exist only on its branch work on Mark.
New-Item -ItemType Directory -Force "$stage\_launcher" | Out-Null
Copy-Item (Join-Path $PSScriptRoot '*.ps1') "$stage\_launcher" -Force
Compress-Archive -Path "$stage\*" -DestinationPath $zip -Force
Remove-Item $stage -Recurse -Force
& scp @ssh $zip "${HostAddr}:C:/mkw/sync/$Name.zip" 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { Remove-Item $zip -Force; "RESULT: FAILED (copy to Mark)"; exit 1 }
Remove-Item $zip -Force

# 2. unpack, write the job, wait for Mark's slot, start the task, wait for the result
# Pre-Playtest-Check gives its games a clean environment (Test-Slot.ps1): run-check.ps1's environment reaches them
# only as MKW_CHECK_SWITCHES, so -Env and this shell's MKW_CHECK_SWITCHES go over as that one variable.
$pairs = @(@($env:MKW_CHECK_SWITCHES) | Where-Object { $_ }) + @($Env.Keys | ForEach-Object { "$_=$($Env[$_])" })
$jobEnv = @{} + $Env
if ($pairs.Count -gt 0) { $jobEnv['MKW_CHECK_SWITCHES'] = $pairs -join ',' }
$job = @{ exe = "C:\mkw\test\$Name"; only = ($Only -join ','); script = $Script; env = $jobEnv; out = "C:\mkw\test\$Name-result.txt" } | ConvertTo-Json -Compress
$remote = @"
`$job = '$($job -replace "'", "''")' | ConvertFrom-Json
# Two job slots on Mark (tasks MkwCheck1/MkwCheck2, job1/job2.json): take whichever is free, wait while both are busy.
`$lock = `$null; `$slot = 0; `$t0 = Get-Date
while (-not `$lock) {
  foreach (`$s in 1, 2) {
    `$m = New-Object System.Threading.Mutex(`$false, "Global\MkwRemoteSlot`$s")
    `$got = `$false; try { `$got = `$m.WaitOne(0) } catch [System.Threading.AbandonedMutexException] { `$got = `$true }
    if (`$got -and (Get-ScheduledTask -TaskName "MkwCheck`$s").State -ne 'Running') { `$lock = `$m; `$slot = `$s; break }
    if (`$got) { `$m.ReleaseMutex() }; `$m.Dispose()
  }
  if (-not `$lock) { if (((Get-Date)-`$t0).TotalMinutes -gt $TimeoutMinutes) { 'RESULT: FAILED (Mark busy)'; exit 1 }; Start-Sleep 5 }
}
try {
  "Mark slot `$slot"
  if (Test-Path `$job.exe) { Remove-Item `$job.exe -Recurse -Force }
  Expand-Archive 'C:\mkw\sync\$Name.zip' -DestinationPath `$job.exe -Force; Remove-Item 'C:\mkw\sync\$Name.zip' -Force
  `$job | ConvertTo-Json -Depth 4 | Set-Content "C:\mkw\test\job`$slot.json" -Encoding UTF8
  Remove-Item `$job.out -ErrorAction SilentlyContinue
  Start-ScheduledTask -TaskName "MkwCheck`$slot"
  `$t0 = Get-Date
  while (-not ((Test-Path `$job.out) -and (Select-String -Path `$job.out -Pattern '^EXIT' -Quiet))) { if (((Get-Date)-`$t0).TotalMinutes -gt $TimeoutMinutes) { 'RESULT: FAILED (timed out on Mark)'; exit 1 }; Start-Sleep 5 }
  Get-Content `$job.out | Select-String 'PASS|FAIL|passed|log:' | ForEach-Object { `$_.Line }
  (Get-Content `$job.out | Select-String '^EXIT').Line
} finally { `$lock.ReleaseMutex() }
"@
$out = Remote $remote
$out
$code = if (($out | Select-String '^EXIT 0$')) { 0 } else { 1 }

# 3. fetch results back if asked
if ($Fetch -and $FetchTo) {
    New-Item -ItemType Directory -Force $FetchTo | Out-Null
    & scp @ssh -r "${HostAddr}:$($Fetch.Replace('\','/'))" $FetchTo 2>&1 | Out-Null
    "fetched $Fetch -> $FetchTo"
}
$verdict = if ($code -eq 0) { 'pass' } else { 'FAIL' }
"RESULT: $verdict on Mark ($($Only -join ',')) in $([int]((Get-Date) - $start).TotalMinutes) min"
exit $code
