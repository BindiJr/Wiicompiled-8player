# Remote-Build.ps1: build the caller's branch on the second PC ("Mark") and optionally run checks there, so workers
# keep building and testing while this PC is quiet (01:00-05:00 timing window) or busy. Run it from your worktree:
#
#   .\Launcher\Remote-Build.ps1 -Name w-mytask                    # build HEAD of this worktree on Mark
#   .\Launcher\Remote-Build.ps1 -Name w-mytask -Only M8,M12       # build, then checks in one of Mark's two slots
#   .\Launcher\Remote-Build.ps1 -Name w-mytask -Only M12 -Env @{ MKW_CAPTURE_STEPS='1800'; MKW_CAPTURE_DIR='C:\mkw\test\cap' } -Fetch C:\mkw\test\cap -FetchTo D:\caps
#
# How: commit first (only committed work goes). The worktree's HEAD and its aurora-main HEAD travel as git bundles
# (only commits Mark lacks), are fetched into Mark's clone, exported with git archive into Mark's workspace
# C:\mkw\ws-<Name> (shared Assets/Dependencies from C:\mkw\ws), copied with fresh timestamps so ninja sees every
# change, built with that commit's LocalBuild.ps1 through ccache, and the exe lands in C:\mkw\test\<Name> with the
# commit's Launcher scripts in _launcher. Checks then run like Remote-Check.ps1. One build at a time on Mark.
param(
    [Parameter(Mandatory = $true)][string]$Name,
    [string[]]$Only = @(),
    [hashtable]$Env = @{},
    [string]$EnvPairs = '',                           # the same as text, 'NAME=value,NAME2=value' (survives powershell -File)
    [string]$Script = '',                             # run this Launcher script (e.g. Test-SimDiff.ps1) with -ExeDir instead of Pre-Playtest-Check
    [switch]$Full,                                     # force a full LocalBuild (new hooks); the default lets LocalBuild decide
    [string]$Fetch = '', [string]$FetchTo = '',
    [string]$HostAddr = 'mason@Mark',                 # by name: its DHCP address changes (.81 -> .59, Dec 10)
    [string]$Key = (Join-Path $env:USERPROFILE '.ssh\id_ed25519_testpc'),
    [int]$TimeoutMinutes = 60
)
foreach ($pair in ($EnvPairs -split ',' | Where-Object { $_ -match '=' })) { $kv = $pair -split '=', 2; $Env[$kv[0].Trim()] = $kv[1].Trim() }
$ErrorActionPreference = 'Continue'
$R = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Name = $Name -replace '[^A-Za-z0-9_.-]', '_'
# OpenSSH doesn't always resolve the LAN name; Windows does. Look the name up here and connect by address.
if ($HostAddr -match '^([^@]+)@([^.:]+)$') { try { $ip = ([Net.Dns]::GetHostAddresses($Matches[2]) | Where-Object { $_.AddressFamily -eq 'InterNetwork' -and $_.IPAddressToString -notlike '169.254.*' } | Sort-Object { if ($_.IPAddressToString -like '192.168.*') { 0 } else { 1 } } | Select-Object -First 1).IPAddressToString; if ($ip) { $HostAddr = "$($Matches[1])@$ip" } } catch { } }
$ssh = @('-i', $Key, '-o', 'BatchMode=yes', '-o', 'StrictHostKeyChecking=accept-new', '-o', 'ServerAliveInterval=30', '-o', 'ConnectTimeout=20')
# Scripts go to Mark as files: Windows' SSH shell cuts command lines at about 8,000 characters (an -EncodedCommand
# of the build step was truncated: "Missing closing '}'").
function Remote([string]$script) {
    $local = Join-Path $env:TEMP "rb-$Name-$PID-$([guid]::NewGuid().ToString('N').Substring(0,8)).ps1"
    [IO.File]::WriteAllText($local, $script, (New-Object Text.UTF8Encoding $true))
    $remoteFile = "C:/mkw/sync/$(Split-Path $local -Leaf)"
    & scp @ssh $local "${HostAddr}:$remoteFile" 2>&1 | Out-Null
    Remove-Item $local -Force
    & ssh @ssh $HostAddr "powershell -NoProfile -ExecutionPolicy Bypass -File $($remoteFile.Replace('/','\')) 2>`$null; Remove-Item $($remoteFile.Replace('/','\')) -ErrorAction SilentlyContinue"
}
$start = Get-Date
$main = git -C $R rev-parse HEAD
$aur = git -C "$R\aurora-main" rev-parse HEAD
if (@(git -C $R status --porcelain --untracked-files=no --ignore-submodules=all).Count) { "note: uncommitted changes are NOT sent; commit first" }

