# Merge-Branch.ps1: the conductor's merge pipeline in one step (CLAUDE.md, merge cycle steps 3-4).
#   1. aurora first: if the branch points aurora-main at a commit the main checkout's aurora doesn't have,
#      fetch it from whichever worktree holds it and merge it into wiicompiled-8player;
#   2. merge the branch into eight-player-split-screen (no fast-forward) and point aurora-main at aurora's HEAD;
#   3. build a test copy (Build-Playtest.ps1), run the quick check on it, then the tests GitHub runs that games don't
#      cover (Test-Platform.ps1 and the translator's hook fingerprint table test, about 5 min; Dec 11: three merges
#      broke them unnoticed), and only if all pass update MergePlay.
# Prints one result line at the end. Stops at the first problem and leaves the tree as it is (no reset).
#
#   .\Launcher\Merge-Branch.ps1 -Branch w/no-cpu-vs
#   .\Launcher\Merge-Branch.ps1 -Branch 1470adca -Message "Merge w/twelve-m3 step (b2): ..." -Checks M8,B8,M12,SOLO12
#   .\Launcher\Merge-Branch.ps1 -Branch w/docs-index -NoBuild          # docs or test-script only
param(
    [Parameter(Mandatory = $true)][string]$Branch,     # branch name or commit
    [string]$Message = '',                             # merge commit subject (default: "Merge <Branch>")
    [string[]]$Checks = @('M8', 'B8', 'M12'),
    [switch]$Full,                                     # force a full LocalBuild
    [switch]$NoBuild,                                  # merge only (docs, scripts)
    [switch]$NoMergePlay,                              # build and check, but leave MergePlay alone
    [switch]$Local,                                    # run the checks on this PC, not on the second PC (Mark)
    [switch]$NoPlatformTests                           # skip the GitHub test suites (platform tests, hook fingerprint table)
)
$ErrorActionPreference = 'Continue'  # native git writes progress to stderr; failures are caught by exit codes
$R = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$A = Join-Path $R 'aurora-main'
$id = @('-c', 'user.email=30727884+BindiJr@users.noreply.github.com', '-c', 'user.name=BindiJr')
$trailer = "`n`nCo-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`n"
$start = Get-Date
function Fail([string]$why) { "RESULT: FAILED at $why ($([int]((Get-Date) - $start).TotalMinutes) min)"; exit 1 }
function GitOk { & git @args 2>&1; if ($LASTEXITCODE -ne 0) { Fail "git $($args -join ' ')" } }
function HasCommit([string]$repo, [string]$sha) { git -C $repo cat-file -e "$sha^{commit}" 2>$null; return ($LASTEXITCODE -eq 0) }
function WriteMsg([string]$text) { $f = Join-Path $env:TEMP "merge-branch-$PID.txt"; [IO.File]::WriteAllText($f, $text + $trailer, (New-Object Text.UTF8Encoding $false)); $f }

