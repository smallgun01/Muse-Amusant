<#
.SYNOPSIS
  Task 3 (G0) round-trip restore: write an 8 MiB whole-flash backup to the StickS3
  on the given serial port and verify it before the app boots. FOR THE OWNER TO RUN.

.DESCRIPTION
  Moved from .cache/v2/evidence/restore/ (G0 close-out); the logic is the one used
  for the G0 R2/R3 restores (docs/v2/restore-test.md). Only the ESP-IDF export path
  and the log directory became parameters.

  0. Device identity record (R1-2): -IdentityFile must point to a LOCAL JSON record, kept outside the
     repository, that was written when the backup was taken (Get-DeviceIdentity.ps1 in this directory, or
     Backup-Flash.ps1 of the session tools in a later PR). A missing, unreadable or incomplete record stops
     the script before anything else. -Yes does not skip this step.
  1. Unsets PYTHONPATH and dot-sources the ESP-IDF v6.0.3 export.ps1 (-IdfExport).
  2. Checks the image: SHA-256 equals -ExpectedSha256, size is exactly 8,388,608 bytes,
     and check_image.py passes (bootloader header, partition table, ota_0 app, otadata).
  3. Refuses to run if a listen*.py / esptool process may hold the port.
  3b. Reads the identity of the chip on -Port with two read-only esptool commands (`esptool read-mac`
     and `esptool flash-id`, esptool 5.7; no write, no erase) and compares MAC, chip type and revision,
     flash manufacturer/device id and flash size with the record. Any difference, or any field that cannot
     be read, refuses the write. The output names the fields only, never their values, and the raw esptool
     text goes to a temp file that is deleted. Not skippable (-Yes does not skip it).
  4. Asks you to type WRITE (skip with -Yes).
  5. esptool write-flash 0x0 <image> with --flash-mode/--flash-freq/--flash-size keep,
     --before default-reset --after no-reset (chip stays in the ROM loader;
     esptool checks the written data's hash itself).
  6. esptool verify-flash 0x0 <image>, --before default-reset --after watchdog-reset.
     default-reset over USB-Serial/JTAG enters the ROM loader again, so the app has
     not booted (and NVS still equals the image) when the verify runs. The watchdog
     reset at the end boots the restored image.
  7. Prints RESULT: PASS or RESULT: FAIL. Log: restore-<timestamp>.log in -LogDir
     (default: the git-ignored .cache/v2/evidence/restore/ of this repository; never
     inside scripts/). esptool's MAC lines are not written to the log.

  -DryRun runs steps 0-3 (record validated; no WRITE prompt), prints the identity fields it would
  compare and the esptool commands (identity reads and the two flash commands), but runs no esptool
  command and does not touch the device.

  Parameters and defaults:
    -Image, -ExpectedSha256  required; the backup and its recorded SHA-256
    -IdentityFile  required; local device-identity.json of the device the backup came from (outside the
                the repository). If the record also holds image_sha256 it must equal -ExpectedSha256
    -Port       serial port of the StickS3 (default COM5, the G0 bench port)
    -IdfExport  ESP-IDF v6.0.3 export.ps1 (default C:\esp\v6.0.3\esp-idf\export.ps1,
                the pinned install of docs/v2/toolchain.md)
    -LogDir     log directory (default <repo>\.cache\v2\evidence\restore)

.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\v2\restore\Restore-Image.ps1 -Image C:\path\img.bin -ExpectedSha256 <hex> -IdentityFile <BACKUP_DIR>\device-identity.json -DryRun
#>
param(
    [Parameter(Mandatory = $true)][string]$Image,
    [Parameter(Mandatory = $true)][string]$ExpectedSha256,
    [Parameter(Mandatory = $true)][string]$IdentityFile,
    [string]$Port = 'COM5',
    [string]$IdfExport = 'C:\esp\v6.0.3\esp-idf\export.ps1',
    [string]$LogDir,
    [switch]$DryRun,
    [switch]$Yes
)
$ErrorActionPreference = 'Continue'   # native stderr must not abort; exit codes are checked
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $LogDir) { $LogDir = Join-Path (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $here))) '.cache\v2\evidence\restore' }
New-Item -ItemType Directory -Path $LogDir -Force | Out-Null
$log = Join-Path $LogDir ("restore-{0}{1}.log" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $(if ($DryRun) { '-dryrun' } else { '' }))

