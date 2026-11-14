#Requires -Version 5.1
<#
  Builds the pinned Muse Gadget SDK for StickS3.
  CjkFont Unifont is the default; NotoTc is an explicit offline evaluation.
  The script never flashes or provisions hardware.
#>
[CmdletBinding()]
param(
    [ValidateSet("Unifont", "NotoTc")]
    [string]$CjkFont = "Unifont"
)

$ErrorActionPreference = "Stop"
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$cacheRoot = Join-Path $repoRoot ".cache"
$upstreamRoot = Join-Path $cacheRoot "issue9-phase2-sdk"
$sourceDir = Join-Path $upstreamRoot "esp32"
$upstreamCommit = "55cbf4822976592002ee05579fca5eb1f79c676b"
$buildDir = if ($CjkFont -eq "NotoTc") { "build-muse-amusant-noto-tc" } else { "build-muse-amusant-unifont" }
$pocOverlay = (Join-Path $repoRoot "config\sdkconfig.muse-amusant-poc").Replace("\", "/")
$fontOverlayName = if ($CjkFont -eq "NotoTc") { "sdkconfig.muse-amusant-noto-tc" } else { "sdkconfig.muse-amusant-cjk-unifont" }
$fontOverlay = (Join-Path $repoRoot "config\$fontOverlayName").Replace("\", "/")
$configDefaults = "sdkconfig.defaults;devices/sdkconfig.muse;devices/sdkconfig.muse-m5stack-sticks3;$pocOverlay;$fontOverlay"

foreach ($tool in @("git", "python")) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) { throw "$tool is required." }
}
if (-not (Get-Command idf.py -ErrorAction SilentlyContinue)) {
    throw "Open an ESP-IDF v6.0.3 PowerShell first (idf.py must be on PATH)."
}
$idfVersion = (& idf.py --version | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or $idfVersion -notmatch "v?6\.0\.3") {
    throw "ESP-IDF v6.0.3 is required. Detected: $idfVersion"
}
Write-Host "Using $idfVersion"

New-Item -ItemType Directory -Path $cacheRoot -Force | Out-Null
if (-not (Test-Path (Join-Path $upstreamRoot ".git"))) {
    & git clone https://github.com/facebookincubator/muse-gadget-sdk.git $upstreamRoot
    if ($LASTEXITCODE -ne 0) { throw "SDK clone failed." }
}
$head = (& git -C $upstreamRoot rev-parse HEAD | Out-String).Trim()
if ($LASTEXITCODE -ne 0) { throw "Unable to inspect upstream Git HEAD." }
if ($head -ne $upstreamCommit) {
    $dirty = (& git -C $upstreamRoot status --porcelain | Out-String).Trim()
    if ($dirty) { throw "The cached SDK is modified at another revision; preserve it and use a clean cache directory." }
    & git -C $upstreamRoot fetch origin $upstreamCommit
    if ($LASTEXITCODE -ne 0) { throw "Unable to fetch pinned SDK commit." }
    & git -C $upstreamRoot checkout --detach $upstreamCommit
    if ($LASTEXITCODE -ne 0) { throw "Unable to check out pinned SDK commit." }
}
$head = (& git -C $upstreamRoot rev-parse HEAD | Out-String).Trim()
if ($head -ne $upstreamCommit) { throw "Pinned upstream commit mismatch." }
if (-not (Test-Path $sourceDir)) { throw "Missing esp32 source directory." }
Write-Host "Pinned upstream SDK: $head"

foreach ($patchName in @("sticks3-lazy-ble.patch", "sticks3-noto-tc.patch")) {
    $patchFile = Join-Path $repoRoot "patches\$patchName"
    if (-not (Test-Path $patchFile)) { throw "Missing reviewed patch: $patchName" }
    & git -C $upstreamRoot apply --reverse --check $patchFile 2>$null
    if ($LASTEXITCODE -ne 0) {
        & git -C $upstreamRoot apply --check $patchFile
        if ($LASTEXITCODE -ne 0) { throw "Patch does not match the pinned SDK: $patchName" }
        & git -C $upstreamRoot apply $patchFile
        if ($LASTEXITCODE -ne 0) { throw "Patch application failed: $patchName" }
    }
}
& git -C $upstreamRoot diff --check
if ($LASTEXITCODE -ne 0) { throw "Reviewed patches produced whitespace errors." }

