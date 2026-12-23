# Jellii Unleashed (Amusant v2): G0 device baseline
> **Historical record** (state of 2026-12-13 to 2026-12-14, checkpoint G0, before the G1 work was merged to `main`). Current status: [`gate-g1.md`](gate-g1.md); rules: [`AGENTS.md`](../../AGENTS.md).

Follow-up to task 1 (`docs/v2/foundation-audit.md`, requirement 1.5).
Date: 2026-12-13 (+08:00, workstation clock). Author: Kiro implementation
session; this is **not** an independent review.

Scope approved by the owner in chat: the StickS3 on `COM5`, **read-only**
operations only. Nothing was written to flash or eFuse. Connecting reset the
chip and loaded the esptool RAM stub; each command ended with esptool's
default hard reset via RTS.

Labels: **VERIFIED** = observed in this session with the command shown;
**UNRESOLVED** = not determined. Identifiers (MAC, custom MAC, optional
unique ID, wafer/package data, key-block bytes) are **redacted** and are not
recorded anywhere in the repository.

## 1. Tools used

| Tool | Version / source | Note |
|---|---|---|
| esptool | v5.4.0, PlatformIO package `%USERPROFILE%\.platformio\packages\tool-esptoolpy` (pioarduino), run as `py -m esptool` with `PYTHONPATH` pointing at that package | The user-site esptool reports v5.5.0 in `--help`; the device commands below ran with 5.4.0 |
| espefuse | v5.4.0 from PyPI, in an isolated git-ignored venv `.cache/v2-audit/efuse-venv` with `bitstring 4.4.0` | All existing installs (user site, `<WORK_DIR>\.venv`, PlatformIO penv) fail with `ImportError: cannot import name 'BitStream' from 'bitstring'` because `bitstring 5.0.0` removed `BitStream`. The venv was created only to run `summary`; no existing environment was changed |
| Python | 3.13.15 | Local parsers in `.cache/v2-audit/` (ignored) |

Command names were checked with `py -m esptool --help` (v5 hyphenated names:
`flash-id`, `read-flash`, `get-security-info`).

## 2. Commands run (VERIFIED)

All on port `COM5`, chip `esp32s3`. `MAC:` lines were filtered from output.

```powershell
py -m esptool --chip esp32s3 --port COM5 flash-id
py -m esptool --chip esp32s3 --port COM5 get-security-info
.cache\v2-audit\efuse-venv\Scripts\python.exe -m espefuse --chip esp32s3 --port COM5 summary
# PYTHONIOENCODING=utf-8 (the cp950 console broke the progress bar on the first try;
# that attempt aborted after ~4 s before creating any file)
py -m esptool --chip esp32s3 --port COM5 -b 921600 read-flash 0x0 0x800000 <BACKUP_DIR>\sticks3_g0_baseline_20261213_8MB.bin
py -m esptool --chip esp32s3 --port COM5 -b 921600 read-flash 0x0 0x800000 <BACKUP_DIR>\sticks3_g0_baseline_20261213_8MB.read2.tmp.bin
Get-FileHash -Algorithm SHA256 <both reads>
# second read deleted after the hashes matched
py .cache\v2-audit\parse_flash.py <dump> <existing 8 MB backups...>
py .cache\v2-audit\verify_dump.py
```

`-b 921600` applies only to that esptool session; nothing persistent was
changed. Over USB-Serial/JTAG each read took about 65-69 s (~1 Mbit/s).

Follow-up (task 3 phase A, same day): when the serial log was next read,
the chip was still sitting in ROM download mode. USB-Serial/JTAG resets did
not leave it; an owner power cycle did. Most likely the esptool "hard reset
via RTS" above never returned it to the app (INFERRED). Details and the
procedure for later esptool sessions are in
[`serial-baseline-v1.md`](serial-baseline-v1.md) section 2.

## 3. Device identity (VERIFIED, redacted)

