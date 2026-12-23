# Jellii Unleashed (Amusant v2): G0 round-trip restore test
> **Procedure current, G0 results historical** (the restore scripts and the device-identity check are in use; the runs and counts below are of 2026-12-14, before the G1 work was merged to `main`). Current status: [`gate-g1.md`](gate-g1.md).

Task 3 (Checkpoint G0). Phase R1 recorded 2026-12-14 from 01:17 to 01:23,
phase R2 from 01:27 to 01:33 and phase R3 from 11:48 to 11:54 (+08:00,
workstation clock). Author: Kiro implementation session; **not an
independent review**.

Labels: **VERIFIED** (observed in this session, command shown),
**INFERRED**, **UNRESOLVED**, **OWNER-RUN** / **OWNER-REPORTED**.
Statuses: PASS / FAIL / BLOCKED / NOT RUN.

Purpose: demonstrate that a whole-flash backup can be written back and the
device returns to the saved state. Before R2 restore was documented
([`device-baseline.md`](device-baseline.md) section 8) but never run.

Owner-approved plan:

| Phase | Who | What |
|---|---|---|
| R1 | Kiro | Read-only backup of the current state (Diag image, paired, Link up); checks; owner script |
| R2 | Owner | Whole-flash write of the v1 backup `sticks3_g0_unpaired_20261213-2221_8MB.bin`; then a listen-only check that v1 boots |
| R3 | Owner | Whole-flash write of the R1 backup; then a listen-only check that Diag boots and Link reconnects without re-pairing |

The writes are owner-run because Kiro's tool safety layer refuses
`write-flash` ([`serial-baseline-diag.md`](serial-baseline-diag.md)
section 4.1).

R1 approval (chat): read-only esptool (`read-flash`, `verify-flash`,
`flash-id`) on `COM5` with `--before default-reset` and `--after
watchdog-reset` (or `--after no-reset` between consecutive reads), and a
short listen-only capture. Not approved and not done: write-flash, erase,
espefuse writes, console input, push or CI.

Environment: ESP-IDF v6.0.3 (`export.ps1`, `PYTHONPATH` removed), esptool
v5.7.0 from the IDF Python env, `PYTHONIOENCODING=utf-8`. No process held
`COM5` before the reads (checked with `Get-CimInstance Win32_Process`).
Raw output and logs stay in the git-ignored
`.cache/v2/evidence/restore/`. The two reusable tools, `Restore-Image.ps1`
and `check_image.py`, were used from there during R1-R3 and moved into the
repository at `scripts/v2/restore/` in the G0 close-out (section 5.1); the
one-off runners (`run_r1.ps1`, `listen_alive.py`) stay in the cache.

## 1. R1 backup (VERIFIED)

Runner `run_r1.ps1`:

```powershell
esptool --chip esp32s3 --port COM5 -b 921600 --before default-reset --after no-reset `
  read-flash 0x0 0x800000 <BACKUP_DIR>\sticks3_g0_diag_paired_20261214-0117_8MB.bin
esptool --chip esp32s3 --port COM5 -b 921600 --before no-reset --after watchdog-reset `
  read-flash 0x0 0x800000 <BACKUP_DIR>\sticks3_g0_diag_paired_20261214-0117_8MB.read2.tmp.bin
python listen_alive.py --total 40 --tag r1-alive     # listen-only, section 4
Get-FileHash -Algorithm SHA256 <both>
```

| Item | Value |
|---|---|
| File | `<BACKUP_DIR>\sticks3_g0_diag_paired_20261214-0117_8MB.bin` (outside the repo) |
| Size | 8,388,608 bytes (`0x0`-`0x7FFFFF`) |
| SHA-256 | `43d564ef01b13d528766d28049e3bd1df684330a120cc820c8201062b1cbccb0` |
| Second read | Same SHA-256 and size; the temporary second read was deleted after comparison |
| Read times | 01:17:31-01:18:38 (66.3 s transfer) and 01:18:38-01:19:39 (60.0 s) |
| Device state at the read | Diag image `1.0.0+g66497341.dirty`, paired, Link up (end of phase B2, [`serial-baseline-diag.md`](serial-baseline-diag.md) section 11) |
| Contains secrets | **Yes**: NVS holds the device (pairing) credentials, the provisioned Wi-Fi network and password, the SDK token and owner data. Keep private; never commit, upload or attach |

