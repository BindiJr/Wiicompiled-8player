# Functions for Bench-Guard.ps1 and Bench-Race.ps1 (see Bench-Guard.ps1).

# Programs that take part in showing the game, or are the idle loop: not counted as competition.
$script:BenchGuardIgnoredNames = @('Idle', 'dwm', 'audiodg')
$script:BenchGuardBuildNames = @('ninja', 'cmake', 'lld', 'ld.lld', 'x86_64-w64-mingw32-clang++')

function New-BenchGuard {
    param([int[]]$IgnorePid = @(), [double]$OtherCpuLimit = 50, [double]$SingleCpuLimit = 25, [double]$MinPerformance = 95)
    $perf = $null
    try {
        $perf = New-Object System.Diagnostics.PerformanceCounter('Processor Information', '% Processor Performance', '_Total')
        [void]$perf.NextValue()
    } catch { $perf = $null }
    $g = [pscustomobject]@{
        IgnorePid      = [System.Collections.Generic.HashSet[int]]::new()
        Last           = @{}            # pid -> total CPU seconds at the previous step
        Names          = @{}            # pid -> process name
        CpuByName      = @{}            # name -> CPU seconds used during the watch
        Builds         = @{}            # "name:pid" of builds and other games seen
        LockSeen       = $false
        PerfSamples    = [System.Collections.Generic.List[double]]::new()
        PerfCounter    = $perf
        Started        = Get-Date
        LastStep       = Get-Date
        Steps          = 0
        OtherCpuLimit  = $OtherCpuLimit
        SingleCpuLimit = $SingleCpuLimit
        MinPerformance = $MinPerformance
    }
    [void]$g.IgnorePid.Add($PID)
    foreach ($p in $IgnorePid) { [void]$g.IgnorePid.Add($p) }
    foreach ($p in Get-Process -ErrorAction SilentlyContinue) { $g.Last[$p.Id] = $p.CPU; $g.Names[$p.Id] = $p.ProcessName }
    $g
}

function Add-BenchGuardIgnore($g, [int]$ProcessId) { [void]$g.IgnorePid.Add($ProcessId) }

function Step-BenchGuard($g) {
    $now = Get-Date
    $seen = @{}
    foreach ($p in Get-Process -ErrorAction SilentlyContinue) {
        $seen[$p.Id] = $true
        $cpu = $p.CPU
        $name = $p.ProcessName
        if ($null -ne $cpu -and -not $g.IgnorePid.Contains($p.Id) -and $script:BenchGuardIgnoredNames -notcontains $name) {
            # A process that started since the last step counts from zero.
            $prev = if ($g.Last.ContainsKey($p.Id) -and $g.Names[$p.Id] -eq $name) { $g.Last[$p.Id] } else { 0 }
            $d = $cpu - $prev
            if ($d -gt 0) { $g.CpuByName[$name] = $(if ($g.CpuByName.ContainsKey($name)) { $g.CpuByName[$name] } else { 0 }) + $d }
            if ($script:BenchGuardBuildNames -contains $name -or $name -like 'clang*' -or $name -eq 'WiiCompiled') {
                $g.Builds["${name}:$($p.Id)"] = $true
            }
        }
        $g.Last[$p.Id] = $cpu
        $g.Names[$p.Id] = $name
    }
    foreach ($id in @($g.Last.Keys)) { if (-not $seen.ContainsKey($id)) { $g.Last.Remove($id); $g.Names.Remove($id) } }
    if (Test-Path -LiteralPath (Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\BuildWorkspace\BUILD_LOCK.txt')) { $g.LockSeen = $true }
    if ($g.PerfCounter) { try { $g.PerfSamples.Add([double]$g.PerfCounter.NextValue()) } catch { } }
    $g.LastStep = $now
    $g.Steps++
}

function Get-BenchGuardVerdict($g) {
    $secs = [math]::Max(0.001, ($g.LastStep - $g.Started).TotalSeconds)
    $byName = $g.CpuByName.GetEnumerator() | ForEach-Object {
        [pscustomobject]@{ Name = $_.Key; Pct = [math]::Round(100 * $_.Value / $secs, 1) }
    } | Sort-Object Pct -Descending
    $other = [math]::Round((($byName | Measure-Object -Property Pct -Sum).Sum), 1)
    $perfMedian = $null; $perfMin = $null
    if ($g.PerfSamples.Count -gt 0) {
        $sorted = @($g.PerfSamples | Sort-Object)
        $perfMedian = [math]::Round($sorted[[int][math]::Floor(($sorted.Count - 1) / 2)], 0)
        $perfMin = [math]::Round($sorted[0], 0)
    }
    $reasons = @()
    if ($other -gt $g.OtherCpuLimit) { $reasons += "other programs used $other% of a CPU (limit $($g.OtherCpuLimit))" }
    $heavy = @($byName | Where-Object { $_.Pct -gt $g.SingleCpuLimit })
    if ($heavy.Count) { $reasons += 'busy: ' + (($heavy | ForEach-Object { "$($_.Name) $($_.Pct)%" }) -join ', ') }
    if ($g.Builds.Count) {
        $reasons += 'builds or other games: ' + (($g.Builds.Keys | ForEach-Object { ($_ -split ':')[0] } | Group-Object |
                ForEach-Object { "$($_.Name) x$($_.Count)" }) -join ', ')
    }
    if ($g.LockSeen) { $reasons += 'BUILD_LOCK.txt present' }
    if ($null -ne $perfMedian -and $perfMedian -lt $g.MinPerformance) { $reasons += "CPU slowed to $perfMedian% of base clock (median)" }
    [pscustomobject]@{
        Disturbed  = ($reasons.Count -gt 0)
        Reasons    = $reasons -join '; '
        Seconds    = [math]::Round($secs, 0)
        OtherCpu   = $other
        Top        = (($byName | Select-Object -First 5 | Where-Object { $_.Pct -ge 0.5 } | ForEach-Object { "$($_.Name) $($_.Pct)%" }) -join ', ')
        PerfMedian = $perfMedian
        PerfMin    = $perfMin
    }
}

function Format-BenchGuardVerdict($v) {
    $state = if ($v.Disturbed) { "DISTURBED: $($v.Reasons)" } else { 'QUIET' }
    $perf = if ($null -ne $v.PerfMedian) { "CPU speed $($v.PerfMedian)% of base (min $($v.PerfMin))" } else { 'CPU speed unknown' }
    $top = if ($v.Top) { $v.Top } else { 'nothing' }
    "$state | $($v.Seconds) s, other programs $($v.OtherCpu)% of a CPU (top: $top) | $perf"
}

Export-ModuleMember -Function New-BenchGuard, Add-BenchGuardIgnore, Step-BenchGuard, Get-BenchGuardVerdict, Format-BenchGuardVerdict

