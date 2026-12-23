<#
.SYNOPSIS
  Gate session: flash one build directory (bootloader, partition table, otadata, app)
  to the StickS3. FOR THE OWNER TO RUN. Never touches NVS; never erases anything beyond
  the sectors esptool rewrites for those four files.

.DESCRIPTION
  Refuses to run unless ALL of these hold:
    - flasher_args.json lists exactly the four files at 0x0, 0x10000, 0x1d000, 0x20000
      (so nothing can overlap nvs 0x11000-0x1CFFF or phy_init 0x1F000) and each exists;
    - each file is within its size cap and the three small files match their expected SHA-256;
    - the SHA-256 of the app bin equals -ExpectedAppSha256;
    - -Backup is an 8 MiB file, written within the last -MaxBackupAgeMinutes (default 60),
      whose SHA-256 equals -BackupSha256 (or the value in <backup>.sha256.txt written by
      Backup-Flash.ps1);
    - no esptool / listener / monitor process may hold the port.
  Then asks you to type FLASH (case-sensitive), and runs
    write  : write-flash <flash args of flasher_args.json> 0x0 .. 0x10000 .. 0x1d000 .. 0x20000 ..
             --before default-reset --after no-reset
    verify1: verify-flash of bootloader, partition table and app (--before default-reset --after no-reset)
    verify2: verify-flash of otadata only (--before no-reset --after watchdog-reset). It is
             informational: a mismatch after the app has booted once is EXPECTED (the app
             rewrites otadata); here the chip has not booted yet, so it should match.
  RESULT: PASS needs write and verify1 to succeed. The final watchdog reset boots the new image.
  Pairing: NVS is not written. In the gate sessions, flashing Beta and BetaRail over a paired
  device kept the pairing (setup=done, no re-pair; docs/v2/gate-g1.md sections 4.2 and 4.5). That is
  all that was measured: a re-pair is not guaranteed to be unnecessary for other images or after
  the server revokes the device (G0 R13, docs/v2/gate-g0.md section 7.2).
  Log: <LogDir>\flash-<timestamp>.log (esptool MAC lines are not written).

  -DryRun runs every check and prints the esptool commands; it runs `esptool version`
  only, never opens the port, and skips the FLASH prompt.

  Parameters:
    -BuildDir            build directory that holds flasher_args.json (required)
    -ExpectedAppSha256   full SHA-256 (64 hex) of the app bin, taken from the build report of the image
                         you flash (required). docs/v2/gate-g1.md section 3 lists only SHORT hashes
                         (first 8 hex) of the images used in the gate sessions; they are not enough here.
    -ExpectedBootloaderSha256, -ExpectedPartitionTableSha256, -ExpectedOtadataSha256
                         full SHA-256 of the other three files, also from the build report (required;
                         docs/v2/gate-g1.md section 3 and docs/v2/session-toolkit.md "Flash" rules).
                         File sizes are capped too: 0x10000, 0x1000, 0x2000, app 0x3E0000.
                         Every value is checked to be exactly 64 hex characters.
    -Backup              path of the fresh backup .bin from Backup-Flash.ps1 (required)
    -BackupSha256        optional; defaults to the sidecar value
    -MaxBackupAgeMinutes default 60
    -Port, -IdfExport, -LogDir  as in Restore-Image.ps1 (defaults COM5 (COM<n> only), C:\esp\v6.0.3\esp-idf\export.ps1,
                                <repo>\.cache\v2\evidence\session). -LogDir inside the repository is
                                refused unless it is under .cache.
    -DryRun