The first read ended with `--after no-reset` and the second started with
`--before no-reset`, so the app did not boot between the reads (it writes
NVS at boot). The second read ended with `--after watchdog-reset`; the app
booted (section 4).

The app booted once after the read, so NVS on the device may already
differ slightly from the backup (INFERRED: PHY calibration and boot records
are written at boot). R2 overwrites the device anyway, and R3 writes the
backup, not the 01:19 state.

## 2. Region comparison: R1 backup vs v1 backup (VERIFIED)

`.cache/v2/evidence/serial-diag/regions.py` (hashes and byte counts only;
NVS not decoded). Output kept in `regions.txt`. Old file:
`sticks3_g0_unpaired_20261213-2221_8MB.bin`, SHA-256
`491e25fa...4e4842`.

| Region | Offset | Size | Identical | Differing bytes | Non-0xFF bytes R1 / v1 |
|---|---|---:|---|---:|---|
| Bootloader area | `0x0` | 64 KiB | **no** | 41 | 22,209 / 22,210 |
| Partition table | `0x10000` | `0xC00` | yes (SHA-256 `67b8fece...`) | 0 | 242 / 242 |
| Rest of partition-table sector | `0x10C00` | `0x400` | yes (erased) | 0 | 0 / 0 |
| nvs | `0x11000` | 48 KiB | **no** | 9,715 | 40,680 / 38,958 |
| otadata | `0x1D000` | 8 KiB | yes (seq 1 VALID) | 0 | 12 / 12 |
| phy_init | `0x1F000` | 4 KiB | yes (erased) | 0 | 0 / 0 |
| ota_0 | `0x20000` | 3,968 KiB | **no** | 2,241,720 | 3,349,039 / 3,319,760 |
| ota_1 | `0x400000` | 3,968 KiB | yes (erased) | 0 | 0 / 0 |
| prod_data, prod_bak | `0x7E0000` | 2 x 4 KiB | yes (erased) | 0 | 0 / 0 |
| Tail to `0x7FFFFF` | `0x7E2000` | 120 KiB | yes (erased) | 0 | 0 / 0 |

- Bootloader: the Diag build's bootloader against v1's; both are 22,752
  bytes (section 3).
- ota_0: the Diag app against the v1 app. The R1 `ota_0` also holds v1
  bytes past the end of the Diag image, because the owner's B1
  `write-flash` erased only the sectors the Diag app needed (INFERRED from
  the non-0xFF counts). The whole-flash write in R2/R3 replaces all of it.
- nvs: pairing, provisioning and the owner-change wipe of phase B2
  ([`serial-baseline-diag.md`](serial-baseline-diag.md) section 11.2).
- **Partition table identical** in both images and equal to the recorded
  table, so writing either image does not change the partition geometry.

## 3. Image sanity checks (VERIFIED)

`check_image.py IMAGE --expect-version V`, run in R1 from
`.cache/v2/evidence/restore/`, now `scripts/v2/restore/check_image.py`
(read-only; outputs `check-v1-2221.txt`, `check-diag-paired.txt`).

| Check | v1 2221 backup | R1 Diag paired backup |
|---|---|---|
| Size 8,388,608 bytes | PASS | PASS |
| Bootloader at `0x0`: magic `0xE9`, chip ID 9 (ESP32-S3), header checksum, appended SHA-256 | PASS: 3 segments, 22,752 B, IDF v6.0.3, built `Nov 13 2026 12:37:42` | PASS: 3 segments, 22,752 B, IDF v6.0.3, built `Dec 13 2026 15:15:24` |
| Bootloader header flash mode | DIO (2) | DIO (2) |
| Partition table MD5 entry | PASS (7 entries) | PASS (7 entries) |
| Geometry = expected 7 entries; bytes = recorded table `67b8fece...` | PASS | PASS |
| ota_0 image checksum and appended SHA-256 | PASS: 8 segments, 3,211,264 B | PASS: 8 segments, 2,293,760 B |
| ota_0 app descriptor | `muse-gadget` `999.0.0`, IDF v6.0.3, built `Nov 13 2026 12:39:40`, secure version 0 | `muse-gadget` `1.0.0+g66497341.dirty`, IDF v6.0.3, built `Dec 13 2026 14:59:21`, secure version 0 |
| otadata | entry 0 seq 1 VALID, CRC OK; entry 1 erased | same |
| NVS page states (counts only) | 10 FULL, 1 ACTIVE, 1 EMPTY; none CORRUPT | same |

