#Requires -Version 5.1
<#
.SYNOPSIS
  Amusant v2 (Jellii Unleashed) deterministic local build for the M5Stack StickS3.

.DESCRIPTION
  Separate from the v1 entry point (scripts/Build-StickS3.ps1), which is unchanged.
  Inputs are pinned in config/v2/sources.json. The script:
    1. checks ESP-IDF v6.0.3 at the pinned commit is active in this shell;
    2. fetches the pinned muse-gadget-sdk commit into .cache/v2/sdk (git-ignored),
       checked out with core.autocrlf=false so the tree is byte-identical to upstream;
    3. puts the SDK tree in the state the variant needs, as config/v2/sources.json declares it (a variant with no
       overlay component and no seam patches is the pristine candidate: patches reversed, overlay removed; any
       other gets the overlay component and the seam patches, and its extra_defaults files turn its features on).
       The variant set, and what each variant is, are read from the manifest at run time and are not repeated
       here: an unknown variant name is refused with the declared variants and their descriptions. A later stacked PR
       adds its variants to the manifest, the overlay files and the checks in one change.
       Seam patches are LF-normalized into a temp copy and checked against their
       pinned SHA-256 before use, so a CRLF working copy (core.autocrlf=true) still
       applies (ADR-4, fixed here only; no .gitattributes change);
       before and after this step the checkout must equal HEAD plus exactly the
       applied seam patches, byte for byte (v2_tools.py check-sdk-tree), with no
       untracked file outside the marker-owned overlay; otherwise it stops;
    4. builds in esp32/build-amusant-v2. The build directory is wiped whenever the
       variant or any sdkconfig defaults file changed, so no stale sdkconfig is reused;
       object reuse across variants comes from ccache (.cache/v2/ccache);
    5. checks the generated sdkconfig, that the lock was not rewritten, and the
       linked image (signature sector, WAMR/HID/Amusant symbols via the required
       xtensa-esp32s3-elf-nm); any failure fails the build. Writes a
       size/slot/config report and the idf.py size / size-components output to
       .cache/v2/evidence/<variant>/.

  It never flashes, erases, opens a serial port, pushes or triggers CI.
  Activate ESP-IDF first (per session only):
    Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
    . C:\esp\v6.0.3\esp-idf\export.ps1

.EXAMPLE
  .\scripts\v2\Build-AmusantV2.ps1 -Variant FeatureOff
#>
[CmdletBinding()]
param(
    # Validated at run time against the variants in config/v2/sources.json (single source of truth).
    [string]$Variant = "FeatureOff",
    # Prepare the SDK tree only (no build).
    [switch]$PrepareOnly,
    [switch]$NoCcache
)

$ErrorActionPreference = "Stop"
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$manifestPath = Join-Path $repoRoot "config\v2\sources.json"
$manifest = Get-Content -Raw -LiteralPath $manifestPath | ConvertFrom-Json
$tools = Join-Path $repoRoot "scripts\v2\v2_tools.py"
if ($manifest.schema -ne 1) {
    throw "config/v2/sources.json schema $($manifest.schema) is not supported by this script (it reads schema 1); see docs/v2/build-baseline.md, Changing a pin."
}
$validVariants = @($manifest.variants.PSObject.Properties.Name)
if ($validVariants -notcontains $Variant) {
    $declared = @($manifest.variants.PSObject.Properties | ForEach-Object { "$($_.Name) ($($_.Value.description))" })
    throw "Variant '$Variant' is not declared in config/v2/sources.json. Supported: $($declared -join '; ')"
}
$variantSpec = $manifest.variants.$Variant

# Native tools: Windows PowerShell 5.1 turns their stderr into terminating errors under
# "Stop", so they run with "Continue" and every call checks $LASTEXITCODE instead.
function Invoke-Git {
    # core.autocrlf=false per invocation: the SDK tree stays LF without changing any git config.
    $ErrorActionPreference = "Continue"
    & git -c core.autocrlf=false -C $sdkRoot @args
}
function Invoke-Tool {
    $ErrorActionPreference = "Continue"
    $exe = $args[0]
    $rest = @($args | Select-Object -Skip 1)
    & $exe @rest
}

