#Requires -Version 5.1
<#
  Read-only full-flash backup of existing firmware on M5Stack StickS3.
  Nothing is erased or flashed. Keep backups private: they may include secrets.
  Requires Python + esptool and a USB COM port.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern("^COM[0-9]+$")]
    [string]$Port
)

$ErrorActionPreference = "Stop"
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$backupDir = Join-Path $repoRoot "backups"
$flashBytes = 0x800000

if (-not (Get-Command py -ErrorAction SilentlyContinue)) {
    throw "Windows Python launcher py is required."
}
New-Item -ItemType Directory -Path $backupDir -Force | Out-Null

Write-Host "Checking StickS3 chip / flash via $Port ..."
& py -m esptool --chip esp32s3 --port $Port flash-id
if ($LASTEXITCODE -ne 0) { throw "Flash ID failed. Check COM port and USB cable." }

# The security info command is intentionally non-destructive. If unsupported,
# stop and inspect esptool version rather than guessing flash/restore safety.
Write-Host "Checking security status (read-only) ..."
& py -m esptool --chip esp32s3 --port $Port get-security-info
if ($LASTEXITCODE -ne 0) { throw "Security query failed; stop before any firmware write." }

$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$one = Join-Path $backupDir "flash-$stamp-1.bin"
$two = Join-Path $backupDir "flash-$stamp-2.bin"

Write-Host "Reading complete 8MB flash, pass 1 ..."
& py -m esptool --chip esp32s3 --port $Port read-flash 0x0 0x800000 $one
if ($LASTEXITCODE -ne 0) { throw "Backup read #1 failed." }
Write-Host "Reading complete 8MB flash, pass 2 ..."
& py -m esptool --chip esp32s3 --port $Port read-flash 0x0 0x800000 $two
if ($LASTEXITCODE -ne 0) { throw "Backup read #2 failed." }

foreach ($path in @($one, $two)) {
    if ((Get-Item $path).Length -ne $flashBytes) { throw "Backup wrong size: $path" }
}
$hash1 = (Get-FileHash $one -Algorithm SHA256).Hash
$hash2 = (Get-FileHash $two -Algorithm SHA256).Hash
if ($hash1 -ne $hash2) { throw "Backups differ! Do NOT flash this device." }
Write-Host "BACKUP PASS: two complete 8MB reads have identical SHA-256."
Write-Host "SHA256: $hash1"
Write-Host "Original: $one"
Write-Host "Verification copy: $two"
Write-Host "Backups are SECRET: never commit, upload, or share them."
Write-Host "Next gate: manually review security output and ensure exact recovery plan before flashing."