| Item | Value |
|---|---|
| Chip | ESP32-S3-PICO-1 (LGA56), revision v0.2 |
| Features | Wi-Fi, BT 5 (LE), dual core + LP core, 240 MHz, embedded flash 8 MB (GD), embedded PSRAM 8 MB (AP_3v3) |
| Crystal | 40 MHz |
| USB mode | USB-Serial/JTAG |
| Flash JEDEC | manufacturer `0xC8` (GigaDevice), device `0x4017`; detected size 8 MB |
| Flash eFuses | `FLASH_TYPE` 4 data lines (quad), `FLASH_CAP` 8M, `FLASH_VENDOR` GD, VDD_SPI 3.3 V forced by eFuse (`VDD_SPI_FORCE`/`XPD`/`TIEH` = 1) |
| PSRAM eFuses | `PSRAM_CAP` 8M, `PSRAM_VENDOR` AP_3v3 |
| Block versions | `BLK_VERSION_MINOR` 4 (BLOCK1), `BLK_VERSION_MAJOR` ADC calib V1 (BLOCK2) |
| MAC, custom MAC, optional unique ID | **REDACTED** |

This matches the design's hardware map (ESP32-S3-PICO-1-N8R8, 8 MiB flash +
8 MiB octal PSRAM). The flash is accessed in quad mode; the image's own
flash-mode header was not re-checked.

## 4. Security state (VERIFIED)

From `get-security-info` and `espefuse summary`:

| Item | State |
|---|---|
| Secure Boot | Disabled (`SECURE_BOOT_EN` = 0, no key revokes) |
| Flash encryption | Disabled (`SPI_BOOT_CRYPT_CNT` = 0b000) |
| `get-security-info` flags | `0x00000000` |
| Key blocks KEY0-KEY5 | Purpose USER/EMPTY; contents all zero (not recorded beyond that) |
| `WR_DIS` / `RD_DIS` | 0 / 0 (no eFuse write- or read-protection) |
| JTAG | `SOFT_DIS_JTAG` 0, `DIS_PAD_JTAG` False, `DIS_USB_JTAG` False, `STRAP_JTAG_SEL` False |
| Download mode | `DIS_DOWNLOAD_MODE` False, `ENABLE_SECURITY_DOWNLOAD` False, `DIS_FORCE_DOWNLOAD` False, `DIS_USB_SERIAL_JTAG_DOWNLOAD_MODE` False, `DIS_USB_OTG_DOWNLOAD_MODE` False |
| USB | `DIS_USB_SERIAL_JTAG` False, `DIS_USB_OTG` False |
| Anti-rollback | `SECURE_VERSION` 0 |
| `DIS_DOWNLOAD_MANUAL_ENCRYPT` | False |

Consequence: plaintext flash, serial download mode available, a raw
whole-flash backup is restorable byte-for-byte, and no eFuse change is needed
or approved.

## 5. Partition map on the device (VERIFIED)

No table at `0x8000` (erased). The table is at **`0x10000`**, MD5 entry
valid. It is byte-identical to
`C:\Muse-Amusant-Firmware\partition_table\partition-table.bin`
(SHA-256 `67b8fece16bf24b7ce2acacbfeeb6fbbfb643437f039931c0a153dbc155340b2`,
3,072 bytes) and matches `esp32/partitions_muse_8mb.csv` at both upstream
revisions (foundation audit section 6).

| Name | Type | Subtype | Offset | Size | Content |
|---|---|---|---|---|---|
| nvs | data | nvs | `0x11000` | `0xC000` (48 KiB) | **Non-empty**: 12 pages = 10 FULL, 1 ACTIVE, 1 EMPTY; 39,870 non-0xFF bytes. Contents not dumped or recorded |
| otadata | data | ota | `0x1D000` | `0x2000` (8 KiB) | entry 0: seq 1, state VALID, CRC OK; entry 1: erased |
| phy_init | data | phy | `0x1F000` | `0x1000` | erased (all 0xFF) |
| ota_0 | app | ota_0 | `0x20000` | `0x3E0000` (3,968 KiB) | running app (section 6) |
| ota_1 | app | ota_1 | `0x400000` | `0x3E0000` (3,968 KiB) | erased (all 0xFF) |
| prod_data | data | 0x40 | `0x7E0000` | `0x1000` | erased |
| prod_bak | data | 0x41 | `0x7E1000` | `0x1000` | erased |

Other regions: bootloader at `0x0`, 22,752 bytes, then erased up to
`0x10000`. Everything after `prod_bak` (`0x7E2000`-`0x7FFFFF`) is erased.
No `apps`, `files` or `mg_queue` partition, as expected.