The R1 app length (2,293,760 B) equals the `app.len` of the Diag
snapshots; the signed file is 4,096 B longer (signature sector,
[`serial-baseline-diag.md`](serial-baseline-diag.md) section 7). The v1
values equal [`device-baseline.md`](device-baseline.md) section 6.

## 4. Alive check after the R1 reads (VERIFIED, `r1-alive.lines.txt`)

`listen_alive.py` opens `COM5` with DTR/RTS deasserted, reopens after
re-enumeration and never writes a byte. Opened 01:19:40, right after the
watchdog reset; 6,563 raw bytes, 90 lines. The `### closed` marker came at
70 s instead of 40 s (port close delay seen before, INFERRED).

| Item | Device ms / result |
|---|---|
| First captured line | 1,197 ms (earlier boot lines lost while the port re-enumerated) |
| `muse: ready` | 1,347 ms (32,915 B internal free) |
| `sent link.register (2821 bytes)` | 4,252 |
| `link.register acked; tunnel may open` | 4,454 |
| `OTA image validated (control WS up)` | 5,225 |
| Heartbeats | 8 from t=2 s to t=37 s: t=2 s `ws=down`, then 7 with `ws=up raw=up ble=off` |
| Heap (heartbeats) | Link up: `int=36K/20K min=28K dma=28K/20K psram=3813K`, as in phase B2 |
| Reset reason | `boot: power-on; raw 0x01/0x01` (the watchdog reset again reports power-on, as in B1) |
| Errors | 0 `E` lines; 0 panic, abort, watchdog or brownout matches; 2 `W` lines of known kinds (`device token maintenance blocked; another setup operation is active`, `plaintext status suppressed: ws_connected`) |

Result: PASS. The Diag image still boots and Link comes up without
re-pairing after the read-only esptool session.

## 5. Owner restore script

`scripts/v2/restore/Restore-Image.ps1` (committed in the G0 close-out;
R1-R3 ran it from the git-ignored `.cache/v2/evidence/restore/`, see
section 5.1). Parameters: `-Image <path>`, `-ExpectedSha256 <hex>`,
optional `-Port` (default `COM5`), `-IdfExport` (default
`C:\esp\v6.0.3\esp-idf\export.ps1`), `-LogDir` (default
`<repo>\.cache\v2\evidence\restore`), `-DryRun`, `-Yes` (skip the typed
confirmation). Steps:

1. Removes `PYTHONPATH`, dot-sources the `-IdfExport` script (aborts if it
   is missing), sets `PYTHONIOENCODING=utf-8`, prints the esptool version.
2. Aborts unless the file exists, its size is 8,388,608 bytes, its SHA-256
   equals `-ExpectedSha256`, and `check_image.py` passes (section 3).
3. Aborts if a `listen*.py`, esptool or idf monitor process is running (it
   could hold the port).
4. Asks the owner to type `WRITE` (case-sensitive).
5. Write (chip stays in the ROM loader afterwards):
   `esptool --chip esp32s3 --port COM5 -b 921600 --before default-reset --after no-reset write-flash --flash-mode keep --flash-freq keep --flash-size keep 0x0 <image>`.
   esptool checks the hash of the written data itself.
6. Verify before the app boots, then boot the restored image:
   `esptool --chip esp32s3 --port COM5 -b 921600 --before default-reset --after watchdog-reset verify-flash --flash-mode keep --flash-freq keep --flash-size keep 0x0 <image>`.
   Over USB-Serial/JTAG `default-reset` enters the ROM loader again, so NVS
   still equals the image when it is compared (INFERRED from esptool's
   reset behaviour; phase B1 used the same sequence for reads).
7. Prints `RESULT: PASS` or `RESULT: FAIL` with the failing step, and logs
   to `restore-<timestamp>.log` in `-LogDir` (MAC lines dropped). In R1-R3
   the log was written next to the script, which was then the same
   directory.

Options (checked with `esptool write-flash --help` and `esptool
verify-flash --help`, v5.7.0): both commands accept `--flash-mode`,
`--flash-freq` and `--flash-size` with the value `keep`. With `keep`
esptool does not patch the bootloader header at `0x0`, so the written and
compared bytes are exactly the file's. `write-flash` erases only the range
it writes, here the whole 8 MiB; `--erase-all` is not used.

