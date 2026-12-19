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

  After a run, successful or not, the installed tools are removed (on by default; -NoCleanup keeps them):
  .cache/v2/tools and node_modules, python and npm-cache under .cache/v2/noto-tc-font-build. Kept: the generated .c,
  the OTF, the subset manifest and the symbol list. The cleanup deletes only those four fixed paths. Before deleting it
  walks every path segment from the filesystem root down to each target and refuses if any segment (the repository
  root, .cache, v2, noto-tc-font-build or an ancestor above them) or anything inside the target is a junction,
  symbolic link or other reparse point, or if the resolved target is not under the repository root. Nothing is deleted
  when any check refuses. An already generated font is accepted only if its SHA-256 equals the pin in
  config/v2/sources.json.
.PARAMETER NoCleanup
  Keep the installed tools after the run (cleanup is on by default). Remove them later with -CleanupOnly.
.PARAMETER CleanupOnly
  Only remove the installed tools (no download, no generation).
.EXAMPLE
  .\scripts\v2\Prepare-NotoTcFont.ps1
#>
[CmdletBinding()]
param(
    [switch]$NoCleanup,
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

$allowedToolDirs = @("tools", "noto-tc-font-build\node_modules", "noto-tc-font-build\python", "noto-tc-font-build\npm-cache")
function Test-DeleteTarget {
    # Returns @{ Status = "ok"|"absent"|"refused"; Reason = ...; Path = full path }. Deletes nothing.
    # Walks EVERY segment from the filesystem root down to the target (inclusive); a junction, symbolic link or other
    # reparse point anywhere on that path (the repository root and the ancestors above it included) is refused.
    param([string]$Root, [string]$Relative)
    if ($allowedToolDirs -notcontains $Relative) { return @{ Status = "refused"; Reason = "'$Relative' is not one of the fixed cleanup paths"; Path = $Relative } }
    $rootFull = [IO.Path]::GetFullPath($Root).TrimEnd('\')
    $target = [IO.Path]::GetFullPath((Join-Path $rootFull (Join-Path ".cache\v2" $Relative)))
    $expected = $rootFull + "\.cache\v2\" + $Relative
    if ($target -ne $expected -or -not $target.StartsWith($rootFull + "\", [StringComparison]::OrdinalIgnoreCase)) {
        return @{ Status = "refused"; Reason = "$target resolves outside the repository root $rootFull"; Path = $target }
    }
    $prefix = [IO.Path]::GetPathRoot($target)
    $current = $prefix
    foreach ($segment in $target.Substring($prefix.Length).Split('\')) {
        $current = Join-Path $current $segment
        $item = Get-Item -LiteralPath $current -Force -ErrorAction SilentlyContinue
        if ($null -eq $item) { return @{ Status = "absent"; Reason = "$current does not exist"; Path = $target } }
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            return @{ Status = "refused"; Reason = "$current is a junction or symbolic link (reparse point) on the path to the cleanup target"; Path = $target }
        }
        if (-not $item.PSIsContainer) { return @{ Status = "refused"; Reason = "$current is not a directory"; Path = $target } }
    }
    # Subtree: walk by hand and never descend into a reparse point.
    $bytes = [long]0
    $pending = New-Object System.Collections.Generic.Stack[IO.DirectoryInfo]
    $pending.Push((New-Object IO.DirectoryInfo $target))
    while ($pending.Count -gt 0) {
        $dir = $pending.Pop()
        foreach ($entry in $dir.GetFileSystemInfos()) {
            if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                return @{ Status = "refused"; Reason = "$target contains a junction or symbolic link ($($entry.FullName))"; Path = $target }
            }
            if ($entry -is [IO.DirectoryInfo]) { $pending.Push($entry) } else { $bytes += $entry.Length }
        }
    }
    return @{ Status = "ok"; Reason = ""; Path = $target; Bytes = $bytes }
}
function Remove-FontTools {
    # Checks all four targets first and deletes nothing if any refuses, so a refusal never leaves a half-cleaned cache.
    $plan = @($allowedToolDirs | ForEach-Object { Test-DeleteTarget -Root $repoRoot -Relative $_ })
    $refused = @($plan | Where-Object { $_.Status -eq "refused" })
    if ($refused.Count -gt 0) {
        foreach ($r in $refused) { Write-Host "Refusing to delete $($r.Path): $($r.Reason)" }
        throw "Cleanup refused ($($refused.Count) of $($plan.Count) paths unsafe); nothing was deleted. Remove the junction or symbolic link manually (rmdir on the link itself), then re-run -CleanupOnly."
    }
    foreach ($r in $plan) {
        if ($r.Status -eq "absent") { continue }
        Remove-Item -LiteralPath $r.Path -Recurse -Force -ErrorAction Stop
        if (Test-Path -LiteralPath $r.Path) { throw "Could not remove $($r.Path)." }
        Write-Host "Removed $($r.Path) ($($r.Bytes) bytes)"
    }
}
if ($CleanupOnly) { Remove-FontTools; return }
$pin = (Get-Content -Raw -LiteralPath (Join-Path $repoRoot "config\v2\sources.json") | ConvertFrom-Json).cjk_tc_font.generated_sha256
if (Test-Path -LiteralPath $out) {
    $have = (Get-FileHash -Algorithm SHA256 -LiteralPath $out).Hash.ToLowerInvariant()
    if ($have -ne $pin) { throw "Existing $out has SHA-256 $have, not the manifest pin $pin. Refusing to reuse it; delete it (or review it) and re-run." }
    Write-Host "Already generated, SHA-256 matches the pin: $out"; return
}
$originalPath = $env:PATH
$failed = $true
$cleanupError = $null
try {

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
    $gotSha = (Get-FileHash -Algorithm SHA256 -LiteralPath $out).Hash.ToLowerInvariant()
    if ($gotSha -ne $pin) { throw "Generated font SHA-256 $gotSha does not match the manifest pin $pin; the build will refuse it. Review before changing the pin." }
    Write-Host "Generated $out ($((Get-Item $out).Length) bytes). Licence: licenses/NotoSansCJKtc-OFL.txt"
    $failed = $false
}
finally {
    $env:PATH = $originalPath
    if (-not $NoCleanup) {
        # Also runs after a failure, but only through the checked helper (fixed paths, no reparse points).
        try { Remove-FontTools } catch { $cleanupError = $_; Write-Warning "Tool cleanup did not run: $($_.Exception.Message)" }
    }
    else { Write-Host "Tools kept (-NoCleanup); remove them with -CleanupOnly." }
}
if ($cleanupError -and -not $failed) { throw $cleanupError }