.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\v2\session\Flash-Image.ps1 -BuildDir <BUILD_DIR> -ExpectedAppSha256 <64-hex> -ExpectedBootloaderSha256 <64-hex> -ExpectedPartitionTableSha256 <64-hex> -ExpectedOtadataSha256 <64-hex> -Backup <BACKUP_DIR>\<name>.bin -DryRun
#>
param(
    [Parameter(Mandatory = $true)][string]$BuildDir,
    [Parameter(Mandatory = $true)][string]$ExpectedAppSha256,
    [Parameter(Mandatory = $true)][string]$ExpectedBootloaderSha256,
    [Parameter(Mandatory = $true)][string]$ExpectedPartitionTableSha256,
    [Parameter(Mandatory = $true)][string]$ExpectedOtadataSha256,
    [Parameter(Mandatory = $true)][string]$Backup,
    [string]$BackupSha256,
    [int]$MaxBackupAgeMinutes = 60,
    [string]$Port = 'COM5',
    [string]$IdfExport = 'C:\esp\v6.0.3\esp-idf\export.ps1',
    [string]$LogDir,
    [switch]$DryRun
)
$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $here))
# True when the full path of $child is $parent or lies below it.
function Test-Inside([string]$child, [string]$parent) {
    $sep = [IO.Path]::DirectorySeparatorChar
    $c = [IO.Path]::GetFullPath($child).TrimEnd($sep, [IO.Path]::AltDirectorySeparatorChar) + $sep
    $p = [IO.Path]::GetFullPath($parent).TrimEnd($sep, [IO.Path]::AltDirectorySeparatorChar) + $sep
    return $c.StartsWith($p, [StringComparison]::OrdinalIgnoreCase)
}
# -LogDir: inside the repository only under the git-ignored .cache; checked before anything is created.
if (-not $LogDir) { $LogDir = Join-Path (Join-Path (Join-Path (Join-Path $repo '.cache') 'v2') 'evidence') 'session' }
$logFull = [IO.Path]::GetFullPath($LogDir)
if ((Test-Inside $logFull $repo) -and -not (Test-Inside $logFull (Join-Path $repo '.cache'))) {
    Write-Host "FAIL: -LogDir $logFull is inside the repository but outside .cache; use .cache or a folder outside the repo"
    Write-Host 'RESULT: FAIL'
    exit 1
}
New-Item -ItemType Directory -Path $logFull -Force | Out-Null
$log = Join-Path $logFull ("flash-{0}{1}.log" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $(if ($DryRun) { '-dryrun' } else { '' }))
function Say([string]$m) { $m | Tee-Object -FilePath $log -Append | Out-Host }
function Fail([string]$m) { Say "FAIL: $m"; Say 'RESULT: FAIL'; exit 1 }

Say "### Flash-Image $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') dryrun=$([bool]$DryRun) port=$Port"

# 0. every value that reaches esptool comes from a fixed list, a validated pattern or a resolved path
#    inside the build directory; the argument lists are arrays (never one joined string).
if ($Port -cnotmatch '^COM[0-9]{1,3}\z') { Fail "-Port '$Port' is not allowed (expected COM<n>)" }
if ($BackupSha256 -and $BackupSha256.Trim().ToLowerInvariant() -cnotmatch '^[0-9a-f]{64}\z') { Fail '-BackupSha256 must be exactly 64 hex characters' }
foreach ($e in @('ExpectedAppSha256', 'ExpectedBootloaderSha256', 'ExpectedPartitionTableSha256', 'ExpectedOtadataSha256')) {
    if ((Get-Variable -Name $e -ValueOnly).Trim().ToLowerInvariant() -cnotmatch '^[0-9a-f]{64}\z') { Fail "-$e must be exactly 64 hex characters" }
}