If `write-flash` fails, the script stops before `verify-flash` and says so;
the chip is then still in the ROM loader with a partial image. Rerun the
script; do not report the restore as done.

### Dry run (VERIFIED)

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .cache\v2\evidence\restore\Restore-Image.ps1 `
  -Image <BACKUP_DIR>\sticks3_g0_unpaired_20261213-2221_8MB.bin `
  -ExpectedSha256 491e25fac06bf128c2fc7544d4eeeb6d2b0d61ea54ceb105faacab694c5e4842 -DryRun
```

| Run | Result |
|---|---|
| v1 2221 backup, correct SHA-256 | `RESULT: DRY-RUN PASS` (size, SHA-256, `check_image.py`, no port holder); exit 0 |
| R1 backup, correct SHA-256 | `RESULT: DRY-RUN PASS`; exit 0 |
| R1 backup with the v1 SHA-256 (negative test) | `FAIL: SHA-256 ... does not equal expected ...`, `RESULT: FAIL`; exit 1 |

The dry run prints both esptool commands and runs neither; the device was
not touched.

### 5.1 Move into the repository (G0 close-out, 2026-12-14)

The independent review (issue 6) found that the only tested restore tools
lived in `.cache/v2/`, which the gate listed for cleanup. Both were moved
to `scripts/v2/restore/` and the originals deleted from the cache; the logs,
raw captures and one-off runners were not moved.

| File | SHA-256 of the version used in R1-R3 | Changes in the repository copy |
|---|---|---|
| `Restore-Image.ps1` | `a24643fdb91b9d5f895b533d9761b84aac8cd6...` (prefix recorded at the move) | New parameters `-IdfExport` (default as before) and `-LogDir` (default `.cache/v2/evidence/restore` of the repo, so logs never land in `scripts/`); abort if the export script is missing; help text. Esptool arguments, checks and order unchanged |
| `check_image.py` | `05660ddd734afab5e3aed220f5f8edcd7fafa2...` (prefix recorded at the move) | Docstring note only |

Checked before committing: no MAC, serial, token, node ID, network name or
host name in either file (the identifier scans of section 9 found 0 hits);
the only paths are the documented `-IdfExport` default and the repo-relative
log default. VERIFIED after the move, without device access: the script
parses without errors; `check_image.py` on the v1 2221 backup prints
`RESULT: PASS`; a dry run with a missing `-IdfExport` and a temporary
`-LogDir` stops with `FAIL: ESP-IDF export script not found`, exit 1, and
writes its log only to that directory. A full dry run was not repeated,
because it calls `esptool version` and the close-out allowed no esptool use.

Current owner command (same behaviour as section 6):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\v2\restore\Restore-Image.ps1 -Image <backup.bin> -ExpectedSha256 <sha256> -IdentityFile <BACKUP_DIR>\device-identity.json
```

## 6. Owner commands

Close every serial monitor or listener first. Each command asks for
`WRITE` before it writes. Add `-DryRun` to check the image without
touching the device.

These are the commands as run in R2 and R3. The script no longer exists at
that path: from the repository root use
`scripts\v2\restore\Restore-Image.ps1` with the same arguments
(section 5.1).

**R2: write the v1 backup (unpaired v1 state of 2026-12-13 22:21)**

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File <REPO>\.cache\v2\evidence\restore\Restore-Image.ps1 -Image <BACKUP_DIR>\sticks3_g0_unpaired_20261213-2221_8MB.bin -ExpectedSha256 491e25fac06bf128c2fc7544d4eeeb6d2b0d61ea54ceb105faacab694c5e4842
```

**R3: write the R1 backup (Diag, paired, 2026-12-14 01:17)**

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File <REPO>\.cache\v2\evidence\restore\Restore-Image.ps1 -Image <BACKUP_DIR>\sticks3_g0_diag_paired_20261214-0117_8MB.bin -ExpectedSha256 43d564ef01b13d528766d28049e3bd1df684330a120cc820c8201062b1cbccb0
```

### What to expect after R2 (v1)

- The device reboots into v1 (`999.0.0`) with the **hedgehog avatar**
  (compiled into the v1 image, [`serial-baseline-diag.md`](serial-baseline-diag.md)
  section 4.2).
- v1 NVS is the unpaired state: BLE advertising, "always on while
  unpaired"; settings mic 18 dB, brightness 75, sleep 60 s; Wi-Fi tries the
  phone hotspot saved in that backup (turn the hotspot on if Wi-Fi should
  come up). Link stays down; the Muse App shows the device offline.
