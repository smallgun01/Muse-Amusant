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

  These tools are the approved exception of docs/v2/toolchain.md section 10.2 ("Approved exception (2026-12-19): font
  generation toolchain", AGENTS.md invariant 8). The exception covers Noto TC font generation only and never a normal
  build. EACH RUN NEEDS THE OWNER'S EXPLICIT APPROVAL: the script downloads and unpacks Node.js and installs
  lv_font_conv and fonttools into the git-ignored .cache/v2 (npm cache inside it too; pip without a cache).
  Build-AmusantV2.ps1 accepts only the output whose SHA-256 and size are pinned in config/v2/sources.json
  (cjk_tc_font.generated_sha256); this script checks the same pin when it finishes.

  After a successful run the installed tools are removed (-CleanupTools, default on): .cache/v2/tools and
  node_modules, python and npm-cache under .cache/v2/noto-tc-font-build. Kept: the generated .c, the OTF, the subset
  manifest and the symbol list. The cleanup deletes only those fixed paths, refuses any path outside .cache/v2 and
  refuses to recurse into a junction or symbolic link.
.PARAMETER CleanupTools
  Remove the installed tools after a successful run (default $true). -CleanupTools:$false keeps them.
.PARAMETER CleanupOnly
  Only remove the installed tools (no download, no generation).
.EXAMPLE
  .\scripts\v2\Prepare-NotoTcFont.ps1
#>
[CmdletBinding()]
param(
    [bool]$CleanupTools = $true,
    [switch]$CleanupOnly
)

# Native tools (npm) write notices to stderr; "Stop" would turn those into errors. Every native call checks $LASTEXITCODE.
$ErrorActionPreference = "Continue"
$ProgressPreference = "SilentlyContinue"
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$cache = Join-Path $repoRoot ".cache\v2"
$out = Join-Path $cache "fonts\muse_font_cjk_tc_16.c"
$tools = Join-Path $cache "tools"
$fontDir = Join-Path $cache "noto-tc-font-build"

function Remove-FontTools {
    # Deletes only the fixed tool paths below. Each must resolve strictly inside .cache\v2 and contain no reparse point
    # (a junction or symlink could make a recursive delete reach outside the cache).
    $cacheFull = [IO.Path]::GetFullPath($cache).TrimEnd('\') + '\'
    foreach ($p in @($tools, (Join-Path $fontDir "node_modules"), (Join-Path $fontDir "python"), (Join-Path $fontDir "npm-cache"))) {
        $full = [IO.Path]::GetFullPath($p)
        if (-not $full.StartsWith($cacheFull, [StringComparison]::OrdinalIgnoreCase)) { throw "Refusing to delete $full (outside .cache\v2)." }
        if (-not (Test-Path -LiteralPath $full)) { continue }
        $items = @(Get-Item -LiteralPath $full -Force) + @(Get-ChildItem -LiteralPath $full -Recurse -Force -Attributes ReparsePoint -ErrorAction Stop)
        $links = @($items | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint })
        if ($links.Count -gt 0) { throw "Refusing to delete ${full}: it contains a junction or symbolic link ($($links[0].FullName))." }
        $bytes = (Get-ChildItem -LiteralPath $full -Recurse -Force -File | Measure-Object Length -Sum).Sum
        Remove-Item -LiteralPath $full -Recurse -Force -ErrorAction Stop
        if (Test-Path -LiteralPath $full) { throw "Could not remove $full." }
        Write-Host "Removed $full ($([long]$bytes) bytes)"
    }
}

if ($CleanupOnly) { Remove-FontTools; return }
if (Test-Path $out) { Write-Host "Already generated: $out"; return }

$nodeVersion = "v24.24.0"
$nodeSha = "97cde0e6f2bfc44422cdb37ea507ca06f257b8bd70852ee532d44684e46561fc"
$fontUrl = "https://github.com/notofonts/noto-cjk/raw/f8d157532fbfaeda587e826d4cd5b21a49186f7c/Sans/OTF/TraditionalChinese/NotoSansCJKtc-Regular.otf"
$fontSha = "dce08bd4fd91aa8aa76ed8fea4b694c2dfb8550f67871e326843212ddbeb88b4"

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

New-Item -ItemType Directory -Force -Path $fontDir | Out-Null
$fontPath = Join-Path $fontDir "NotoSansCJKtc-Regular.otf"
if (-not (Test-Path $fontPath)) { Invoke-WebRequest -Uri $fontUrl -OutFile $fontPath -UseBasicParsing -ErrorAction Stop }
if ((Get-FileHash -Algorithm SHA256 -LiteralPath $fontPath).Hash.ToLowerInvariant() -ne $fontSha) { throw "Pinned Noto Sans CJK TC font SHA-256 mismatch." }

$env:PATH = "$nodeDir;$env:PATH"
$conv = Join-Path $fontDir "node_modules\lv_font_conv\lv_font_conv.js"
if (-not (Test-Path $conv)) {
    & $npmCmd install --prefix $fontDir --no-save --ignore-scripts --no-audit --no-fund --cache (Join-Path $fontDir "npm-cache") "lv_font_conv@1.5.3"
    if ($LASTEXITCODE -ne 0) { throw "Pinned lv_font_conv installation failed." }
}
$pythonLib = Join-Path $fontDir "python"
if (-not (Test-Path (Join-Path $pythonLib "fontTools"))) {
    & python -m pip install --disable-pip-version-check --no-warn-script-location --no-cache-dir --target $pythonLib "fonttools==4.59.2"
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
if ($CleanupTools) { Remove-FontTools } else { Write-Host "Tools kept (-CleanupTools:`$false); remove them with -CleanupOnly." }
