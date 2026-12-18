<#
.SYNOPSIS
  Reads the identity of the ESP32-S3 on a serial port (read-only) and writes the local
  device-identity record that Restore-Image.ps1 checks before it writes anything.
  FOR THE OWNER TO RUN, with the device that a backup came from connected.
.DESCRIPTION
  Runs two read-only esptool commands (esptool 5.7): `esptool read-mac` and `esptool flash-id`.
  Neither writes or erases anything. The device is left in the ROM loader (--after no-reset);
  unplug and replug it, or run a watchdog reset, to boot it again.
  The record (JSON: MAC address, chip type and revision, flash manufacturer/device id and size,
  optional backup SHA-256) is written to -Out, which must be OUTSIDE this repository, next to
  the backup it belongs to. Nothing is printed except "written": the values are never shown,
  logged or committed. A later PR's Backup-Flash.ps1 is meant to write the same record next to
  every backup it takes; until then this script is the way to create it.
  -DryRun prints the two esptool commands and the output path and touches nothing.
.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\v2\restore\Get-DeviceIdentity.ps1 -Out <BACKUP_DIR>\device-identity.json -ImageSha256 <hex>
#>
param(
    [Parameter(Mandatory = $true)][string]$Out,
    [string]$Port = 'COM5',
    [string]$ImageSha256,
    [string]$IdfExport = 'C:\esp\v6.0.3\esp-idf\export.ps1',
    [switch]$Force,
    [switch]$DryRun
)
$ErrorActionPreference = 'Continue'   # native stderr must not abort; exit codes are checked
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$identityPy = Join-Path $here 'device_identity.py'
$macArgs = @('--chip', 'esp32s3', '--port', $Port, '--before', 'default-reset', '--after', 'no-reset', 'read-mac')
$flashIdArgs = @('--chip', 'esp32s3', '--port', $Port, '--before', 'default-reset', '--after', 'no-reset', 'flash-id')
Write-Host "read-only: esptool $($macArgs -join ' ')"
Write-Host "read-only: esptool $($flashIdArgs -join ' ')"
Write-Host "record   : $Out (must be outside the repository)"
if ($DryRun) { Write-Host 'DRY RUN: no esptool command was run; the device was not touched.'; exit 0 }
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
if (-not (Test-Path -LiteralPath $IdfExport -PathType Leaf)) { Write-Host "FAIL: ESP-IDF export script not found: $IdfExport"; exit 1 }
. $IdfExport *> $null
$env:PYTHONIOENCODING = 'utf-8'
if (-not (Get-Command esptool -ErrorAction SilentlyContinue)) { Write-Host 'FAIL: esptool not found after export.ps1'; exit 1 }
$macTmp = [IO.Path]::GetTempFileName()
$flashTmp = [IO.Path]::GetTempFileName()
try {
    foreach ($job in @(@{ Args = $macArgs; Out = $macTmp; Name = 'read-mac' }, @{ Args = $flashIdArgs; Out = $flashTmp; Name = 'flash-id' })) {
        & esptool @($job.Args) *> $job.Out
        if ($LASTEXITCODE -ne 0) { Write-Host "FAIL: esptool $($job.Name) exit code $LASTEXITCODE"; exit 1 }
    }
    $writeArgs = @('write', '--out', $Out, '--read-mac-output', $macTmp, '--flash-id-output', $flashTmp)
    if ($ImageSha256) { $writeArgs += @('--image-sha256', $ImageSha256) }
    if ($Force) { $writeArgs += '--force' }
    & python $identityPy @writeArgs
    exit $LASTEXITCODE
} finally {
    Remove-Item -LiteralPath $macTmp, $flashTmp -Force -ErrorAction SilentlyContinue
}