# One merge at a time machine-wide (the conductor and workers merging docs/test-only changes share the checkout).
$lock = New-Object System.Threading.Mutex($false, 'Global\MkwMergeBranch')
try { if (-not $lock.WaitOne([TimeSpan]::FromMinutes(30))) { Fail 'another merge has held the lock for 30 minutes' } }
catch [System.Threading.AbandonedMutexException] { }  # the last holder died; the lock is ours now
Push-Location $R
try {
    if ((git branch --show-current) -ne 'eight-player-split-screen') { Fail 'main checkout is not on eight-player-split-screen' }
    if (@(git status --porcelain --ignore-submodules=all --untracked-files=no).Count) { Fail 'main checkout has uncommitted changes' }
    $tip = git rev-parse --verify --quiet "$Branch^{commit}"; if (-not $tip) { Fail "unknown branch or commit $Branch" }
    if (-not $Message) { $Message = "Merge $Branch" }

    # 1. aurora first
    $want = ((git ls-tree $tip aurora-main) -split '\s+')[2]
    $have = git -C $A rev-parse HEAD
    if ($want -and $want -ne $have) {
        if (-not (HasCommit $A $want)) {
            $src = git worktree list --porcelain | Where-Object { $_ -like 'worktree *' } | ForEach-Object { $_.Substring(9) } |
                Where-Object { (Test-Path (Join-Path $_ 'aurora-main\.git')) -and (HasCommit (Join-Path $_ 'aurora-main') $want) } |
                Select-Object -First 1
            if (-not $src) { Fail "aurora commit $($want.Substring(0,7)) not found in any worktree" }
            git -C $A fetch (Join-Path $src 'aurora-main') $want 2>&1 | Out-Null
        }
        git -C $A merge-base --is-ancestor $want $have
        if ($LASTEXITCODE -ne 0) {
            git -C $A merge-base --is-ancestor $have $want
            if ($LASTEXITCODE -eq 0) { GitOk -C $A merge --ff-only $want | Out-Null; "aurora: fast-forward to $($want.Substring(0,7))" }
            else {
                $f = WriteMsg "$Message (aurora)"
                & git -C $A @id merge --no-ff $want -F $f 2>&1 | Select-Object -Last 1
                if ($LASTEXITCODE -ne 0) { Fail 'aurora merge (conflict: resolve in aurora-main, then rerun)' }
                "aurora: merged $($want.Substring(0,7))"
            }
        } else { "aurora: already has $($want.Substring(0,7))" }
    }

    # 2. main
    $f = WriteMsg $Message
    & git @id merge --no-ff $tip -F $f 2>&1 | Select-Object -Last 1
    if ($LASTEXITCODE -ne 0) {
        # The usual conflict is only the aurora-main pointer (both sides moved it; aurora is already merged
        # above). Settle that one on aurora's HEAD and commit; any other conflicted file still stops here.
        $unmerged = @(git diff --name-only --diff-filter=U)
        if ($unmerged.Count -eq 1 -and $unmerged[0] -eq 'aurora-main') {
            git update-index --cacheinfo "160000,$(git -C $A rev-parse HEAD),aurora-main"
            GitOk @id commit -q --no-edit | Out-Null
            "main: aurora-main pointer conflict settled on aurora's HEAD"
        } else { Fail 'main merge (conflict: resolve, commit, then rerun with -Branch HEAD to build and check)' }
    }
    $aur = git -C $A rev-parse HEAD
    if (((git ls-tree HEAD aurora-main) -split '\s+')[2] -ne $aur) {
        git add aurora-main; $f = WriteMsg "Point aurora-main at $($aur.Substring(0,7)) after $Branch"
        GitOk @id commit -q -F $f | Out-Null
    }
    $head = git rev-parse --short HEAD
    "main: $head"
    if ($NoBuild) { "RESULT: merged $Branch as $head (no build) in $([int]((Get-Date) - $start).TotalMinutes) min"; exit 0 }

    # 3. build, check, MergePlay
    if (-not $env:COMBINED_TOOLKIT -and (Test-Path 'D:\mariokart_8_player\mkw-merge-toolkit')) { $env:COMBINED_TOOLKIT = 'D:\mariokart_8_player\mkw-merge-toolkit' }
    $bArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $PSScriptRoot 'Build-Playtest.ps1'), '-Target', 'PlaytestCheck')
    if ($Full) { $bArgs += '-Full' }
    & powershell @bArgs 2>&1 | Select-Object -Last 2
    if ($LASTEXITCODE -ne 0) { Fail 'build' }
    # The playtest switches: Pre-Playtest-Check gives its games a clean environment and takes switches only from
    # -Switch or MKW_CHECK_SWITCHES (Remote-Check passes this one on to the second PC). Geometry reuse and the
    # display-list digest by generation are the game's defaults since P14 (Dec 12, 2026), draw replay since D1 (same
    # day), so the checks run the game as shipped: no playtest switches left.
    Remove-Item Env:MKW_CHECK_SWITCHES -ErrorAction SilentlyContinue
    $exeDir = Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\PlaytestCheck'
    $where = 'here'
    if (-not $Local) {
        # The second PC first (Remote-Check.ps1); this PC only if Mark can't be reached or never started the job.
        $out = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Remote-Check.ps1') -ExeDir $exeDir -Name MergeCheck -Only ($Checks -join ',') 2>&1
        $code = $LASTEXITCODE
        if ($out | Select-String '^(PASS|FAIL) ') { $where = 'on Mark' } else { "Mark unavailable, checking here"; $out = $null }
    }
    if (-not $out) {
        $out = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Pre-Playtest-Check.ps1') -ExeDir $exeDir -Only ($Checks -join ',') 2>&1
        $code = $LASTEXITCODE
    }
    $out | Select-String 'PASS|FAIL|passed' | ForEach-Object { $_.Line }
    if ($code -ne 0) { Fail "checks ($($Checks -join ','))" }
    if (-not $NoPlatformTests) {
        $pt = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Test-Platform.ps1') 2>&1
        $ptCode = $LASTEXITCODE
        $pt | Select-Object -Last 2 | ForEach-Object { "$_" }
        if ($ptCode -ne 0) { Fail 'platform tests (see Test-Platform output above)' }
        & dotnet build (Join-Path $R 'translator\Translator.sln') -c Release -v q 2>&1 | Out-Null
        $fp = & dotnet test (Join-Path $R 'translator\Translator.sln') -c Release --no-build --filter 'FullyQualifiedName~HookFingerprintTableTests' 2>&1
        if ($LASTEXITCODE -ne 0) { $fp | Select-String 'Error Message' -Context 0,1 | ForEach-Object { "$_" }; Fail 'hook fingerprint table (regenerate: doc 84)' }
        'hook fingerprint table: pass'
    }
    if (-not $NoMergePlay) {
        $mp = Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\MergePlay'
        while (Get-Process WiiCompiled -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$mp*" }) { Start-Sleep 15 }
        Copy-Item 'D:\mariokart_8_player\mkw-playtest-out\*' $mp -Recurse -Force
    }
    $mpNote = if ($NoMergePlay) { 'MergePlay unchanged' } else { 'MergePlay updated' }
    "RESULT: merged $Branch as $head, checks $($Checks -join ',') pass $where, $mpNote, in $([int]((Get-Date) - $start).TotalMinutes) min"
} finally { Pop-Location; $lock.ReleaseMutex() }