otadata seq 1 with only entry 0 valid selects `ota_0`
(`(seq - 1) % 2 = 0`), consistent with the image being in `ota_0` and
`ota_1` being empty.

## 6. Running firmware identity (VERIFIED from the dump)

| Item | Value |
|---|---|
| Bootloader descriptor | version 1, IDF `v6.0.3`, built `Nov 13 2026 12:37:42`; SHA-256 of the 22,752 bytes `527bfc2963374441578e753da71f2fffc12c0638589f95d2d787fd58b67cec27` |
| App (`ota_0`) project | `muse-gadget` |
| App version string | `999.0.0` |
| App IDF version | `v6.0.3` |
| App compile time | `Nov 13 2026 12:39:40` |
| App secure_version | 0 |
| App ELF SHA-256 prefix | `3a6ed2e519fd7dd4` |
| Image length | 3,211,264 bytes (`0x310000`), 8 segments, header checksum OK, appended SHA-256 OK |
| Image SHA-256 | `b63f171cce8a903d89f326ced6f2a1b7c32ba817b02dbaf2f6bf7fb6d814f24e` |

Observations:

- The build date (2026-11-13) is one day before the v1 integrated
  five-patch CI run cited in the design (2026-11-14, 3,215,360 bytes). The
  running image is 4,096 bytes smaller than that CI artifact, so it is
  **not** proven to be the same build. It is an ESP-IDF v6.0.3
  `muse-gadget` build, most likely a local v1-era build; the exact source
  revision and patch set are UNRESOLVED (the app descriptor carries no Git
  SHA).
- It is **not** identical to either local build in `C:\Muse-Amusant-Firmware`
  (`muse-gadget.bin` and `muse-lazy\muse-gadget.bin`, both 2,166,784 bytes,
  2026-11-10/11). The bootloader also differs from both local
  `bootloader.bin` files, although the lengths are equal (22,752 bytes).
- `ota_0` holds residue from an earlier, larger image beyond the running
  image's end (last non-0xFF byte at offset `0x3404C0` inside the
  partition). It is not executed; it is preserved by a whole-flash restore.