# 1. bundles of what Mark lacks: ask Mark which of our commits it has
$haveMain = (Remote "git -C C:\mkw\Wiicompiled for-each-ref --format='%(objectname)' refs/heads refs/remotes refs/remote-build") -split "`r?`n" | Where-Object { $_ }
$haveAur  = (Remote "git -C C:\mkw\Wiicompiled\aurora-main for-each-ref --format='%(objectname)' refs/heads refs/remotes refs/remote-build") -split "`r?`n" | Where-Object { $_ }
function Bundle([string]$repo, [string]$tip, [string[]]$have, [string]$file) {
    $not = @($have | Where-Object { git -C $repo cat-file -e "$_^{commit}" 2>$null; $LASTEXITCODE -eq 0 } | ForEach-Object { "^$_" })
    git -C $repo update-ref "refs/remote-build/$Name" $tip
    git -C $repo bundle create $file "refs/remote-build/$Name" @not 2>&1 | Out-Null
    return ($LASTEXITCODE -eq 0)
}
$tmp = Join-Path $env:TEMP "remote-build-$Name"; New-Item -ItemType Directory -Force $tmp | Out-Null
$mb = Join-Path $tmp 'main.bundle'; $ab = Join-Path $tmp 'aurora.bundle'
$sendMain = Bundle $R $main $haveMain $mb
$sendAur = if ($haveAur -contains $aur) { $false } else { Bundle "$R\aurora-main" $aur $haveAur $ab }
$files = @(); if ($sendMain) { $files += $mb }; if ($sendAur) { $files += $ab }
foreach ($f in $files) { & scp @ssh $f "${HostAddr}:C:/mkw/sync/$Name-$(Split-Path $f -Leaf)" 2>&1 | Out-Null; if ($LASTEXITCODE) { "RESULT: FAILED (copy to Mark)"; exit 1 } }
Remove-Item $tmp -Recurse -Force