function Say([string]$m) { $m | Tee-Object -FilePath $log -Append | Out-Host }
function Fail([string]$m) {
    Say "FAIL: $m"
    Say 'RESULT: FAIL'
    exit 1
}

Say "### Restore-Image $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') dryrun=$([bool]$DryRun) port=$Port"
Say "image=$Image"
# 0. Device identity record: validated before anything else; -Yes cannot skip it.
$identityPy = Join-Path $here 'device_identity.py'
if (-not (Test-Path -LiteralPath $IdentityFile -PathType Leaf)) {
    Fail 'identity record not found. Without it the target device cannot be checked, so nothing is written. Create it with Get-DeviceIdentity.ps1 while the device the backup came from is connected.'
}
$repoRootFull = (Resolve-Path (Join-Path $here '..\..\..')).Path
if ((Resolve-Path -LiteralPath $IdentityFile).Path.StartsWith($repoRootFull, [StringComparison]::OrdinalIgnoreCase)) {
    Fail 'the identity record is inside the repository; it holds the chip MAC address and must live outside it'
}
$recOut = & python $identityPy validate --record $IdentityFile 2>&1
$recCode = $LASTEXITCODE
$recOut | ForEach-Object { Say "  $_" }
if ($recCode -ne 0) { Fail 'identity record is not valid' }
Say 'PASS: identity record present and valid (values not shown)'

# 1. Environment
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
if (-not (Test-Path -LiteralPath $IdfExport -PathType Leaf)) { Fail "ESP-IDF export script not found: $IdfExport" }
. $IdfExport *> $null
$env:PYTHONIOENCODING = 'utf-8'
$esptool = Get-Command esptool -ErrorAction SilentlyContinue
if (-not $esptool) { Fail 'esptool not found after export.ps1' }
Say "esptool: $(& esptool version 2>&1 | Select-Object -Last 1) ($($esptool.Source))"

# 2. Image checks
if (-not (Test-Path -LiteralPath $Image -PathType Leaf)) { Fail "image not found: $Image" }
$size = (Get-Item -LiteralPath $Image).Length
if ($size -ne 8388608) { Fail "size is $size bytes, expected 8388608" }
Say "PASS: size 8388608 bytes"
$sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $Image).Hash.ToLowerInvariant()
if ($sha -ne $ExpectedSha256.Trim().ToLowerInvariant()) { Fail "SHA-256 $sha does not equal expected $ExpectedSha256" }
Say "PASS: SHA-256 $sha"
$chk = & python (Join-Path $here 'check_image.py') $Image 2>&1
$chkCode = $LASTEXITCODE
$chk | ForEach-Object { Say "  check_image: $_" }
if ($chkCode -ne 0) { Fail 'check_image.py reported a failure' }
Say 'PASS: check_image.py'

# 3. Port holders
$holders = Get-CimInstance Win32_Process |
    Where-Object { $_.ProcessId -ne $PID -and $_.CommandLine -match 'listen[^\\/ ]*\.py|esptool|idf_monitor|idf\.py.*monitor' }
if ($holders) {
    $holders | ForEach-Object { Say "  possible port holder: PID $($_.ProcessId) $($_.Name)" }
    Fail 'another process may hold the serial port; close it first'
}
Say 'PASS: no listener/esptool/monitor process running'

$writeArgs = @('--chip', 'esp32s3', '--port', $Port, '-b', '921600', '--before', 'default-reset', '--after', 'no-reset',
               'write-flash', '--flash-mode', 'keep', '--flash-freq', 'keep', '--flash-size', 'keep', '0x0', $Image)
$verifyArgs = @('--chip', 'esp32s3', '--port', $Port, '-b', '921600', '--before', 'default-reset', '--after', 'watchdog-reset',
                'verify-flash', '--flash-mode', 'keep', '--flash-freq', 'keep', '--flash-size', 'keep', '0x0', $Image)
