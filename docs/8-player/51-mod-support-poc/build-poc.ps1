# Doc 51 PoC: patch one constant in StaticR.rel (2 laps instead of 3), re-translate and build into ModPocTest,
# then put the clean REL and project file back. Every step here is one line of the automation plan.
$ErrorActionPreference = 'Stop'
$P = "$env:LOCALAPPDATA\Programs\WiiCompiled"
$Ws = 'D:\mariokart_8_player\mod-support-ws'
$Out = "$P\ModPocTest"
$rel = "$Ws\Assets\StaticR.rel"
$yml = "$Ws\projects\mkwii-ntsc-u\recomp.yml"
$clean = '1168107f8fdef27a356df76036db55afe4fbf7752606dbac991726701133a617'
[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'BelowNormal'
while (@(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -in @('WiiCompiled', 'ninja', 'cmake') }).Count) { Start-Sleep 20 }
# 1. keep the clean inputs
if ((Get-FileHash $rel).Hash.ToLower() -ne $clean) { throw 'Assets\StaticR.rel is not the clean NTSC-U REL' }
Copy-Item $rel "$Ws\poc\StaticR.clean.rel" -Force
Copy-Item $yml "$Ws\poc\recomp.clean.yml" -Force
try {
    # 2. patch the image
    python "$Ws\poc\patch.py" "$Ws\poc\StaticR.clean.rel" $rel
    $patched = (Get-FileHash $rel).Hash.ToLower()
    # 3. a derived project: same file, the patched REL's digest
    (Get-Content $yml -Raw).Replace($clean, $patched) | Set-Content $yml -NoNewline -Encoding utf8
    # 4. the normal build against it
    "build starts $(Get-Date -Format HH:mm)"
    $start = Get-Date
    $ErrorActionPreference = 'Continue'  # the build's stderr lines are not failures; its exit code decides
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$Ws\LocalBuild.ps1" -Workspace $Ws -Toolkit "$P\Toolkit" -Profile base -OutputDirectory $Out -NoLto *> "$Ws\poc\localbuild-poc.log"
    $code = $LASTEXITCODE
    "LocalBuild exit $code after $([int]((Get-Date) - $start).TotalMinutes) min"
    # 5. show the change in the translated code
    Select-String -Path "$Ws\generated\build_shards\*\*.cpp" -Pattern 'func_8052EB5C\(CpuContext' -List | ForEach-Object {
        $lines = Get-Content $_.Path; $i = $_.LineNumber
        $lines[$i..($i + 14)] | Select-String 'r3 = [0-9]+;' | ForEach-Object { "translated GetLapCount: $($_.Line.Trim())" }
    }
    if ($code -eq 0 -and -not (Test-Path "$Out\UserData\Config.toml")) {
        $src = "$P\MergePlay\UserData"
        New-Item -ItemType Directory -Force "$Out\UserData" | Out-Null
        foreach ($f in 'Config.toml', 'controller_ports.dat', 'imgui.ini') { if (Test-Path "$src\$f") { Copy-Item "$src\$f" "$Out\UserData" -Force } }
        if (Test-Path "$src\NAND") { robocopy "$src\NAND" "$Out\UserData\NAND" /E /NFL /NDL /NJH /NJS /NP | Out-Null }
        Set-Content "$Out\portable.txt" 'portable copy of the MergePlay setup, mod PoC (2 laps) build' -Encoding utf8
    }
} finally {
    # 6. back to the clean inputs
    Copy-Item "$Ws\poc\StaticR.clean.rel" $rel -Force
    Copy-Item "$Ws\poc\recomp.clean.yml" $yml -Force
    "restored clean REL: $((Get-FileHash $rel).Hash.ToLower() -eq $clean)"
}
