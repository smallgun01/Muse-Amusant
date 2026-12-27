# IR transmit presets (BetaRail only)
Evidence labels (VERIFIED, INFERRED, UNRESOLVED, NOT RUN) are used only for hardware and measurement claims. Nothing here is independently reviewed. Hardware results are in section 10.
## 1. Purpose
Lets the owner send a few fixed signals from the device without learning them. `Tools > IR remote > Add preset` offers the entries below. Picking one and confirming it creates an ordinary store record (`amusant_store_save_labeled`, a save that takes a caller-chosen label) that the owner can then send with Test send and, if the owner allows it on the device, Muse can send by record ID.
## 2. Preset table
The table is compiled in (`components/amusant/amusant_ir_presets.c`, at most 8 entries, 6 today). Nothing is typed or swept. Labels are at most 9 characters (the Tools list line), so the InFocus and Hitachi entries carry short labels.
| Label | Preset id | Protocol | Payload | Source |
| --- | --- | --- | --- | --- |
| IR TEST | `test` | NEC standard | address 0x00, command 0x00 | Arbitrary valid frame for a phone-camera check. Not from any device. |
| TV POWER | `infocus_power` | NEC standard | address 0x24, command 0x16 (on air `24 DB 16 E9`, LSB first) | Owner's InFocus TV remote (CCPRC027), decoded offline by interval decoding (section 3). |
| AC ON | `hitachi_ac_on` | HITACHI_AC344 (built-in long frame, ref 0x0101) | 43 bytes, power on, cool, 26 C, fan auto, button POWER | Generated offline by `scripts/v2/ir/hitachi_ac344.py` (section 4). |
| AC OFF | `hitachi_ac_off` | HITACHI_AC344 (built-in long frame, ref 0x0102) | 43 bytes, the same with the power flag clear | Same generator. |
| AOC POWER | `aoc_power` | NEC extended | address 0xBD00, command 0x01 | Open IR database irdb, `codes/AOC/TV/0,189.csv`, KEY_POWER. Tried on the owner's InFocus TV: no response. Kept because the table has room (6 of 8). |
| AOC MUTE | `aoc_mute` | NEC extended | address 0xBD00, command 0x04 | Same file, KEY_MUTE. Same result on the InFocus TV. |

irdb is distributed under its own terms; only these numbers are used.

The AC344 payloads (hex):
- ON: `01 10 00 40 BF FF 00 CC 33 92 6D 13 EC 68 97 00 FF 00 FF 00 FF 00 FF 00 FF 53 AC F1 0E 00 FF 00 FF 80 7F 03 FC 00 FF 00 FF 00 FF`
- OFF: `01 10 00 40 BF FF 00 CC 33 92 6D 13 EC 68 97 00 FF 00 FF 00 FF 00 FF 00 FF 53 AC E1 1E 00 FF 00 FF 80 7F 03 FC 00 FF 00 FF 00 FF`

They differ only in bytes 27 and 28 (power flag, byte 27 bit 4, and its inverse).
## 3. TV decode summary (offline, no device)
The receive path is degraded: the receiver mostly reports a short pulse at the end of each optical mark, and pulses are often missed. Pulse-distance protocols can still be read from the intervals between pulses (interval = space + next mark). Applied to raw dumps of the owner's remote (POWER key):
- Consensus NEC standard, address 0x24, command 0x16. Address inverse (0xDB) and command inverse (0xE9) are both valid.
- 8 captures held all 34 pulses and each decodes uniquely to `24 DB 16 E9`. 28 of 30 captures with at least 28 pulses fit that timeline within 120 us; the 2 exceptions contain extra pulses, not another payload. The decoder's top candidate won 20 of 33 frame-sized captures; minority candidates (support 1 each) are swapped-adjacent-bit artifacts of merged intervals.
- Confidence: high (INFERRED from the offline decode). Confirmed on the device by the TV reacting (section 10).