- None of the three app-only backups in `<BACKUP_DIR>\`
  (`sticks3-app0-before-oci-20261028.bin`, `sticks3-app0-before-pr170-20261103.bin`,
  `sticks3-oci-ip-known-good.bin`) equals the start of `ota_0`.

## 7. Backup (VERIFIED)

| Item | Value |
|---|---|
| File | `<BACKUP_DIR>\sticks3_g0_baseline_20261213_8MB.bin` (outside the repo) |
| Size | 8,388,608 bytes (`0x0`-`0x7FFFFF`) |
| SHA-256 | `869497b7dddf9ca3de71d400f171837b9a9529e5658d00fc89e46639183a8a25` |
| Second read | Same SHA-256; the temporary file `sticks3_g0_baseline_20261213_8MB.read2.tmp.bin` was deleted after comparison |
| Contains secrets | **Yes**: NVS may hold the SDK token, Wi-Fi credentials and owner/pairing data. Keep private; never commit, upload or attach |

### Comparison with existing backups (hash only; nothing moved or modified)

| File | Size | Matches new backup |
|---|---:|---|
| `<WORK_DIR>\sticks3_factory_8MB.bin` | 8,388,608 | No |
| `backups\sticks3_jellii_pre_w1_8MB.bin` | 8,388,608 | No |
| `backups\sticks3_pre_w2b1_20261020_8MB.bin` | 8,388,608 | No |
| `backups\sticks3_w15_cjk_before_diag_8MB.bin` | 8,388,608 | No |
| `backups\sticks3_w1_before_w15_cjk_8MB.bin` | 8,388,608 | No |
| `backups\sticks3-app0-before-oci-20261028.bin` | 3,342,336 | No (app-only; also not equal to the start of `ota_0`) |
| `backups\sticks3-app0-before-pr170-20261103.bin` | 3,342,336 | No (app-only; also not equal to the start of `ota_0`) |
| `backups\sticks3-oci-ip-known-good.bin` | 2,439,936 | No (app-only; also not equal to the start of `ota_0`) |

Full SHA-256 hashes (`Get-FileHash -Algorithm SHA256`):

```text
D9AB833DE870773791BFD0203B0E05263F6AAA3D81FBE6E2389B478C608CCE63  sticks3_factory_8MB.bin
E7EBA267B3760A3152D9702677A9FBF7E1944D7060B907FEC6532A7FBE341A2B  sticks3_jellii_pre_w1_8MB.bin
F63D404D24D0A9F756F5AED68A309D60725D1A3EC57A079E64AE881400BA7E58  sticks3_pre_w2b1_20261020_8MB.bin
1E23E1972FE26FAAA6200AFC608AD1DAF80CC9BB608CA5F15A8B1CBABA529BE3  sticks3_w15_cjk_before_diag_8MB.bin
343B6452C375ACD72F6900293EEA4114279A41D920415EFF15F0928B2932D2D1  sticks3_w1_before_w15_cjk_8MB.bin
444FAAFA07DF09868024B305B0F6E78C0A42C5E5BC6E2E3AD7AA41316A2082E6  sticks3-app0-before-oci-20261028.bin
B41484794250B48819EAF42B07F11EB2E746CCB13AE31F91400D79B5DF558B9B  sticks3-app0-before-pr170-20261103.bin
9F334E2E1E28381263C402C34FDE9298AEE8965FD5C5B3641D7D2456F912B937  sticks3-oci-ip-known-good.bin
```

The new backup is **unique**: it matches no existing backup exactly. Comparing
each partition region against the five older 8 MB backups, only the erased
`prod_data` and `prod_bak` regions are identical; `nvs`, `otadata`,
`phy_init`, `ota_0` and `ota_1` differ from all of them (so the older
backups have content in `phy_init` and/or `ota_1` where this device is now
erased). The bootloader and partition-table regions were not compared
against the older backups. The folder `backups\kai-h0.2-known-good\`
was not inspected (not a top-level `.bin`).

## 8. Restore command (documented, NOT executed)

Restore writes the whole flash, including NVS (token, Wi-Fi, owner and
pairing data). It needs **separate owner approval**, and first a fresh
read-only backup of whatever is on the device at that time.

```powershell
# 1. Confirm the backup is intact
Get-FileHash -Algorithm SHA256 <BACKUP_DIR>\sticks3_g0_baseline_20261213_8MB.bin
#    expect 869497B7DDDF9CA3DE71D400F171837B9A9529E5658D00FC89E46639183A8A25

# 2. Whole-flash restore (NOT RUN; owner approval required)
py -m esptool --chip esp32s3 --port COM5 -b 921600 write-flash `
  --flash-mode keep --flash-freq keep --flash-size keep `
  0x0 <BACKUP_DIR>\sticks3_g0_baseline_20261213_8MB.bin

# 3. Read-only confirmation
py -m esptool --chip esp32s3 --port COM5 -b 921600 verify-flash `
  0x0 <BACKUP_DIR>\sticks3_g0_baseline_20261213_8MB.bin
```

Preconditions that hold today: flash encryption and Secure Boot are off, so
a plaintext image restores as-is. Restore has **never been demonstrated**
on this device; do not report it as verified. An app-only write to `ota_0`
would not undo NVS changes (e.g. a #575 unpair or owner-data wipe); only
the whole-flash write above restores NVS.

## 9. Not read / unresolved

- NVS contents were deliberately not decoded (count of page states only).
- Source revision and patch set of the running image: UNRESOLVED (no Git SHA
  in the descriptor; differs from local builds; close to but not equal in
  size to the 2026-11-14 CI artifact).
- Whether the device is currently paired / registered: not checked
  (would need NVS decoding or a running-firmware check).
- `backups\kai-h0.2-known-good\` contents not hashed.
- Board revision / K150 schematic, IR power topology: out of scope here.

## 10. Requirement 1.5 status

| Part | Status |
|---|---|
| Real flash map recorded | PASS (section 5) |
| Running image identified | PASS for identity fields; source revision UNRESOLVED |
| Two matching full backups taken and stored outside the repo | PASS (identical SHA-256; one kept, temp read deleted) |
| Restore procedure documented | PASS (section 8) |
| Restore demonstrated | NOT RUN (needs separate owner approval) |
| Security state recorded | PASS (section 4) |
