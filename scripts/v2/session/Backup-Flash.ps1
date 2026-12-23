<#
.SYNOPSIS
  Gate session step: read-only double read of the whole 8 MiB flash with a SHA-256
  compare. Writes nothing to the device. Run before every flash.

.DESCRIPTION
  Same sequence as the G0 backup (docs/v2/restore-test.md section 1):
    read 1: --before default-reset --after no-reset   (app does not boot, NVS stays as is)
    read 2: --before no-reset      --after watchdog-reset (boots the app once)
  Both files must have equal SHA-256. The second file is deleted after the compare.
  A sidecar <name>.sha256.txt (hash, size, UTC time) is written next to the backup;
  Flash-Image.ps1 reads it as the recorded hash.
  Refuses to run if an esptool / listener / monitor process may hold the port, or if
  -OutDir is inside this repository (outside .cache): the backup holds the Wi-Fi
  password, pairing credentials and tokens, so it must never be committable.

  -DryRun checks the environment and the port holders and prints the commands; it runs no
  esptool read and does not open the port.

  Parameters:
    -OutDir     directory for the backup (required; keep it private, outside the repo)
    -Name       base file name (default sticks3_session_<yyyyMMdd-HHmm>_8MB). Allowlist
                ^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$, no '..', must not end with '.'; anything
                else (including an explicit empty or blank value) is refused. The
                resolved output paths must stay inside -OutDir.
    -Port       serial port, COM<n> only (default COM5)
    -IdfExport  ESP-IDF v6.0.3 export.ps1 (default C:\esp\v6.0.3\esp-idf\export.ps1)
    -DryRun

.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\v2\session\Backup-Flash.ps1 -OutDir <BACKUP_DIR>
#>
param(
    [Parameter(Mandatory = $true)][string]$OutDir,
    [string]$Name,
    [string]$Port = 'COM5',
    [string]$IdfExport = 'C:\esp\v6.0.3\esp-idf\export.ps1',
    [switch]$DryRun
)
$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $here))
# Only an omitted -Name gets the default. An explicit empty or whitespace-only -Name is not replaced: it
# fails the allowlist below, before the ESP-IDF script, esptool or any directory is touched.
if (-not $PSBoundParameters.ContainsKey('Name')) { $Name = 'sticks3_session_{0}_8MB' -f (Get-Date -Format 'yyyyMMdd-HHmm') }
function Say([string]$m) { Write-Host $m }
function Fail([string]$m) { Say "FAIL: $m"; Say 'RESULT: FAIL'; exit 1 }
# Name allowlist: 1-64 characters, starts with a letter or digit, no separator, colon, drive letter or '..'.
# \z (not $) so that a trailing newline cannot slip through.
function Test-SafeName([string]$s) {
    return ($s -cmatch '^[A-Za-z0-9][A-Za-z0-9._-]{0,63}\z') -and (-not $s.Contains('..')) -and (-not $s.EndsWith('.'))
}
# True when the full path of $child is $parent or lies below it.
function Test-Inside([string]$child, [string]$parent) {
    $sep = [IO.Path]::DirectorySeparatorChar
    $c = [IO.Path]::GetFullPath($child).TrimEnd($sep, [IO.Path]::AltDirectorySeparatorChar) + $sep
    $p = [IO.Path]::GetFullPath($parent).TrimEnd($sep, [IO.Path]::AltDirectorySeparatorChar) + $sep
    return $c.StartsWith($p, [StringComparison]::OrdinalIgnoreCase)
}
if (-not (Test-SafeName $Name)) { Fail "-Name '$Name' is not allowed: use 1-64 characters of A-Z a-z 0-9 . _ - (start with a letter or digit; no path separator, colon or '..')" }
if ($Port -cnotmatch '^COM[0-9]{1,3}\z') { Fail "-Port '$Port' is not allowed (expected COM<n>)" }