- **Do not pair the device in the Muse App while v1 is on it.** A new
  pairing changes the device credentials on the server side and would
  likely stop the R3 state from reconnecting (INFERRED).
- v1 prints `running image not validated` at about 300 s because its Link
  never comes up ([`serial-baseline-v1.md`](serial-baseline-v1.md)); no
  rollback is expected because otadata already says VALID and `ota_1` is
  empty (INFERRED).

### What to expect after R3 (Diag, paired)

- The device reboots into the Diag image (`1.0.0+g66497341.dirty`) with the
  **default Muse avatar**.
- NVS is the paired state of 01:17: BLE off, Wi-Fi on the provisioned
  network, settings mic 30 dB, brightness 100, sleep 120 s.
- Link reconnects **without re-pairing**: `link.register acked` within a
  few seconds of boot and `ws=up` heartbeats, as in section 4.

### Risk

If R3 does not reconnect (no `register acked`, `ws` stays down, or the
server rejects the device), the device may need **re-pairing in the Muse
App**. Possible causes (INFERRED, not observed): the server rotated or
revoked a device token after 01:17 (the firmware runs a device-token
maintenance step at boot), or a pairing was made during R2. The R1 image
itself is not changed by a failed reconnect and can be written again.

Restore writes NVS. Anything written to NVS on the device after the R1
read (the 01:19 boot, and the whole v1 run in R2) is lost when R3 writes
the backup.

## 7. R2 result: v1 backup written back

### 7.1 Write and verify (OWNER-RUN; script log read by Kiro)

The owner ran the R2 command of section 6 without `-DryRun`. Kiro read the
script's log, `.cache/v2/evidence/restore/restore-20261214-012725.log`
(git-ignored; the script already drops esptool's MAC lines, and the log
holds no other device identifier). The owner's pasted tail matches the
log's last lines.

| Step | Log (host clock) | Result |
|---|---|---|
| Image | `sticks3_g0_unpaired_20261213-2221_8MB.bin`, 8,388,608 B, SHA-256 `491e25fa...4e4842` | PASS: size, SHA-256 and `check_image.py` (all checks of section 3 for the v1 image) |
| Port holders | No listener, esptool or monitor process | PASS |
| Typed confirmation | Given (the script reached the write) | OWNER-RUN |
| `write-flash ... --flash-mode keep --flash-freq keep --flash-size keep 0x0` | 01:27:41-01:28:10; ESP32-S3 over USB-Serial/JTAG; `Flash will be erased from 0x00000000 to 0x007fffff`; `Wrote 8388608 bytes (2196012 compressed) at 0x00000000 in 22.2 seconds`; `Hash of data verified.`; `Staying in bootloader.`; exit 0, 29.2 s | PASS |
| `verify-flash ... 0x0` (whole 8 MiB) | 01:28:10-01:28:17; `Verifying 0x800000 (8388608) bytes at 0x00000000 ...`; `Verification successful (digest matched).`; `Hard resetting with a watchdog...`; exit 0, 7.2 s | PASS |
| Script result | `RESULT: PASS (the device was reset with a watchdog and boots the restored image)` | PASS |

The compare ran while the chip was still in the ROM loader, before the
restored app could boot and write NVS (section 5 step 6), so flash
`0x0`-`0x7FFFFF` equalled the v1 backup byte for byte at 01:28:17.

### 7.2 Boot to v1 (VERIFIED, listen-only, `r2-alive.lines.txt`)

`listen_alive.py --total 90 --tag r2-alive`: `COM5` opened at 01:31:19
with DTR/RTS deasserted, nothing written, closed at 01:32:49. Before the
capture no listener, esptool or monitor process was running (checked with
`Get-CimInstance Win32_Process`). No esptool command was run in this
phase. 18 lines, all heartbeats.

| Item | Result |
|---|---|
| Uptime | Heartbeats `t=184s` to `t=269s` (device 185,872 to 270,940 ms), every 5,004 ms, no gap |
| Boot time | 01:31:23 minus 185.9 s = about 01:28:17, the end of `verify-flash` (watchdog reset). So the device booted once from the restored flash and did not restart up to 01:32:48 (no reboot loop). INFERRED from host second resolution, about 1 s |
| Setup / BLE | `setup=advertising`, `ble=advertising` in all 18: the unpaired state of the v1 backup |
| Wi-Fi | `wifi=up` in all 18 |
| Link | `ws=down raw=down` in all 18; tunnel `rx+0/0B tx+0/0B drop+0` |
| Heap | `int=33K/16K min=7K dma=26K/16K psram=3237K` in all 18 |
| Errors | 0 `E` lines; 0 panic, abort, watchdog, brownout or `Rebooting` matches; 0 boot markers (the boot was before the capture) |

