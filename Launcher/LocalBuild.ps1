[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$Workspace,
    [Parameter(Mandatory)] [string]$Toolkit,
    # 'both' translates once (retro-aware) and compiles the two products from one build
    # graph, which shares every profile-neutral shard object between them. Building the
    # legs separately recompiles all of mkw_base_shared in the second leg, because the
    # retro-aware shard emission changes the content identity of every base_common shard.
    [Parameter(Mandatory)] [ValidateSet('base', 'retro-rewind', 'both')] [string]$Profile,
    [Parameter(Mandatory)] [string]$OutputDirectory,
    [string]$BaseOutputDirectory,
    [string]$RetroRewindPackageDirectory,
    [string]$RetroWfcOfflineDirectory,
    [ValidateSet('offline', 'downloaded')] [string]$RetroWfcPayloadOrigin = 'offline',
    [switch]$SkipRetroWfcPayload,
    # The caller's recomputed cache-reuse identities (see ToolkitFingerprint.ComputeComponents).
    # They are compared against the provenance recorded beside the caches themselves; a missing or
    # mismatched identity degrades that cache to a clean rebuild, never the other way around.
    [string]$TranslationFingerprint = '',
    [string]$NativeToolchainFingerprint = '',
    # 'project=identity;...': the translation identity narrowed to the files each translation
    # project reads. The entry of the project selected for the extracted disc replaces
    # -TranslationFingerprint; without one, -TranslationFingerprint applies unchanged.
    [string]$TranslationFingerprintsByRelease = '',
    # The compile identity the caller proved for exactly this toolkit (hashed in full, or verified
    # while installing it). Only with it may a recorded or release-proved precompiled-package gate
    # verdict stand in for re-running the gate; a development workspace always runs it.
    [string]$VerifiedCompileIdentity = '',
    [string]$AcceptedNativePrebuiltProvenanceSha256 = '',
    # Discards every cache first. Used when a product was reported broken/blocked, so a possibly
    # corrupted translation or build directory can never contribute to the repaired product.
    [switch]$ForceCleanBuild,
    [int]$Parallel = 0,
    [ValidateSet('v2', 'v3')] [string]$X86CpuProfile = 'v3',
    # Build without the profile-guided optimisation profile in runtime\pgo (see the configure step).
    [switch]$NoPgo,
    # Build without thin LTO (on by default since Dec 3, 2026; see the configure step).
    [switch]$NoLto,
    # Build mode (doc 40, T4). -Release (also what no switch means, so the installer, Build-Pgo and
    # Train-Pgo are unchanged): PGO + thin LTO, for anything shipped or timed. -Dev: PGO, no LTO, so a
    # one-line change relinks in seconds instead of the ~72 s ThinLTO link; for workers' test builds.
    [switch]$Dev,
    [switch]$Release,
    # Compiler cache (ccache) between builds; see the compiler-cache step. Used when ccache.exe is
    # found (this path, $env:MKW_COMPILER_CACHE, <Toolkit>\ccache, %LOCALAPPDATA%\Programs\WiiCompiled\ccache);
    # -NoCompilerCache turns it off.
    [string]$CompilerCache = '',
    [switch]$NoCompilerCache,
    # The translator (doc 40, U1). A development workspace carries the checkout's translator\ source (the
    # callers mirror it in beside runtime\), and the build publishes Translator.Cli.exe from it, cached under
    # a hash of that source in <Workspace>\translator-build, so translator changes reach the build. A staged
    # install workspace has no translator\ source and keeps the toolkit's bundled one. -Translator names an
    # exe to use instead of either; -TranslatorSource a translator\ folder elsewhere.
    [string]$Translator = '',
    [string]$TranslatorSource = '',
    # Extra options for the translate commands (translate-recursive and translate-mod), e.g.
    # --no-indirect-call-cache to build a comparison variant. The step provenance records them.
    [string[]]$TranslatorOptions = @()
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# Canonical configure flags (plus Assert-File / Invoke-Checked / Get-MkwFileSha256),
# shared with launcher/Prepare-NativePrebuilt.ps1 so the precompiled aurora/third-party
# archives and the objects compiled here can never be produced with different settings.
# See NativeBuildFlags.ps1; Build-Installer.ps1 stages it beside this script.
. (Join-Path $PSScriptRoot 'NativeBuildFlags.ps1')

function Write-MkwBuildStep([string]$StepId, [string]$Message) {
    <#
    Announces a build step. The identifier is the contract (BuildStepIds in
    WiiCompiled.Setup/InstallProgress.cs); the trailing sentence is only for the log.
    #>
    Write-Host "MKWCBUILD:STEP:${StepId} $Message"
}

function Reset-LocalDirectory([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path)
    $root = [IO.Path]::GetFullPath($Workspace).TrimEnd('\') + '\'
    $installRoot = [IO.Path]::GetFullPath((Split-Path -Parent $realWorkspace)).TrimEnd('\') + '\'
    # The caller-supplied output destinations are legitimate reset targets by
    # definition, wherever the caller placed them: a fresh install's operation
    # scratch lives beside the installation directory rather than inside it.
    $allowedDestinations = @($OutputDirectory, $BaseOutputDirectory) |
        Where-Object { -not [string]::IsNullOrWhiteSpace($_) } |
        ForEach-Object { [IO.Path]::GetFullPath($_).TrimEnd('\') }
    $isAllowedDestination = $allowedDestinations |
        Where-Object { $full.TrimEnd('\').Equals($_, [StringComparison]::OrdinalIgnoreCase) }
    if (-not $isAllowedDestination -and
        -not $full.StartsWith($root, [StringComparison]::OrdinalIgnoreCase) -and
        -not $full.StartsWith($installRoot, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to reset a directory outside the local build workspace: $full"
    }
    if (Test-Path -LiteralPath $full) { Remove-Item -LiteralPath $full -Recurse -Force }
    [IO.Directory]::CreateDirectory($full) | Out-Null
}

$Workspace = [IO.Path]::GetFullPath($Workspace)
$Toolkit = [IO.Path]::GetFullPath($Toolkit)
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
if ($Dev -and $Release) { throw 'Pass -Dev or -Release, not both.' }
if ($Release -and $NoLto) { throw '-Release builds keep thin LTO; leave out -NoLto (or use -Dev).' }
$buildMode = if ($Dev) { 'dev' } else { 'release' }
if ($Dev) { $NoLto = [switch]$true }
if (-not [string]::IsNullOrWhiteSpace($BaseOutputDirectory)) {
    $BaseOutputDirectory = [IO.Path]::GetFullPath($BaseOutputDirectory)
}
if (-not [string]::IsNullOrWhiteSpace($RetroRewindPackageDirectory)) {
    $RetroRewindPackageDirectory = [IO.Path]::GetFullPath($RetroRewindPackageDirectory)
}
if (-not [string]::IsNullOrWhiteSpace($RetroWfcOfflineDirectory)) {
    $RetroWfcOfflineDirectory = [IO.Path]::GetFullPath($RetroWfcOfflineDirectory)
}
$hasOfflineRetroWfc = -not [string]::IsNullOrWhiteSpace($RetroWfcOfflineDirectory)
$buildsRetro = $Profile -in @('retro-rewind', 'both')
if (-not $buildsRetro -and ($hasOfflineRetroWfc -or $SkipRetroWfcPayload)) {
    throw 'Retro-WFC payload options are valid only for a Retro Rewind build.'
}
if ($buildsRetro -and ($hasOfflineRetroWfc -eq [bool]$SkipRetroWfcPayload)) {
    throw 'Choose exactly one Retro-WFC mode: -RetroWfcOfflineDirectory or -SkipRetroWfcPayload.'
}
if (-not $buildsRetro -and -not [string]::IsNullOrWhiteSpace($RetroRewindPackageDirectory)) {
    throw '-RetroRewindPackageDirectory is valid only for a Retro Rewind build.'
}
if ($Profile -eq 'both' -and [string]::IsNullOrWhiteSpace($BaseOutputDirectory)) {
    throw "-BaseOutputDirectory is required with -Profile both; -OutputDirectory receives the Retro Rewind product."
}
if ($Profile -ne 'both' -and -not [string]::IsNullOrWhiteSpace($BaseOutputDirectory)) {
    throw '-BaseOutputDirectory is valid only with -Profile both.'
}
$realWorkspace = $Workspace.TrimEnd('\')
$Workspace = Get-MkwBuildSafePath $realWorkspace 'workspace' 'runtime\CMakeLists.txt'
# A selected package inside the install may also name the same Code.pul through the real path.
# Give it the workspace spelling before comparing it with the staged copy.
if (-not [string]::IsNullOrWhiteSpace($RetroRewindPackageDirectory) -and
    $RetroRewindPackageDirectory.StartsWith($realWorkspace + '\', [StringComparison]::OrdinalIgnoreCase)) {
    $RetroRewindPackageDirectory = $Workspace + $RetroRewindPackageDirectory.Substring($realWorkspace.Length)
}
# Which translator: an explicit -Translator, else one published from translator\ source (the workspace's own,
# or -TranslatorSource), else the toolkit's bundled one. The translate steps' provenance records the binary,
# so a different translator re-runs translation by itself.
function Get-MkwTranslatorSourceSha256([string[]]$Roots) {
    <#
    One hash over every source file the CLI is built from (root name, relative path and bytes), tests and
    outputs left out: translator\ and the one project outside it the CLI references
    (Launcher\WiiCompiled.Setup.Common, which a workspace carries at the same relative place).
    #>
    $sha = [Security.Cryptography.SHA256]::Create()
    $buffer = New-Object IO.MemoryStream
    try {
    foreach ($Root in $Roots) {
    if (-not (Test-Path -LiteralPath $Root)) { continue }
    $label = [Text.Encoding]::UTF8.GetBytes("root $(Split-Path -Leaf $Root)`n")
    $buffer.Write($label, 0, $label.Length)
    $files = Get-ChildItem -LiteralPath $Root -Recurse -File |
        Where-Object {
            $rel = $_.FullName.Substring($Root.Length).TrimStart('\')
            $rel -notmatch '(^|\\)(bin|obj|tests|TestResults)(\\|$)' -and
            $_.Extension -in @('.cs', '.csproj', '.sln', '.props', '.targets', '.json', '.resx', '.editorconfig')
        } | Sort-Object { $_.FullName.Substring($Root.Length).ToLowerInvariant() }
        foreach ($f in $files) {
            $rel = [Text.Encoding]::UTF8.GetBytes($f.FullName.Substring($Root.Length).TrimStart('\').ToLowerInvariant().Replace('\', '/') + "`n")
            $buffer.Write($rel, 0, $rel.Length)
            $bytes = [IO.File]::ReadAllBytes($f.FullName)
            $len = [Text.Encoding]::UTF8.GetBytes("$($bytes.Length)`n")
            $buffer.Write($len, 0, $len.Length)
            $buffer.Write($bytes, 0, $bytes.Length)
        }
    }
        return ([BitConverter]::ToString($sha.ComputeHash($buffer.ToArray())) -replace '-', '').ToLowerInvariant()
    } finally { $sha.Dispose() }
}
if ([string]::IsNullOrWhiteSpace($TranslatorSource)) {
    $candidate = Join-Path $Workspace 'translator'
    if (Test-Path -LiteralPath (Join-Path $candidate 'src\Translator.Cli\Translator.Cli.csproj') -PathType Leaf) {
        $TranslatorSource = $candidate
    }
}
if (-not [string]::IsNullOrWhiteSpace($Translator)) {
    $translator = [IO.Path]::GetFullPath($Translator)
    $translatorOrigin = 'override (-Translator)'
} elseif (-not [string]::IsNullOrWhiteSpace($TranslatorSource)) {
    $TranslatorSource = [IO.Path]::GetFullPath($TranslatorSource).TrimEnd('\')
    $setupCommon = Join-Path (Split-Path -Parent $TranslatorSource) 'Launcher\WiiCompiled.Setup.Common'
    if (-not (Test-Path -LiteralPath (Join-Path $setupCommon 'WiiCompiled.Setup.Common.csproj') -PathType Leaf)) {
        throw "The translator CLI references $setupCommon, which is missing: mirror Launcher\WiiCompiled.Setup.Common beside translator\."
    }
    $translatorSourceSha = Get-MkwTranslatorSourceSha256 @($TranslatorSource, $setupCommon)
    $translatorBuild = Join-Path $Workspace ('translator-build\' + $translatorSourceSha.Substring(0, 16))
    $translator = Join-Path $translatorBuild 'Translator.Cli.exe'
    if (Test-Path -LiteralPath $translator -PathType Leaf) {
        $translatorOrigin = "source $TranslatorSource (hash $translatorSourceSha, cached build)"
    } else {
        $dotnet = Get-Command dotnet -ErrorAction SilentlyContinue
        if ($null -eq $dotnet) { throw "Building the translator from $TranslatorSource needs the .NET SDK (dotnet) on PATH; pass -Translator to use a prebuilt one." }
        # Not a MKWCBUILD:STEP: the installer's step list is a contract, and install workspaces never get here.
        Write-Host "MKWCBUILD: Building the translator from source ($TranslatorSource)"
        $staging = "$translatorBuild.partial"
        if (Test-Path -LiteralPath $staging) { Remove-Item -LiteralPath $staging -Recurse -Force }
        & $dotnet.Source publish (Join-Path $TranslatorSource 'src\Translator.Cli\Translator.Cli.csproj') -c Release -r win-x64 `
            --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true `
            -p:PublishReadyToRun=true -p:DebugType=None -o $staging --nologo -v quiet
        if ($LASTEXITCODE -ne 0) { throw "Building the translator from $TranslatorSource failed (dotnet publish exit $LASTEXITCODE)." }
        if (-not (Test-Path -LiteralPath (Join-Path $staging 'Translator.Cli.exe') -PathType Leaf)) { throw "dotnet publish left no Translator.Cli.exe in $staging." }
        # Older builds of other sources stay until the next clean; only the hash's own folder is replaced.
        if (Test-Path -LiteralPath $translatorBuild) { Remove-Item -LiteralPath $translatorBuild -Recurse -Force }
        Move-Item -LiteralPath $staging -Destination $translatorBuild
        $translatorOrigin = "source $TranslatorSource (hash $translatorSourceSha, built now)"
    }
} else {
    $translator = Join-Path $Toolkit 'Translator\Translator.Cli.exe'
    $translatorOrigin = 'toolkit (bundled)'
}
# A translator step takes 3-19 s on 16 threads; past this it has hung, and failing lets the clean retry run.
$translatorTimeoutSeconds = 1800
$toolchain = Get-MkwBuildSafePath $Toolkit 'toolchain' 'CMake\bin\cmake.exe'
$cmake = Join-Path $toolchain 'CMake\bin\cmake.exe'
$ninja = Join-Path $toolchain 'Ninja\ninja.exe'
$toolchainBin = Join-Path $toolchain 'llvm-mingw\bin'
$cc = Join-Path $toolchainBin 'x86_64-w64-mingw32-clang.exe'
$cxx = Join-Path $toolchainBin 'x86_64-w64-mingw32-clang++.exe'
$windres = Join-Path $toolchainBin 'x86_64-w64-mingw32-windres.exe'
$assets = Join-Path $Workspace 'Assets'
$generated = Join-Path $Workspace 'generated'
$functions = Join-Path $generated 'functions'
$baseMetadata = Join-Path $generated 'base_translation_output.json'
$baseManifestDir = Join-Path $Workspace 'build\base'
$baseManifest = Join-Path $baseManifestDir 'mkwii_base_manifest.json'
$shards = Join-Path $generated 'build_shards'
$build = Join-Path $Workspace 'native-build'
$retroRoot = if ([string]::IsNullOrWhiteSpace($RetroRewindPackageDirectory)) {
    Join-Path $Workspace 'PulsarPacks\completed\RetroRewind\RetroRewind6'
} else {
    $RetroRewindPackageDirectory
}

foreach ($required in @(
    @($translator, 'Bundled translator'), @($cmake, 'Bundled CMake'), @($ninja, 'Bundled Ninja'),
    @($cc, 'Bundled C compiler'), @($cxx, 'Bundled C++ compiler'), @($windres, 'Bundled resource compiler'),
    @((Join-Path $assets 'main.dol'), 'Extracted main.dol'), @((Join-Path $assets 'StaticR.rel'), 'Extracted StaticR.rel')
)) { Assert-File $required[0] $required[1] }
Write-Host ("MKWCBUILD: translator {0}: {1} (exe sha256 {2})" -f $translatorOrigin, $translator, (Get-MkwFileSha256 $translator))
if ($TranslatorOptions.Count -gt 0) { Write-Host "MKWCBUILD: translator options: $($TranslatorOptions -join ' ')" }

# Everything Mario-Kart-specific this script needs is read from the project file rather than
# restated here: the translation entry point below, and (through the retro-rewind profile the
# translator loads itself) the module guest/link bases the mod translation uses. The project is
# the one pinned to the extracted main.dol, which decides the region.
$selectedProject = Resolve-MkwProjectForAssets $Workspace $assets
$project = $selectedProject.Path
$pins = $selectedProject.Pins
$retroWfcPayloadFile = "binary\payload.$(($pins.RetroWfcPayloadUri -split 'g=')[-1]).bin"
# The caller derives one translation identity per translation project; the one for the project
# this disc selects decides base-translation reuse. A malformed list simply falls back.
$projectName = Split-Path -Leaf (Split-Path -Parent $project)
foreach ($pair in @($TranslationFingerprintsByRelease -split ';')) {
    if ($pair -cmatch '^([A-Za-z0-9._-]+)=([0-9a-f]{64})$' -and $Matches[1] -ceq $projectName) {
        $TranslationFingerprint = $Matches[2]
        break
    }
}

# Three independent knobs: $translatorThreads (the translator's own worker threads; peak memory is
# one heap that barely moves with thread count, so clamping it only slows translation), $translatedJobs
# (the real RAM guard, capping concurrent clang compiles of memory-hungry translated TUs via the Ninja
# MKW_TRANSLATED_COMPILE_JOBS pool), and $globalJobs (Ninja's overall parallelism for everything else).
# An explicit -Parallel pins all three.
$memoryGiB = [math]::Max(1, [math]::Floor((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB))
if ($Parallel -gt 0) {
    $translatorThreads = $Parallel
    $translatedJobs = $Parallel
    $globalJobs = $Parallel
} else {
    $translatorThreads = [math]::Max(1, [math]::Min([Environment]::ProcessorCount, 16))
    # A translated TU peaks around 0.26 GB in clang; 0.5 GiB each after a 2 GiB reserve.
    $translatedJobs = [math]::Max(1, [math]::Min([Environment]::ProcessorCount,
        [math]::Floor(($memoryGiB - 2) / 0.5)))
    $globalJobs = [math]::Max($translatedJobs, [Environment]::ProcessorCount)
}

# Compiler cache. A development LocalBuild passes no toolchain fingerprint, so it clears native-build
# and recompiles every object, even after a one-line change; ccache returns the unchanged objects
# from its store instead. Keys are ccache's own (preprocessed source or direct-mode include hashes,
# the full command line, the compiler named below), so a hit is only an identical compile:
# - the command line carries this workspace's absolute paths (no base_dir), so workspaces never
#   share entries and a precompiled header from one workspace can never reach another;
# - the PGO profile is hashed by content (ccache knows -fprofile-instr-use), and it is named by
#   its own hash besides, so a new profile misses everywhere, exactly as a plain rebuild would;
# - compiler_check names clang-22.exe by its SHA-256: the llvm-mingw driver wrappers stay
#   byte-identical across toolchain releases, so their size and mtime would not tell clangs apart.
# Shipped builds keep PGO + LTO: the cache only skips compiles whose output would be the same bytes.
$compilerCacheExe = ''
$compilerCacheEnv = [ordered]@{}
$oldCompilerCacheEnv = @{}
if ($NoCompilerCache) {
    Write-Host 'MKWCBUILD: Compiler cache off (-NoCompilerCache)'
} else {
    $candidates = @($CompilerCache, $env:MKW_COMPILER_CACHE, (Join-Path $Toolkit 'ccache\ccache.exe'))
    if (-not [string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
        $candidates += Join-Path $env:LOCALAPPDATA 'Programs\WiiCompiled\ccache\ccache.exe'
    }
    foreach ($candidate in $candidates) {
        if (-not [string]::IsNullOrWhiteSpace($candidate) -and (Test-Path -LiteralPath $candidate -PathType Leaf)) {
            $compilerCacheExe = [IO.Path]::GetFullPath($candidate)
            break
        }
    }
    if (-not [string]::IsNullOrWhiteSpace($CompilerCache) -and -not $compilerCacheExe) {
        throw "The compiler cache named by -CompilerCache is missing: $CompilerCache"
    }
    if ($compilerCacheExe) {
        $compilerCacheDir = if ([string]::IsNullOrWhiteSpace($env:CCACHE_DIR)) {
            Join-Path (Split-Path -Parent $compilerCacheExe) 'cache'
        } else { $env:CCACHE_DIR }
        $compilerCacheEnv['CCACHE_DIR'] = $compilerCacheDir
        $compilerCacheClangSha = Get-MkwFileSha256 (Join-Path $toolchainBin 'clang-22.exe')
        $compilerCacheEnv['CCACHE_COMPILERCHECK'] = "string:clang-22 sha256:$compilerCacheClangSha"
        # Needed for precompiled headers (ccache manual, "Precompiled headers"), which are built with
        # -fno-pch-timestamp. The mtime/ctime entries keep direct mode on for
        # headers written moments before the compile, which the translator does for every shard.
        # (CMake 4.3 does not add -fno-pch-timestamp itself; the configure step below does.)
        $compilerCacheEnv['CCACHE_SLOPPINESS'] = 'pch_defines,time_macros,include_file_mtime,include_file_ctime'
        # One base+retro build is ~3 GB of LTO bitcode; room for a few workspaces before eviction.
        $compilerCacheEnv['CCACHE_MAXSIZE'] = '40G'
        $compilerCacheEnv['CCACHE_NOHASHDIR'] = $null
        $compilerCacheEnv['CCACHE_BASEDIR'] = $null
        Write-Host "MKWCBUILD: Compiler cache on ($compilerCacheExe, store $compilerCacheDir; -NoCompilerCache turns it off)"
    } else {
        Write-Host 'MKWCBUILD: No compiler cache (ccache) installed; compiling every object'
    }
}

$oldPath = $env:PATH
$oldDotnet = $env:DOTNET_ROOT
try {
    foreach ($name in $compilerCacheEnv.Keys) {
        $oldCompilerCacheEnv[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
        [Environment]::SetEnvironmentVariable($name, $compilerCacheEnv[$name], 'Process')
    }
    $env:PATH = Get-MkwToolchainPath $toolchain
    Remove-Item Env:DOTNET_ROOT -ErrorAction SilentlyContinue
    Push-Location $Workspace
    try {
        # This script is the single owner of every cache-reuse decision: it is what would misbuild.
        # The caller only supplies the identities to compare recorded provenance against.
        $translationProvenance = Join-Path $generated 'translation-provenance.json'
        $toolchainProvenance = Join-Path $build 'toolchain-provenance.json'
        # Per-step records the translator itself writes and checks (--provenance-file): a step is
        # skipped only when every input, scanned directory, probed path, output and the translator
        # binary still match. Kept under generated/, so a forced clean build discards them too.
        $stepProvenance = Join-Path $generated 'step-provenance'

        function Get-RecordedFingerprint([string]$Path, [string]$Property) {
            if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return '' }
            try {
                $record = Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json
                $value = $record.PSObject.Properties[$Property]
                if ($null -eq $value -or [string]::IsNullOrWhiteSpace($value.Value)) { return '' }
                return [string]$value.Value
            } catch { return '' }
        }

        if ($ForceCleanBuild) {
            Write-Host 'MKWCBUILD: A clean build was requested; discarding every translation and build cache'
            Reset-LocalDirectory $generated
            if (Test-Path -LiteralPath $baseManifestDir) { Remove-Item -LiteralPath $baseManifestDir -Recurse -Force }
            if (Test-Path -LiteralPath $build) { Remove-Item -LiteralPath $build -Recurse -Force }
        }

        # Reused only when its exact inputs match, its artifacts survived, and (for a modded build) it
        # already knows this Code.pul. Otherwise it retranslates incrementally: content-addressed
        # outputs plus --prune-stale mean Ninja only recompiles shards whose bytes actually moved.
        $reuseBase = $false
        if (-not $ForceCleanBuild -and -not [string]::IsNullOrWhiteSpace($TranslationFingerprint) -and
            (Get-RecordedFingerprint $translationProvenance 'TranslationFingerprint') -eq $TranslationFingerprint -and
            (Get-RecordedFingerprint $translationProvenance 'DolSha256') -eq $pins.DolSha256) {
            $artifacts = @($baseMetadata, $baseManifest, (Join-Path $generated 'base_translation_sources.bin'),
                (Join-Path $generated 'base_translation_mod_awareness.json'))
            $reuseBase = -not ($artifacts | Where-Object { -not (Test-Path -LiteralPath $_ -PathType Leaf) })
        }
        if ($buildsRetro) {
            # The translator discovers mods through the project file's workspace-relative profile
            # paths, and both the base and the mod leg block leaf inlining at every address those
            # profiles patch. A staged install workspace ships without any mod payload, so the
            # selected Retro Rewind Code.pul must sit at the profile's mod_root before either leg
            # runs - and it must be this build's pul, not the one a previous build left behind.
            $awarenessBinaries = Join-Path $Workspace 'PulsarPacks\completed\RetroRewind\RetroRewind6\Binaries'
            $sourcePul = Join-Path $retroRoot 'Binaries\Code.pul'
            Assert-File $sourcePul 'Retro Rewind Code.pul'
            [IO.Directory]::CreateDirectory($awarenessBinaries) | Out-Null
            $stagedPul = Join-Path $awarenessBinaries 'Code.pul'
            if (-not $stagedPul.Equals($sourcePul, [StringComparison]::OrdinalIgnoreCase)) {
                Copy-Item -LiteralPath $sourcePul -Destination $stagedPul -Force
            }
        }

        if ($reuseBase -and $buildsRetro) {
            # The base translation bakes leaf-inlining and residency decisions around the mod patch
            # sets it knew about when it ran, and it records that knowledge as a modPatchAwareness
            # stamp. A base tree that never saw this Code.pul would silently bake vanilla code into
            # the modded product, so it may only be reused once that has been ruled out.
            $retroCodePul = Join-Path $retroRoot 'Binaries\Code.pul'
            Assert-File $retroCodePul 'Retro Rewind Code.pul'
            $pulSha = Get-MkwFileSha256 $retroCodePul
            # The metadata file is tens of megabytes of machine-written JSON; a raw substring probe
            # for the uniquely named stamp field avoids a multi-minute ConvertFrom-Json parse.
            $rawMetadata = [IO.File]::ReadAllText($baseMetadata)
            if (-not $rawMetadata.Contains('"codePulSha256":"' + $pulSha + '"')) {
                # A different Code.pul is not automatically a different base translation: the base
                # reads a pul for one thing, the addresses it patches, so a pul that patches the
                # same translated functions produces the same base tree. Only the translator can
                # decide that - it takes parsing the Kamek patch set against the recorded translated
                # function ranges - and it fails closed, so anything but exit 0 retranslates.
                $modAware = $true
                try {
                    Invoke-Checked $translator @(
                        'check-base-mod-awareness', '--project', $project, '--profile', 'retro-rewind',
                        '--translation-output-metadata', $baseMetadata, '--code-pul', $retroCodePul
                    ) 'Checking whether the base translation covers the new Code.pul' `
                        -TimeoutSeconds $translatorTimeoutSeconds
                } catch {
                    Write-Host "MKWCBUILD: $($_.Exception.Message)"
                    $modAware = $false
                }
                if (-not $modAware) {
                    Write-MkwBuildStep 'retranslate-base' 'The base translation is stale; retranslating the base game for the new Code.pul'
                    $reuseBase = $false
                }
            }
        }

        # A fresh base-only translation writes the build shards in the same process, from the
        # sources it just emitted. Reused bases and Retro Rewind builds (whose shards also need
        # translate-mod's output) keep the separate emit-build-shards step below.
        $fuseBuildShards = (-not $reuseBase) -and (-not $buildsRetro)

        if ($reuseBase) {
            Write-MkwBuildStep 'reuse-base-translation' 'Reusing the completed base translation'
        } else {
            # A failed translation must never leave provenance claiming the old outputs are current.
            if (Test-Path -LiteralPath $translationProvenance) { Remove-Item -LiteralPath $translationProvenance -Force }
            $shardProvenance = Join-Path $stepProvenance 'emit-build-shards.json'
            if (Test-Path -LiteralPath $shardProvenance) { Remove-Item -LiteralPath $shardProvenance -Force }
            [IO.Directory]::CreateDirectory($generated) | Out-Null
            [IO.Directory]::CreateDirectory($baseManifestDir) | Out-Null

            # No --clean-outdir: shard names are content-addressed and unchanged files keep their
            # bytes and mtimes, which is exactly what lets Ninja skip them. --prune-stale (active
            # only without --clean-outdir) removes everything the new translation no longer emits.
            $translateArguments = @(
                'translate-recursive', $pins.EntryPoint, '--project', $project,
                '--outdir', $functions, '--output-metadata', $baseMetadata,
                '--production-source-bundle', (Join-Path $generated 'base_translation_sources.bin'),
                '--no-function-files', '--prune-stale', '--threads', $translatorThreads
            ) + $TranslatorOptions
            if ($fuseBuildShards) {
                $translateArguments += @('--emit-build-shards', $shards,
                    '--native-source-dir', (Join-Path $Workspace 'runtime\src'))
            }
            Invoke-Checked $translator $translateArguments 'Translating the user-owned base game' -StepId 'translate-base' `
                -TimeoutSeconds $translatorTimeoutSeconds

            Invoke-Checked $translator @(
                'emit-base-manifest', '--project', $project, '--out', $baseManifestDir,
                '--functions-dir', $functions, '--translation-output-metadata', $baseMetadata, '--region', $pins.Region
            ) 'Creating the local base translation manifest' -StepId 'emit-base-manifest' `
                -TimeoutSeconds $translatorTimeoutSeconds

            if (-not [string]::IsNullOrWhiteSpace($TranslationFingerprint)) {
                [ordered]@{ SchemaVersion = 1; TranslationFingerprint = $TranslationFingerprint; DolSha256 = $pins.DolSha256 } |
                    ConvertTo-Json | Set-Content -LiteralPath $translationProvenance -Encoding UTF8
            }
        }

        if ($buildsRetro) {
            $codePul = Join-Path $retroRoot 'Binaries\Code.pul'
            Assert-File $codePul 'Retro Rewind Code.pul'
            $retroOut = Join-Path $Workspace 'build\mods\retro_rewind_full_cpp'
            $translateModArguments = @(
                'translate-mod', '--project', $project, '--profile', 'retro-rewind',
                '--base-manifest', $baseManifest, '--base-translation-output-metadata', $baseMetadata,
                '--code-pul', $codePul, '--mod-root', $retroRoot, '--mod-name', 'Retro Rewind',
                '--region', $pins.Region, '--out', $retroOut, '--prefer-cached-inputs', '--emit-cpp',
                '--threads', $translatorThreads
            ) + $TranslatorOptions
            if ($SkipRetroWfcPayload) {
                $translateModArguments += '--skip-retro-wfc'
            } elseif (-not [string]::IsNullOrWhiteSpace($RetroWfcOfflineDirectory)) {
                $offlineRoot = [IO.Path]::GetFullPath($RetroWfcOfflineDirectory)
                $offlinePayload = Join-Path $offlineRoot $retroWfcPayloadFile
                Assert-File $offlinePayload 'Offline Retro-WFC shared payload'
                $translateModArguments += @('--retro-wfc-payload', $offlinePayload)
            } else {
                throw 'Retro Rewind requires either -RetroWfcOfflineDirectory or -SkipRetroWfcPayload.'
            }
            [IO.Directory]::CreateDirectory($stepProvenance) | Out-Null
            $translateModArguments += @('--provenance-file', (Join-Path $stepProvenance 'translate-mod.json'))
            Invoke-Checked $translator $translateModArguments 'Translating the selected Retro Rewind Code.pul' `
                -StepId 'translate-mod' -TimeoutSeconds $translatorTimeoutSeconds
        }

        [IO.Directory]::CreateDirectory($stepProvenance) | Out-Null
        Invoke-Checked $translator @('generate-data-init', '--project', $project,
            '--provenance-file', (Join-Path $stepProvenance 'generate-data-init.json')) `
            'Generating local game data initialization' -StepId 'generate-data-init' `
            -TimeoutSeconds $translatorTimeoutSeconds

        if ($fuseBuildShards) {
            Write-MkwBuildStep 'emit-build-shards' 'Local native build shards were prepared during translation'
        } else {
            $shardArgs = @(
                'emit-build-shards', '--project', $project, '--base-metadata', $baseMetadata,
                '--base-functions-dir', $functions,
                '--native-source-dir', (Join-Path $Workspace 'runtime\src'), '--out', $shards
            )
            if ($buildsRetro) {
                $retroOut = Join-Path $Workspace 'build\mods\retro_rewind_full_cpp'
                $shardArgs += @('--resolved-profile', (Join-Path $retroOut 'resolved_dispatch_profile.json'),
                    '--retro-cpp-dir', (Join-Path $retroOut 'cpp'))
            }
            $shardArgs += @('--provenance-file', (Join-Path $stepProvenance 'emit-build-shards.json'))
            Invoke-Checked $translator $shardArgs 'Preparing local native build shards' -StepId 'emit-build-shards' `
                -TimeoutSeconds $translatorTimeoutSeconds
        }

        $dependencies = Join-Path $Workspace 'Dependencies'
        # The precompiled-package gate re-hashes aurora-main and runtime/third_party under Windows
        # PowerShell, which takes long. Its verdict depends only on bytes the compile identity
        # covers (compiler, configure flags, Dawn, aurora-main, runtime/third_party) plus the
        # package's provenance.json, so for a compile identity the caller verified it is taken from
        # the release build (which ran this exact gate on this exact toolkit) or from this
        # workspace's record of a previous run, keyed on both. Anything else runs the full gate.
        $nativePrebuiltPackage = Join-Path $dependencies 'native_prebuilt'
        $nativePrebuiltProvenance = Join-Path $nativePrebuiltPackage 'provenance.json'
        $prebuiltGateRecord = Join-Path $stepProvenance 'native-prebuilt-gate.json'
        $nativePrebuiltProvenanceSha = if (Test-Path -LiteralPath $nativePrebuiltProvenance -PathType Leaf) {
            Get-MkwFileSha256 $nativePrebuiltProvenance
        } else { '' }
        $nativePrebuilt = $null
        if ($VerifiedCompileIdentity -cmatch '^[0-9a-f]{64}$' -and $nativePrebuiltProvenanceSha) {
            $releaseProved = $AcceptedNativePrebuiltProvenanceSha256 -ceq $nativePrebuiltProvenanceSha
            $recorded = (Get-RecordedFingerprint $prebuiltGateRecord 'CompileIdentity') -ceq $VerifiedCompileIdentity -and
                (Get-RecordedFingerprint $prebuiltGateRecord 'ProvenanceSha256') -ceq $nativePrebuiltProvenanceSha
            if ($releaseProved -or $recorded) {
                Write-Host 'MKWCBUILD: Using the precompiled aurora and third-party libraries (verified for this toolkit)'
                $nativePrebuilt = $nativePrebuiltPackage
            }
        }
        if ($null -eq $nativePrebuilt) {
            if (Test-Path -LiteralPath $prebuiltGateRecord) { Remove-Item -LiteralPath $prebuiltGateRecord -Force }
            $nativePrebuilt = Resolve-MkwNativePrebuiltDirectory $dependencies $toolchainBin `
                (Join-Path $Workspace 'aurora-main') (Join-Path $Workspace 'runtime\third_party')
            if ($nativePrebuilt -and $VerifiedCompileIdentity -cmatch '^[0-9a-f]{64}$' -and $nativePrebuiltProvenanceSha) {
                [IO.Directory]::CreateDirectory($stepProvenance) | Out-Null
                $gateTemp = "$prebuiltGateRecord.tmp-$PID"
                [ordered]@{ SchemaVersion = 1; CompileIdentity = $VerifiedCompileIdentity
                    ProvenanceSha256 = $nativePrebuiltProvenanceSha } |
                    ConvertTo-Json | Set-Content -LiteralPath $gateTemp -Encoding UTF8
                Move-Item -LiteralPath $gateTemp -Destination $prebuiltGateRecord -Force
            }
        }
        if ($X86CpuProfile -eq 'v2') {
            Write-Host 'MKWCBUILD: This CPU does not support x86-64-v3; building for x86-64-v2'
        }
        # Profile-guided optimisation (docs/8-player/30-pgo.md). On by default when the sources carry
        # a profile for this disc's translation project (runtime\pgo\<project>.profdata.gz, trained by
        # Launcher\Train-Pgo.ps1); without one (e.g. a PAL or Japanese disc with no trained profile),
        # or with -NoPgo, the build is plain. The profile is unpacked into the build folder under the
        # hash of its contents, so a new profile changes the configure flags and recompiles everything
        # once, and an unchanged one rebuilds nothing (Ninja can't see the file itself).
        # Thin LTO is on by default (-NoLto leaves it out): +0.5 to +0.9 ms of idle per frame at 8
        # players. Its ThinLTO cache keeps a one-file rebuild at ~11 s; the first, uncached link takes
        # about a minute and ~1.2 GB on a 12-core machine (docs/8-player/30-pgo.md). Switching LTO on
        # or off recompiles everything once.
        $pgoProjectName = Split-Path -Leaf (Split-Path -Parent $project)
        $pgoSource = Join-Path $Workspace "runtime\pgo\$pgoProjectName.profdata.gz"
        $pgoFlags = ''
        $pgoUse = ''
        if ($NoPgo) {
            Write-Host 'MKWCBUILD: Profile-guided optimisation off (-NoPgo)'
        } elseif (-not (Test-Path -LiteralPath $pgoSource -PathType Leaf)) {
            Write-Host "MKWCBUILD: No PGO profile for $pgoProjectName; building without profile-guided optimisation"
        } else {
            $pgoDir = Join-Path $build 'pgo'
            [IO.Directory]::CreateDirectory($pgoDir) | Out-Null
            $pgoUnpacked = Join-Path $pgoDir 'unpacking.profdata'
            $pgoIn = [IO.File]::OpenRead($pgoSource)
            try {
                $pgoGz = New-Object IO.Compression.GZipStream($pgoIn, [IO.Compression.CompressionMode]::Decompress)
                $pgoOut = [IO.File]::Create($pgoUnpacked)
                try { $pgoGz.CopyTo($pgoOut) } finally { $pgoOut.Dispose(); $pgoGz.Dispose() }
            } finally { $pgoIn.Dispose() }
            $pgoHash = (Get-MkwFileSha256 $pgoUnpacked).Substring(0, 16)
            $pgoCopy = Join-Path $pgoDir "$pgoProjectName-$pgoHash.profdata"
            if (Test-Path -LiteralPath $pgoCopy -PathType Leaf) {
                Remove-Item -LiteralPath $pgoUnpacked -Force
            } else {
                Get-ChildItem -LiteralPath $pgoDir -Filter "$pgoProjectName-*.profdata" | Remove-Item -Force
                Move-Item -LiteralPath $pgoUnpacked -Destination $pgoCopy
            }
            $pgoUse = ConvertTo-MkwCMakePath $pgoCopy
            $pgoFlags = "-fprofile-instr-use=$pgoUse -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date -Wno-profile-instr-missing"
            $pgoAge = ''
            $pgoInfo = Join-Path $Workspace "runtime\pgo\$pgoProjectName.json"
            if (Test-Path -LiteralPath $pgoInfo -PathType Leaf) {
                try {
                    $trained = [DateTime]::Parse((Get-Content -LiteralPath $pgoInfo -Raw | ConvertFrom-Json).TrainedUtc)
                    $pgoAge = " (trained $([int]([DateTime]::UtcNow - $trained.ToUniversalTime()).TotalDays) days ago)"
                } catch { }
            }
            Write-Host "MKWCBUILD: Profile-guided optimisation with $pgoProjectName.profdata.gz$pgoAge"
        }
        $ltoLink = ''
        if ($Dev) {
            Write-Host 'MKWCBUILD: Dev build: thin LTO off (-Release for a shipped or timed build)'
        } elseif ($NoLto) {
            Write-Host 'MKWCBUILD: Thin LTO off (-NoLto)'
        } else {
            $pgoFlags = ("$pgoFlags -flto=thin").Trim()
            # The ThinLTO cache keeps each module's optimised code between links, so a rebuild after a
            # small change redoes only the changed modules' code generation instead of the whole program.
            $ltoCache = ConvertTo-MkwCMakePath (Join-Path $build 'thinlto-cache')
            $ltoLink = "-flto=thin -Wl,--thinlto-cache-dir=$ltoCache -Wl,--thinlto-cache-policy=cache_size_bytes=8g:prune_after=168h"
            Write-Host 'MKWCBUILD: Thin LTO on (-NoLto turns it off)'
        }
        # Precompiled headers without the input headers' mtimes. Otherwise a header touched with the same
        # content (a workspace refresh does that) makes clang reject a PCH the compiler cache returned,
        # and every PCH's bytes change with mtimes alone, so no TU using one could ever hit. Passed with the
        # cache on or off, so both compile the same command lines; it changes no generated code.
        $pgoFlags = ("-Xclang -fno-pch-timestamp $pgoFlags").Trim()
        # Always passed, empty when off, so switching back clears the cached flags.
        # The profile reaches the translated code through CMAKE_CXX_FLAGS like every other TU, so
        # MKW_TRANSLATED_PGO_USE (Build-Pgo's per-target switch) stays empty here. Passing both gave each
        # translated TU -fprofile-instr-use twice: the same optimisation, but ccache refuses a command
        # line with two profiling options, so none of the translated shards was ever cached.
        $pgoArguments = @('-DMKW_TRANSLATED_PGO_USE=', "-DCMAKE_C_FLAGS=$pgoFlags", "-DCMAKE_CXX_FLAGS=$pgoFlags",
            "-DCMAKE_EXE_LINKER_FLAGS=$ltoLink", "-DCMAKE_SHARED_LINKER_FLAGS=$ltoLink")
        # Always passed, empty when off, so -NoCompilerCache also clears a launcher a cached configure kept.
        $launcher = if ($compilerCacheExe) { ConvertTo-MkwCMakePath $compilerCacheExe } else { '' }
        $pgoArguments += @("-DCMAKE_C_COMPILER_LAUNCHER=$launcher", "-DCMAKE_CXX_COMPILER_LAUNCHER=$launcher")
        $configure = Get-MkwNativeConfigureArguments `
            -SourceDirectory (Join-Path $Workspace 'runtime') -BuildDirectory $build `
            -Ninja $ninja -CCompiler $cc -CxxCompiler $cxx -ResourceCompiler $windres `
            -DependenciesDirectory $dependencies -NativePrebuiltDirectory $nativePrebuilt `
            -AdditionalArguments (@("-DMKW_TRANSLATED_COMPILE_JOBS=$translatedJobs", "-DMKW_X86_CPU_PROFILE=$X86CpuProfile",
                '-DMKW_BUILD_PLATFORM_TESTS=OFF') + $pgoArguments)

        # The native-toolchain identity covers the compiler, CMake and its modules, Ninja, and the
        # shipped fixed configure flags. What it cannot see is recorded here beside the cache: the
        # names of every -D option this run passes (values are paths or per-machine settings that
        # CMake already tracks; a vanished or new option would leave a stale cache entry) and the
        # CPU profile. MKW_TRANSLATED_COMPILE_JOBS is a per-machine job count and is left out, and
        # so is MKW_BUILD_PLATFORM_TESTS: it only registers test targets this script never builds.
        $optionNames = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
        foreach ($argument in $configure) {
            if ("$argument" -cmatch '^-D([^:=]+)' -and $Matches[1] -cne 'MKW_TRANSLATED_COMPILE_JOBS' -and
                $Matches[1] -cne 'MKW_BUILD_PLATFORM_TESTS') {
                [void]$optionNames.Add($Matches[1])
            }
        }
        $configureOptionNames = @($optionNames) -join ','

        $configureFlagsFile = Join-Path $Workspace 'native-configure-flags.txt'
        $shippedFlagsCurrent = (Test-Path -LiteralPath $configureFlagsFile -PathType Leaf) -and
            ([IO.File]::ReadAllText($configureFlagsFile) -ceq ((Get-MkwNativeFixedConfigureFlags) -join "`n"))
        if (-not $shippedFlagsCurrent -and -not [string]::IsNullOrWhiteSpace($NativeToolchainFingerprint)) {
            Write-Host 'MKWCBUILD: The shipped configure flags do not match the build script; the native build cache cannot be trusted'
        }

        $configureIdentityFile = Join-Path $build 'configure-identity.txt'
        $configureIdentity = ''
        if ($compilerCacheExe) {
            $configureIdentity = (@('SchemaVersion 1', "clang-22 $compilerCacheClangSha",
                "cmake $(Get-MkwFileSha256 $cmake)") + @($configure | ForEach-Object { "$_" })) -join "`n"
        }

        # The build directory is kept whenever the exact toolchain that filled it is the one
        # installed now and its CMake cache still belongs to this workspace path. Object files are
        # only ever unsafe to reuse when the compiler/flags changed - source changes are what
        # CMake/Ninja exist to track, so a kept directory turns a small runtime or dependency
        # change into a recompile of just the affected objects instead of every shard.
        if (Test-Path -LiteralPath $build) {
            $keepNativeBuild = $shippedFlagsCurrent -and
                -not [string]::IsNullOrWhiteSpace($NativeToolchainFingerprint) -and
                (Get-RecordedFingerprint $toolchainProvenance 'NativeToolchainFingerprint') -eq $NativeToolchainFingerprint -and
                (Get-RecordedFingerprint $toolchainProvenance 'ConfigureOptionNames') -ceq $configureOptionNames -and
                (Get-RecordedFingerprint $toolchainProvenance 'X86CpuProfile') -ceq $X86CpuProfile -and
                (Test-Path -LiteralPath (Join-Path $build 'CMakeCache.txt') -PathType Leaf)
            if ($keepNativeBuild) {
                # A moved workspace invalidates every absolute path in the cache; CMake would hard
                # error rather than reconfigure. Move healing already deletes the directory for
                # portable installs, so this only fires for hand-moved trees.
                $expectedHome = (Join-Path $Workspace 'runtime')
                $cacheHome = Select-String -LiteralPath (Join-Path $build 'CMakeCache.txt') `
                    -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$' | Select-Object -First 1
                if ($null -eq $cacheHome -or
                    -not [string]::Equals([IO.Path]::GetFullPath($cacheHome.Matches[0].Groups[1].Value),
                        [IO.Path]::GetFullPath($expectedHome), [StringComparison]::OrdinalIgnoreCase)) {
                    $keepNativeBuild = $false
                }
            }
            if ($keepNativeBuild) {
                Write-Host 'MKWCBUILD: Reusing the incremental native build directory'
            } else {
                Write-Host 'MKWCBUILD: The native build cache does not belong to this toolchain; rebuilding from scratch'
                # Everything but the PGO profile unpacked above: a first build (a fresh install) gets here
                # with nothing else in the folder, and deleting the profile left the compiler pointed at a
                # missing file. The profile is named by its own hash, so it is never stale.
                # With the compiler cache on, the ThinLTO cache stays too: LLVM keys each entry on the
                # module's bitcode hash, the LLVM version and every code-generation option, so a stale
                # entry can never match, and keeping it saves the minute-long uncached link.
                $keep = @('pgo')
                if ($compilerCacheExe) {
                    $keep += 'thinlto-cache'
                    # CMake's own results (compiler and feature checks, ~90 s of SDL/absl try-compiles)
                    # are kept as well when the configure that produced them was this exact one: the
                    # same clang and CMake binaries and the same complete argument list (every path,
                    # flag and option, so also this workspace's location). Only CMakeCache.txt stays;
                    # every object is compiled again, through the compiler cache's content hashes.
                    if ((Test-Path -LiteralPath $configureIdentityFile -PathType Leaf) -and
                        [IO.File]::ReadAllText($configureIdentityFile) -ceq $configureIdentity) {
                        $keep += @('CMakeCache.txt', (Split-Path -Leaf $configureIdentityFile))
                        Write-Host 'MKWCBUILD: Keeping the CMake configure results (same toolchain and arguments)'
                    }
                }
                Get-ChildItem -LiteralPath $build -Force | Where-Object { $keep -notcontains $_.Name } |
                    Remove-Item -Recurse -Force
            }
        }
        if (Test-Path -LiteralPath $configureIdentityFile) { Remove-Item -LiteralPath $configureIdentityFile -Force }
        Invoke-Checked $cmake $configure 'Configuring the bundled native toolchain' -StepId 'configure-native'
        if ($compilerCacheExe) {
            [IO.File]::WriteAllText($configureIdentityFile, $configureIdentity)
        }
        # The cache settings above live only in this process. A later ninja-only rebuild of this folder
        # (Build-Playtest's fast path) loads them from here, or every compile would miss the cache.
        $compilerCacheEnvFile = Join-Path $build 'compiler-cache-env.json'
        if ($compilerCacheExe) {
            $compilerCacheEnv | ConvertTo-Json | Set-Content -LiteralPath $compilerCacheEnvFile -Encoding UTF8
        } elseif (Test-Path -LiteralPath $compilerCacheEnvFile) {
            Remove-Item -LiteralPath $compilerCacheEnvFile -Force
        }
        if ($shippedFlagsCurrent -and -not [string]::IsNullOrWhiteSpace($NativeToolchainFingerprint)) {
            [ordered]@{
                SchemaVersion = 2
                NativeToolchainFingerprint = $NativeToolchainFingerprint
                ConfigureOptionNames = $configureOptionNames
                X86CpuProfile = $X86CpuProfile
            } | ConvertTo-Json | Set-Content -LiteralPath $toolchainProvenance -Encoding UTF8
        }
        $targets = switch ($Profile) {
            'base' { @('WiiCompiled') }
            'retro-rewind' { @('RetroRewind') }
            'both' { @('WiiCompiled', 'RetroRewind') }
        }
        $buildArguments = @('--build', $build)
        foreach ($target in $targets) { $buildArguments += @('--target', $target) }
        $buildArguments += @('--parallel', $globalJobs)
        Invoke-Checked $cmake $buildArguments "Compiling $($targets -join ' and ') locally" -StepId 'compile'

        # Hashed once here; every published product records the same digests.
        $dolSha = Get-MkwFileSha256 (Join-Path $assets 'main.dol')
        $relSha = Get-MkwFileSha256 (Join-Path $assets 'StaticR.rel')
        $compilerSha = Get-MkwFileSha256 (Join-Path $toolchainBin 'clang-22.exe')

        function Publish-BuiltProduct([string]$Target, [string]$Destination, [string]$ProvenanceProfile) {
            Reset-LocalDirectory $Destination
            $exe = Join-Path $build "$Target.exe"
            Assert-File $exe 'Locally compiled game executable'
            Copy-Item -LiteralPath $exe -Destination (Join-Path $Destination "$Target.exe")
            foreach ($name in @('dxcompiler.dll','dxil.dll','libc++.dll','libpng16.dll','libunwind.dll','libz.dll','libzlib1.dll','SDL3.dll','sqlite3.dll','webgpu_dawn.dll','z.dll','noshaders.zip','dsp_coef.bin','initial_pipeline_cache.db')) {
                $file = Join-Path $build $name
                if (Test-Path -LiteralPath $file -PathType Leaf) { Copy-Item -LiteralPath $file -Destination $Destination }
            }
            $redist = Join-Path $Toolkit 'Redist'
            if (Test-Path -LiteralPath $redist -PathType Container) {
                Get-ChildItem -LiteralPath $redist -Filter '*.dll' -File |
                    Copy-Item -Destination $Destination -Force
            }
            foreach ($name in @('config','wii_bootstrap')) {
                $directory = Join-Path $build $name
                if (Test-Path -LiteralPath $directory -PathType Container) {
                    Copy-Item -LiteralPath $directory -Destination (Join-Path $Destination $name) -Recurse
                }
            }
            $isRetro = $ProvenanceProfile -eq 'retro-rewind'
            $provenance = [ordered]@{
                SchemaVersion = 1
                Profile = $ProvenanceProfile
                BuiltUtc = [DateTime]::UtcNow.ToString('O')
                DolSha256 = $dolSha
                RelSha256 = $relSha
                CodePulSha256 = if ($isRetro) { Get-MkwFileSha256 (Join-Path $retroRoot 'Binaries\Code.pul') } else { $null }
                RetroWfcPayloadMode = if (-not $isRetro) { $null } elseif ($SkipRetroWfcPayload) { 'skipped' } else { $RetroWfcPayloadOrigin }
                RetroWfcPayloadSha256 = if ($isRetro -and -not $SkipRetroWfcPayload) { Get-MkwFileSha256 (Join-Path $RetroWfcOfflineDirectory $retroWfcPayloadFile) } else { $null }
                RetroWfcPayloadLength = if ($isRetro -and -not $SkipRetroWfcPayload) { (Get-Item -LiteralPath (Join-Path $RetroWfcOfflineDirectory $retroWfcPayloadFile)).Length } else { $null }
                Compiler = "llvm-mingw clang-22 sha256:$compilerSha"
                BuildMode = $buildMode
                ThinLto = -not $NoLto
                PgoProfile = if ($pgoUse) { Split-Path -Leaf $pgoUse } else { $null }
            }
            $provenance | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Destination 'local-build.json') -Encoding UTF8
        }

        if ($Profile -eq 'both') {
            Publish-BuiltProduct 'WiiCompiled' $BaseOutputDirectory 'base'
            Publish-BuiltProduct 'RetroRewind' $OutputDirectory 'retro-rewind'
        } elseif ($Profile -eq 'retro-rewind') {
            Publish-BuiltProduct 'RetroRewind' $OutputDirectory 'retro-rewind'
        } else {
            Publish-BuiltProduct 'WiiCompiled' $OutputDirectory 'base'
        }
        Write-Host "MKWCBUILD:OUTPUT=$OutputDirectory"
    } finally { Pop-Location }
} finally {
    $env:PATH = $oldPath
    if ($null -ne $oldDotnet) { $env:DOTNET_ROOT = $oldDotnet }
    foreach ($name in $oldCompilerCacheEnv.Keys) {
        [Environment]::SetEnvironmentVariable($name, $oldCompilerCacheEnv[$name], 'Process')
    }
}