# ---------------------------------------------------------------- 1. toolchain
foreach ($tool in @("git", "python")) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) { throw "$tool is required." }
}
if (-not $env:IDF_PATH -or -not (Get-Command idf.py -ErrorAction SilentlyContinue)) {
    throw "Activate ESP-IDF $($manifest.idf.version) first: . C:\esp\v6.0.3\esp-idf\export.ps1"
}
if ($env:PYTHONPATH) { throw "PYTHONPATH is set; clear it before building (Remove-Item Env:PYTHONPATH)." }
$idfVersion = (Invoke-Tool idf.py --version | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or $idfVersion -notmatch [regex]::Escape($manifest.idf.version)) {
    throw "ESP-IDF $($manifest.idf.version) is required. Detected: $idfVersion"
}
$idfCommit = (Invoke-Tool git -C $env:IDF_PATH rev-parse HEAD | Out-String).Trim()
if ($idfCommit -ne $manifest.idf.commit) {
    throw "ESP-IDF commit $idfCommit does not match the pinned $($manifest.idf.commit)."
}
$idfDirty = (Invoke-Tool git -C $env:IDF_PATH status --porcelain --untracked-files=no | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or $idfDirty) {
    throw "ESP-IDF checkout at $env:IDF_PATH has local changes to tracked files or submodules: $($idfDirty -replace "`r?`n", '; ')"
}
# Link-level checks need nm from the activated IDF toolchain; without it the build fails here, not later.
$nm = (Get-Command xtensa-esp32s3-elf-nm -ErrorAction SilentlyContinue).Source
if (-not $nm -and -not $PrepareOnly) { throw "xtensa-esp32s3-elf-nm not found; the ESP-IDF export did not put the toolchain on PATH." }
Write-Host "ESP-IDF: $idfVersion ($idfCommit), tracked tree clean"

