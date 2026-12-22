<#
.SYNOPSIS
  Gate session: start the listen-only serial capture (capture.py) with the ESP-IDF Python
  environment (pyserial). Writes nothing to the device unless -Send is given.

.DESCRIPTION
  Refuses to run while an esptool / monitor / other capture process may hold the port.
  Raw log: <repo>\.cache\v2\evidence\session\<tag>-<time>.raw.log (git-ignored; may hold the
  Wi-Fi name and ids; never commit or paste it). After the run the script prints the
  redacted summary (summarize.py), which is what goes into docs/v2/gate-g1.md.

  -Send (optional, WIRED console only): types read-only bench words once after the port
  opens. Allowed: ">amusant.diag", ">amusant.ir status", ">amusant.ir cancel". The owner
  types learn/send words by hand.

  Parameters: -Tag (required, e.g. beta-boot; allowlist ^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$, no '..',
  must not end with '.'; anything else, including an empty value, is refused), -Port (COM<n>, default COM5), -Duration seconds (0 = until
  Ctrl+C), -Send, -IdfExport (C:\esp\v6.0.3\esp-idf\export.ps1), -DryRun (checks and prints
  the command; does not open the port).

.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\v2\session\Capture.ps1 -Tag beta-boot -Duration 120
#>
param(
    [Parameter(Mandatory = $true)][string]$Tag,
    [string]$Port = 'COM5',
    [double]$Duration = 0,
    [string[]]$Send,
    [string]$IdfExport = 'C:\esp\v6.0.3\esp-idf\export.ps1',
    [switch]$DryRun
)
$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
# Repo root, computed once: scripts\v2\session -> scripts\v2 -> scripts -> repo (three steps, the same
# as parents[3] of capture.py). The evidence folder below is the default of capture.py as well.
$repo = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $here))
$evDir = Join-Path (Join-Path (Join-Path (Join-Path $repo '.cache') 'v2') 'evidence') 'session'
function Fail([string]$m) { Write-Host "FAIL: $m"; exit 1 }
# Tag allowlist: 1-64 characters, starts with a letter or digit, no separator, colon, drive letter or '..'.
# \z (not $) so that a trailing newline cannot slip through.
function Test-SafeName([string]$s) {
    return ($s -cmatch '^[A-Za-z0-9][A-Za-z0-9._-]{0,63}\z') -and (-not $s.Contains('..')) -and (-not $s.EndsWith('.'))
}
if (-not (Test-SafeName $Tag)) { Fail "-Tag '$Tag' is not allowed: use 1-64 characters of A-Z a-z 0-9 . _ - (start with a letter or digit; no path separator, colon or '..')" }
if ($Port -cnotmatch '^COM[0-9]{1,3}\z') { Fail "-Port '$Port' is not allowed (expected COM<n>)" }
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
if (-not (Test-Path -LiteralPath $IdfExport -PathType Leaf)) { Fail "ESP-IDF export script not found: $IdfExport" }
. $IdfExport *> $null
$env:PYTHONIOENCODING = 'utf-8'
$holders = Get-CimInstance Win32_Process |
    Where-Object { $_.ProcessId -ne $PID -and $_.CommandLine -match 'capture\.py|listen[^\\/ ]*\.py|esptool|idf_monitor|idf\.py.*monitor' }
if ($holders) {
    $holders | ForEach-Object { Write-Host "  possible port holder: PID $($_.ProcessId) $($_.Name)" }
    Fail 'another process may hold the serial port; close it first'
}
$py = @((Join-Path $here 'capture.py'), '--port', $Port, '--tag', $Tag, '--duration', "$Duration", '--out-dir', $evDir)
foreach ($s in $Send) { $py += @('--send', $s) }
Write-Host "python $($py -join ' ')"
if ($DryRun) { Write-Host 'DRY RUN: the port was not opened.'; exit 0 }
$before = Get-Date
& python @py
$captureExit = $LASTEXITCODE
$newest = Get-ChildItem -LiteralPath $evDir -Filter "$Tag-*.raw.log" -ErrorAction SilentlyContinue |
    Where-Object { $_.LastWriteTime -ge $before.AddSeconds(-5) } | Sort-Object LastWriteTime | Select-Object -Last 1
if ($newest) { & python (Join-Path $here 'summarize.py') $newest.FullName }
else {
    Write-Host "WARNING: no raw log '$Tag-*.raw.log' found in $evDir (capture.py exit code $captureExit); no summary was printed."
    exit 1
}
