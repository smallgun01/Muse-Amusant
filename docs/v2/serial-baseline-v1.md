# Jellii Unleashed (Amusant v2): read-only serial baseline of the current firmware
> **Historical record** (state of 2026-12-13 to 2026-12-14, checkpoint G0, before the G1 work was merged to `main`). Current status: [`gate-g1.md`](gate-g1.md); rules: [`AGENTS.md`](../../AGENTS.md).

Task 3 (Checkpoint G0), phase A, part 2. Recorded 2026-12-13 between 20:30
and 20:57 (+08:00, workstation clock). Author: Kiro implementation session;
this is **not** an independent review.

Labels: **VERIFIED** = observed in this session (capture file and method
below); **INFERRED** = concluded from verified observations, not observed
directly; **ASSUMED**; **UNRESOLVED**. Statuses: PASS / FAIL / BLOCKED /
NOT RUN.

Scope approved by the owner in chat: open `COM5` and listen; a DTR/RTS reset
is acceptable. Not done in this session: no bytes written to the serial port
(no console commands, no input), no esptool or espefuse command, no flash,
erase or eFuse write, no download-mode session. The device ran the image
already on it; nothing on it was changed by this session. The firmware
itself writes NVS during normal boot (section 6, item 4).

The image under test is the one in
[`device-baseline.md`](device-baseline.md) section 6: project
`muse-gadget`, version `999.0.0`, ESP-IDF v6.0.3, compiled
`Nov 13 2026 12:39:40`, ELF SHA-256 prefix `3a6ed2e51`, source revision
UNRESOLVED. It is treated as the current v1 baseline. The boot log confirms
the same project, version, compile time, ELF prefix and IDF version
(VERIFIED).

Redaction: node ID, BLE name suffix, MAC addresses, device serial, the
SDK-token line, the saved Wi-Fi network name and scan results are not
reproduced here. Section 9 adds a second, owner-assisted listen-only
capture (phase A2, 21:30-21:42 the same evening) and sections 4, 7 and 8
are updated with its results. Raw logs stay in the git-ignored
`.cache/v2/evidence/serial-v1/` (`.gitignore` line 2) and must not be
committed or shared; a redacted copy (`powercycle.lines.sanitized.txt`) is
next to them. A script check found 0 of the 7 identifier values from the raw
log in the redacted copy.

## 1. Capture method (VERIFIED)

| Item | Value |
|---|---|
| Port | `COM5`, Espressif USB-Serial/JTAG (VID `0x303A`, PID `0x1001`) |
| Reader | `.cache/v2/evidence/serial-v1/listen.py` (ignored), pyserial 3.5 from the ESP-IDF Python env (`%USERPROFILE%\.espressif\python_env\idf6.0_py3.13_env`). It only calls `read()`; it never calls `write()` |
| Line settings | 115200 8N1 (ignored by USB-Serial/JTAG). The final capture opened with DTR and RTS deasserted and did **not** reset the chip |
| Output | raw bytes (`*.raw.bin`) and host-timestamped lines (`*.lines.txt`, monotonic seconds since the script started) |
| Power | StickS3 on its own battery with USB connected to the workstation. No current measurement. Correction (phase A2): the `@power.saved` boot line (48 %, 3,702 mV) is a record saved by an earlier run (`"boot":"deep sleep"`, uptime 187,270 s), not the battery state at this boot (INFERRED from its fields), so the battery level during this capture is unknown |

The firmware log goes to the USB-Serial/JTAG port (`cpu_start: GPIO 44 and
43 are used as console UART I/O pins` is printed, but the log arrived over
USB). Lines printed before Windows re-enumerates the port after power-on are
lost: each power-on capture starts in the 2nd-stage bootloader's segment
list (about 340 ms after reset by the device clock), so ROM lines and the
first app start's reset reason are missing.

## 2. Session timeline

