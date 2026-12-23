# Jellii Unleashed (Amusant v2): phase B1, backup and Diag flash preparation
> **Historical record** (state of 2026-12-13 to 2026-12-14, checkpoint G0, before the G1 work was merged to `main`). Current status: [`gate-g1.md`](gate-g1.md); rules: [`AGENTS.md`](../../AGENTS.md).

Task 3 (Checkpoint G0), phase B1. Recorded 2026-12-13 from 22:20 to 22:27
(sections 1-3) and, second attempt, 22:35 to 22:49 (sections 4-8)
(+08:00, workstation clock). Author: Kiro implementation sessions; **not an
independent review**.

Labels: **VERIFIED** (observed in this session, command shown),
**INFERRED**, **UNRESOLVED**, **OWNER-REPORTED** (what the owner said he
did or saw). Statuses: PASS / FAIL / BLOCKED / NOT RUN.

Owner approval (chat): read-only operations on `COM5`; flashing the v2
**Diag** image from `scripts/v2/Build-AmusantV2.ps1` (regions from the
build's `flasher_args.json` only); esptool `--after watchdog-reset`;
sending `>amusant.diag` on the wired console. Not approved and not done:
erase, NVS or other region writes, espefuse writes, partition changes, OTA,
provisioning, pairing, other console commands, push or CI.

**Outcome:** steps 1-3 (backup, artifact checks, partition identity,
signature finding) PASS. In the first attempt Kiro's tool safety layer
refused `write-flash`. **The owner then flashed the Diag image himself**
(section 4). `verify-flash` of the bootloader, partition table and app
regions PASS; otadata differs from the build file for an explained reason
(section 4). The Diag image boots without a board-init abort, keeps the
existing NVS (no wipe), comes up unpaired with BLE advertising and Wi-Fi up,
and answers `>amusant.diag` with a 287-288-byte snapshot (sections 5-7).
The device was left running the Diag image.

**Phase B2 (section 11), 2026-12-14 00:49-00:59:** listen-only capture
while the owner paired the device in the Muse App and tested push-to-talk.
Pairing completed with one pairing-triggered restart and no panic;
`link.register` was 2,821 bytes and acked; Link stayed up 525 s; five
voice turns worked; with Link up the DMA minimum was 21,271 B against the
16 KiB reserve.

Second-attempt approval (chat): read-only esptool (`verify-flash`,
`read-flash`) with `--before default-reset --after watchdog-reset`;
listen-only serial on `COM5`; sending exactly `>amusant.diag` after
`muse: ready`. Not approved and not done: write-flash, erase, espefuse
writes, other console input, pairing, provisioning, restore, push or CI.

Environment: ESP-IDF v6.0.3 (`export.ps1`, `PYTHONPATH` removed), esptool
v5.7.0 from the IDF Python env, `PYTHONIOENCODING=utf-8`. No leftover
capture process held `COM5` (checked with `Get-CimInstance Win32_Process`).
Raw output stays in the git-ignored `.cache/v2/evidence/serial-diag/`.

## 1. Fresh backup (VERIFIED)

```powershell
esptool --chip esp32s3 --port COM5 -b 921600 --before default-reset --after no-reset `
  read-flash 0x0 0x800000 <BACKUP_DIR>\sticks3_g0_unpaired_20261213-2221_8MB.bin
esptool --chip esp32s3 --port COM5 -b 921600 --before no-reset --after watchdog-reset `
  read-flash 0x0 0x800000 <BACKUP_DIR>\sticks3_g0_unpaired_20261213-2221_8MB.read2.tmp.bin
Get-FileHash -Algorithm SHA256 <both>
```

| Item | Value |
|---|---|
| File | `<BACKUP_DIR>\sticks3_g0_unpaired_20261213-2221_8MB.bin` (outside the repo) |
| Size | 8,388,608 bytes (`0x0`-`0x7FFFFF`) |
| SHA-256 | `491e25fac06bf128c2fc7544d4eeeb6d2b0d61ea54ceb105faacab694c5e4842` |
| Second read | Same SHA-256; the temporary second read was deleted after comparison |
| Read times | 60.2 s and 58.1 s |
| Contains secrets | **Yes** (NVS: Wi-Fi credentials, SDK token, device data). Keep private; never commit, upload or attach |

Reset choice: the first read ended with `--after no-reset` (chip stays in
the ROM loader) and the second started with `--before no-reset`, so the
app did not run between the two reads. Reason: the v1 firmware writes NVS
at every boot ([`serial-baseline-v1.md`](serial-baseline-v1.md) section 6
item 4), so an app boot between the reads could make them differ. The
second read ended with `--after watchdog-reset`. VERIFIED: the app booted
afterwards. A listen-only capture at 22:26 (`postbackup-check.*`, nothing
written) showed v1 heartbeats with uptime 148-153 s
(`setup=advertising wifi=up ws=down ble=advertising int=34K/16K min=7K
dma=26K/16K psram=3237K`), so the watchdog reset at 22:24:00 left download
mode as expected (compare the RTS reset in `serial-baseline-v1.md`
section 2).

### Region comparison with the 12-13 backup

`.cache/v2/evidence/serial-diag/regions.py` (hashes and byte counts only;
NVS not decoded). Old file: `sticks3_g0_baseline_20261213_8MB.bin`, SHA-256
`869497b7...183a8a25` (re-hashed, unchanged).

| Region | Offset | Size | Identical | Differing bytes |
|---|---|---:|---|---:|
| Bootloader area | `0x0` | 64 KiB | yes | 0 |
| Partition table | `0x10000` | `0xC00` | yes (SHA-256 `67b8fece...`) | 0 |
| nvs | `0x11000` | 48 KiB | **no** | 13,778 (non-0xFF bytes: 38,958 now, 39,870 on 12-13) |
| otadata | `0x1D000` | 8 KiB | yes | 0 |
| phy_init | `0x1F000` | 4 KiB | yes (erased) | 0 |
| ota_0 | `0x20000` | 3,968 KiB | yes | 0 |
| ota_1 | `0x400000` | 3,968 KiB | yes (erased) | 0 |
| prod_data, prod_bak, tail to `0x7FFFFF` | `0x7E0000` | | yes (erased) | 0 |

Only NVS changed since 12-13. This fits the known causes (PHY calibration
saved at every boot, the pairing removal and new power record between 20:57
and 21:24; `serial-baseline-v1.md` sections 6 and 9.2). INFERRED; NVS was
not decoded.

## 2. Diag build artifacts (VERIFIED)

Build directory `.cache/v2/sdk/esp32/build-amusant-v2`; its fingerprint
file says `variant=Diag`, IDF `76f5dedd`, SDK `66497341`.

| Artifact | Bytes | SHA-256 | Check |
|---|---:|---|---|
| `muse-gadget.bin` (signed) | 2,297,856 | `880a36eefe49989db6e627f5e8d4a5ee87ace3218e6ee4a9ed44f3cd908edfe9` | Equals `build-baseline.md` section 4 (Diag) and `evidence/Diag/summary.json`. PASS |
| `sdkconfig` | 139,022 | `9626a1ebeb99487e889a0763b2e301fb753233bab45b7c325e7691648c7e7bd3` | Equals the recorded raw Diag hash. PASS |
| `partition_table/partition-table.bin` | 3,072 | `67b8fece16bf24b7ce2acacbfeeb6fbbfb643437f039931c0a153dbc155340b2` | Equals `device-baseline.md` section 5 and is byte-identical to the device's table at `0x10000` in the fresh backup. PASS |
| `bootloader/bootloader.bin` | 22,752 | `e12b1782fbd6895de88dc904f5a107166babd3a2ecbedbd7c927faac82844efa` | No hash was recorded in `build-baseline.md`. Provenance checked instead: written 15:15:54 and `image-info` compile time 15:15:24, inside the Diag build (start about 14:47:43, end 15:16:52); IDF v6.0.3; header checksum and validation hash valid. Differs from the device's v1 bootloader (`527bfc29...`) |
| `ota_data_initial.bin` | 8,192 | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` | Not recorded in `build-baseline.md`; content is 8,192 bytes of `0xFF` (blank otadata, boots `ota_0`) |

App `image-info`: project `muse-gadget`, version `1.0.0+g66497341.dirty`,
IDF v6.0.3, compiled `Dec 13 2026 14:59:21`, secure version 0, header
checksum and validation hash valid, flash mode DIO, 80 MHz, 8 MB.

## 3. Flash arguments and signature handling (VERIFIED)

`flasher_args.json` of the Diag build:

| Offset | File |
|---|---|
| `0x0` | `bootloader/bootloader.bin` |
| `0x10000` | `partition_table/partition-table.bin` |
| `0x1d000` | `ota_data_initial.bin` |
| `0x20000` | `muse-gadget.bin` |

Settings `--flash-mode dio --flash-freq 80m --flash-size keep`; extra args
`before default-reset`, `after hard-reset` (replaced by the approved
`watchdog-reset`), stub on, chip esp32s3. No NVS, `phy_init` or `ota_1`
write. The `sdkconfig` has `CONFIG_ESPTOOLPY_FLASHMODE_QIO=y` with the
header in DIO; the 2nd-stage bootloader switches to QIO (standard ESP-IDF
behaviour, ASSUMED).

Signature handling in the candidate bootloader:

- `CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=y`, RSA scheme
  (`CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME=y`), `CONFIG_SECURE_BOOT` not set.
- `CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT=y`: the app checks the
  signature of an **OTA update** before accepting it.
- `CONFIG_SECURE_SIGNED_ON_BOOT_NO_SECURE_BOOT` is absent. In ESP-IDF
  v6.0.3 `components/bootloader/Kconfig.projbuild` line 619 it depends on
  `SECURE_SIGNED_APPS_ECDSA_SCHEME`, so with RSA it cannot be enabled. The
  bootloader therefore does **not** verify the app signature at boot; it
  checks only the image header checksum and appended SHA-256
  (`BOOTLOADER_SKIP_VALIDATE_*` all unset).
- Consequence: a serial flash of this image is not signature-checked by the
  device; the signature sector matters only for the firmware's own OTA path
  (OTA is off in v2, `CONFIG_HOMEHUB_OTA_ENABLED=n`).
- `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`, anti-rollback off. With blank
  otadata no image is in the pending-verify state, so no rollback is
  expected after a serial flash (INFERRED from ESP-IDF behaviour).

## 4. Flash and verify

### 4.1 First attempt: BLOCKED

The planned command (run in the build directory) was:

```powershell
esptool --chip esp32s3 --port COM5 -b 921600 --before default-reset --after watchdog-reset `
  write-flash --flash-mode dio --flash-freq 80m --flash-size keep `
  0x0 bootloader\bootloader.bin 0x10000 partition_table\partition-table.bin `
  0x1d000 ota_data_initial.bin 0x20000 muse-gadget.bin
esptool --chip esp32s3 --port COM5 -b 921600 --before default-reset --after watchdog-reset `
  verify-flash --flash-mode dio --flash-freq 80m --flash-size keep `
  0x0 bootloader\bootloader.bin 0x10000 partition_table\partition-table.bin `
  0x1d000 ota_data_initial.bin 0x20000 muse-gadget.bin
python .cache\v2\evidence\serial-diag\listen_diag.py --listen 90 --sends 2 --gap 15 --tail 20 --tag b1
```

Kiro's tool safety layer refused it ("flashes new firmware to a physical
ESP32-S3 device"); it was not retried or worked around. VERIFIED nothing
was written: no esptool write ran, and the 22:26 listen shows the v1 app
still running. `flash.log` was not created.

`listen_diag.py` (git-ignored) opens `COM5` with DTR/RTS deasserted,
reopens after re-enumeration, and writes only `>amusant.diag\n` (the
console reads `>` and a line up to `\n`, skipping `\r`), at most twice, and
only after `muse: ready` was logged and the listen-only window passed. The
console treats some single bytes outside a `>` line as bench keys (`a`, `s`
menu keys, `m` MP3 test, `d`/`u` PTT), so the line is sent as one write
after boot, never before `muse: ready`.

### 4.2 Owner flash (OWNER-RUN)

OWNER-REPORTED: after the first attempt the owner ran the `write-flash`
command above himself (bootloader `0x0`, partition table `0x10000`,
`ota_data_initial.bin` `0x1d000`, app `0x20000`; no other region). The
device rebooted, and the screen avatar changed from his custom hedgehog to
the default Muse avatar. Kiro did not run or observe the write; no write
log exists in the evidence directory.

The avatar change is expected (INFERRED): the hedgehog is compiled into the
v1 image by `patches/sticks3-hedgehog-animation.patch` (new
`avatar/muse_hedgehog_sprite.h`, `avatar/muse_pixel.c`;
[`foundation-audit.md`](foundation-audit.md)), and the Diag build applies
only `patches/v2/0001-amusant-diag-console-seam.patch`
([`build-baseline.md`](build-baseline.md) section 1). It is not a sign of an
NVS wipe (section 6).

### 4.3 Verify (VERIFIED)

First check, 22:35:46, previous session (`verify.log`, all four regions):
bootloader, partition table and app digest matched; **otadata digest
mismatch**. A read-only `read-flash 0x1d000 0x2000` (`otadata-read.log`,
`otadata_after.bin`, SHA-256 `8ba3b110...2d4b91a3`) shows otadata sector 0
with seq 1, state VALID and a correct CRC, sector 1 blank (`0xFF`), and is
byte-identical to otadata in the pre-flash backup (section 1).

Explanation, INFERRED from code and the matching bytes: the build's
`ota_data_initial.bin` is blank. ESP-IDF v6.0.3
`components/bootloader_support/src/bootloader_utility.c` lines 487-501
(`set_actual_ota_seq()`) writes a seq-1 VALID record on the first boot when
otadata is blank and there is no factory partition. The result equals the
record v1 had. **Owner decision:** accept this mismatch as expected.
Status: *mismatch explained by first-boot bootloader write*, not PASS.

Second check, 22:43:59-22:44:03, this session (`verify3.log`), the three
image regions only, build flash settings, in the build directory:

```powershell
esptool --chip esp32s3 --port COM5 -b 921600 --before default-reset --after watchdog-reset `
  verify-flash --flash-mode dio --flash-freq 80m --flash-size keep `
  0x0 bootloader\bootloader.bin 0x10000 partition_table\partition-table.bin `
  0x20000 muse-gadget.bin
```

| Region | Bytes | Result |
|---|---:|---|
| `0x0` bootloader | 22,752 | digest matched. PASS |
| `0x10000` partition table | 3,072 | digest matched. PASS |
| `0x1d000` otadata | 8,192 | not re-checked; first check mismatch explained above |
| `0x20000` app | 2,297,856 | digest matched. PASS |

esptool exit code 0, then "Hard resetting with a watchdog". The runner
script (`run_b1b.ps1`, git-ignored) starts `listen_diag.py` as soon as
esptool exits; `### opened` was at 22:44:03 (section 5).

## 5. Diag boot (VERIFIED, `b1.lines.txt`)

Capture: `listen_diag.py --listen 90 --sends 2 --gap 15 --tail 20 --tag b1`,
opened 22:44:03, 13,865 raw bytes, no `port lost` marker. The
`### closed` marker came at 155 s instead of the planned 125 s; the last
device line is at 124 s, so the extra time is the port close, as in
[`serial-baseline-v1.md`](serial-baseline-v1.md) section 9.1 (INFERRED).
A listen-only check at 22:48:27-22:48:39 (`b1-alive.lines.txt`) showed
heartbeats at uptime 269 s and 274 s: the same boot was still running.

### Lost first 824 ms

The first captured line is device time 824 ms (`link.config: NVS mode:
plaintext`). The ROM and 2nd-stage bootloader lines, the app descriptor
(`app_init`), `app_main()` and board init were not captured. INFERRED: the
watchdog reset happened before esptool exited, and the USB-Serial/JTAG port
drops output while no host reader is attached. Boot-to-`app_main` time is
therefore NOT RUN for this image.

### Identity of the running image

| Item | Value |
|---|---|
| Version (banner) | `1.0.0+g66497341.dirty`, equals the Diag `image-info` (section 2). Candidate Diag confirmed together with the app digest match (section 4.3) and the `"flags":["diag"]` snapshot (section 7) |
| Board | `muse: board: M5Stack StickS3` |
| Node ID | `gadget-<ID>`; v1 printed `homelink-<ID>`. The candidate offers the `gadget` prefix for a setup that has not stored a node ID (`main/identity.c` lines 35-55); the device is unpaired. BLE name `MuseGadget-<ID>`, same as v1 (redacted) |
| Banner | Serial all zero, colour WHITE, region USA, `Verify: NO FUSE DRIVER`, same as v1. `community pairing: no manufacturer attestation`, same as v1 |
| SDK token | `48 chars, sha256 <redacted>`: the candidate prints only length and hash prefix; v1 printed the token itself (redacted in v1 docs) |

### Board-init abort: none

0 matches for `pmic`, `abort`, `panic`, `Guru`, `Rebooting`, `wdt` and
`brownout` in the raw bytes. The abort itself would have been in the lost
first second, but the boot that ran reports reset reason `poweron`
(`link.main: boot: power-on; raw 0x01/0x01` and `"reset":"poweron"` in the
snapshot). A restart after an abort reports `RTC_SW_CPU_RST`, which ESP-IDF
maps to `sw` (`esp_system/port/soc/esp32s3/reset_reason.c`). INFERRED: this
boot was not preceded by an abort. Risk R5 stays open (1 boot observed).

Reset reason: esptool's watchdog reset gave raw reason 1 on both cores
(`RESET_REASON_CHIP_POWER_ON`), not an RTC-watchdog code. Why is
UNRESOLVED; it matters only for reading `reset` in later snapshots.

### Timings (device ms since reset)

| Milestone | Diag | v1 phase A2 ([`serial-baseline-v1.md`](serial-baseline-v1.md) 9.3) |
|---|---:|---:|
| `app_main()` | not captured | 992 |
| `HEAP after config+id` | 979 | not listed |
| `HEAP after wifi_mgr_init` | 1,181 | |
| UI built | 1,207 | |
| `HEAP after ble_start` | 1,262 | |
| BLE advertising | 1,341 | 1,430 |
| `muse: ready` | **1,405** | 2,872-2,878 |
| Wi-Fi join started | 2,410 | 2,499-2,500 |
| Failed attempts | reason 2 at 3,609; reason 202 at 6,601 | 2 or 3, same reasons |
| Got IP | **9,655** (on `retry connect (2/3)`) | 9,602 and 13,522 |
| First heartbeat | 9,673 | |
| `ws=up` / registration | never (unpaired) | never (unpaired) |

`muse: ready` is about 1.5 s earlier than v1. `muse: ready` follows audio
start in both images: Diag `audio ready` at 1,394 ms, v1 `Audio codec ready`
at 2,803 ms (phase A, section 3). Why v1's audio start is later was not
isolated (UNRESOLVED). Boot to IP is
the same as v1 boot 1, with the same two failed Wi-Fi attempts against the
owner's hotspot.

### Errors and warnings

0 `E` lines. 5 `W` lines, all known kinds: one `i2s_common ... full-duplex`
and four `link.wifi` disconnect lines for the two failed attempts. LVGL
prints 4 `[Warn]` deprecation lines at UI start (`lv_obj_*_flag`
deprecated; cosmetic). No panic, restart or boot loop: the uptime reached
274 s.

`running image not validated`: not observed. The capture ended at 124 s and
the alive check at 274 s, both before the 300 s point at which v1 printed it.
NOT RUN.

`register` lines: 0 matches; the device is unpaired and never opens the
control WebSocket (section 6). The registration size and the model ID sent
in it (`muse-gadget-m5stack-sticks3`) cannot be observed until it is
paired.

## 6. NVS handling (VERIFIED from the log unless marked)

| Item | Observation |
|---|---|
| NVS opened | `NVS mode: plaintext`, as v1. No NVS init error, no erase message |
| Owner-data wipe | None. 0 matches for `wipe`, `owner_data`, `erased`, `unfinished`. The candidate wipes owner data only on unpair, reset or owner change (`main/app.c` lines 1076-1170, 3039) or resumes a wipe left marked by an earlier run (`owner_data_resume()`, `app.c` line 5605, called after the `NVS mode` line). v1 wrote no such marks (INFERRED) |
| Settings | `vol 70, mic 18 dB, bright 75, sleep 60s, wifi on (network saved by Link), ble off, muse no token`: identical to v1 |
| Wi-Fi credentials | Kept and used: `found provisioned creds in NVS, reconnecting`, then joined the saved network (name, BSSID and addresses redacted) |
| SDK token | Kept (48 chars) |
| Device credentials | Absent: `no device credentials in NVS, waiting for BLE provision`, as v1 before the flash |
| Pairing | Unpaired: `boot: unpaired - advertising (always on while unpaired)`, `BLE advertising; press the button to confirm pairing`, heartbeats `setup=advertising ble=advertising` |
| Power record | `@power.saved` prints the v1 record (224 s run ending in `"boot":"restart"`), the same record as v1 phase A2. The candidate reads v1's record format without error |
| Migration | No migration message. Only the node-ID prefix differs from v1 (section 5) because no stored node ID exists |

Nothing in NVS was decoded; the device's NVS was not read after the flash.

## 7. `amusant.diag` snapshots (VERIFIED)

Two sends of exactly `>amusant.diag\n` at 90.087 s and 105.157 s (host
time, after `muse: ready` and 90 s listen-only). Each produced one line
about 0.2 s later. No other bytes were written.

```text
@amusant.diag {"v":1,"t_ms":90139,"reset":"poweron","link":"off","flags":["diag"],"leases":[],"app":{"len":2293760,"slot":4063232,"free":1769472},"int":{"free":40031,"largest":23552,"min":32063},"dma":{"free":32415,"largest":23552,"min":24495},"psram":{"free":4938188,"largest":4849664,"min":4927968}}
@amusant.diag {"v":1,"t_ms":105209,"reset":"poweron","link":"off","flags":["diag"],"leases":[],"app":{"len":2293760,"slot":4063232,"free":1769472},"int":{"free":39995,"largest":23552,"min":32063},"dma":{"free":32379,"largest":23552,"min":24495},"psram":{"free":4938188,"largest":4849664,"min":4927968}}
```

| Field | Snapshot 1 | Snapshot 2 | Note |
|---|---:|---:|---|
| Internal free / largest / min | 40,031 / 23,552 / 32,063 | 39,995 / 23,552 / 32,063 | Matches the heartbeat `int=39K/23K min=31K` |
| DMA free / largest / min | 32,415 / 23,552 / 24,495 | 32,379 / 23,552 / 24,495 | Heartbeat `dma=31K/23K` |
| PSRAM free / largest / min | 4,938,188 / 4,849,664 / 4,927,968 | same | Heartbeat `psram=4823K` |
| App len / slot / free | 2,293,760 / 4,063,232 / 1,769,472 | same | Slot = `ota_0` 3,968 KiB. `len` is 4,096 B less than the signed file (2,297,856), the signature sector (INFERRED). Free = slot - len |
| `reset`, `link`, `flags`, `leases` | `poweron`, `off`, `["diag"]`, `[]` | same | `link` off is consistent with `ws=down` |

- Length: JSON 287 and 288 bytes (line with the `@amusant.diag ` prefix 301
  and 302). Cap: `AMUSANT_DIAG_LINE_MAX` 448 including the NUL
  (`components/amusant/include/amusant_diag.h` line 29). PASS, 159 bytes
  spare.
- Identifiers: none. Every value is a number or a fixed word from the
  formatter. PASS.
- Both lines parse as JSON (PowerShell `ConvertFrom-Json`).
- Between the snapshots internal free fell 36 B and the minimum did not
  move; the snapshot buffer is freed after printing (INFERRED from
  `amusant_diag.c` lines 87-99).

## 8. Heap compared with v1 (Wi-Fi up, BLE advertising, Link down)

Heartbeats (KiB; 24 heartbeats from 8 s to 124 s, plus 2 at 269-274 s, all
the same within 1 K) against v1 phase A2 before the 300 s OTA-verify point
([`serial-baseline-v1.md`](serial-baseline-v1.md) section 9.6, boot 2,
14-299 s):

| | Diag | v1 A2 | Difference |
|---|---:|---:|---:|
| Internal free / largest | 38-39 / 23 | 33-34 / 16 | +5 / +7 |
| Internal min since boot | **31** | **7** | +24 |
| DMA free / largest | 31 / 23 | 26 / 16 | +5 / +7 |
| PSRAM free | 4,823 | 3,237 | +1,586 |
| `muse: ready` internal free (B) | 32,111 | 24,527-24,655 | +7.5 K |

Boot checkpoints (free / largest, KiB): after config+id 201/128 (v1
198/124); after `wifi_mgr_init` 108/62 (103/62); after `noise_ctrl_init`
78/62 (90/62); after `ble_start` 31/24 (49/40); after `wifi_scan` 39/23
(32/24-25). The two images start their parts in a different order and
interleave tasks, so the per-step figures are not compared one by one.

- The v1 internal minimum of 7 K (risk R9, cause unresolved) does not occur
  in the Diag boot: 31 K, reached during boot. INFERRED: the v1 dip comes
  from code not in the candidate (one of the v1 patches or the older SDK).
- Against the Link reserve in the candidate source (16 KiB total free DMA,
  2 KiB largest DMA block): 31 K DMA free and a 23 K largest block, before
  any Link session. Heap with Link up: NOT RUN (unpaired).
- The difference includes the cost of the v1 patches (hedgehog sprite,
  ElevenLabs, fonts) and the older SDK; it is not attributed to any one
  change.
- Heartbeats stayed every 5 s after `muse_input: sleeping (auto-sleep)` at
  60.9 s, as in v1 phase A2.

## 9. Pairing: what the owner will see and do (for the next phase)

From the log and the candidate source (`main/app.c`); not yet observed with
the Muse App.

1. Now: the device is unpaired and advertises over BLE as
   `MuseGadget-<ID>` all the time ("always on while unpaired"). Wi-Fi is up
   on the saved hotspot; the hotspot must stay on.
2. In the Muse App, add a device and pick `MuseGadget-<ID>`. The app
   connects over BLE.
3. When the device screen shows the pairing confirmation prompt, press the
   **front (talk) key** once. Rules in the source: the press must begin
   after the prompt is on screen (an earlier press confirms nothing), and
   the prompt waits 60 s (`PAIRING_CONFIRM_WINDOW_MS`, line 193); after
   that it times out (`pairing_confirm_timeout`) and pairing must be
   restarted from the app. On an unpaired device the talk key confirms;
   it only dismisses the prompt for a re-setup of a device that is already
   set up (`talk_press_dismisses()`).
4. After the press the screen shows `pairing_confirmed`. The app then has
   120 s (`PAIRING_CONFIRMED_IDLE_TIMEOUT_MS`, line 194) to send the device
   credentials. The SDK token is present (48 chars), so the "no SDK token"
   warning (line 4247) should not appear.
5. The device stores the credentials in NVS, connects the control
   WebSocket and registers. For the next phase, run the listener during
   pairing and look for `link.register` lines, `ws=up` heartbeats and
   `@amusant.diag` with `"link":"connected"` (formatter names:
   `unavailable`, `off`, `disconnected`, `connected`).

Before pairing: owner approval and a fresh read-only backup, because
pairing writes NVS (section 1 is the current backup; it was taken before
the Diag flash, so its NVS is from v1). Restore to v1 is still never
demonstrated.

## 10. Status

| Item | Status |
|---|---|
| Fresh full backup, two matching reads, outside the repo | PASS |
| Region diff vs 12-13 backup | PASS (only NVS differs) |
| Diag artifacts match recorded hashes | PASS for app and `sdkconfig`; bootloader and otadata had no recorded hash (provenance and content checked, section 2) |
| Diag partition table identical to device | PASS |
| Signature verification at boot | Not performed by the candidate bootloader (section 3) |
| Flash Diag image | Done by the owner (OWNER-RUN); Kiro's attempt BLOCKED |
| `verify-flash` bootloader, partition table, app | PASS (twice) |
| `verify-flash` otadata | Mismatch explained by first-boot bootloader write (INFERRED from code + matching bytes); owner accepted. Not PASS |
| Diag boot | PASS: no abort, no errors, `muse: ready` 1,405 ms, IP 9,655 ms, uptime 274 s without restart. First 824 ms not captured |
| NVS handling | PASS: no wipe; settings, Wi-Fi credentials and SDK token kept; unpaired as before |
| BLE / pairing state | Unpaired, advertising |
| `register` lines, Link | NOT RUN (blocked: unpaired) |
| `amusant.diag` snapshot | PASS: 2 snapshots, 287-288 B of 448, no identifiers |
| Heap vs v1 | Diag has more free internal, DMA and PSRAM; internal minimum 31 K vs 7 K (section 8) |
| `running image not validated` | Not printed. B1: NOT RUN (capture ended before 300 s). B2: `OTA image validated (control WS up)` 72 ms after the register ack (section 11.6) |
| Avatar | Default Muse avatar (OWNER-REPORTED); expected without the hedgehog patch |
| Device state (end of B1) | Diag image running, unpaired, BLE advertising, Wi-Fi up, Link down (VERIFIED 22:48) |
| **Phase B2 (section 11)** | |
| Pairing with the Muse App | PASS: BLE connect to `auth_ok` 33.7 s, every step from the BLE connection on is in the capture (OWNER-RUN, Kiro listened only) |
| Restarts | 1, pairing-triggered (`restarting (setup)`, `RTC_SW_CPU_RST`, no crash record). The second host "boot marker" is the 15 s repeat of the boot-reason line, not a reset |
| `link.register` size | PASS: 2,821 bytes, limit 8,192, target 7,168. Acked 165 ms after sending |
| Model ID in registration | Not logged; `muse-gadget-m5stack-sticks3` from the Diag `sdkconfig` (INFERRED) |
| Credentials to Link up | 8.1 s (host), including the setup restart. Reset to register ack 4,055 ms (software reset) |
| Link stability | 106 `ws=up` heartbeats over 525 s, no drop |
| Heap with Link up vs reserve | PASS at all samples: DMA minimum 21,271 B (16 KiB reserve), largest DMA block 20,480 B (2 KiB). Internal minimum 28,815 B |
| PTT / voice | PASS: 5 voice turns, 2 replies played to the end, 3 interrupted on purpose by the next press; 0 errors. Internal and DMA heap unchanged during voice |
| Settings after pairing | Back to source defaults (mic 30 dB, bright 100, sleep 120 s); INFERRED owner-change wipe |
| Power-on boot with Link, Link reconnect, tunnel traffic | NOT RUN |
| Backup after pairing | NOT RUN. The section 1 backup holds the unpaired v1 NVS |
| Device state (end of B2) | Diag image, paired, Link up, BLE off, Wi-Fi on the network from provisioning (VERIFIED 00:59:26) |
| Restore | Never demonstrated |

## 11. Pairing, Link and PTT capture (phase B2)

Recorded 2026-12-14 from 00:49:27 to 00:59:27 (+08:00, 600 s). Owner
actions (OWNER-REPORTED): he paired the device in the Muse App (BLE add
device, front-key confirm), then tested push-to-talk voice several times.
Kiro only listened; no esptool, no flash read or write, no input other
than the two diag lines below.

Method (VERIFIED): `listen_pair.py` (git-ignored,
`.cache/v2/evidence/serial-diag-pair/`) opened `COM5` with DTR/RTS
deasserted, would reopen after re-enumeration (it never had to: no `port
lost` marker), and wrote only `>amusant.diag\n`, twice: (a) 5 s after Link
was first seen up, (b) at 540 s. Each send required `muse: ready` or a
heartbeat in the current boot. Output: `b2.raw.bin` 49,011 bytes,
`b2.lines.txt` 666 lines. "Host" times are seconds since the port opened;
"device" times are the log's own ms since that boot's reset.

### 11.1 What the capture covers

- The capture starts 7,536 s (about 2 h 6 min) into the B1 boot of
  section 5: same boot, same node ID, uptime continuous.
- Every pairing step from the phone's BLE connection onwards is in the
  capture (section 11.2). Missing: only what the owner did in the App
  before the phone connected (finding the advertised device leaves no
  device log).
- Before pairing, at host 11.7 s, a talk-key press woke the device: `PTT
  down (waking)`, released after 171 ms, nothing sent (unpaired). Waking
  started a rejoin of the phone hotspot (`looking for a saved wifi
  network`, IP at device 7,537,103 ms), so Wi-Fi was down before the press.
  No heartbeat appears until device 7,556,574 ms, although the B1 boot
  printed one every 5 s. Why Wi-Fi was down and the heartbeats paused:
  UNRESOLVED (nothing was logged before 00:49:27).

### 11.2 Pairing timeline (VERIFIED, B1 boot, device ms)

| Host s | Device ms | Event |
|---:|---:|---|
| 30.3 | 7,555,004 | Phone connects over BLE (`conn_handle=1`); MTU 256 at 7,556,025 |
| 31.3 | 7,556,092 | `get_device_info` (384-byte reply) |
| 31.5 | 7,556,281 | `pairing_client_hello` (518-byte reply); `pairing_encrypted` + `pairing_client_finished` at 7,556,821 |
| 32.1 | 7,556,936 | `status: confirm_required`, stage `advertising -> confirm`, `@pair.pending`: the confirm prompt |
| 37.9 | 7,562,697 | Talk key pressed, 5.76 s after the prompt. Stage `confirm -> confirmed`; `pairing_confirmed carries the SDK token (48 chars, sha256 <redacted>)`; status `pairing_confirmed` at 7,562,820 |
| 40.8 | 7,565,612 | App asks for a Wi-Fi scan, 2.9 s after the confirm; results (5 APs, 3 networks) returned at 7,568,829 |
| 61.8-62.4 | 7,586,522-7,587,131 | Credentials: 7 BLE writes reassembled to 1,523 bytes, `pairing_encrypted` + `provision_v2`, 24.3 s after the confirm (window 120 s). Stage `confirmed -> wifi` |
| 62.4-63.6 | 7,587,252-7,588,519 | Device leaves the hotspot (`disconnected reason=8`) and joins the network sent in the provisioning: IP after 1.28 s; `status: wifi_connected`, stage `wifi -> auth` |
| 63.6 | 7,588,558-7,588,559 | Owner change: `forgot 0 bonded phone(s); the connected one keeps its bond`; `owner change: Muse server, VM, device token and Developer mode back to their defaults` |
| 63.8 | 7,588,687-7,588,689 | `status: auth_ok`, stage `auth -> done`, `paired; restarting to connect without BLE` |
| 64.9 | 7,589,688-7,589,700 | Advertising stopped; BLE `disconnect reason=531` (NimBLE HCI base 0x200 + 0x13, remote user terminated: the phone closed the link; INFERRED) |
| 66.3 | 7,591,196 | `muse_restart: restarting (setup)`, then ROM `rst:0xc (RTC_SW_CPU_RST)` |

BLE connect to `auth_ok`: 33.7 s, of which 5.8 s was the owner's key press
and 24.3 s the App between confirm and credentials (network choice in the
App, INFERRED). BLE connect to register ack in the next boot: 40.2 s
(host).

NVS: no log line names an NVS write; the device's NVS was not read or
decoded. What the next boot reports (VERIFIED) and what it implies
(INFERRED):

| Item | After pairing |
|---|---|
| Device credentials | Present: `found device credentials in NVS, fetching leased VM` |
| Wi-Fi | The network from the provisioning is now the first saved one (`found provisioned creds in NVS, reconnecting (first: <redacted>)`); the B1 boot used the hotspot. The hotspot no longer has to stay on (section 9 item 1) |
| SDK token | Kept: 48 chars, same hash prefix as B1 |
| Node ID | Unchanged from B1 (`gadget-<ID>`), BLE name unchanged |
| BLE | `BLE setup disabled; long-press reset to pair again`; heartbeats `ble=off`. The phone's bond was kept |
| Settings | `vol 70, mic 30 dB, bright 100, sleep 120s` (B1: mic 18 dB, bright 75, sleep 60 s). These are the source defaults (`components/muse/muse_settings.c` lines 62-66; `MUSE_MIC_GAIN_TUNED` 30, `muse_settings.h` line 46). INFERRED cause: the owner-change wipe erases every NVS key not on its keep lists (`components/muse/muse_owner_keys.h` lines 58-89, "Anything not listed goes before the pairing's erase"), which includes these settings |
| Power record | No `@power.saved` line in this boot (B1 printed v1's record); consistent with the same wipe (INFERRED) |

### 11.3 The two host "boot markers"

- **66.3 s: a real restart, triggered by pairing.** `paired; restarting to
  connect without BLE` → `muse_restart: restarting (setup)` → ROM
  `rst:0xc (RTC_SW_CPU_RST)`. The new boot reports `boot: intentional
  restart (setup, from core 0); chip: software, raw 0x0c/0x0c`, and both
  snapshots say `"reset":"sw"`. Source: an owner change restarts once
  `auth_ok` is out (`main/app.c` line 2547). No `crash:` line (printed
  after a recorded crash, `components/muse_restart/muse_restart.c` lines
  139-141); 0 matches for `panic`, `Guru`, `abort`, `wdt`, `brownout`,
  `Rebooting` in the raw bytes.
- **82.2 s: not a restart.** The line is the same `link.main: boot:
  intentional restart ...` at device 15,815 ms. `muse_restart_log_boot()`
  logs the boot reason at boot and again from a one-shot 15 s timer
  (`muse_restart.c` lines 148-160). Uptime is continuous (heartbeats
  t=11 s then t=16 s; snapshot `t_ms` 8,541 then 473,002). The host script's
  boot pattern matches `link.main: boot:`, so it took the repeat for a
  boot; that only reset its send gate.
- No further restart: the last heartbeat is t=531 s.

### 11.4 Boot after pairing (VERIFIED, complete from the ROM banner)

This software-reset boot was captured from the first ROM line, unlike the
power-on boot of section 5 (first 824 ms lost). The reset types differ, so
the timings are not a power-on baseline.

| Milestone | Device ms |
|---|---:|
| 2nd-stage bootloader (IDF v6.0.3, compiled 15:15:24) | 24 |
| App loaded from `0x20000` | 489 |
| `app_main()` | 799 |
| `HEAP after config+id` (202 K / 128 K) | 889 |
| `muse: ready` (32,927 B internal free) | 1,302 |
| Got IP (saved channel, boot scan skipped, first attempt) | 1,586 |
| VM list `HTTP 200` | 2,316 |
| Link TLS connected (764 ms) | 3,105 |
| WebSocket upgraded | 3,545 |
| Noise session established | 3,857 |
| `control WebSocket connected` | 3,864 |
| `sent link.register (2821 bytes)` | 3,890 |
| `got response status=200 on stream 1` | 4,006 |
| `link.register acked; tunnel may open` | 4,055 |
| Tunnel stream open | 4,059 |
| `OTA image validated (control WS up)` | 4,127 |
| Muse chat session connected (1,304 ms: TLS 713, upgrade 273, Noise 314, subscribe 2) | 4,942 |
| First `ws=up` heartbeat (t=6 s) | 7,394 |

- Image: `1.0.0+g66497341.dirty`, compiled `Dec 13 2026 14:59:21`, the
  same 7-entry partition table. The bootloader logs `Enabling default
  flash chip QIO` and `SPI Mode : QIO`, which confirms the QIO switch
  assumed in section 3.
- Banner unchanged except the settings (section 11.2): serial all zero,
  WHITE, USA, `Verify: NO FUSE DRIVER`, `community pairing: no
  manufacturer attestation`.
- Audio self-test at 30 dB: left mic -56.8 dBFS idle, right channel
  -100 dBFS (mono mic), capture 16,139 Hz, playback 16,162 Hz: the same as
  v1 ([`serial-baseline-v1.md`](serial-baseline-v1.md) section 6 item 3).

### 11.5 Link (VERIFIED unless marked)

- **Credentials to Link up: 8.1 s.** Host: last credentials chunk read at
  62.39 s, register ack read at 70.46 s (host reads arrive in batches of
  about 0.2 s). Device: `provision_v2` to `restarting (setup)` 4.07 s, then
  reset to ack 4.06 s; the sum (8.13 s) agrees.
- **Reset to Link ready: 4,055 ms** (`app_main` to ack 3,256 ms), for a
  software reset with a cached Wi-Fi channel. A power-on boot needed
  9,655 ms just for the IP in section 5; power-on to Link ready is NOT RUN.
- **Registration size: 2,821 bytes.** The logged value is
  `control_tx.json_len`, the `strlen()` of the serialized `link.register`
  JSON (`main/noise_control.cpp` lines 3603-3622 and 3189-3194), without
  transport framing. That is 34% of the 8,192-byte limit, 5,371 bytes under
  it and 4,347 bytes under the 7,168-byte target. PASS. The JSON includes
  the network name and LAN address (`build_register_json()`, lines
  2014-2024), so the size changes by a few bytes with the network. The
  `link.register: N bytes` line named in
  [`build-baseline.md`](build-baseline.md) section 5 (line 3620) is compiled
  only with `CONFIG_MUSE_WASM_APPS`, which the Diag build leaves off, so the
  `sent link.register (N bytes)` line is the measurement.
- **Model ID:** not logged. The Diag `sdkconfig` sets
  `CONFIG_MUSE_DEVICE_MODEL_ID="muse-gadget-m5stack-sticks3"`, sent as
  `model_id` (`noise_control.cpp` line 2001, `main/register_family.h` line
  47). INFERRED; not observed on the wire.
- **Ack:** `status=200` 116 ms and `acked` 165 ms after the send. The
  tunnel netif came up and tunnel stream 2 opened (status 200 at
  4,207 ms). Tunnel traffic was zero throughout (`tun rx+0/0B tx+0/0B
  drop+0`).
- **Stability:** 106 heartbeats with `ws=up raw=up` from t=6 s to t=531 s
  (in 105 lines, see 11.9), no disconnect, no reconnect.
- **Muse voice without a Muse token:** the settings line still says `muse
  no token`, but the chat session connects `via device account, keyless`.
  In v1 phase A2 the talk key was blocked by the missing token
  ([`serial-baseline-v1.md`](serial-baseline-v1.md) section 9.5).

### 11.6 OTA verify

`OTA image validated (control WS up)` at 4,127 ms, 72 ms after the ack
(`main/app.c` lines 5272-5286, `esp_ota_mark_app_valid_cancel_rollback()`).
`running image not validated`: 0 matches (v1 printed it at about 300 s
because its Link never came up). otadata already held a seq-1 VALID record
(section 4.3), so this call probably wrote nothing (INFERRED from ESP-IDF
behaviour; not checked). No rollback.

### 11.7 Heap

| State | Internal free / largest (B) | Internal min | DMA free / largest | DMA min | PSRAM free | Source |
|---|---|---:|---|---:|---:|---|
| B1 boot, pairing over BLE (7,555-7,585 s) | 42 K / 23 K | 31 K | 34-35 K / 23 K | | 4,819-4,823 K | heartbeats |
| New boot, Link not yet up (t=1 s) | 34 K / 24 K | 32 K | 27 K / 24 K | | 4,728 K | heartbeat |
| Link up, idle, before PTT (8.5 s) | 37,239 / 20,480 | 28,815 | 29,647 / 20,480 | 21,271 | 3,903,836 (min 3,716,732) | snapshot (a) |
| Link up, voice turns (t=21-91 s) | 36 K / 20 K | 28 K | 28 K / 20 K | | 3,340 K | heartbeats |
| Link up, idle, after PTT (473 s) | 37,115 / 20,480 | 28,815 | 29,523 / 20,480 | 21,271 | 3,903,468 (min 3,406,544) | snapshot (b) |
| B1, Link down, BLE advertising (section 7) | 40,031 / 23,552 | 32,063 | 32,415 / 23,552 | 24,495 | 4,938,188 | snapshot |
| v1 A2, Link down (section 8) | 33-34 K / 16 K | 7 K | 26 K / 16 K | | 3,237 K | heartbeats |

Snapshots (sent at host 75.6 s and 540.1 s, answered 0.2 s later):

```text
@amusant.diag {"v":1,"t_ms":8541,"reset":"sw","link":"connected","flags":["diag"],"leases":[],"app":{"len":2293760,"slot":4063232,"free":1769472},"int":{"free":37239,"largest":20480,"min":28815},"dma":{"free":29647,"largest":20480,"min":21271},"psram":{"free":3903836,"largest":3801088,"min":3716732}}
@amusant.diag {"v":1,"t_ms":473002,"reset":"sw","link":"connected","flags":["diag"],"leases":[],"app":{"len":2293760,"slot":4063232,"free":1769472},"int":{"free":37115,"largest":20480,"min":28815},"dma":{"free":29523,"largest":20480,"min":21271},"psram":{"free":3903468,"largest":3801088,"min":3406544}}
```

JSON 287 and 289 bytes (lines 301 and 303) of the 448-byte cap; both parse;
`"link":"connected"`; no identifiers. PASS.

- **Internal minimum 28,815 B**, reached between the t=1 s heartbeat (min
  32 K) and the t=6 s one (min 28 K): during Link and Muse chat setup
  (2.4-7.4 s). Snapshot (b) has the same minimum, so the voice turns did
  not go lower. During pairing the since-boot minimum of the B1 boot stayed
  at 31 K up to the last heartbeat (7,586,606 ms); the 4.6 s from the
  credentials to the restart have no heap report (NOT RUN).
- **Link reserve (16 KiB total free DMA, 2 KiB largest DMA block):** the
  lowest total free DMA since boot is 21,271 B, 4,887 B above the reserve.
  The largest DMA block is 20,480 B in both snapshots and 20 K in every
  heartbeat. PASS at every sample. No counter tracks the smallest largest
  block, so that is NOT RUN.
- **Link up compared with B1 Link down:** internal free -2,792 B, largest
  -3,072 B, minimum -3,248 B; DMA -2,768 / -3,072 / -3,224 B; PSRAM free
  -1,034,352 B (-1,010 KiB). Not like for like: B1 advertised over BLE,
  here NimBLE is started but not advertising, and the Muse chat session
  came up together with Link, so the costs are not separated.
- **Against v1:** v1 never had Link up, so there is no Link-up v1 figure.
  The Diag image with Link up still has more internal and DMA headroom
  than v1 without Link (internal minimum 28 K against 7 K; DMA 28 K / 20 K
  against 26 K / 16 K).
- **Idle drift** over 464 s with Link up (snapshot a to b): internal and
  DMA -124 B, PSRAM -368 B, minima unchanged. Two samples; not a leak test.

### 11.8 Push-to-talk and voice (VERIFIED)

Seven talk-key presses: the wake press before pairing (section 11.1), one
tap after pairing (211 ms, `tap: under 250 ms, nothing sent`), and five
voice turns.

| Turn | Hold (`PTT down` to `PTT up`) | Recorded | Request | Ack after send | Reply text | `PTT up` to reply audio | Result |
|---:|---:|---:|---:|---:|---:|---:|---|
| 1 | 773 ms | 0.90 s | 38,644 B | 702 ms | 162 chars | 7,319 ms | Played to the end: 12.12 s audio, 19.19 s total |
| 2 | 13,181 ms | 13.28 s | 566,856 B | 510 ms | 144 chars | 2,956 ms | Interrupted at 30% by the press for turn 3 |
| 3 | 6,989 ms | 6.96 s | 297,204 B | 360 ms | 150 chars | 4,102 ms | Interrupted at 20% by turn 4 |
| 4 | 2,044 ms | 2.04 s | 87,284 B | 453 ms | 189 chars | 3,402 ms | Interrupted at 40% by turn 5 |
| 5 | 2,167 ms | 2.14 s | 91,552 B | 408 ms | 99 chars | 3,322 ms | Played to the end: 8.19 s audio, 11.25 s total |

"Ack after send" runs from the `voice note: ... byte request` line to
`chat/stream ack`; "reply audio" from `PTT up` to `reply audio after`
(the firmware's own figure counts from the send). The firmware's timing
line, in ms after the end of recording (145-161 ms after `PTT up`,
derived from its ack and done figures): turn 1 `sent +31 ack +732 text
+5861 done +7165`, turn 5 `sent +9 ack +415 text +2474 done +3152`.
Cancelled turns print no timing line.

- Each turn opened its chat stream (`POST /chat/stream`, streams 2-6)
  12-417 ms after the press, while the key was still held. A press during
  playback logs `reply interrupted` and `turn cancelled` within 29 ms and
  opens the next stream: the interruptions were the owner starting the
  next turn, and the firmware handled them without errors.
- Request size is 42,667 B per recorded second plus 243-245 B in all five
  turns: base64 of 16 kHz 16-bit mono PCM plus a fixed header (INFERRED).
- Levels at 30 dB mic gain: RMS -28.5 to -32.0 dBFS, peak 0 dBFS with 0-2
  clipped samples per turn. Whether the restored 30 dB default is too high
  for this mic was not assessed.
- What the owner said and the reply text are not in the log (only lengths
  and message IDs, redacted here). Recognition and reply quality: not
  reported by the owner, NOT RUN.
- Heap: internal 36 K / 20 K and DMA 28 K / 20 K in every heartbeat before,
  during and after the turns; internal and DMA minima unchanged (28,815 /
  21,271 B). PSRAM free fell from 3,813 K to 3,340 K by the first heartbeat
  after turn 1 started (t=21 s), stayed there through turn 5's reply and
  was back at 3,812 K at t=96 s, after that reply ended. The PSRAM minimum
  since boot fell by 310,188 B to 3,406,544 B. The turn-2 request
  (566,856 B) is larger than the lowest PSRAM dip below idle (497,292 B), so
  it was not held whole in memory on top of idle use; INFERRED that the
  audio is streamed while recording, which fits the stream opening at the
  press.

### 11.9 Errors, warnings and capture quality

- 0 `E` lines. 0 matches in the raw bytes for `panic`, `Guru`, `abort`,
  `wdt`, `brownout`, `Rebooting`, `rollback`, `not validated`, `error`,
  `fail`. The 3 `timeout` matches are the Wi-Fi driver's `bcn_timeout`
  setting.
- 9 `W` lines:
  - `link.wifi` reason 8 (station leaving), 2 when provisioning switched
    networks and 3 at the setup restart (driver stop, `scheduling
    reconnect` before the reset). Expected.
  - `Muse Wi-Fi connect blocked; another setup operation is active`
    (7,588,254 ms, during provisioning) and `device token maintenance
    blocked; another setup operation is active` (2,358 ms, while the VM was
    being fetched): the setup operation gate (`main/app.c` lines 485-492)
    was held. No later retry line for the token maintenance appears;
    whether it reran is UNRESOLVED. Voice worked.
  - `plaintext status suppressed: ws_connected` (`main/ble_server.c` line
    1009): after pairing the BLE status is not sent unencrypted. Expected.
  - `i2s_common ... full-duplex`, once per boot as before. LVGL printed its
    4 deprecation `[Warn]` lines as before.
- Capture loss: between host 509.0 s and 519.0 s the reader got no bytes,
  and the heartbeat at device 447,665 ms lost its last 20 bytes or so
  (`0/0B tx+0/0B drop+0` and the line end); the next heartbeat follows on
  the same line. `b2.raw.bin` has the same cut, so the bytes were lost
  before the host wrote them (USB-Serial/JTAG or the host USB stack,
  INFERRED). No other gap.
- Counts: 114 heartbeats (7 in the B1 boot, 107 after the restart, 106 of
  them `ws=up`), 2 `register` lines (sent, acked), 17 lines containing
  `pair`, 14 containing `PTT`.

### 11.10 Not run and open items

- Power-on boot to Link ready; Link reconnect after a Wi-Fi or server loss.
- Heap during the 4.6 s from credentials to the setup restart; the smallest
  largest DMA block.
- Tunnel traffic (0 bytes in the whole capture).
- STT and reply quality as heard by the owner.
- A backup after pairing. The section 1 backup holds the unpaired v1 NVS;
  the device's NVS now holds the pairing, the provisioned Wi-Fi and reset
  settings. Whether the owner took one before pairing: not reported.
  Restore is still never demonstrated.
- Risk R5 (board-init abort): 2 boots observed (B1 power-on, B2 software
  reset), no abort.
- Sanitizing (VERIFIED): MACs, node ID, BLE name suffix, token hash, network
  names, BSSIDs, IP addresses, server host name, VM, message and session IDs
  are left out or shown as `<redacted>`/`<ID>`. Checked with
  `redact_scan.py` and `scan_extra.py`, both extended with these
  identifiers from the B2 log.