# 1. flasher_args.json: exactly the four allowed files
try { $buildFull = (Resolve-Path -LiteralPath $BuildDir -ErrorAction Stop).ProviderPath } catch { Fail "BuildDir not found: $BuildDir" }
$fa = Join-Path $buildFull 'flasher_args.json'
if (-not (Test-Path -LiteralPath $fa -PathType Leaf)) { Fail "flasher_args.json not found in $buildFull" }
$faRaw = Get-Content -LiteralPath $fa -Raw
try { $fargs = $faRaw | ConvertFrom-Json -ErrorAction Stop } catch { Fail 'flasher_args.json is not valid JSON' }
if (-not $fargs.flash_files) { Fail 'flasher_args.json has no flash_files' }
$allowed = [ordered]@{ '0x0' = 'bootloader'; '0x10000' = 'partition-table'; '0x1d000' = 'otadata'; '0x20000' = 'app' }
$props = @($fargs.flash_files.PSObject.Properties)
# a repeated key would be collapsed silently by the JSON parser: compare with the keys in the raw text
$ffm = [regex]::Match($faRaw, '"flash_files"\s*:\s*\{([^}]*)\}')
if (-not $ffm.Success) { Fail 'cannot read the flash_files block of flasher_args.json' }
$rawKeys = @([regex]::Matches($ffm.Groups[1].Value, '"([^"]*)"\s*:') | ForEach-Object { $_.Groups[1].Value })
if ($rawKeys.Count -ne $props.Count) { Fail "flash_files has repeated or unreadable keys ($($rawKeys.Count) in the text, $($props.Count) parsed); an offset may appear only once" }
$files = [ordered]@{}
foreach ($p in $props) {
    try { $off = ('0x{0:x}' -f [Convert]::ToInt64($p.Name, 16)) } catch { Fail "flash_files key '$($p.Name)' is not a hex offset" }
    if (-not $allowed.Contains($off)) { Fail "flash_files has an entry at $($p.Name) ($($p.Value)); only 0x0, 0x10000, 0x1d000, 0x20000 are allowed (never NVS)" }
    if ($files.Contains($off)) { Fail "flash_files lists offset $off more than once" }
    $rel = [string]$p.Value
    if (-not $rel -or [IO.Path]::IsPathRooted($rel) -or $rel.StartsWith('-')) { Fail "file name for $off is not a relative path inside the build directory: $rel" }
    $path = Join-Path $buildFull ($rel -replace '[\\/]', [string][IO.Path]::DirectorySeparatorChar)
    if (-not (Test-Inside $path $buildFull)) { Fail "file for $off resolves outside the build directory: $path" }
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { Fail "missing file for $off`: $path" }
    $files[$off] = [IO.Path]::GetFullPath($path)
}
if ($files.Count -ne 4) { Fail "flasher_args.json lists $($files.Count) files, expected 4" }
Say 'PASS: flasher_args.json = bootloader 0x0, partition table 0x10000, otadata 0x1d000, app 0x20000; no NVS; each offset once; files inside the build directory'
$fs = $fargs.flash_settings
if (-not $fs) { Fail 'flasher_args.json has no flash_settings' }
if (@('dio', 'dout', 'qio', 'qout', 'keep') -cnotcontains [string]$fs.flash_mode) { Fail "flash_mode '$($fs.flash_mode)' is not one of dio, dout, qio, qout, keep" }
if ([string]$fs.flash_freq -cnotmatch '^(keep|[0-9]{2,3}m)\z') { Fail "flash_freq '$($fs.flash_freq)' is not keep or <n>m" }
if ([string]$fs.flash_size -cnotmatch '^(keep|[0-9]{1,2}MB)\z') { Fail "flash_size '$($fs.flash_size)' is not keep or <n>MB" }
Say "flash settings: mode=$($fs.flash_mode) freq=$($fs.flash_freq) size=$($fs.flash_size)"

# 1b. size caps (each file must end before the next region: nothing may reach nvs 0x11000-0x1CFFF,
#     phy_init 0x1F000 or the next file) and pinned hashes of the three small files
$caps = [ordered]@{ '0x0' = 0x10000; '0x10000' = 0x1000; '0x1d000' = 0x2000; '0x20000' = 0x3E0000 }
foreach ($k in $caps.Keys) {
    $len = (Get-Item -LiteralPath $files[$k]).Length
    if ($len -le 0 -or $len -gt $caps[$k]) { Fail ('{0} file is {1} bytes; allowed 1..{2} (would overlap the next region)' -f $allowed[$k], $len, $caps[$k]) }
}
Say 'PASS: file sizes within caps (bootloader <= 0x10000, partition table <= 0x1000, otadata <= 0x2000, app <= 0x3E0000)'
$pinned = [ordered]@{ '0x0' = $ExpectedBootloaderSha256; '0x10000' = $ExpectedPartitionTableSha256; '0x1d000' = $ExpectedOtadataSha256 }
foreach ($k in $pinned.Keys) {
    $h = (Get-FileHash -Algorithm SHA256 -LiteralPath $files[$k]).Hash.ToLowerInvariant()
    if ($h -ne $pinned[$k].Trim().ToLowerInvariant()) { Fail ('{0} SHA-256 {1} does not equal expected {2}' -f $allowed[$k], $h, $pinned[$k]) }
}
Say 'PASS: bootloader, partition table and otadata SHA-256 equal the expected values'

# 2. app hash
$appSha = (Get-FileHash -Algorithm SHA256 -LiteralPath $files['0x20000']).Hash.ToLowerInvariant()
if ($appSha -ne $ExpectedAppSha256.Trim().ToLowerInvariant()) { Fail "app SHA-256 $appSha does not equal expected $ExpectedAppSha256" }
Say "PASS: app SHA-256 $appSha ($((Get-Item -LiteralPath $files['0x20000']).Length) bytes)"
foreach ($k in $files.Keys) { Say ("  {0,-8} {1} {2}" -f $k, (Get-FileHash -Algorithm SHA256 -LiteralPath $files[$k]).Hash.ToLowerInvariant().Substring(0, 16), (Split-Path -Leaf $files[$k])) }