| # | Capture file | What happened | Result |
|---|---|---|---|
| 1 | `attempt1.*` | Opened with DTR/RTS deasserted; an RTS pulse without esptool's Windows DTR re-write (so most likely never reached the device, INFERRED); listened 30 s | 0 bytes received |
| 2 | `attempt2-download.*` | Opened, `RTS` hard reset with DTR re-written after each RTS change (esptool's Windows sequence) | ROM banner: `rst:0x15 (USB_UART_CHIP_RESET),boot:0x2 (DOWNLOAD(USB/UART0))`, `Saved PC:0x40041a76`, `waiting for download` |
| 3 | `attempt3.*` | Opened like esp-idf-monitor, then `esp_pylib` `hard_reset` (same library esptool 5.7.0 uses) | Same: `boot:0x2 (DOWNLOAD(USB/UART0))`, same saved PC |
| - | | Stopped; asked the owner (chat). Owner chose a physical power cycle | |
| 4 | `powercycle.*` | Listen only, no reset, 20-minute window; owner power-cycled with the power button and then left the device alone. Stopped by me after 444 s | 801 lines, 46,906 bytes; 3 app boots after power-on, then 342 s idle (sections 3-5) |

### Download-mode finding (VERIFIED observations, INFERRED cause)

- Before this session's first reset, the chip was executing the ROM download
  loop: attempt 2 reports `Saved PC:0x40041a76`, the address the ROM shows
  while waiting for download (same address in
  [esp-idf issue #13287](https://github.com/espressif/esp-idf/issues/13287)),
  and attempt 1 received nothing in 30 s.
- INFERRED: the device had stayed in ROM download mode since the read-only
  esptool probe earlier the same day
  ([`device-baseline.md`](device-baseline.md) section 2). Those commands
  ended with esptool's "hard reset via RTS", which on this board does not
  return to the app. Not proven: nothing listened between that probe and
  this session.
- USB-Serial/JTAG resets did not leave download mode (attempts 2 and 3);
  only the physical power cycle did (attempt 4 shows
  `SPI_FAST_FLASH_BOOT`). This matches Espressif's explanation in issue
  #13287: the ESP32-S3 latches the strapping pins on power-on and certain
  watchdog resets, not on a USB-Serial/JTAG reset. The issue's suggested
  remedy is esptool's `--after watchdog-reset`. It was not used here.
- Consequence for phase B (flash) and any later esptool session: after
  esptool finishes, check on the serial log that the app actually booted.
  Either the owner power-cycles the device, or `--after watchdog-reset` is
  approved together with the esptool operation. Do not assume
  "Hard resetting via RTS" restarted the app.

## 3. Boot (VERIFIED, capture 4)

### Abort at board init on every observed power-on

On each of the 3 power-ons the first app start aborted at board init, then
restarted on its own and came up normally:

```text
E (1022) board: pmic_update(113): pmic read 13
E (1029) board: init(175): pmic gpio push-pull
ESP_ERROR_CHECK failed: esp_err_t 0x108 (ESP_ERR_INVALID_RESPONSE) at 0x4201550a
file: "./components/muse/muse_app.c" line 74
func: muse_app_run
expression: board->init()
abort() was called at PC 0x4038cbbb on core 1
...
Rebooting...
rst:0xc (RTC_SW_CPU_RST),boot:0xa (SPI_FAST_FLASH_BOOT)
```

- Count: 3 aborts, 3 `ESP_ERROR_CHECK failed`, 3 `RTC_SW_CPU_RST` restarts,
  in 3 of 3 power-ons. The restarted boot never failed.
- The failing transfer is the first PMIC access in `init()`, a read of
  register `0x13` (`pmic read %02x`). In the candidate source that register
  is `PMIC_GPIO_OD` (`board_m5stack_sticks3.c`, `pmic_update(PMIC_GPIO_OD,
  ...)`, "pmic gpio push-pull", with 3 tries of 50 ms each). The line numbers
  in the log (113, 175) differ from the candidate file, so the running image
  has an older board file (INFERRED).
- INFERRED: right after power-on the PMIC (a microcontroller, per the
  upstream comment) does not answer I2C yet. The software restart about
  1 s later succeeds, so the cost on this image is one extra restart (about
  1 s) per power-on.
- Relevance: risk R5 / ADR-6 (PMIC ownership, task 4). Whether the candidate
  image shows the same abort is NOT RUN (needs phase B). Any Amusant PMIC
  access must tolerate a PMIC that does not answer yet.

### Boot timing (device clock, the restarted boot after the abort)

The ESP log timestamps start at the software restart. All three restarted
boots agree within about 45 ms; the values below are from the third.

| Milestone | Device time |
|---|---:|
| 2nd-stage bootloader starts | 24 ms |
| `app_main()` called | 989 ms |
| `HEAP after config+id` | 1,151 ms |
| Wi-Fi driver up, `HEAP after wifi_mgr_init` | 1,306 ms |
| UI built | 1,327 ms |
| `HEAP after noise_ctrl_init` | 1,335 ms |
| Saved Wi-Fi network: scan started | 1,365 ms |
| Audio codec ready | 2,803 ms |
| `muse: ready` | 2,823 ms |
| First heartbeat (`hb t=2s`) | 3,188 ms |
| Link (control WebSocket) up | **never** (section 4) |

Host time from the port reappearing after the third power-on to `muse:
ready` was 3.7 s (100.139 s to 103.862 s). That includes the aborted first
start but not the USB enumeration delay, which is unknown.

## 4. Link and registration

| Item | Result |
|---|---|
| Wi-Fi | **Not connected.** The firmware found provisioned credentials in NVS, scanned (channel 1, then channels 1-13) and reported `no saved wifi network nearby` each time: rescans at 33 s, 95 s, 217 s (backoff 30, 60, 120, 240 s). VERIFIED |
| Control WebSocket / Noise Link | Never up: every heartbeat shows `wifi=down ws=down raw=down`. At 302 s: `W link.app: running image not validated (control WS never came up)`. VERIFIED |
| `link.register: N bytes` | **NOT RUN / not observed.** No registration attempt is possible without Wi-Fi. 0 lines matching `register` in the capture. Phase A2 update: still NOT RUN. Wi-Fi connected, but the device then reported `no device credentials in NVS, waiting for BLE provision` and never attempted registration (section 9.4) |
| BLE | Off: `BLE setup disabled; long-press reset to pair again`, `ble=off` in every heartbeat. VERIFIED. Phase A2: advertising for pairing (section 9.2) |
| Settings line | `vol 70, mic 18 dB, bright 75, sleep 60s, wifi on (network saved by Link), ble off, muse no token`. VERIFIED (unchanged in phase A2) |
| Pairing state | The boot banner prints a node ID, an SDK-token identifier line (redacted) and `community pairing: no manufacturer attestation`; Wi-Fi credentials are stored. During phase A the device booted as paired (`setup=done`). **Resolved in phase A2:** by 21:24 the device was unpaired (`boot: unpaired - advertising`, `no device credentials in NVS`). What changed it between 20:57 and 21:24 is UNRESOLVED (section 9.2) |

`running image not validated`: in the candidate source this comes from the
OTA verify task (`OTA_VERIFY_TIMEOUT_US` 300 s) and a revert happens only for
an image in the pending-verify state. `otadata` holds this image as `VALID`
([`device-baseline.md`](device-baseline.md) section 5), so no rollback is
expected (INFERRED from the candidate source; the v1 image's own code was not
read). The device did not restart during the 342 s idle.

## 5. Heap and stack figures (VERIFIED)

Field meanings come from the candidate source (`main/app.c`): `HEAP`
lines print `free/largest block` in KiB; the heartbeat prints
`int=free/largest min=<lowest free since boot>`, `dma=free/largest`,
`psram=free`, all KiB. The v1 image uses the same labels (ASSUMED same
meaning).

### Boot checkpoints (same in all three restarted boots unless a range is given)

| Checkpoint | Internal free / largest | DMA free / largest | PSRAM free |
|---|---:|---:|---:|
| `heap_init` regions | 215 KiB + 21 KiB RAM, 7 KiB RTC RAM; 5,158 KiB + 15 KiB PSRAM pool; 64 KiB internal reserved for DMA/internal | | |
| after config+id | 198 / 124 K | 190 / 124 K | 5,144 K |
| after `wifi_mgr_init` | 93-103 / 62 K | 85-95 / 62 K | 5,039-5,049 K |
| UI built | 104,119-105,235 B free internal | | |
| after `noise_ctrl_init` | 80 / 62 K | 73 / 62 K | 5,039-5,040 K |
| boot scan skipped | 76 / 62 K | 68 / 62 K | 5,039-5,040 K |
| `muse: ready` | 62,955-63,099 B free internal | | 3,344,256-3,344,628 B |

### Heartbeats (all 20 from the 3 restarted boots; the third idled 342 s, screen auto-sleep at 61 s)

| Heartbeat state | int free / largest | int min since boot | DMA free / largest | PSRAM free |
|---|---:|---:|---:|---:|
| Steady idle (17 of 20 heartbeats over the 3 boots) | 71 / 52-54 K | **7 K** | 64 / 52-54 K | 3,266 K |
| During a Wi-Fi rescan (2 heartbeats) | 69 / 52 K | 7 K | 61 / 52 K | 3,266 K |
| Last heartbeat, 342 s (after the 300 s OTA-verify task ended) | 75 / 52 K | 7 K | 68 / 52 K | 3,266 K |

- Against the Link reserve in the candidate source (16 KiB total free DMA and
  a 2 KiB largest DMA block): idle without Link has 61-68 K DMA free and a
  52 K largest block. That is before any Link session. Link-up headroom is
  NOT RUN.
- The internal minimum since boot is **7 K**, reached during boot, before the
  first heartbeat at about 3.2 s. Which step causes it is UNRESOLVED (the
  boot `HEAP` checkpoints never go below 62 K). This matters for risk R9.
- Stack high-water marks (bytes free): `main` 5,588-5,620; `muse_boot`
  5,588; `muse_keep` 4,072-4,184 in the first 5 s, lowest 3,784 at 220 s;
  `ota_verify` 2,368.

## 6. Idle behaviour and other observations (VERIFIED)

1. Periodic output: a heartbeat every 5 s while the screen is on (t = 2 to
   37 s), then about every 60 s after `muse_input: sleeping (auto-sleep)` at
   61 s (97, 157, 217, 282, 342 s, plus 222 s). Wi-Fi rescans with
   increasing backoff (section 4). No other periodic lines.
2. Errors and resets during the 342 s idle: **none**. Every `E` line and
   every restart in the capture is the board-init abort in section 3. The
   only other warnings are `i2s_common: the rx channel on I2S0 is switched
   from master to slave for full-duplex mode` (once per boot, codec setup)
   and the OTA-verify warning.
3. Audio self-test at boot: capture 16,139-16,140 Hz and playback 16,162 Hz
   against 16,000 Hz expected; left mic -55 to -58 dBFS idle, right channel
   silent (-100 dBFS, as expected for a mono mic).
4. Each boot logs `phy_init: Saving new calibration data due to checksum
   failure or outdated calibration data`. ESP-IDF stores PHY calibration in
   NVS by default (ASSUMED for this image). If so, the firmware rewrites NVS
   on every boot. The NVS region on the device then no longer matches the
   12-13 backup byte for byte, and that difference comes from the firmware.
   It is not a sign of a failed restore.
5. Owner interaction during capture 4, as seen in the log: between the
   second and third power-on the menu was opened, `Power off` was selected
   with the talk key, and the device logged `shutting down`. That was part
   of the power cycle, not a PTT test.
6. The boot banner prints the device serial, node ID and an SDK-token
   identifier line in clear text over USB at every boot (redacted here).
   Anyone with a cable can read them. Recorded for requirement 10.1
   awareness. In the candidate source the token line goes through
   `token_fp_text()`; whether the v1 image prints a prefix or a fingerprint
   was not determined.

## 7. Not run, and what the owner would need to do

Updated after phase A2 (section 9). "Power cycle" on this device means
**menu `Power off` (selected with the talk key), then the power button**.
Unplugging USB does not power-cycle it, because the StickS3 keeps running
on its battery. Every item that writes NVS (pairing, Muse voice setup,
Wi-Fi re-provisioning) needs explicit owner approval and a fresh read-only
flash backup first, because the device's NVS has changed since the 12-13
backup (section 6 item 4, section 9.2).

| Item | Status | Why | Owner procedure and log lines to look for |
|---|---|---|---|
| Link connect and `link.register` size | NOT RUN (blocked) | Phase A: saved Wi-Fi network not in range. Phase A2: Wi-Fi connects, but the device is unpaired (`no device credentials in NVS, waiting for BLE provision`), so it never opens the control WebSocket or registers | Pair the device in the Muse App over BLE (writes device credentials to NVS; approval and backup first). Then power-cycle with the listener running. Look for `link.register: <N> bytes` / `link.register sent (<N> bytes)` (candidate `noise_control.cpp`; the v1 image may word it differently), `link.register acked; tunnel may open`, and a heartbeat with `wifi=up ws=up`. Compare N with the 8,192-byte limit and the 7,168-byte target |
| Boot-to-Link-ready time | NOT RUN (blocked) | Same | From the boot's device timestamps: `app_main` to the first `ws=up` heartbeat or the `acked` line. Boot to Wi-Fi IP is now measured (9.6 s and 13.5 s, section 9.3) |
| PTT record and playback | NOT RUN (blocked) | The Muse voice token is not provisioned (`muse no token`); on a talk-key press the screen says to set up Muse first (OWNER-REPORTED) and the log shows only `PTT down` / `PTT up` (section 9.5). Link is also down | Owner runs Muse voice setup (token provisioning writes NVS; approval and backup first), with Link up. Then hold the talk key, speak, release; wait for the reply audio. Look for `muse_input: talk key: press` / `release`, the voice-session and playback lines, and the heartbeats before and after (`int=`, `min=`, `dma=`). Note any `E` lines or restarts |
| Link reconnect | NOT RUN (blocked) | Link never came up | With Link up, power-cycle (menu `Power off` + power button) and time `app_main` to `ws=up` again. Wi-Fi reconnect after power-cycle is measured (section 9.3) |
| Re-pairing | NOT RUN | Needs the Muse App and changes NVS and owner data | Only with explicit approval and a fresh read-only backup first. The pairing that has to happen for the Link items above is this step |
| Idle heap with Link up | NOT RUN (blocked) | Link never came up | Heartbeats over at least 5 min with `ws=up`; compare with section 9.6 |
| Current or power measurement | NOT RUN | No meter | USB power meter or bench supply in series; idle with the screen asleep and after `muse_input: sleeping` |

## 8. Requirement view (phase A and A2, current v1 image only)

| Item | Status |
|---|---|
| Read-only serial capture: boot, at least 5 min idle | PASS (phase A: 342 s idle; phase A2: 543 s after the second boot, Wi-Fi up) |
| Heap figures at boot and idle | PASS without Link: Wi-Fi down, BLE off (section 5) and Wi-Fi up, BLE advertising (section 9.6). Idle heap with Link up: NOT RUN |
| Idle errors or resets | PASS: none during idle in either capture. Cold boot: board-init abort on 3 of 3 power-ons in phase A, 0 of 2 in phase A2 (section 9.3); recovered by an automatic restart when it happens |
| Link registration size (req. 2.7) | NOT RUN (blocked: device unpaired, no device credentials in NVS) |
| PTT (req. 2.2 phases) | NOT RUN (blocked: Muse voice token not provisioned; Link down) |
| Pairing and Link reconnect (req. 2.2 phases) | NOT RUN (blocked: device unpaired). Wi-Fi reconnect after power-cycle: measured, section 9.3 |
| Device left in normal app mode | PASS in both captures: idle in the app at the end; port closed |

## 9. Owner-assisted Link/PTT capture (phase A2)

Recorded 2026-12-13 from 21:30:05 to 21:42:35 (+08:00, workstation clock)
by the same Kiro session; not an independent review. Same scope as phase A:
listen only, no bytes written to the port, no reset from the host, no
esptool. The owner operated the device by hand. Labels as above, plus
**OWNER-REPORTED** = what the owner said they did; section 9.8 checks each
step against the log.

### 9.1 Capture method (VERIFIED)

| Item | Value |
|---|---|
| Files | `.cache/v2/evidence/serial-v1-link/a2.lines.txt` and `a2.raw.bin` (git-ignored; raw, not to be committed or shared). Redacted copy: `a2.lines.sanitized.txt`, written by `redact_scan.py` in the same directory, which also scans files for the identifier values found in the raw logs |
| Reader | `listen.py` in the same directory, same behaviour as phase A: opens `COM5` with DTR and RTS deasserted, only calls `read()`, reopens the port after it disappears, writes `### opened` / `### port lost` / `### closed` marker lines; timestamps are host seconds since the script started |
| Window | 750 s listen window. `### opened` at 5.161 s (21:30:10); last device line at 749.347 s (about 21:42:34); `### closed` at 780.186 s (21:43:05). `listen.py` writes that marker after `close()` returns, so the last 31 s are the port close, not lost data (INFERRED: the next heartbeat was due at about 754 s, after the window ended) |
| Size | 587 lines, 49,682 raw bytes, 145 heartbeats |
| Power | Battery, USB connected throughout (OWNER-REPORTED). The port disappeared only at the two menu power-offs |
| Lost bytes | As in phase A, each boot's first line starts inside the bootloader segment list (about 339 ms after reset): the `segment 1` line runs into `segment 3`. Earlier output is lost while the port re-enumerates |

`cancelled-run.link.*` (started 21:26:52, cancelled partway) is
not used as evidence. It shows the same pre-capture boot as below
(heartbeats at uptime 177-342 s, `setup=advertising wifi=up ws=down`).

### 9.2 Device state at the start: unpaired

VERIFIED: when the capture started the device had been running since about
21:23:55 (uptime 378 s in the first heartbeat), with Wi-Fi up, BLE
advertising and Link down (`setup=advertising wifi=up ws=down raw=down
ble=advertising`). Both boots in the capture printed:

```text
I (1394) link.app: boot: unpaired - advertising (always on while unpaired)
I (1430) link.ble: advertising as MuseGadget-<ID>
I (1433) link.app: BLE advertising; press the button to confirm pairing
...
I (9603) link.app: no device credentials in NVS, waiting for BLE provision
```

In phase A (20:49-20:57) the same image booted as paired:
`BLE setup disabled; long-press reset to pair again`, `setup=done`,
`ble=off`.

The `@power.saved` record also changed. Phase A printed a record of a
`deep sleep` run of 187,270 s. Both A2 boots print the same record of a
224 s run that ended with `"boot":"restart"`. The menu power-offs did not
change the record, in A2 or in phase A.

INFERRED: between 20:57 and about 21:24 the device's pairing credentials
were removed from NVS, and the firmware saved a new power record after a
224 s run that ended in a software restart. A pairing reset would explain
both (the phase A banner names "long-press reset to pair again"), but
nothing was listening in that window, so the cause is UNRESOLVED. This
session wrote nothing to the device. **Question for the owner:** what was
done to the device between 20:57 and 21:24?

Unchanged (VERIFIED): stored Wi-Fi credentials (`found provisioned creds in
NVS`), the settings line, the node ID and the SDK-token identifier line.
Whether other owner data changed is UNRESOLVED. Consequences: registration
size, boot-to-Link time and Link reconnect cannot be measured until the
device is paired again (section 7). The device's NVS now differs from the
12-13 backup for this reason as well as the PHY calibration (section 6
item 4).

### 9.3 Boots (VERIFIED; device times in ms since that boot's reset)

| | Boot 1 | Boot 2 |
|---|---:|---:|
| Started by | menu `Power off`, port back 21:31:18 | menu `Power off`, port back 21:33:31 |
| Board-init abort (`pmic read 13`) | none in log | none in log |
| `app_main()` called | 992 | 992 |
| `muse: ready` | 2,878 (24,527 B internal, 3,316,600 B PSRAM free) | 2,872 (24,655 B, 3,316,584 B) |
| Wi-Fi join started | 2,499 | 2,500 |
| Failed attempts | 2: reason 2 at 3,579, reason 202 at 6,555 | 3: reason 2 at 3,607 and 7,517, reason 202 at 10,471 |
| Wi-Fi connected | 9,537 | 13,457 (on `retry connect (3/3)`) |
| Got IP | **9,602** | **13,522** |
| `ws=up` / registration ack | never | never |
| Ran for | about 130 s, until the second power-off | 544 s, until the capture ended |

- Wi-Fi: one AP on channel 1, WPA2-PSK, RSSI -21 to -33 dBm, the owner's
  phone hotspot (OWNER-REPORTED; name, BSSID and addresses redacted).
  ESP-IDF reason 2 is `WIFI_REASON_AUTH_EXPIRE` and 202 is
  `WIFI_REASON_AUTH_FAIL`. Each failed attempt cost about 3 s. The 3.9 s
  difference between the boots is one extra failed attempt. Whether the
  failures come from the hotspot or the device is UNRESOLVED. Boot 2
  connected on its last logged retry; what v1 does after a third failed
  retry was not observed.
- Board-init abort: 0 matches for `pmic`, `abort`, `ESP_ERROR_CHECK` and
  `Rebooting` in the raw bytes, and no ROM `rst:` banner between the
  bootloader lines and `app_main()`. In phase A the port came back at the
  same point of the power-on boot (bootloader segment list, about 339 ms)
  and the abort and the restart banner were captured, 3 of 3. INFERRED: the
  abort did not occur on these 2 power-ons. Cause of the difference
  UNRESOLVED. Risk R5 stays open: the abort is intermittent, 3 of 5
  observed power-ons.

Boot heap checkpoints (KiB, free / largest block; both boots, the second
where they differ):

| Checkpoint | Internal | DMA | PSRAM free |
|---|---:|---:|---:|
| after config+id | 198 / 124 | 190 / 124 | 5,144 |
| after `wifi_mgr_init` | 103 / 62 | 95 / 62 | 5,054 |
| after `noise_ctrl_init` | 90 / 62 | 83 / 62 | 5,044 |
| after `ble_start` (BLE was off in phase A) | 49 / 40 | 41 / 40 | 5,012 |
| after `wifi_scan` | 32 / 25, 32 / 24 | 25 / 25, 25 / 24 | 5,012 |
| UI built | 50,323 B, 50,451 B free internal | | |
| `muse: ready` | 24,527 B, 24,655 B free internal (phase A: about 63,000 B) | | 3,316,600 B, 3,316,584 B |

Stack high-water marks (bytes free): `nimble_host` 3,560; `scan_rfsh`
1,268; `muse_boot` 5,588; `muse_keep` 4,184, then 4,072 in boot 1; `main`
5,476; `ota_verify` 2,372.

### 9.4 Link and registration

| Item | Result |
|---|---|
| Wi-Fi | Up in both boots (section 9.3). VERIFIED |
| Control WebSocket / Noise Link | **Never up.** All 145 heartbeats show `ws=down raw=down` and zero tunnel traffic. VERIFIED |
| Registration (`link.register ...`) | **NOT RUN (blocked).** 0 matches for `register` in the lines file and in the raw bytes. Right after `got IP` the firmware logs `no device credentials in NVS, waiting for BLE provision` and makes no further network step. VERIFIED |
| Size vs. 8,192-byte limit / 7,168-byte target | Not measurable |
| Boot to Link ready | NOT RUN (blocked) |
| Reconnect after power-cycle | Link: NOT RUN (blocked). Wi-Fi only: boot to IP 9.6 s, then 13.5 s on the second power-cycle |
| `running image not validated` | Still printed: boot 2 at 302,327 ms (about 21:38:33), `control WS never came up`. Boot 1 was powered off at about 130 s, before the 300 s check. No restart followed, as in phase A. Whether the warning stops once Link is up: NOT RUN |

### 9.5 PTT

| Host time | Boot | Log lines (device ms) |
|---|---|---|
| 21:31:34 | 1, 13.7 s after `muse: ready` (host clock) | `talk key: press`, `PTT down` (16,514); `talk key: release`, `PTT up` (17,868) |
| 21:31:37 | 1 | `PTT down` (19,462); `PTT up` (19,693) |
| 21:32:26 | 1 | `PTT down` (69,114); `PTT up` (69,445) |
| 21:39:21 | 2 | `talk key: press`, `waking (front)`, `PTT down (waking)` (350,378); `PTT up` (350,539) |

- Nothing follows `PTT down` or `PTT up`: no voice-session, recording,
  network, playback or error line, and the heartbeats before and after are
  unchanged (33 K / 16 K internal, 26 K / 16 K DMA in boot 1). VERIFIED.
- The screen message asking to set up Muse first is not logged: 0 matches
  for `setup muse` or `muse first` in the raw bytes. It is OWNER-REPORTED
  only. The settings line `muse no token` is VERIFIED in both boots.
- **Voice PTT test: NOT RUN, blocked: the Muse voice token is not
  provisioned** (and Link is down). Muse voice setup writes the token to
  NVS, so it needs owner approval and a fresh read-only backup first
  (section 7).

### 9.6 Heap with Wi-Fi up, BLE advertising, Link down (VERIFIED)

| State | Heartbeats | Internal free / largest | Internal min | DMA free / largest | PSRAM free |
|---|---:|---:|---:|---:|---:|
| Pre-capture boot, uptime 378-438 s | 13 | 37 / 16 K | 7 K | 30 / 16 K | 3,237 K |
| Boot 1, 10-130 s | 25 | 33-34 / 16 K | 7 K | 26 / 16 K | 3,237 K |
| Boot 2, 14-299 s | 58 | 33-34 / 16 K | 7 K | 26 / 16 K | 3,237 K |
| Boot 2, 304-544 s (after the OTA-verify task ended) | 49 | 37-38 / 16 K | 7 K | 30 / 16 K | 3,237 K |

- Against the Link reserve in the candidate source (16 KiB total free DMA,
  2 KiB largest DMA block): 26-30 K DMA free is 10-14 K above the reserve,
  and the 16 K largest block is 8 times the 2 K minimum. This is without a
  Link session. Idle heap with Link up: NOT RUN (blocked).
- Against phase A (Wi-Fi down, BLE off; section 5: internal 71 / 52-54 K,
  DMA 64 / 52-54 K, PSRAM 3,266 K): Wi-Fi association plus BLE advertising
  costs about 37 K internal and 38 K DMA free memory and 29 K PSRAM, and
  the largest block falls from 52 K to 16 K.
- A paired device keeps BLE off (phase A), and BLE start took 41 K internal
  at boot (`ble_start` checkpoint). A Link session adds its own buffers.
  The heap of a paired device with Link up is therefore UNRESOLVED.
- Internal minimum since boot: 7 K in every boot, as in phase A. Cause
  still UNRESOLVED (risk R9).
- Heartbeat interval: 5 s throughout, also after `sleeping (auto-sleep)`
  (boot 2 at 61 s and 410 s). In phase A the interval grew to about 60 s
  after auto-sleep. The cause was not checked.

### 9.7 Errors, warnings and resets (VERIFIED)

- One `E` line: `E (439424) sleep: Incorrect wakeup source (4) to disable.`
  in the pre-capture boot, 1.4 s after `shutting down` and just before the
  port dropped. It was not logged at the second power-off (the last line
  there is a heartbeat 0.9 s after `shutting down`; whether it was printed
  and lost with the port is unknown) and not in phase A. Source 4 is
  `ESP_SLEEP_WAKEUP_TIMER` in ESP-IDF's `esp_sleep_source_t` (ASSUMED
  unchanged in v6.0.3). The device powered off as requested; no effect
  observed.
- 15 `W` lines, all of known kinds: per boot one `wifi:Password length
  matches WPA2 standards` and one `i2s_common ... full-duplex` line; two
  `link.wifi` disconnect lines per failed Wi-Fi attempt (5 attempts, 10
  lines); and the OTA-verify warning in boot 2.
- Resets: only the two owner power-offs. 0 matches for abort, panic,
  `Guru`, watchdog/`wdt`, brownout or `Rebooting`.

### 9.8 Owner steps against the log

| # | OWNER-REPORTED | Log |
|---|---|---|
| 1 | Soon after start: menu `Power off` with the talk key, then power button | VERIFIED: `waking (side)` at 59.9 s, `muse_menu: open` 62.1 s, `select Power off` 66.9 s, `shutting down` 67.7 s (about 21:31:13), port lost 69.2 s, port back 72.8 s (21:31:18), boot 1 follows. The power-button press itself is not logged; only the boot after it |
| 2 | After ready: talk key; screen said to set up Muse first; no Muse setup done | Press VERIFIED at 21:31:34 (section 9.5). Screen text not in the log. No setup lines in the log, consistent with no Muse setup. Two further presses (21:31:37, 21:32:26) were not mentioned |
| 3 | Second menu power-off and power-button boot, before 21:38 | VERIFIED: `muse_menu: open` 194.9 s, `select Power off` 200.1 s, `shutting down` 201.7 s (about 21:33:27), port lost 203.2 s, port back 205.7 s (21:33:31); 2 min 14 s after the first |
| 4 | Otherwise idle until the end | Mostly VERIFIED: boot 2 idle from 21:33:31 to 21:42:34, except a talk-key press at 21:39:21 that woke the screen |
| - | Phone hotspot on; device ready on Wi-Fi before the capture | VERIFIED: `wifi=up` in all 13 pre-capture heartbeats; but Link was already down (`ws=down`, unpaired) |
| - | Not reported | Boot 1: menu opened at 21:31:43 with no selection logged; menu opened at 21:32:30 and `select Volume` logged 7 times within 3 s. Boot 2's settings line still says `vol 70`, so the volume either ended at 70 or was not saved (UNRESOLVED) |

### 9.9 Phase A2 status

| Item | Status |
|---|---|
| Boot with Wi-Fi up, timings | PASS: boot to IP 9.6 s and 13.5 s; `muse: ready` at 2.9 s |
| Cold-boot board-init abort | Not observed, 0 of 2 power-ons (phase A: 3 of 3) |
| Link connect, `link.register` size (req. 2.7) | NOT RUN, blocked: device unpaired (`no device credentials in NVS`) |
| Boot-to-Link-ready and Link reconnect | NOT RUN, blocked: same |
| Voice PTT | NOT RUN, blocked: Muse voice token not provisioned; Link down |
| Idle heap, Wi-Fi up and BLE advertising | PASS (section 9.6); idle heap with Link up NOT RUN |
| Errors and resets during idle | PASS: none; one `E` line at a power-off (section 9.7) |
| Device left in normal app mode | PASS: idle in the app, unpaired, Wi-Fi up, port closed |