if ($CjkFont -eq "NotoTc") {
    foreach ($tool in @("node", "npm")) {
        if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) { throw "$tool is required for the opt-in Noto TC build." }
    }
    $fontDir = Join-Path $cacheRoot "noto-tc-font-build"
    New-Item -ItemType Directory -Path $fontDir -Force | Out-Null
    $fontPath = Join-Path $fontDir "NotoSansCJKtc-Regular.otf"
    $fontUrl = "https://github.com/notofonts/noto-cjk/raw/f8d157532fbfaeda587e826d4cd5b21a49186f7c/Sans/OTF/TraditionalChinese/NotoSansCJKtc-Regular.otf"
    if (-not (Test-Path $fontPath)) { Invoke-WebRequest -Uri $fontUrl -OutFile $fontPath }
    $fontSha = (Get-FileHash -Algorithm SHA256 -LiteralPath $fontPath).Hash.ToLowerInvariant()
    if ($fontSha -ne "dce08bd4fd91aa8aa76ed8fea4b694c2dfb8550f67871e326843212ddbeb88b4") {
        throw "Pinned Noto Sans CJK TC font SHA-256 mismatch."
    }
    $nodeModules = Join-Path $fontDir "node_modules"
    if (-not (Test-Path (Join-Path $nodeModules "lv_font_conv\lv_font_conv.js"))) {
        & npm install --prefix $fontDir --no-save --ignore-scripts --no-audit --no-fund "lv_font_conv@1.5.3"
        if ($LASTEXITCODE -ne 0) { throw "Pinned lv_font_conv installation failed." }
    }
    $pythonLib = Join-Path $fontDir "python"
    if (-not (Test-Path (Join-Path $pythonLib "fontTools"))) {
        & python -m pip install --disable-pip-version-check --no-warn-script-location --target $pythonLib "fonttools==4.59.2"
        if ($LASTEXITCODE -ne 0) { throw "Pinned fonttools installation failed." }
    }
    $priorPythonPath = $env:PYTHONPATH
    try {
        $env:PYTHONPATH = if ($priorPythonPath) { "$pythonLib;$priorPythonPath" } else { $pythonLib }
        $symbols = Join-Path $fontDir "noto_tc_symbols.txt"
        $manifest = Join-Path $fontDir "noto_tc_subset.json"
        & python (Join-Path $repoRoot "scripts\fonts\prepare_noto_tc.py") --font $fontPath --symbols $symbols --manifest $manifest
        if ($LASTEXITCODE -ne 0) { throw "Noto TC subset generation failed." }
        & python (Join-Path $repoRoot "scripts\fonts\convert_noto_tc.py") --node (Get-Command node).Source --converter (Join-Path $nodeModules "lv_font_conv\lv_font_conv.js") --font $fontPath --symbols $symbols
        if ($LASTEXITCODE -ne 0) { throw "Noto TC LVGL conversion failed." }
    }
    finally {
        $env:PYTHONPATH = $priorPythonPath
    }
    $generated = Join-Path $fontDir "muse_font_cjk_tc_16.c"
    $sdkFont = Join-Path $sourceDir "components\muse\fonts\muse_font_cjk_tc_16.c"
    Copy-Item -LiteralPath $generated -Destination $sdkFont -Force
    Write-Host "Generated TC font staged in the private SDK cache."
}

    # Apply optional speech before the avatar and its playback lifecycle.
    $speechPatch = Join-Path $repoRoot "patches\sticks3-elevenlabs.patch"
    $patches = @()
    if (Test-Path $speechPatch) { $patches += $speechPatch }
    $patches += (Join-Path $repoRoot "patches\sticks3-hedgehog-animation.patch")
    if (Test-Path $speechPatch) {
        $patches += (Join-Path $repoRoot "patches\sticks3-integration-lifecycle.patch")
    }
    foreach ($patchFile in $patches) {
        if (-not (Test-Path $patchFile)) { throw "Required integration patch missing: $patchFile" }
        & git -C $upstreamRoot apply --reverse --check $patchFile 2>$null
        if ($LASTEXITCODE -ne 0) {
            & git -C $upstreamRoot apply --check $patchFile
            if ($LASTEXITCODE -ne 0) { throw "Patch does not match pinned SDK: $patchFile" }
            & git -C $upstreamRoot apply $patchFile
            if ($LASTEXITCODE -ne 0) { throw "Patch application failed: $patchFile" }
        }
    }
    & git -C $upstreamRoot diff --check
    if ($LASTEXITCODE -ne 0) { throw "Reviewed patches produced whitespace errors." }

Push-Location $sourceDir
try {
    & idf.py -B $buildDir -DIDF_TARGET=esp32s3 -DSDKCONFIG="$buildDir/sdkconfig" -DSDKCONFIG_DEFAULTS=$configDefaults build
    if ($LASTEXITCODE -ne 0) { throw "ESP-IDF build failed." }
    $configFile = Join-Path $sourceDir "$buildDir\sdkconfig"
    $config = Get-Content $configFile
    foreach ($required in @(
        "CONFIG_MUSE_BOARD_M5STACK_STICKS3=y",
        "CONFIG_MUSE_REALTIME_VOICE=y",
        "CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y",
        "CONFIG_MUSE_CJK_FONT=y"
    )) {
        if ($config -notcontains $required) { throw "Missing required config in build: $required" }
    }
    if ($CjkFont -eq "NotoTc") {
        foreach ($required in @("CONFIG_MUSE_CJK_FONT_NOTO_TC=y", "CONFIG_LV_USE_FONT_PLACEHOLDER=y")) {
            if ($config -notcontains $required) { throw "Missing required config in build: $required" }
        }
    } elseif ($config -contains "CONFIG_MUSE_CJK_FONT_NOTO_TC=y") {
        throw "The default Unifont build unexpectedly enabled the Noto TC font."
    }
    if ($config -contains "CONFIG_HOMEHUB_OTA_ENABLED=y") { throw "OTA must not be enabled in this offline evaluation." }
    $appFile = Join-Path $sourceDir "$buildDir\muse-gadget.bin"
    $elfFile = Join-Path $sourceDir "$buildDir\muse-gadget.elf"
    $partitionsFile = Join-Path $sourceDir "partitions_muse_8mb.csv"
    if (-not (Test-Path $appFile) -or -not (Test-Path $elfFile)) { throw "Expected linked application image or ELF is missing." }
    Write-Host "`nVariant | app bytes | ota_0 bytes free | static writable ELF bytes"
    & python (Join-Path $repoRoot "scripts\report_noto_tc_build.py") --variant $CjkFont --app $appFile --elf $elfFile --partitions $partitionsFile
    if ($LASTEXITCODE -ne 0) { throw "Image/partition/memory report failed." }
    Write-Host "No flashing or provisioning performed."
}
finally {
    Pop-Location
}