Which image runs: the boot banner (version `999.0.0`, `homelink-` node
prefix, settings line) fell before the capture and was not seen. The
heartbeat figures identify v1 instead:

| Unpaired, Wi-Fi up, BLE advertising, Link down | int free / largest | int min | dma | psram |
|---|---|---:|---|---:|
| **R2 (this capture)** | 33 K / 16 K | 7 K | 26 K / 16 K | 3,237 K |
| v1 phase A2, 14-299 s ([`serial-baseline-v1.md`](serial-baseline-v1.md) section 9.6) | 33-34 K / 16 K | 7 K | 26 K / 16 K | 3,237 K |
| Diag phase B1, same state ([`serial-baseline-diag.md`](serial-baseline-diag.md) section 8) | 38-39 K / 23 K | 31 K | 31 K / 23 K | 4,823 K |

The R2 heartbeats equal v1's in every field and differ from the Diag
image's by 1,586 K PSRAM free and 24 K internal minimum. With the flash equal to
the v1 backup (7.1), whose `otadata` selects `ota_0` holding `muse-gadget`
`999.0.0` (section 3), the running app is v1 (INFERRED from flash content
plus the heap fingerprint; the version string itself was not observed).

Not observed: the v1 OTA-verify warning at about 300 s (`running image not
validated`), because the capture ended at uptime 270 s. No rollback is
expected (section 6).

### 7.3 Owner observations (OWNER-REPORTED)

- The StickS3 restarted after the script and shows the **hedgehog
  avatar** (compiled into the v1 image). Not visible on serial.
- It joined the phone hotspot. Consistent with `wifi=up` in 7.2; the
  network name is not in the heartbeats and is not recorded.
- The device has **not** been paired in the Muse App while v1 is on it,
  and must not be before R3 (section 6). Consistent with
  `setup=advertising` in every heartbeat.

### 7.4 What R2 shows

A whole-flash backup was written back with full-flash verification and
the device booted into the backed-up firmware and NVS state (unpaired,
Wi-Fi provisioned, BLE advertising). This is one demonstrated restore of a
full backup (requirement 1.5). The round trip back to the Diag paired
state (R3) and Link reconnect without re-pairing were run afterwards
(section 8).

NVS on the device has changed since 01:28:17: v1 writes NVS at boot
(PHY calibration, section 1; INFERRED). The flash therefore no longer
equals the v1 backup byte for byte. That does not affect R3, which writes
the R1 image.

## 8. R3 result: R1 backup (Diag, paired) written back

### 8.1 Write and verify (OWNER-RUN; script log read by Kiro)

The owner ran the R3 command of section 6 without `-DryRun`. Kiro read the
newest script log, `.cache/v2/evidence/restore/restore-20261214-114817.log`
(git-ignored). It holds esptool's chip lines but no MAC line (the script
drops them; a MAC pattern match on the log found none). The owner's pasted
tail matches the log's last three lines.

| Step | Log (host clock) | Result |
|---|---|---|
| Image | `sticks3_g0_diag_paired_20261214-0117_8MB.bin`, 8,388,608 B, SHA-256 `43d564ef...cbccb0` (the R1 backup, section 1) | PASS: size, SHA-256 and `check_image.py` (bootloader built `Dec 13 2026 15:15:24`; ota_0 `muse-gadget` `1.0.0+g66497341.dirty`, 2,293,760 B; otadata seq 1 VALID; NVS 10 FULL, 1 ACTIVE, 1 EMPTY) |
| Port holders | No listener, esptool or monitor process | PASS |
| Typed confirmation | Given (the script reached the write) | OWNER-RUN |
| `write-flash ... --flash-mode keep --flash-freq keep --flash-size keep 0x0` | 11:48:38-11:49:06; `Flash will be erased from 0x00000000 to 0x007fffff`; `Wrote 8388608 bytes (2308747 compressed) at 0x00000000 in 20.7 seconds`; `Hash of data verified.`; `Staying in bootloader.`; exit 0, 27.7 s | PASS |
| `verify-flash ... 0x0` (whole 8 MiB) | 11:49:06-11:49:13; `Verifying 0x800000 (8388608) bytes at 0x00000000 ...`; `Verification successful (digest matched).`; `Hard resetting with a watchdog...`; exit 0, 7.2 s | PASS |
| Script result | `RESULT: PASS (the device was reset with a watchdog and boots the restored image)` | PASS |