The decode note and its JSON summary are kept outside the repository (git-ignored evidence); they contain no raw lines and no identifiers.
## 4. Hitachi A/C frames
- Family: the remote's intervals (bit 0 about 915 us, bit 1 about 1680 us, header end to first bit about 2109 us) fit the public IRremoteESP8266 Hitachi AC timings (header 3300/1700, bit mark 400, zero space 500, one space 1250) and rule out AC424 and AC3. Bytes 0-16 were recovered from the capture: they match the generator's output except bytes 13/14 (temperature: the capture had 25 C, the owner asked for 26 C).
- Bytes 17-42 (including the power flag) were never captured. They come from the library's AC344 default state as reproduced by the generator. The A/C accepted them on the device (section 10).
- Generator: `scripts/v2/ir/hitachi_ac344.py` (commit c46828f), pure Python, uses the public library only as a reference for layout and constants. `build(True)` and `build(False)` give the two payloads above.
- Drift guard: `tests/v2/test_hitachi_ac344.py` (`FirmwareTableTests`) parses the C table in `components/amusant/amusant_ir_long.c`, compares it byte for byte with the generator, compares the protocol constants, and compiles the firmware table with the host compiler to compare a word sequence with `timeline()` (346 pairs per frame, exact).
- What that comparison covers: the Python tests compare the generator against the **host reference expander `amusant_long_expand()`** (`amusant_ir_long.c`), compiled with the host C compiler. That expander is a stand-in written to the same protocol constants. It is not the code that runs on the device: on the device the frame is produced by the ESP-IDF composite RMT encoder (header copy encoder, `rmt_new_bytes_encoder`, stop copy encoder; section 6.3), and the host tests drive that path only through a fake ops table. The **RMT encoder's real output still needs a measurement** (logic analyzer, oscilloscope or an independent receiver); see section 10.2. Until then the device-side waveform is checked only by the A/C accepting the frame.
## 5. Owner-approved change (2026-12-21)
The owner approved a requirement and design change: besides NEC, the device may send **built-in, fixed, offline-generated long-frame presets**: a protocol id plus a fixed byte payload compiled into the image. They are sendable only from the device menu (Tools) and by an authorized Muse `ir.send` of a stored record whose Muse permission the owner turned on. Never remote-supplied waveforms or bytes; no sweeps; no address search. AGENTS.md invariant 5 is updated accordingly (it keeps "no raw IR timings accepted from a remote party" and "no address sweep or brute force").