# 3. fresh backup with a recorded hash
if (-not (Test-Path -LiteralPath $Backup -PathType Leaf)) { Fail "backup not found: $Backup" }
$bk = Get-Item -LiteralPath $Backup
if ($bk.Length -ne 8388608) { Fail "backup size $($bk.Length), expected 8388608" }
$age = ((Get-Date) - $bk.LastWriteTime).TotalMinutes
if ($age -gt $MaxBackupAgeMinutes -or $age -lt -5) { Fail ("backup is {0:N0} minutes old (limit {1}); take a fresh one with Backup-Flash.ps1" -f $age, $MaxBackupAgeMinutes) }
$want = $BackupSha256
if (-not $want) {
    $side = [IO.Path]::ChangeExtension($Backup, 'sha256.txt')  # <name>.bin -> <name>.sha256.txt
    if (-not (Test-Path -LiteralPath $side)) { Fail "no -BackupSha256 and no sidecar $side" }
    # fail closed: exactly one sha256= line, and its value is exactly 64 hex characters
    $shaLines = @(Get-Content -LiteralPath $side | Where-Object { $_ -like 'sha256=*' })
    if ($shaLines.Count -ne 1) { Fail "sidecar $side must hold exactly one sha256= line (found $($shaLines.Count))" }
    $want = ($shaLines[0] -replace '^sha256=', '').Trim()
}
$want = $want.Trim().ToLowerInvariant()
if ($want -cnotmatch '^[0-9a-f]{64}\z') { Fail 'the recorded backup SHA-256 is missing or is not exactly 64 hex characters; fail closed' }
$bsha = (Get-FileHash -Algorithm SHA256 -LiteralPath $Backup).Hash.ToLowerInvariant()
if ($bsha -ne $want) { Fail "backup SHA-256 $bsha does not equal the recorded $want" }
Say ("PASS: backup {0} ({1:N0} min old), SHA-256 {2}" -f $bk.Name, $age, $bsha)

# 4. environment, port holders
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

$flashOpts = @('--flash-mode', $fs.flash_mode, '--flash-freq', $fs.flash_freq, '--flash-size', $fs.flash_size)
$pairs = @(); foreach ($k in $files.Keys) { $pairs += @($k, $files[$k]) }
$common = @('--chip', 'esp32s3', '--port', $Port, '-b', '921600')
$writeArgs = $common + @('--before', 'default-reset', '--after', 'no-reset', 'write-flash') + $flashOpts + $pairs
$v1Pairs = @('0x0', $files['0x0'], '0x10000', $files['0x10000'], '0x20000', $files['0x20000'])
$verify1 = $common + @('--before', 'default-reset', '--after', 'no-reset', 'verify-flash') + $flashOpts + $v1Pairs
$verify2 = $common + @('--before', 'no-reset', '--after', 'watchdog-reset', 'verify-flash') + $flashOpts + @('0x1d000', $files['0x1d000'])
Say "write   : esptool $($writeArgs -join ' ')"
Say "verify1 : esptool $($verify1 -join ' ')"
Say "verify2 : esptool $($verify2 -join ' ')"
if ($DryRun) {
    Say 'DRY RUN: no esptool command was run (except version); the port was not opened.'
    Say 'RESULT: DRY-RUN PASS (all checks)'
    exit 0
}

# 5. confirmation
Write-Host ''
Write-Host "This WRITES bootloader, partition table, otadata and the app (SHA-256 $($appSha.Substring(0, 16))...) on $Port. NVS is not touched." -ForegroundColor Yellow
$ans = Read-Host 'Type FLASH to continue'
if ($ans -cne 'FLASH') { Say 'aborted by user; nothing written'; Say 'RESULT: NOT RUN'; exit 2 }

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
if ((Run-Esptool $writeArgs 'write-flash') -ne 0) { Fail 'write-flash failed. The chip may be in the ROM loader with a partial image: rerun this script, or restore from the verified backup (docs/v2/restore-test.md section 6, Owner commands).' }
Say 'PASS: write-flash'
if ((Run-Esptool $verify1 'verify-flash bootloader+partition-table+app') -ne 0) { Fail 'verify-flash failed: flash differs from the build. Do not use the device; rerun or restore.' }
Say 'PASS: verify-flash bootloader, partition table, app'
$c2 = Run-Esptool $verify2 'verify-flash otadata (informational)'
if ($c2 -eq 0) { Say 'otadata equals the build (chip had not booted yet).' }
else { Say 'NOTE: otadata verify failed or differs; expected only once the app has booted. The chip may still be in the ROM loader: press the power button / replug USB if the screen stays dark.' }
Say 'RESULT: PASS (new image written and verified; the device boots it after the watchdog reset)'
exit 0