This is a different run from R2: the R2 log
(`restore-20261214-012725.log`, started 01:27:25) names the v1 image, SHA-256
`491e25fa...4e4842`, app `999.0.0`, and wrote 2,196,012 compressed bytes;
the R3 log (started 11:48:17) names the R1 image, SHA-256
`43d564ef...cbccb0`, app `1.0.0+g66497341.dirty`, and wrote 2,308,747
compressed bytes. The two log files have different SHA-256 values.

As in R2, the compare ran while the chip was still in the ROM loader, so
flash `0x0`-`0x7FFFFF` equalled the R1 backup byte for byte at 11:49:13.

### 8.2 Boot to Diag and Link reconnect (VERIFIED, listen-only, `r3-alive.lines.txt`)

`listen_alive.py --total 120 --tag r3-alive`: `COM5` opened at 11:51:26
with DTR/RTS deasserted, nothing written, closed at 11:53:26. Before the
capture no listener, esptool or monitor process was running (checked with
`Get-CimInstance Win32_Process`; the only matches were browser crash
handlers with `--monitor-self-annotation` in their command line). No
esptool command and no console input in this phase. 24 lines, all
heartbeats.

| Item | Result |
|---|---|
| Uptime | Heartbeats `t=133s` to `t=248s` (device 134,323 to 249,392 ms), every 5,003 ms, no gap |
| Boot time | 11:51:27 minus 134.3 s = about 11:49:13, the end of `verify-flash` (watchdog reset). So the device booted once from the restored flash and did not restart up to 11:53:22. INFERRED from host second resolution, about 1 s |
| Setup / BLE | `setup=done`, `ble=off` in all 24: the paired state, not the unpaired `setup=advertising` of R2 |
| Wi-Fi | `wifi=up` in all 24 |
| Link | `ws=up raw=up` in all 24; tunnel `rx+0/0B tx+0/0B drop+0` (no voice traffic) |
| Heap | `int=36K/20K min=28K dma=28K/20K psram=3813K` in all 24 |
| Errors | 0 `E` lines; 0 `W` lines; 0 panic, abort, watchdog, brownout or `Rebooting` matches; 0 boot markers (the boot was before the capture) |

Which image runs: the boot banner and the `link.register acked` line fell
before the capture and were not seen. The heartbeat figures identify the
Diag image with Link up:

| State | int free / largest | int min | dma | psram |
|---|---|---:|---|---:|
| **R3 (this capture)**, paired, Link up | 36 K / 20 K | 28 K | 28 K / 20 K | 3,813 K |
| Diag after the R1 reads, paired, Link up (section 4) | 36 K / 20 K | 28 K | 28 K / 20 K | 3,813 K |
| v1 in R2, unpaired, Link down (section 7.2) | 33 K / 16 K | 7 K | 26 K / 16 K | 3,237 K |

The R3 heartbeats equal the Diag Link-up heartbeats of section 4 in every
field and differ from v1's. With the flash equal to the R1 backup (8.1),
whose `otadata` selects `ota_0` holding `1.0.0+g66497341.dirty`
(section 3), the running app is the Diag image (INFERRED from flash content
plus the heap fingerprint; the version string itself was not observed).

Re-pairing: none was done in this phase. `setup=done` and `ble=off` in
every heartbeat mean the device was not in the setup or BLE pairing flow
during the capture, and `ws=up` means the control WebSocket to the server
was open with the device credentials restored from the R1 NVS. The device
reached that state within 133 s of boot. A pairing in those 133 s would
have needed BLE advertising, which the paired NVS state does not start
(INFERRED; the first 133 s were not captured). The owner reported no
pairing (8.3).

### 8.3 Owner observations (OWNER-REPORTED)

- After the script's restart the screen shows the **default Muse avatar**
  (the Diag image), no longer the hedgehog of v1. Not visible on serial.
- The owner reported the script run and the avatar only; he did not report
  a pairing in the Muse App, and none was requested.

### 8.4 What R3 shows