$macArgs = @('--chip', 'esp32s3', '--port', $Port, '--before', 'default-reset', '--after', 'no-reset', 'read-mac')
$flashIdArgs = @('--chip', 'esp32s3', '--port', $Port, '--before', 'default-reset', '--after', 'no-reset', 'flash-id')
Say "identity (read-only): esptool $($macArgs -join ' ')"
Say "identity (read-only): esptool $($flashIdArgs -join ' ')"
Say "write : esptool $($writeArgs -join ' ')"
Say "verify: esptool $($verifyArgs -join ' ')"

if ($DryRun) {
    Say 'DRY RUN: would read the device identity (the two read-only commands above) and refuse the write on any difference from the record.'
    Say 'DRY RUN: no esptool command was run; the device was not touched.'
    Say 'RESULT: DRY-RUN PASS (image checks and identity record validation only; the device identity was NOT compared)'
    exit 0
}

# 3b. Identity of the chip on the port, read-only, compared with the record. Not skippable.
$macTmp = [IO.Path]::GetTempFileName()
$flashTmp = [IO.Path]::GetTempFileName()
try {
    foreach ($job in @(@{ Args = $macArgs; Out = $macTmp; Name = 'read-mac' }, @{ Args = $flashIdArgs; Out = $flashTmp; Name = 'flash-id' })) {
        & esptool @($job.Args) *> $job.Out
        if ($LASTEXITCODE -ne 0) { Fail "esptool $($job.Name) exit code $LASTEXITCODE; cannot verify which device is on $Port, so nothing is written" }
    }
    $idOut = & python $identityPy check --record $IdentityFile --read-mac-output $macTmp --flash-id-output $flashTmp --expect-sha256 $ExpectedSha256 2>&1
    $idCode = $LASTEXITCODE
    $idOut | ForEach-Object { Say "  $_" }
    if ($idCode -ne 0) { Fail "the device on $Port is not the one in the identity record; nothing was written" }
} finally {
    Remove-Item -LiteralPath $macTmp, $flashTmp -Force -ErrorAction SilentlyContinue
}
Say 'PASS: device identity equals the record'
# 4. Confirmation
if (-not $Yes) {
    Write-Host ''
    Write-Host 'This ERASES AND REWRITES THE WHOLE 8 MiB FLASH on' $Port '(bootloader, partition table, NVS, otadata, apps).' -ForegroundColor Yellow
    $ans = Read-Host 'Type WRITE to continue'
    if ($ans -cne 'WRITE') { Say 'aborted by user; nothing written'; Say 'RESULT: NOT RUN'; exit 2 }
}

function Run-Esptool([string[]]$argv, [string]$label) {
    $t = Get-Date
    Say "### $label start $($t.ToString('HH:mm:ss'))"
    & esptool @argv 2>&1 | ForEach-Object {
        $line = "$_"
        if ($line -notmatch '^\s*MAC:') { Add-Content -Path $log -Value $line }
        Write-Host $line
    }
    $code = $LASTEXITCODE
    Say "### $label exit=$code seconds=$([math]::Round(((Get-Date) - $t).TotalSeconds, 1))"
    return $code
}

# 5. Write (chip stays in the ROM loader afterwards)
$wc = Run-Esptool $writeArgs 'write-flash'
if ($wc -ne 0) {
    Fail "write-flash exit code $wc. The chip is still in the ROM loader. Do NOT power-cycle blindly: rerun this script, or ask for help."
}
Say 'PASS: write-flash (esptool hash check of written data)'

# 6. Verify before the app boots, then watchdog reset into the restored image
$vc = Run-Esptool $verifyArgs 'verify-flash'
if ($vc -ne 0) { Fail "verify-flash exit code $vc (flash differs from the image, or the connection failed)" }
Say 'PASS: verify-flash 0x0-0x7FFFFF equals the image'
Say 'RESULT: PASS (the device was reset with a watchdog and boots the restored image)'
exit 0
