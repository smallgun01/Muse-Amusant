# Bench session toolkit (`scripts/v2/session/`)

Tools the owner runs for a hardware session on the StickS3. Docs and scripts only; they are not part of any firmware image. The restore side is `scripts/v2/restore/` ([`restore-test.md`](restore-test.md)); the record of the sessions that used these tools is [`gate-g1.md`](gate-g1.md).

Run each script as `powershell -NoProfile -ExecutionPolicy Bypass -File <script> <args>`. `<BACKUP_DIR>` is a folder you choose outside the repository. All scripts default to `-Port COM5` and `-IdfExport C:\esp\v6.0.3\esp-idf\export.ps1`, the pinned install of [`toolchain.md`](toolchain.md); both are parameters. Every script has `-DryRun`, which checks and prints the commands without opening the port (`Flash-Image.ps1` runs `esptool version` only).

| Tool | Purpose | Writes to the device |
| --- | --- | --- |
| `Backup-Flash.ps1 -OutDir <BACKUP_DIR>` | Two reads of the whole 8 MiB flash, SHA-256 compare, sidecar `<name>.sha256.txt`. Run before every flash. | No |
| `Flash-Image.ps1 -BuildDir <dir> -Expected*Sha256 ... -Backup <file>` | Flashes bootloader, partition table, otadata and app from one build directory. | Yes, after you type `FLASH` |
| `Capture.ps1 -Tag <name> [-Duration s] [-Send words]` | Listen-only serial capture (`capture.py`), then the redacted summary (`summarize.py`). | Only the allowed read-only words |
| `summarize.py <raw.log>` | Prints key lines with MAC, IP, Wi-Fi name, ids and tokens replaced. | No |

## Safety rules (enforced by the scripts and by `tests/v2/test_session_tools.py`)

- **Flash:** `flasher_args.json` must list exactly 0x0, 0x10000, 0x1d000 and 0x20000, so nothing can reach NVS (0x11000-0x1CFFF) or phy_init (0x1F000). Each file has a size cap, the three small files must match the pinned SHA-256, and the app must match `-ExpectedAppSha256`. No erase command is built.
- **Backup gate:** `-Backup` must be 8 MiB, written within `-MaxBackupAgeMinutes` (default 60), and its SHA-256 must equal `-BackupSha256` or the sidecar value.
- **Confirmation:** the flash starts only after you type `FLASH` (case-sensitive).
- **Port:** every script refuses to run if an esptool, monitor, listener or capture process may hold the serial port.
- **Backup location:** `Backup-Flash.ps1` refuses an `-OutDir` inside the repository (except the git-ignored `.cache`). A backup holds the Wi-Fi password, pairing data and tokens.
- **Capture:** the port opens with DTR and RTS low (no reset). `--send` accepts only `>amusant.diag`, `>amusant.ir status` and `>amusant.ir cancel`; learn and send are typed by the owner.
- **Raw logs** go to git-ignored `.cache/v2/evidence/session/` and can hold the Wi-Fi name, BSSID and device ids. Only `summarize.py` output goes into documents.

## Known limits

- `Flash-Image.ps1` does not compare the chip identity with a device-identity record; `Restore-Image.ps1` does (`scripts/v2/restore/Get-DeviceIdentity.ps1`). `Backup-Flash.ps1` does not write that record. Take it separately when you take a backup you may want to restore.
- `Backup-Flash.ps1 -Name` should be a plain file name.
- The summary patterns are tuned to the log lines of the current firmware; check a summary before pasting it.