# the backup holds secrets: never inside the repository (except the git-ignored .cache)
$outFull = [IO.Path]::GetFullPath($OutDir)
if ((Test-Inside $outFull $repo) -and -not (Test-Inside $outFull (Join-Path $repo '.cache'))) {
    Fail "OutDir $outFull is inside the repository; use a private directory outside it (or .cache)"
}
$f1 = Join-Path $outFull ($Name + '.bin')
$f2 = Join-Path $outFull ($Name + '.read2.tmp.bin')
$side = Join-Path $outFull ($Name + '.sha256.txt')
# fail closed: every file written must resolve to a place directly inside the verified OutDir
foreach ($p in @($f1, $f2, $side)) {
    if (-not (Test-Inside $p $outFull) -or ([IO.Path]::GetFullPath((Split-Path -Parent $p)).TrimEnd('\', '/') -ine $outFull.TrimEnd('\', '/'))) { Fail "output path $p escapes $outFull" }
}
New-Item -ItemType Directory -Path $outFull -Force | Out-Null
if ((Test-Path -LiteralPath $f1) -or (Test-Path -LiteralPath $side)) { Fail "$f1 or its sidecar already exists; choose another -Name" }

Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
if (-not (Test-Path -LiteralPath $IdfExport -PathType Leaf)) { Fail "ESP-IDF export script not found: $IdfExport" }
. $IdfExport *> $null
$env:PYTHONIOENCODING = 'utf-8'
if (-not (Get-Command esptool -ErrorAction SilentlyContinue)) { Fail 'esptool not found after export.ps1' }
Say "esptool: $(& esptool version 2>&1 | Select-Object -Last 1)"

$holders = Get-CimInstance Win32_Process |
    Where-Object { $_.ProcessId -ne $PID -and $_.CommandLine -match 'listen[^\\/ ]*\.py|capture\.py|esptool|idf_monitor|idf\.py.*monitor' }
if ($holders) {
    $holders | ForEach-Object { Say "  possible port holder: PID $($_.ProcessId) $($_.Name)" }
    Fail 'another process may hold the serial port; close it first'
}
Say 'PASS: no listener/esptool/monitor process running'

$r1 = @('--chip', 'esp32s3', '--port', $Port, '-b', '921600', '--before', 'default-reset', '--after', 'no-reset', 'read-flash', '0x0', '0x800000', $f1)
$r2 = @('--chip', 'esp32s3', '--port', $Port, '-b', '921600', '--before', 'no-reset', '--after', 'watchdog-reset', 'read-flash', '0x0', '0x800000', $f2)
Say "read 1: esptool $($r1 -join ' ')"
Say "read 2: esptool $($r2 -join ' ')"
if ($DryRun) {
    Say 'DRY RUN: no read was run; the port was not opened.'
    Say 'RESULT: DRY-RUN PASS'
    exit 0
}

function Run-Read([string[]]$argv, [string]$label) {
    Say "### $label $(Get-Date -Format 'HH:mm:ss')"
    & esptool @argv 2>&1 | ForEach-Object { if ("$_" -notmatch '^\s*MAC:') { Write-Host "$_" } }
    return $LASTEXITCODE
}
if ((Run-Read $r1 'read 1') -ne 0) { Fail 'read 1 failed (the chip may be in the ROM loader; rerun)' }
if ((Run-Read $r2 'read 2') -ne 0) { Fail 'read 2 failed; the first file is NOT a verified backup (the chip may be in the ROM loader)' }
$s1 = (Get-FileHash -Algorithm SHA256 -LiteralPath $f1).Hash.ToLowerInvariant()
$s2 = (Get-FileHash -Algorithm SHA256 -LiteralPath $f2).Hash.ToLowerInvariant()
$n1 = (Get-Item -LiteralPath $f1).Length
$n2 = (Get-Item -LiteralPath $f2).Length
if ($n1 -ne 8388608 -or $n2 -ne 8388608) { Fail "sizes $n1 / $n2, expected 8388608" }
if ($s1 -ne $s2) { Fail "the two reads differ ($s1 vs $s2); the second file is kept as $f2 for inspection" }
Remove-Item -LiteralPath $f2 -Force
@("sha256=$s1", "bytes=$n1", "utc=$((Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'))", "file=$Name.bin") | Set-Content -LiteralPath $side -Encoding ascii
Say "PASS: two reads equal, SHA-256 $s1"
Say "Backup : $f1"
Say "Sidecar: $side"
Say 'RESULT: PASS (keep this file private: it holds Wi-Fi, pairing and token data)'
exit 0