The round trip is demonstrated: the Diag paired state was backed up (R1),
the device was taken to the v1 unpaired state by writing the v1 backup
(R2), and writing the R1 backup brought back the Diag image with the paired
NVS state. Both writes were verified over the whole 8 MiB, and in R3 Link
came back up (`ws=up`) without re-pairing. Requirement 1.5 (restore of a
full backup): PASS for the round trip v1 ⇄ Diag paired.

Limits: the boot banner, the version string and the `register acked` line
were not captured in R3 (the capture started 133 s after boot), and no
voice turn was run, so the tunnel counters stay at 0. NVS on the device
has changed since 11:49:13 (INFERRED: the app writes NVS at boot), so the
flash no longer equals the R1 backup byte for byte; the backup file itself
is unchanged.

## 9. Sanitizing

MACs, node ID, BLE name suffix, token hash, network names, BSSIDs, IP
addresses, server host name and VM, message and session IDs are not
recorded here. VERIFIED: `serial-v1-link/redact_scan.py` (31 identifier
values from the earlier logs) and `serial-diag/scan_extra.py` (32 values)
found 0 hits and no generic MAC, IPv4, UUID or token pattern in this file;
the 6 MAC, node-ID, BLE-name and IPv4 values in `r1-alive.lines.txt` do not
appear in it either. `r2-alive.lines.txt` and `r3-alive.lines.txt` hold
heartbeats only, with no identifier; the R2 and R3 script logs hold none
apart from file paths and chip type lines (sections 7.1 and 8.1).

## 10. Status

| Item | Status |
|---|---|
| R1 backup, two matching reads, outside the repo | PASS (VERIFIED) |
| Region diff vs v1 2221 backup | PASS: bootloader, nvs and ota_0 differ; partition table identical |
| Sanity checks of both images | PASS (VERIFIED) |
| Alive check after R1 (Diag boots, Link up) | PASS (VERIFIED) |
| `Restore-Image.ps1` dry run (both images, negative SHA test) | PASS (VERIFIED) |
| R2 write of the v1 backup + full-flash verify | PASS (OWNER-RUN; script log read, section 7.1) |
| R2 v1 boot check (listen-only) | PASS (VERIFIED: one boot at the watchdog reset, no restart, unpaired, Wi-Fi up, BLE advertising, Link down, v1 heap fingerprint, 0 errors; version string not observed, section 7.2) |
| R2 hedgehog avatar, hotspot join, no pairing | OWNER-REPORTED (section 7.3) |
| R3 write of the R1 backup + full-flash verify | PASS (OWNER-RUN; script log read, section 8.1) |
| R3 Diag boot and Link reconnect without re-pairing (listen-only) | PASS (VERIFIED: one boot at the watchdog reset, no restart, `setup=done`, `ble=off`, Wi-Fi up, `ws=up raw=up` in all 24 heartbeats, Diag Link-up heap fingerprint, 0 errors; version string and `register acked` not observed, section 8.2) |
| R3 default Muse avatar | OWNER-REPORTED (section 8.3) |
| Restore of a full backup (requirement 1.5) | PASS for the round trip v1 ⇄ Diag paired (R2 and R3, section 8.4) |
| Restore tools preserved in the repository (`scripts/v2/restore/`) | DONE (G0 close-out, section 5.1); parse, `check_image.py` and missing-export checks VERIFIED; full dry run from the new path NOT RUN (needs esptool) |
## Device identity check (added in PR 1 review round 1)
Since PR 1 review round 1 (R1-2) the script also needs `-IdentityFile <BACKUP_DIR>\device-identity.json`: a local record,
outside the repository, of the chip the backup came from. Before any write the script reads the identity of the chip on the
port with the read-only `esptool read-mac` and `esptool flash-id`, compares MAC, chip type and revision, flash id and size, and
refuses on any difference or unreadable field. `-Yes` does not skip it; `-DryRun` validates the record and prints what it would
compare without touching the device. Create the record with `scripts\v2\restore\Get-DeviceIdentity.ps1 -Out <BACKUP_DIR>\device-identity.json`
(read-only, device connected); `Backup-Flash.ps1` (`scripts/v2/session/`, [`session-toolkit.md`](session-toolkit.md)) does not write it, so take it separately next to each backup you may restore. The G0 restores below ran
before this check existed. The new gate is host-tested only (record comparison and the refusal paths); it has NOT RUN against a device.
