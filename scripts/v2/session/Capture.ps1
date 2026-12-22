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

  Parameters: -Tag (required, e.g. beta-boot), -Port (COM5), -Duration seconds (0 = until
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
function Fail([string]$m) { Write-Host "FAIL: $m"; exit 1 }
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
$py = @((Join-Path $here 'capture.py'), '--port', $Port, '--tag', $Tag, '--duration', "$Duration")
foreach ($s in $Send) { $py += @('--send', $s) }
Write-Host "python $($py -join ' ')"
if ($DryRun) { Write-Host 'DRY RUN: the port was not opened.'; exit 0 }
$before = Get-Date
& python @py
$newest = Get-ChildItem (Join-Path (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $here)))) '.cache\v2\evidence\session') -Filter "$Tag-*.raw.log" -ErrorAction SilentlyContinue |
    Where-Object { $_.LastWriteTime -ge $before.AddSeconds(-5) } | Sort-Object LastWriteTime | Select-Object -Last 1
if ($newest) { & python (Join-Path $here 'summarize.py') $newest.FullName }