# 2. on Mark: fetch, export, build
$fullArg = if ($Full) { '$true' } else { '$false' }
$out = Remote @"
`$lock = New-Object System.Threading.Mutex(`$false, 'Global\MkwRemoteBuild')
try { [void]`$lock.WaitOne([TimeSpan]::FromMinutes($TimeoutMinutes)) } catch [System.Threading.AbandonedMutexException] { }
try {
  `$C = 'C:\mkw\Wiicompiled'; `$W = 'C:\mkw\ws-$Name'; `$X = 'C:\mkw\x-$Name'; `$O = 'C:\mkw\out-$Name'; `$T = 'C:\mkw\test\$Name'
  if (Test-Path 'C:\mkw\sync\$Name-main.bundle') { git -C `$C fetch 'C:\mkw\sync\$Name-main.bundle' "refs/remote-build/${Name}:refs/remote-build/$Name" 2>&1 | Out-Null; Remove-Item 'C:\mkw\sync\$Name-main.bundle' }
  if (Test-Path 'C:\mkw\sync\$Name-aurora.bundle') { git -C "`$C\aurora-main" fetch 'C:\mkw\sync\$Name-aurora.bundle' "refs/remote-build/${Name}:refs/remote-build/$Name" 2>&1 | Out-Null; Remove-Item 'C:\mkw\sync\$Name-aurora.bundle' }
  git -C `$C cat-file -e '$main^{commit}' 2>`$null; if (`$LASTEXITCODE) { 'RESULT: FAILED (main commit $main not on Mark)'; exit 1 }
  git -C "`$C\aurora-main" cat-file -e '$aur^{commit}' 2>`$null; if (`$LASTEXITCODE) { 'RESULT: FAILED (aurora commit $aur not on Mark)'; exit 1 }
  if (Test-Path `$X) { Remove-Item `$X -Recurse -Force }; New-Item -ItemType Directory -Force "`$X\aurora-main", `$W, `$O | Out-Null
  git -C `$C archive --format=tar -o "`$X\main.tar" '$main' runtime projects Launcher translator
  git -C "`$C\aurora-main" archive --format=tar -o "`$X\aurora.tar" '$aur'
  tar -xf "`$X\main.tar" -C `$X; tar -xf "`$X\aurora.tar" -C "`$X\aurora-main"; Remove-Item "`$X\*.tar"
  foreach (`$d in 'Assets','Dependencies','generated') { if (-not (Test-Path "`$W\`$d")) { cmd /c mklink /J "`$W\`$d" "C:\mkw\ws\`$d" | Out-Null } }
  foreach (`$d in 'runtime','projects','aurora-main','translator','Launcher\WiiCompiled.Setup.Common') {
    `$lines = & robocopy "`$X\`$d" "`$W\`$d" /MIR /FP /NS /NC /NDL /NJH /NJS /NP
    `$now = Get-Date; foreach (`$l in `$lines) { `$p = `$l.Trim(); if (`$p -and (Test-Path -LiteralPath `$p -PathType Leaf)) { `$dest = "`$W\`$d" + `$p.Substring("`$X\`$d".Length); if (Test-Path -LiteralPath `$dest) { (Get-Item -LiteralPath `$dest).LastWriteTime = `$now } } }
  }
  robocopy 'C:\mkw\ws\projects' "`$W\projects" /E /XC /XN /XO /NFL /NDL /NJH /NJS /NP | Out-Null   # the installer's per-disc files the repo doesn't carry
  Copy-Item "`$X\Launcher\LocalBuild.ps1", "`$X\Launcher\NativeBuildFlags.ps1" `$W -Force
  # the installed product's ccache: under its new folder name, or the old one until that install is updated
  `$env:MKW_COMPILER_CACHE = @("`$env:LOCALAPPDATA\Programs\WiiCompiled12P\ccache\ccache.exe", "`$env:LOCALAPPDATA\Programs\WiiCompiled8P\ccache\ccache.exe") | Where-Object { Test-Path `$_ } | Select-Object -First 1
  `$args2 = @('-NoProfile','-ExecutionPolicy','Bypass','-File',"`$W\LocalBuild.ps1",'-Workspace',`$W,'-Toolkit','C:\mkw\toolkit','-Profile','base','-OutputDirectory',`$O)
  `$t0 = Get-Date; & powershell @args2 *> "`$W\build.log"; `$code = `$LASTEXITCODE
  "build exit `$code in `$([int]((Get-Date)-`$t0).TotalMinutes) min"
  if (`$code -ne 0) { Get-Content "`$W\build.log" | Select-String 'error:|FAILED' | Select-Object -First 10 | ForEach-Object { `$_.Line }; 'RESULT: FAILED (build on Mark)'; exit 1 }
  robocopy `$O `$T /MIR /XD UserData _launcher /NFL /NDL /NJH /NJS /NP | Out-Null
  robocopy "`$X\Launcher" "`$T\_launcher" /MIR /NFL /NDL /NJH /NJS /NP | Out-Null
  Remove-Item `$X -Recurse -Force
  'BUILT'
} finally { `$lock.ReleaseMutex() }
"@
$out | Where-Object { $_ -notmatch '^BUILT$' }
if (-not ($out -contains 'BUILT')) { "RESULT: FAILED on Mark ($([int]((Get-Date) - $start).TotalMinutes) min)"; exit 1 }
if (-not $Only -and -not $Script) { "RESULT: built $($main.Substring(0,8)) on Mark as C:\mkw\test\$Name in $([int]((Get-Date) - $start).TotalMinutes) min"; exit 0 }

# 3. checks in one of Mark's two slots (same as Remote-Check.ps1)
# The check scripts' clean environment keeps only MKW_CHECK_SWITCHES, so the playtest switches, this shell's
# MKW_CHECK_SWITCHES and -Env all travel in it (as Remote-Check.ps1 does).
$base = if ($env:MKW_CHECK_SWITCHES) { $env:MKW_CHECK_SWITCHES } else { '' }   # draw replay is the default since D1
$pairs = @($base) + @($Env.Keys | Where-Object { $_ -ne 'MKW_CHECK_SWITCHES' } | ForEach-Object { "$_=$($Env[$_])" })
if ($Env.ContainsKey('MKW_CHECK_SWITCHES')) { $pairs = @($Env['MKW_CHECK_SWITCHES']) + $pairs[1..($pairs.Count)] }
$jobEnv = @{} + $Env
$jobEnv['MKW_CHECK_SWITCHES'] = ($pairs | Where-Object { $_ }) -join ','
$job = @{ exe = "C:\mkw\test\$Name"; only = ($Only -join ','); script = $Script; env = $jobEnv; out = "C:\mkw\test\$Name-result.txt" } | ConvertTo-Json -Compress
$res = Remote @"
`$job = '$($job -replace "'", "''")' | ConvertFrom-Json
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
  `$job | ConvertTo-Json -Depth 4 | Set-Content "C:\mkw\test\job`$slot.json" -Encoding UTF8
  Remove-Item `$job.out -ErrorAction SilentlyContinue
  Start-ScheduledTask -TaskName "MkwCheck`$slot"
  `$t0 = Get-Date
  while (-not ((Test-Path `$job.out) -and (Select-String -Path `$job.out -Pattern '^EXIT' -Quiet))) { if (((Get-Date)-`$t0).TotalMinutes -gt $TimeoutMinutes) { 'RESULT: FAILED (timed out on Mark)'; exit 1 }; Start-Sleep 5 }
  Get-Content `$job.out | Select-String 'PASS|FAIL|passed|log:' | ForEach-Object { `$_.Line }
  (Get-Content `$job.out | Select-String '^EXIT').Line
} finally { `$lock.ReleaseMutex() }
"@
$res
$code = if (($res | Select-String '^EXIT 0$')) { 0 } else { 1 }
if ($Fetch -and $FetchTo) { New-Item -ItemType Directory -Force $FetchTo | Out-Null; & scp @ssh -r "${HostAddr}:$($Fetch.Replace('\','/'))" $FetchTo 2>&1 | Out-Null; "fetched $Fetch -> $FetchTo" }
$verdict = if ($code -eq 0) { 'pass' } else { 'FAIL' }
"RESULT: built $($main.Substring(0,8)) on Mark, checks $($Only -join ',') $verdict, in $([int]((Get-Date) - $start).TotalMinutes) min"
exit $code