The `.kiro/specs/jellii-unleashed/` files (requirements, design, tasks) were not edited in the change that introduced the presets. The docs-alignment change (PR #9, after PR #8) brought them in line (requirements criterion 4.8 and "Owner decisions and release scope", the design section "As built and merged", task 20).
### 5.1 Amendment B (owner, 2026-12-23, task 24; merged in PR #15 `460dd11`)
The owner approved a second change: besides NEC and the built-in long frames, **long frames learned on the device from the owner's own remote through the device's own receiver** may be stored and sent, from the device menu or by an authorized Muse `ir.send` of a stored record (Muse permission default off). The rules that stay: the capture happens only during a local, owner-initiated learn (a device button or the wired bench); Muse cannot learn, upload or supply a waveform, bytes or timings; no sweeps and no address search; every record is bounded (per record and in total) and validated on capture (carrier, plausible timings, maximum duration, maximum pairs). The first step stores **decoded bytes for known protocols** (the AC344 case is 43 bytes), not raw timings; a raw record is a later option that needs a separate owner decision. The requirement is `requirements.md` 4.16 to 4.19 and the design is `design.md` section 11. `AGENTS.md` invariant 5 carries the same wording. **Implemented and merged in PR #15 (`460dd11`, [`ir-learn-long.md`](ir-learn-long.md)):** once any write runs under `CONFIG_AMUSANT_IR_LEARN_LONG=y`, the store blob is upgraded from schema 1 (`596 B`, `buf[4] == 1`) to schema 2 (`868 B`, `buf[4] == 2`). Deleting individual learned records does **not** shrink the blob or downgrade `buf[4]`, and on schema-1 firmware the `868 B` blob hits `ESP_ERR_NVS_INVALID_LENGTH` → `AMUSANT_INVALID` → `AMUSANT_STORE_DAMAGED` before `buf[4]` is inspected (a fresh save then overwrites old NEC records); roll back by restoring the pre-upgrade flash backup or wiping and re-learning ([`ir-store-ui.md`](ir-store-ui.md) top note).
## 6. Design
### 6.1 Records
A long-frame preset becomes a store record that holds only a small reference, not the bytes. The reference rides in the existing frame struct (`amusant_nec_frame_t`): variant `AMUSANT_FRAME_LONG_REF` (3), address `(protocol << 8) | frame id`, command 0 (`amusant_frame_make_long_ref`, `amusant_frame_is_long_ref` in `amusant_nec.c`). The store and the broker accept a valid NEC frame or a well-formed reference (`amusant_frame_holdable`); a save of anything else is refused before a port call. On load, a record this firmware cannot use is hidden instead of failing the image (section 6.6). The record layout (36 bytes), image size (596 bytes) and schema are unchanged, so the NVS budget is unchanged. `ir.list` and `ir.send` behave as before: the list shows no payload, and a send names a record ID only. Muse permission defaults to off, as for every record.
### 6.2 Send path
`amusant_ir_send` with a reference checks it **before any lease, EXT_5V or hardware call**, in this order:
1. The image has no long frames (port hooks `tx_send_long` and `tx_long_known` are NULL in every variant but `BetaRail`): `UNSUPPORTED`.
2. The reference is well formed but not in this image's built-in table (`tx_long_known`, a pure table lookup; today ids 3..8 of protocol 1): `UNSUPPORTED`. Such a reference can come from a newer or other firmware's store.
3. Repeats other than 0: `INVALID`.

A malformed reference (command not 0, unknown protocol, id 0 or above 8) is not a reference at all and is refused as an invalid NEC frame (`INVALID`), also before any claim. No path answers `INVALID` after a claim. The device menu, Muse `ir.send` and the bench word all submit `AMUSANT_ACT_IR_SEND` to the broker, which calls this one function, so all three behave the same; the Tools page shows `Unsupported`, Muse gets `unsupported`. Otherwise the usual leases, rail claim, `tx_open`, then `tx_send_long(ref, AMUSANT_IR_TX_LONG_TIMEOUT_MS)`, then the usual cleanup. Broker, lease, rail retry, fault latch and ADR-6 semantics are unchanged. The TX wait for a long frame is 1,500 ms (the frame is 536.5 ms on air including the 100 ms gap); NEC keeps 1,000 ms.
### 6.3 Encoder
`amusant_long_tx_run` (`amusant_ir_long.c`, host-testable) resolves the reference against the built-in table and drives the RMT through a small ops table that the ESP binding implements (`amusant_ir_esp.c`, inside `#if CONFIG_AMUSANT_IR_PRESETS`):
1. Carrier for the protocol: 38 kHz, 50 % duty (generator values). NEC keeps 38 kHz at 33 % (`tx_open` applies it for every send; a long send reapplies its own on the open channel, and the channel is deleted at close).
2. Copy of the 43-byte payload in internal RAM (the driver reads it while transmitting).
3. Composite encoder as in the ESP-IDF NEC example: header copy encoder (one symbol 3300/1700), `rmt_new_bytes_encoder` for the payload (bit 0 = 400/500, bit 1 = 400/1250, LSB first), stop copy encoder (stop mark 400 followed by the 100 ms gap as three symbols, since one RMT duration holds at most 32,767 us). No large symbol buffer; the existing 48-symbol TX block refills from the encoder. No DMA.
4. `rmt_transmit`, then `rmt_tx_wait_all_done` with the bounded timeout.

On every path everything is released: a failed step frees exactly what earlier steps made; after a started transmission that failed or timed out, the channel is disabled before the payload copy is freed; the composite encoder deletes its three sub-encoders. No repeat.
### 6.4 Memory
Per long send, internal RAM only for the duration of the send: 43 bytes of payload, the composite encoder struct (about 80 bytes), and the three sub-encoders the driver allocates (small, from its own encoder allocator). No transient symbol buffer. The NEC path is unchanged (47-word buffer). Flash: two 43-byte tables, the protocol row and the encoder code, in `BetaRail` only.
### 6.5 Gates
`CONFIG_AMUSANT_IR_PRESETS`, default `n`, depends on `AMUSANT_IR_STORE && AMUSANT_TOOLS && AMUSANT_IR_RAIL_ALLOWED`, so Kconfig cannot enable it in an image without the rail switch. Only `config/sdkconfig.muse-amusant-v2-rail` sets it, so only `BetaRail` has it. `check_config` (`scripts/v2/v2_tools.py`) also rejects `PRESETS=y` without `RAIL_ALLOWED=y` in every variant, and `PresetGateTests` pins the Kconfig line, that only `BetaRail` has the presets, and that `Beta` has neither the presets nor the rail. With it off neither `amusant_ir_presets.c` nor `amusant_ir_long.c` is built, the port hook is NULL, and the menu row does not exist. The link rules count `amusant_preset_*` and `amusant_long_*` symbols together: BetaRail must link some, every other variant none.
### 6.6 Long-reference lifecycle
- **Create.** Only from the built-in table: `Tools > IR remote > Add preset`, confirmed on the device. `amusant_preset_frame` returns a reference only if this image's table has the frame. No other path creates one: Muse and the bench cannot save, and nothing types an id.
- **Send.** Menu, Muse `ir.send` (record permission on) or bench, all through `amusant_ir_send` (section 6.2). The reference is resolved against the table of the image that is running, never against bytes in the store.
- **Rename or delete.** As for any record. An overwrite keeps the ID and clears the Muse permission. Deleting the record removes only the reference; the built-in frame stays in the image.
- **Firmware upgrade.** Ids are stable: a later image keeps ids 1 and 2 for AC ON/OFF and only adds new ids. A record made by this image keeps working.
- **Unknown reference** (a well-formed id that the running image's table does not have, for example a record from a newer image): the record loads, is listed and can be deleted. A send answers `UNSUPPORTED` before any lease or rail claim.
- **Unknown record** (a kind byte or a frame variant this firmware does not know, for example a future record type): from this PR on, the store hides only that record. It is not listed, resolved or changed, it is counted as `unusable` on the `>amusant.ir status` store line, and a rewrite keeps it byte for byte. Every other record stays usable. The image layout, CRC, IDs and labels are still checked; an image that fails those is still `damaged`.
- **Rollback to released firmware (main `2abb7c3`, without this PR).** That firmware cannot be changed. Its `amusant_store_decode` requires every record to pass `amusant_nec_frame_valid` (`components/amusant/amusant_store.c` lines 235-238 at `2abb7c3`), which is false for variant 3. One such record makes that whole slot invalid. The load (lines 387-402) then does one of two things:
  - The other slot is still valid (it holds the previous generation, from before the last commit): released firmware loads that older image. The last change is lost (for example, the AC record just added), and the next save there overwrites the slot that held the reference.
  - Both slots hold a variant-3 record (two or more commits since the first AC record was added, which is the normal case): the store is `damaged` (Tools shows `Store damaged`). No record is usable, and the next save starts a new empty store, so every NEC record is lost (lines 461-464).
  - **Recovery:** before a rollback, delete every AC preset record (AC ON, AC OFF) on this firmware. The newest slot then holds no reference, and released firmware loads it. The older slot may still hold a reference; released firmware counts it as `slot_invalid`, still picks the newest valid slot, and its next save replaces the older one. If a rollback already happened with both slots damaged, the only recovery is a wipe (owner reset or unpair) and learning or adding the records again. A firmware backup restore (`<BACKUP_DIR>`) also brings back the NVS of the time of the backup.
## 7. Planned next (not in this change)
On-device NEC interval-decoding learn: since the receive path is degraded but usable for pulse-distance protocols, a learn mode that decodes NEC from pulse intervals on the device is planned as the next step. Not implemented here.
## 8. Tests (local, worktree)
- Host C (`tests/v2/run_host_c_tests.py`, MinGW-w64 gcc 16.2.0): 9 programs PASS. `amusant_long_test` 2,286 checks: table and reference checks, the host reference expander's 346-pair timeline for ON and OFF with bit order, carrier per protocol, a failure injected at each of the 8 encoder/RMT/alloc steps with cleanup checked, `amusant_ir_send` with a reference, and (council R1-1) phantom references 3..8 and every reference on a no-encoder port answering `UNSUPPORTED` with zero lease-lock, rail, TX-open and port calls, then a valid AC ON reference still sending. `amusant_store_test` 3,795 checks, including a store with an unknown-variant, an unknown-protocol and an unknown-kind record plus NEC records: it loads `ready`, the NEC records list and resolve, the three are hidden and counted, and a rewrite keeps them. `amusant_presets_test` 10,240 checks. `amusant_tools_test` 204,368 checks (a send answered `UNSUPPORTED` shows `Unsupported`).
- Python (`python -m unittest discover -s tests/v2`): 219 tests OK, 11 skipped (every skip is a build-evidence test for a variant with no local build output: Upstream, FeatureOff, Diag, IrOn, IrTools, IrMuse, Beta). It includes regenerate-and-compare (`FirmwareTableTests`, against the host reference expander, section 4), the presets gate and link rules (BetaRail only; the Kconfig dependency on `AMUSANT_IR_RAIL_ALLOWED`; `check_config` rejecting presets without the rail in every variant; Beta without presets or rail), the long-frame no-input-path check and the POSIX portability guard (no `strnlen`).
- Secret scan (`scripts/v2/scan_secrets.py --all --generic-only`) and `git diff --check origin/main..HEAD`: clean at the PR head.
## 9. Build evidence
| Variant | Commit | Result |
| --- | --- | --- |
| BetaRail (image BetaRail-tx2) | 7238894 | Built and flashed by the owner; hardware results in section 10. Superseded by the council round 1 fixes. |
| BetaRail, Beta (final head) | the PR head after council round 1 | Both built from the head that contains this text, one after the other. The build reports name that head, so their hashes, sizes and symbol checks are posted in the council round 1 reply on the PR, not here (a commit cannot record a build of itself). The BetaRail image is kept as `BetaRail-tx3`. Not flashed. |
## 10. Hardware evidence and limits
Image `BetaRail-tx2`, built from 7238894 (before the council round 1 fixes), bare StickS3 on USB, one session on 2026-12-21. Times are the capture PC's clock from the session log.
### 10.1 The seven sends
| # | Time | Path | Preset | Initial state | Reaction |
| --- | --- | --- | --- | --- | --- |
| 1 | 20:12:57-20:13:53, approximate (no per-send log line in tx2) | Device menu (Tools) | TV POWER | TV off (implied: it turned on) | TV turned on |
| 2 | same window, approximate | Device menu (Tools) | TV POWER | TV on (after send 1) | TV turned off |
| 3 | same window, approximate | Device menu (Tools) | AC ON | A/C off (owner-confirmed) | Beep; COOL 26 C, fan AUTO |
| 4 | same window, approximate | Device menu (Tools) | AC OFF | A/C on (after send 3) | A/C turned off |
| 5 | 20:14:19 | Muse `ir.send`, record allowed on the device | TV POWER ("TV off") | TV on (implied by "TV off"; how it was turned back on after send 2 is not recorded) | TV turned off; Muse reported completion |
| 6 | 20:14:36 | Muse `ir.send` | AC ON | A/C off (after send 4) | A/C turned on; Muse reported completion |
| 7 | 20:14:56 | Muse `ir.send` | AC OFF | A/C on (after send 6) | A/C turned off; Muse reported completion |

The menu window runs from `muse_menu: select Tools` (20:12:57) to the last talk-key press (20:13:53); the image logs key presses but no line per send, so sends 1-4 cannot be timed one by one and their order inside the window is the owner's account. The Muse times are the `invoke request: command=ir.send` lines.
- **Results (VERIFIED on the device by the owner):** all 7 sends actuated the target.
- **Counters (bench status before and after):** `sent` 10 at 20:12:18, 17 at 20:15:33. `send_failed`, `rejected_captures`, `rejected` and `rate_limited` 0 at both.
- **Rail and memory:** after the sends: state off, `rail_claims` 0, leases empty, `rail_fault` false. Internal heap minimum 69,831 B at both points.
- **Known limit:** the menu send path does not log a line per preset sent. That line is added on the interval-learn branch, which is not merged, so `main` does not have it.
- **Other limits:** AOC POWER/MUTE gave no response on the InFocus TV. The A/C was tested with one unit and one remote family; other Hitachi models are not covered.
### 10.2 A/C waveform: NOT MEASURED (historical G1 state; encoder envelope closed 2026-12-27)
> **Post-G1 update (2026-12-27):** Task 21 `4.13(b)` on `BetaRail-extio4` (merged via PR #12 `e308569`) captured all 3 emitters × AC344 (346/346, all 43 bytes equal, `fails=0`) and NEC (34/34), closing this observation for the device-side encoder envelope ([`ir-ext-tx.md`](ir-ext-tx.md)). Carrier frequency, duty cycle, and same-send synchrony remain **UNVERIFIED**.

No logic analyzer, oscilloscope or independent IR receiver was available, so the on-air frame (43 bytes, LSB first, stop mark and the ~100 ms gap) was not captured. The built-in receiver is not valid evidence for this: it cannot hold the full frame and stops near byte 17 (section 4: only bytes 0-16 of the owner's remote were ever captured). Substitute evidence only: the A/C responded with the requested settings (sends 3, 4, 6, 7), and the generator's bytes and timeline match the host reference expander `amusant_long_expand()` exactly (section 4), which is not the device's RMT encoder. This is a known evidence gap left for the council. Planned closure (spec only): requirement 4.13(b) captures the emitter output with the external receiver of task 23 and compares the decoded 43 bytes and the timings with the frame that was sent (tasks 21 and 23, `design.md` section 8.10). The carrier frequency and duty would stay unmeasured.
### 10.3 Brownout: UNRESOLVED
The `@amusant.diag` snapshot at 20:12:18 reported `reset:"brownout"` with `t_ms` 2,242,893 (the boot was about 37 minutes before the capture, near 19:35, about 88 minutes after the tx2 flash finished at 18:06). The second snapshot at 20:15:33 reported the same boot (`t_ms` 2,437,722), so there was no reset during the sends. No serial boot log of that boot was captured: nothing was logging between the flash and 20:12. One earlier brownout boot is on record on this branch: the `BetaRail-tx1` session snapshot at 00:31:56 (`t_ms` 961,818) puts that boot at about 00:15:54, the time of the reset at the end of the tx1 flash. The `BetaRail-dump1` boot after its flash reported `poweron`. Cause unknown; not shown to be related to IR.
### 10.4 Flash accounting (this branch's images)
| Image | Built from | Flashed (PC clock) | App SHA-256 (short) | Backup taken before the flash |
| --- | --- | --- | --- | --- |
| BetaRail-tx1 | 0c35d66 (presets v1, NEC only) | 2026-12-21 00:15 | `4d97958e` | `<BACKUP_DIR>\sticks3_tx1_pre_8MB.bin` (`a2067f2f`) |
| BetaRail-dump1 | 217b5a3 (raw dump) | 2026-12-21 08:10 | `ec4ea133` | `<BACKUP_DIR>\sticks3_dump1_pre_8MB.bin` (`29ab1550`) |
| BetaRail-tx2 | 7238894 (presets v2, long frames) | 2026-12-21 18:05 | `601837ad` | `<BACKUP_DIR>\sticks3_tx2_pre_8MB.bin` (`3afac1b2`) |

Each flash log reports the backup check, the app hash, a write and a verify of bootloader, partition table, otadata and app, and `RESULT: PASS`; NVS was not written. The app hashes equal the `muse-gadget.bin` files kept under `.cache/v2/images/<image>` (git-ignored). No other flash of this branch's images is on record. Later flashes (`BetaRail-learn1` and onward) are images of another branch and not part of this PR. `BetaRail-tx3` (final head, section 9) is built but not flashed.
## 11. Owner test plan
1. Back up, flash the `BetaRail` image, bare StickS3 on USB, nothing on Grove or Hat.
2. `Tools > IR remote > Add preset > IR TEST > Yes`; Test send while watching the LED through a phone camera (flash expected).
3. Add TV POWER; aim at the InFocus TV from 1-2 m; Test send. Expected: the TV toggles power. Repeat 3 times.
4. Add AC ON and AC OFF; aim at the Hitachi A/C indoor unit from 1-3 m; Test send AC ON (expected: beep and start in cool, 26 C, fan auto), wait 30 s, Test send AC OFF.
5. Optional: allow Muse for one record on the device, send it by `ir.send`, then turn Muse off again.
6. Restore the backup if needed. Record results (no identifiers) outside the repository.
