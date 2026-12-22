# Bench session toolkit (`scripts/v2/session/`)

Tools the owner runs for a hardware session on the StickS3. Docs and scripts only; they are not part of any firmware image. The restore side is `scripts/v2/restore/` ([`restore-test.md`](restore-test.md)); the record of the sessions that used these tools is [`gate-g1.md`](gate-g1.md).

Run each script as `powershell -NoProfile -ExecutionPolicy Bypass -File <script> <args>`. `<BACKUP_DIR>` is a folder you choose outside the repository. All scripts default to `-Port COM5` and `-IdfExport C:\esp\v6.0.3\esp-idf\export.ps1`, the pinned install of [`toolchain.md`](toolchain.md); both are parameters. Every script has `-DryRun`, which checks and prints the commands without opening the port (`Flash-Image.ps1` runs `esptool version` only).

| Tool | Purpose | Writes to the device |
| --- | --- | --- |
| `Backup-Flash.ps1 -OutDir <BACKUP_DIR>` | Two reads of the whole 8 MiB flash, SHA-256 compare, sidecar `<name>.sha256.txt`. Run before every flash. | No |
| `Flash-Image.ps1 -BuildDir <dir> -Expected*Sha256 ... -Backup <file>` | Flashes bootloader, partition table, otadata and app from one build directory. | Yes, after you type `FLASH` |
| `Capture.ps1 -Tag <name> [-Duration s] [-Send words]` | Listen-only serial capture (`capture.py`), then the redacted summary (`summarize.py`). | Only the allowed read-only words |
| `summarize.py <raw.log>` | Prints key lines with MAC, IP, Wi-Fi name, ids and tokens replaced. | No |

## Safety rules (enforced by the scripts; tests listed under "What the tests cover")

- **Flash:** `flasher_args.json` must list exactly 0x0, 0x10000, 0x1d000 and 0x20000, each once (a repeated key or one offset spelled two ways is refused), so nothing can reach NVS (0x11000-0x1CFFF) or phy_init (0x1F000). Each file must resolve to a path inside the build folder, have a size cap, and the three small files must match the pinned SHA-256; the app must match `-ExpectedAppSha256`. All four hashes are the full 64 hex characters from the build report ([`gate-g1.md`](gate-g1.md) section 3 lists short hashes only). No erase command is built.
- **What reaches esptool:** the port (`COM<n>` only), the flash mode, frequency and size from `flasher_args.json` (checked against a fixed list or pattern), the four fixed offsets, file paths resolved inside the build folder, and fixed options. The arguments are PowerShell arrays, never one joined string.
- **Backup gate:** `-Backup` must be 8 MiB, written within `-MaxBackupAgeMinutes` (default 60), and its SHA-256 must equal `-BackupSha256` or the sidecar value. The sidecar must hold exactly one `sha256=` line with exactly 64 hex characters; anything else fails closed.
- **Names and folders:** `Backup-Flash.ps1 -Name` and the capture tag (`Capture.ps1 -Tag`, `capture.py --tag`) must match `^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$`, contain no `..` and must not end with `.`, so no separator, drive letter, colon or leading dash gets through. An explicit empty or blank `-Name` is refused (only an omitted `-Name` gets the default name). After joining, the resolved path must stay inside the verified folder, otherwise the script stops. `Flash-Image.ps1 -LogDir` and `capture.py --out-dir` may point outside the repository or under `.cache`, nowhere else inside it.
- **Confirmation:** the flash starts only after you type `FLASH` (case-sensitive).
- **Port:** every script refuses to run if an esptool, monitor, listener or capture process may hold the serial port.
- **Backup location:** `Backup-Flash.ps1` refuses an `-OutDir` inside the repository (except the git-ignored `.cache`). A backup holds the Wi-Fi password, pairing data and tokens.
- **Capture:** the port opens with DTR and RTS low (no reset). `--send` accepts only `>amusant.diag`, `>amusant.ir status` and `>amusant.ir cancel`; learn and send are typed by the owner.
- **Raw logs** go to git-ignored `.cache/v2/evidence/session/` and can hold the Wi-Fi name, BSSID and device ids. Only `summarize.py` output goes into documents. `Capture.ps1` and `capture.py` use the same repository root (three folders above the script) and the wrapper passes the folder to `capture.py`; if no log is found afterwards, the wrapper prints a warning and exits 1.
- **Redaction (`summarize.py`):** the value after `Authorization:`, `Bearer` and `Basic`, and the value of `token`, `access_token`, `refresh_token`, `id_token`, `password`, `passwd`, `pwd`, `secret`, `api_key`, `psk` and `key` (also with a prefix such as `device_token` or `x-api-key`), as `key=value`, `key: value` or JSON `"key":"value"`, quoted or not, are replaced, then MAC, IP, UUID, node ids and long hex or base64-like runs.

## What the tests cover

`tests/v2/test_session_tools.py` and `tests/v2/test_session_hardening.py`.

| Layer | Tests | Runs on |
| --- | --- | --- |
| Python: `capture.py` helpers, tag and out-dir checks, `summarize.py` redaction forms and summary | unit tests | every platform, including CI (ubuntu-24.04) |
| Static text checks of the three `.ps1` files: name allowlist and containment present, mandatory parameters, typed `FLASH`, backup age and size, `--before` / `--after` options, only the four allowed offsets, array arguments, sidecar check, wrapper and `capture.py` agree on the evidence folder, help cross-references exist. `RejectionRulesStatic` in `test_session_tools.py` checks, for the four flash refusals (expired backup, wrong app SHA-256, well-formed but wrong backup SHA-256, `Backup-Flash.ps1 -OutDir` inside the repository), that the check and its exact message are in the script and come before the ESP-IDF script, `esptool` and the port-holder scan | text checks | every platform, including CI |
| PowerShell parse of the three scripts | parser | any host with `pwsh` or `powershell`; `pwsh` is preinstalled on GitHub ubuntu-24.04 runners, so CI runs it (first CI run to confirm) |
| `Flash-Image.ps1 -DryRun`, `Backup-Flash.ps1 -DryRun` and `Capture.ps1 -DryRun` on a synthetic temporary folder: oversized or wrong-hash files, bad `flasher_args.json`, bad sidecars, unsafe or empty names, repository log folder, and the four flash refusals (`test_r2_1_expired_backup_is_refused`, `test_r2_1_wrong_app_sha_is_refused`, `test_r2_1_well_formed_but_wrong_backup_sha_is_refused`, `test_r2_1_backup_flash_refuses_outdir_inside_the_repo`; each asserts exit 1 and the exact message that the static check finds in the script) | behavioural | Windows PowerShell only (checked on 5.1). Skipped on CI. They never open a port or run esptool |

Not covered by any automated test: the real esptool write, verify and read, the FLASH prompt at run time, port-holder detection, and everything that needs the device. Those were exercised by the owner in the gate sessions ([`gate-g1.md`](gate-g1.md)).

## Known limits

- `Flash-Image.ps1` does not compare the chip identity with a device-identity record; `Restore-Image.ps1` does (`scripts/v2/restore/Get-DeviceIdentity.ps1`). `Backup-Flash.ps1` does not write that record. Take it separately when you take a backup you may want to restore.
- The path checks compare resolved paths as text. They do not follow symbolic links or junctions: an `-OutDir` that is itself a junction into the repository is not detected.
- The summary patterns are tuned to the log lines of the current firmware; check a summary before pasting it.