# ---------------------------------------------------------------- 1b. one build at a time
# .cache/v2/sdk is one mutable checkout shared by every variant (patches applied and reversed, overlay
# replaced, build directory wiped). Two builds at once, or one that died half way, would contaminate it.
# - build.lock: an exclusive OS file lock held for the whole run; released automatically if the process dies.
# - prepare.marker: written before the tree is changed and removed only after the post-preparation guard
#   passed; if it is still there at the next start, the previous run died while preparing the tree.
$cacheV2 = Join-Path $repoRoot ".cache\v2"
New-Item -ItemType Directory -Force -Path $cacheV2 | Out-Null
$lockFile = Join-Path $cacheV2 "build.lock"
$prepareMarker = Join-Path $cacheV2 "prepare.marker"
$lockStream = $null
try {
    $lockStream = [IO.File]::Open($lockFile, [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
} catch {
    throw "Another Build-AmusantV2.ps1 holds $lockFile. Parallel builds share .cache/v2/sdk and are not supported; wait for it to finish."
}
try {
$lockBytes = [Text.Encoding]::ASCII.GetBytes("pid=$PID variant=$Variant started=$((Get-Date).ToString('o'))")
$lockStream.SetLength(0)
$lockStream.Write($lockBytes, 0, $lockBytes.Length)
$lockStream.Flush()
$resumedAfterCrash = Test-Path -LiteralPath $prepareMarker
if ($resumedAfterCrash) {
    Write-Warning "A previous run did not finish preparing .cache/v2/sdk (prepare.marker found: $((Get-Content -Raw -LiteralPath $prepareMarker).Trim())). The tree guard below decides whether the cache is still in a known state; if it is not, the build stops and the cache is left as it is."
}

# ---------------------------------------------------------------- 2. pinned SDK
$sdkRoot = Join-Path $repoRoot ($manifest.sdk.checkout_dir -replace "/", "\")
$projectDir = Join-Path $sdkRoot $manifest.sdk.project_dir
$commit = $manifest.sdk.commit
if (-not (Test-Path (Join-Path $sdkRoot ".git"))) {
    New-Item -ItemType Directory -Force -Path $sdkRoot | Out-Null
    Invoke-Tool git init -q $sdkRoot
    if ($LASTEXITCODE -ne 0) { throw "git init failed." }
    Invoke-Git remote add origin $manifest.sdk.url
    Invoke-Git fetch --depth 1 --no-tags origin $commit
    if ($LASTEXITCODE -ne 0) { throw "Unable to fetch the pinned SDK commit." }
    Invoke-Git checkout -q --detach FETCH_HEAD
    if ($LASTEXITCODE -ne 0) { throw "Unable to check out the pinned SDK commit." }
}
$head = (Invoke-Git rev-parse HEAD | Out-String).Trim()
if ($head -ne $commit) { throw "SDK cache is at $head, not the pinned $commit; preserve it and use a clean cache." }
Write-Host "Pinned SDK: $head"

# ---------------------------------------------------------------- 3. tree state
$tmpDir = Join-Path $repoRoot ".cache\v2\tmp"
New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
$patches = @()
foreach ($p in $manifest.seam_patches) {
    $src = Join-Path $repoRoot ($p.file -replace "/", "\")
    if (-not (Test-Path -LiteralPath $src)) { throw "Missing seam patch $($p.file)" }
    $lf = Join-Path $tmpDir ((Split-Path $src -Leaf) + ".lf")
    $sha = (Invoke-Tool python $tools lf $src $lf | Out-String).Trim()
    if ($LASTEXITCODE -ne 0) { throw "Unable to normalize $($p.file)" }
    if ($sha -ne $p.sha256_lf) { throw "Seam patch $($p.file) SHA-256 (LF) $sha does not match the manifest $($p.sha256_lf)." }
    $patches += [pscustomobject]@{ File = $p.file; Lf = $lf; Applied = $false; Sha = $sha; Group = $(if ($p.group) { $p.group } else { "seam" }) }
}

$overlaySrc = Join-Path $repoRoot ($manifest.overlay_component.source -replace "/", "\")
$overlayRel = $manifest.overlay_component.destination
$overlayDst = Join-Path $sdkRoot ($overlayRel -replace "/", "\")
$marker = Join-Path $overlayDst $manifest.overlay_component.marker
if ((Test-Path $overlayDst) -and -not (Test-Path $marker)) {
    throw "$overlayDst exists but was not created by this script; not touching it."
}

# How many leading patches this variant wants: none (Upstream), the seam group, or seam + companion.
$wanted = 0
if ($variantSpec.seam_patches) {
    $wanted = @($patches | Where-Object { $_.Group -eq "seam" }).Count
    if ($variantSpec.companion_patches) { $wanted = $patches.Count }
}
# Which leading seam patches are applied: the checkout must equal HEAD plus exactly the
# first k patches (content compare, v2_tools.py applied-prefix). Stacked patches that touch
# the same file cannot be detected one by one with `git apply --reverse --check`.
$prefixArgs = @("applied-prefix", "--root", $sdkRoot)
foreach ($x in $patches) { $prefixArgs += @("--patch", $x.Lf) }
if (Test-Path $marker) { $prefixArgs += @("--allow-untracked", $overlayRel) }
$prefixOut = @(Invoke-Tool python $tools @prefixArgs)
$appliedCount = [int]($prefixOut[-1])
if ($LASTEXITCODE -ne 0 -or $appliedCount -lt 0) {
    throw "SDK cache matches no prefix of the seam patch series (preserved, not touched); run v2_tools.py check-sdk-tree for details."
}
for ($i = 0; $i -lt $patches.Count; $i++) { $patches[$i].Applied = ($i -lt $appliedCount) }
Write-Host "Seam patches applied in the cache: $appliedCount of $($patches.Count)"

# Content guard (before any change): the checkout must be byte-identical to HEAD plus the
# seam patches that are currently applied, with no untracked file outside the marker-owned
# overlay directory. Anything else is someone's work: preserved, and the build stops.
function Test-SdkTree([object[]]$expectedPatches, [bool]$allowOverlay, [string]$when) {
    $guardArgs = @("check-sdk-tree", "--root", $sdkRoot)
    foreach ($x in $expectedPatches) { $guardArgs += @("--patch", $x.Lf) }
    if ($allowOverlay) { $guardArgs += @("--allow-untracked", $overlayRel) }
    Invoke-Tool python $tools @guardArgs
    if ($LASTEXITCODE -ne 0) { throw "SDK cache $when is not in a known state (preserved, not touched); see 'sdk tree:' lines above." }
}
Test-SdkTree @($patches | Where-Object Applied) (Test-Path $marker) "before preparation"
Set-Content -LiteralPath $prepareMarker -Value "variant=$Variant pid=$PID started=$((Get-Date).ToString('o'))" -Encoding ascii
# Reverse first (newest first) any applied patch beyond what the variant wants, then apply in
# manifest order; each `git apply` is all-or-nothing, so a failure leaves a known prefix.
$extra = @($patches | Select-Object -Skip $wanted | Where-Object Applied)
[array]::Reverse($extra)
foreach ($p in $extra) {
    Invoke-Git apply --reverse $p.Lf
    if ($LASTEXITCODE -ne 0) { throw "Unable to reverse seam patch: $($p.File)" }
    $p.Applied = $false
    Write-Host "Reversed $($p.File)"
}
foreach ($p in @($patches | Select-Object -First $wanted) | Where-Object { -not $_.Applied }) {
    Invoke-Git apply --check $p.Lf
    if ($LASTEXITCODE -ne 0) { throw "Seam patch does not apply on top of the earlier ones: $($p.File)" }
    Invoke-Git apply $p.Lf
    if ($LASTEXITCODE -ne 0) { throw "Seam patch failed: $($p.File)" }
    $p.Applied = $true
    Write-Host "Applied $($p.File)"
}
if (Test-Path $overlayDst) { Remove-Item -LiteralPath $overlayDst -Recurse -Force }
if ($variantSpec.overlay_component) {
    Copy-Item -LiteralPath $overlaySrc -Destination $overlayDst -Recurse
    Set-Content -LiteralPath $marker -Value "Materialized from $($manifest.overlay_component.source) by scripts/v2/Build-AmusantV2.ps1" -Encoding ascii
    Write-Host "Materialized $($manifest.overlay_component.source) -> $($manifest.overlay_component.destination)"
    if ($variantSpec.cjk_tc_font) {
        # The generated Noto TC font source is not committed: it comes from Prepare-NotoTcFont.ps1.
        $fontSrc = Join-Path $repoRoot ($manifest.cjk_tc_font.generated_source -replace "/", "\")
        if (-not (Test-Path -LiteralPath $fontSrc)) { throw "Missing $($manifest.cjk_tc_font.generated_source); run $($manifest.cjk_tc_font.script) first (needs the owner's approval: it installs Node.js, lv_font_conv and fonttools into .cache)." }
        # The font is a generated, git-ignored artifact: only the exact bytes the manifest pins are staged.
        $fontSha = (Get-FileHash -Algorithm SHA256 -LiteralPath $fontSrc).Hash.ToLowerInvariant()
        if ($fontSha -ne $manifest.cjk_tc_font.generated_sha256) { throw "$($manifest.cjk_tc_font.generated_source) SHA-256 $fontSha does not match the manifest $($manifest.cjk_tc_font.generated_sha256); refusing to stage it." }
        if ((Get-Item -LiteralPath $fontSrc).Length -ne [int64]$manifest.cjk_tc_font.generated_bytes) { throw "$($manifest.cjk_tc_font.generated_source) size does not match the manifest; refusing to stage it." }
        $fontDst = Join-Path $overlayDst ($manifest.cjk_tc_font.overlay_destination -replace "/", "\")
        New-Item -ItemType Directory -Force -Path (Split-Path $fontDst) | Out-Null
        Copy-Item -LiteralPath $fontSrc -Destination $fontDst -Force
        Write-Host "Staged the generated Noto TC font into the overlay ($($manifest.cjk_tc_font.overlay_destination))"
    }
}
Invoke-Git diff --check
if ($LASTEXITCODE -ne 0) { throw "Seam patches produced whitespace errors." }
# Postcondition: exactly the variant's tree (Upstream: pristine, nothing untracked).
Test-SdkTree @($patches | Select-Object -First $wanted) ([bool]$variantSpec.overlay_component) "after preparation"
Remove-Item -LiteralPath $prepareMarker -Force -ErrorAction SilentlyContinue
$treeState = (Invoke-Git status --porcelain --untracked-files=no | Out-String).Trim()
Write-Host "SDK tracked changes: $(if ($treeState) { $treeState -replace "`r?`n", '; ' } else { 'none' })"
if ($PrepareOnly) { Write-Host "Prepared $Variant; no build (PrepareOnly)."; return }

# ---------------------------------------------------------------- 4. build
$buildName = $manifest.build.build_dir
$buildDir = Join-Path $projectDir $buildName
$defaults = @($manifest.build.board_defaults)
foreach ($extra in $variantSpec.extra_defaults) { $defaults += (Join-Path $repoRoot ($extra -replace "/", "\")).Replace("\", "/") }
$defaultsArg = $defaults -join ";"
$fpLines = @("variant=$Variant", "defaults=$defaultsArg", "idf=$idfCommit", "sdk=$head")
foreach ($d in $defaults) {
    $path = if ([IO.Path]::IsPathRooted($d)) { $d } else { Join-Path $projectDir $d }
    $fpLines += "$d=$((Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash)"
}
# Kconfig-relevant inputs besides the defaults: the overlay's Kconfig, the seam patches, the lock.
$fpLines += "overlay_kconfig=$((Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $overlaySrc 'Kconfig')).Hash)"
foreach ($p in $patches) { $fpLines += "seam $($p.File)=$($p.Sha)" }
if ($variantSpec.cjk_tc_font) { $fpLines += "tc_font=$((Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $repoRoot ($manifest.cjk_tc_font.generated_source -replace '/', '\'))).Hash)" }
$repoLockFp = Join-Path $repoRoot "config\v2\dependencies.lock"
if (Test-Path $repoLockFp) { $fpLines += "lock=$((Get-FileHash -Algorithm SHA256 -LiteralPath $repoLockFp).Hash)" }
$fingerprint = $fpLines -join "`n"
$fpFile = Join-Path $buildDir "amusant-v2-fingerprint.txt"
if (Test-Path $buildDir) {
    $old = if (Test-Path $fpFile) { (Get-Content -Raw -LiteralPath $fpFile).Trim() } else { "" }
    if ($old -ne $fingerprint.Trim()) {
        Write-Host "Build inputs changed (or unknown build dir); wiping $buildName so no stale sdkconfig is reused."
        Remove-Item -LiteralPath $buildDir -Recurse -Force
    }
}
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
Set-Content -LiteralPath $fpFile -Value $fingerprint -Encoding ascii

# ADR-3: the component manager's resolution, pinned once and reused.
$repoLock = Join-Path $repoRoot "config\v2\dependencies.lock"
$projectLock = Join-Path $projectDir "dependencies.lock"
if (Test-Path $repoLock) { Copy-Item -LiteralPath $repoLock -Destination $projectLock -Force }

$ccacheArgs = @()
if (-not $NoCcache) {
    $env:CCACHE_DIR = Join-Path $repoRoot ($manifest.build.ccache_dir -replace "/", "\")
    # No __DATE__/__TIME__/__TIMESTAMP__ in components/amusant or patches/v2; skipping
    # mtime/ctime checks keeps ccache in fast Direct mode instead of falling back to gcc -E.
    # Content hashes remain strictly checked by ccache.
    $env:CCACHE_SLOPPINESS = "include_file_mtime,include_file_ctime"
    $env:CCACHE_BASEDIR = $sdkRoot
    $ccacheArgs = @("--ccache")
}
$evidence = Join-Path $repoRoot (($manifest.build.evidence_dir -replace "/", "\") + "\$Variant")
New-Item -ItemType Directory -Force -Path $evidence | Out-Null
# Toolchain versions are build evidence too (host tools beyond the SDK/IDF pins live in docs/v2/toolchain.md).
$repoHead = (Invoke-Tool git -C $repoRoot rev-parse HEAD | Out-String).Trim()
$repoDirty = (Invoke-Tool git -C $repoRoot status --porcelain --untracked-files=no | Out-String).Trim() -replace "`r?`n", '; '
if (-not $repoDirty) { $repoDirty = "none" }
$xtensaGcc = (Invoke-Tool xtensa-esp32s3-elf-gcc --version | Select-Object -First 1 | Out-String).Trim()
$pythonVersion = (Invoke-Tool python --version | Out-String).Trim()
$ccacheVersion = if ($NoCcache) { "not used" } else { ((Invoke-Tool ccache --version 2>&1 | Select-Object -First 1) | Out-String).Trim() }
$started = Get-Date
Push-Location $projectDir
try {
    Invoke-Tool idf.py -B $buildName "-DIDF_TARGET=$($manifest.idf.target)" "-DSDKCONFIG=$buildName/sdkconfig" "-DSDKCONFIG_DEFAULTS=$defaultsArg" @ccacheArgs build
    if ($LASTEXITCODE -ne 0) { throw "ESP-IDF build failed ($Variant)." }
    $seconds = [int]((Get-Date) - $started).TotalSeconds
    Write-Host "Build $Variant finished in $seconds s"

    if (-not (Test-Path $repoLock) -and (Test-Path $projectLock)) {
        New-Item -ItemType Directory -Force -Path (Split-Path $repoLock) | Out-Null
        [IO.File]::WriteAllBytes($repoLock, [IO.File]::ReadAllBytes($projectLock))
        Write-Host "Recorded the component manager lock at config/v2/dependencies.lock (ADR-3)."
    }
    # ADR-3: the component manager must not have rewritten the pinned lock (LF-compared).
    $lockRepoSha = (Invoke-Tool python $tools lf $repoLock (Join-Path $tmpDir "repo.lock.lf") | Out-String).Trim()
    $lockProjSha = (Invoke-Tool python $tools lf $projectLock (Join-Path $tmpDir "project.lock.lf") | Out-String).Trim()
    if ($lockRepoSha -ne $lockProjSha) {
        throw "The build rewrote dependencies.lock ($lockProjSha); it no longer equals config/v2/dependencies.lock ($lockRepoSha)."
    }
    Write-Host "dependencies.lock unchanged by the build (LF SHA-256 $lockRepoSha)"

    # ------------------------------------------------------------ 5. checks + evidence
    Invoke-Tool python $tools check-config --variant $Variant --sdkconfig "$buildName/sdkconfig"
    if ($LASTEXITCODE -ne 0) { throw "sdkconfig check failed ($Variant)." }
    # Fails the build on: slot overflow, config problems, a missing or invalid signature
    # sector (magic, CRC32, image digest), WAMR or BLE HID symbols in any variant, Amusant
    # code or the console word in Upstream/FeatureOff, or their absence in Diag.
    $reportArgs = @("report", "--variant", $Variant, "--build-dir", $buildName, "--partitions", $manifest.build.partition_csv,
        "--out", (Join-Path $evidence "summary.json"), "--lock", $projectLock, "--nm", $nm)
    Invoke-Tool python $tools @reportArgs
    if ($LASTEXITCODE -ne 0) { throw "Image/link report failed ($Variant); see 'report check:' lines above." }
    Copy-Item -LiteralPath (Join-Path $buildDir "sdkconfig") -Destination (Join-Path $evidence "sdkconfig") -Force
    Invoke-Tool idf.py -B $buildName size *> (Join-Path $evidence "size.txt")
    Invoke-Tool idf.py -B $buildName size-components *> (Join-Path $evidence "size-components.txt")
    Invoke-Tool idf.py -B $buildName size-components --format json2 --output-file (Join-Path $evidence "size-components.json") *> $null
    Set-Content -LiteralPath (Join-Path $evidence "build-info.txt") -Encoding utf8 -Value @(
        "variant=$Variant", "sdk=$head", "idf=$idfVersion $idfCommit", "defaults=$defaultsArg",
        "repo_head=$repoHead", "repo_tracked_changes=$repoDirty",
        "xtensa_gcc=$xtensaGcc", "python=$pythonVersion", "ccache_version=$ccacheVersion",
        "ccache=$(-not $NoCcache)", "build_seconds=$seconds", "finished=$((Get-Date).ToString('o'))",
        "sdk_tracked_changes=$($treeState -replace "`r?`n", '; ')")
    Write-Host "Evidence: $evidence"
    Write-Host "No flashing, erasing or serial access performed."
}
finally {
    Pop-Location
}
}
finally {
    $lockStream.Dispose()
    Remove-Item -LiteralPath $lockFile -Force -ErrorAction SilentlyContinue
}
