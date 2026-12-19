#Requires -Version 5.1
<#
.SYNOPSIS
  Generates the Noto Sans CJK TC LVGL font source for the Amusant v2 Beta build.

.DESCRIPTION
  Reuses the v1 pipeline unchanged (scripts/fonts/prepare_noto_tc.py and convert_noto_tc.py,
  lv_font_conv 1.5.3, fonttools 4.59.2, the pinned notofonts/noto-cjk revision and OTF
  SHA-256). Output: .cache/v2/fonts/muse_font_cjk_tc_16.c (git-ignored; the Beta build
  copies it into the overlay component). Node.js is not installed system-wide on this
  workstation, so a pinned portable Node (SHA-256 checked) is unpacked into
  .cache/v2/tools/node. Nothing outside .cache is changed. Never touches a device.

  NEEDS THE OWNER'S EXPLICIT APPROVAL before it runs (AGENTS.md invariant 8): it downloads and unpacks Node.js and
  installs lv_font_conv and fonttools into .cache. Build-AmusantV2.ps1 accepts only the output whose SHA-256 and size are
  pinned in config/v2/sources.json (cjk_tc_font.generated_sha256); this script checks the same pin when it finishes.
.EXAMPLE
  .\scripts\v2\Prepare-NotoTcFont.ps1
#>
[CmdletBinding()]
param()

# Native tools (npm) write notices to stderr; "Stop" would turn those into errors. Every native call checks $LASTEXITCODE.
$ErrorActionPreference = "Continue"
$ProgressPreference = "SilentlyContinue"
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$cache = Join-Path $repoRoot ".cache\v2"
$out = Join-Path $cache "fonts\muse_font_cjk_tc_16.c"
if (Test-Path $out) { Write-Host "Already generated: $out"; return }

$nodeVersion = "v24.24.0"
$nodeSha = "97cde0e6f2bfc44422cdb37ea507ca06f257b8bd70852ee532d44684e46561fc"
$fontUrl = "https://github.com/notofonts/noto-cjk/raw/f8d157532fbfaeda587e826d4cd5b21a49186f7c/Sans/OTF/TraditionalChinese/NotoSansCJKtc-Regular.otf"
$fontSha = "dce08bd4fd91aa8aa76ed8fea4b694c2dfb8550f67871e326843212ddbeb88b4"

$tools = Join-Path $cache "tools"
$nodeDir = Join-Path $tools "node-$nodeVersion-win-x64"
$nodeExe = Join-Path $nodeDir "node.exe"
if (-not (Test-Path $nodeExe)) {
    New-Item -ItemType Directory -Force -Path $tools | Out-Null
    $zip = Join-Path $tools "node-$nodeVersion-win-x64.zip"
    Invoke-WebRequest -Uri "https://nodejs.org/dist/$nodeVersion/node-$nodeVersion-win-x64.zip" -OutFile $zip -UseBasicParsing -ErrorAction Stop
    if ((Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash.ToLowerInvariant() -ne $nodeSha) { Remove-Item $zip; throw "Node.js SHA-256 mismatch." }
    Expand-Archive -LiteralPath $zip -DestinationPath $tools -Force
    Remove-Item $zip
}
$npmCmd = Join-Path $nodeDir "npm.cmd"

$fontDir = Join-Path $cache "noto-tc-font-build"
New-Item -ItemType Directory -Force -Path $fontDir | Out-Null
$fontPath = Join-Path $fontDir "NotoSansCJKtc-Regular.otf"
if (-not (Test-Path $fontPath)) { Invoke-WebRequest -Uri $fontUrl -OutFile $fontPath -UseBasicParsing -ErrorAction Stop }
if ((Get-FileHash -Algorithm SHA256 -LiteralPath $fontPath).Hash.ToLowerInvariant() -ne $fontSha) { throw "Pinned Noto Sans CJK TC font SHA-256 mismatch." }

$env:PATH = "$nodeDir;$env:PATH"
$conv = Join-Path $fontDir "node_modules\lv_font_conv\lv_font_conv.js"
if (-not (Test-Path $conv)) {
    & $npmCmd install --prefix $fontDir --no-save --ignore-scripts --no-audit --no-fund "lv_font_conv@1.5.3"
    if ($LASTEXITCODE -ne 0) { throw "Pinned lv_font_conv installation failed." }
}
$pythonLib = Join-Path $fontDir "python"
if (-not (Test-Path (Join-Path $pythonLib "fontTools"))) {
    & python -m pip install --disable-pip-version-check --no-warn-script-location --target $pythonLib "fonttools==4.59.2"
    if ($LASTEXITCODE -ne 0) { throw "Pinned fonttools installation failed." }
}
$prior = $env:PYTHONPATH
try {
    $env:PYTHONPATH = if ($prior) { "$pythonLib;$prior" } else { $pythonLib }
    $symbols = Join-Path $fontDir "noto_tc_symbols.txt"
    & python (Join-Path $repoRoot "scripts\fonts\prepare_noto_tc.py") --font $fontPath --symbols $symbols --manifest (Join-Path $fontDir "noto_tc_subset.json")
    if ($LASTEXITCODE -ne 0) { throw "Noto TC subset generation failed." }
    & python (Join-Path $repoRoot "scripts\fonts\convert_noto_tc.py") --node $nodeExe --converter $conv --font $fontPath --symbols $symbols
    if ($LASTEXITCODE -ne 0) { throw "Noto TC LVGL conversion failed." }
}
finally { $env:PYTHONPATH = $prior }
New-Item -ItemType Directory -Force -Path (Split-Path $out) | Out-Null
Copy-Item -LiteralPath (Join-Path $fontDir "muse_font_cjk_tc_16.c") -Destination $out -Force
$pin = (Get-Content -Raw -LiteralPath (Join-Path $repoRoot "config\v2\sources.json") | ConvertFrom-Json).cjk_tc_font.generated_sha256
$gotSha = (Get-FileHash -Algorithm SHA256 -LiteralPath $out).Hash.ToLowerInvariant()
if ($gotSha -ne $pin) { throw "Generated font SHA-256 $gotSha does not match the manifest pin $pin; the build will refuse it. Review before changing the pin." }
Write-Host "Generated $out ($((Get-Item $out).Length) bytes). Licence: licenses/NotoSansCJKtc-OFL.txt"
