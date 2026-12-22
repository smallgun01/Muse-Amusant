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
- Drift guard: `tests/v2/test_hitachi_ac344.py` (`FirmwareTableTests`) parses the C table in `components/amusant/amusant_ir_long.c`, compares it byte for byte with the generator, compares the protocol constants, and compiles the firmware table with the host compiler to compare the encoder's word sequence with `timeline()` (346 pairs per frame, exact).
## 5. Owner-approved change (2026-12-21)
The owner approved a requirement and design change: besides NEC, the device may send **built-in, fixed, offline-generated long-frame presets**: a protocol id plus a fixed byte payload compiled into the image. They are sendable only from the device menu (Tools) and by an authorized Muse `ir.send` of a stored record whose Muse permission the owner turned on. Never remote-supplied waveforms or bytes; no sweeps; no address search. AGENTS.md invariant 5 is updated accordingly (it keeps "no raw IR timings accepted from a remote party" and "no address sweep or brute force").

The `.kiro/specs/jellii-unleashed/` files (requirements, design, tasks) are not edited in this change; a later docs-alignment PR brings them in line.
## 6. Design
### 6.1 Records
A long-frame preset becomes a store record that holds only a small reference, not the bytes. The reference rides in the existing frame struct (`amusant_nec_frame_t`): variant `AMUSANT_FRAME_LONG_REF` (3), address `(protocol << 8) | frame id`, command 0 (`amusant_frame_make_long_ref`, `amusant_frame_is_long_ref` in `amusant_nec.c`). The store and the broker accept a valid NEC frame or a well-formed reference (`amusant_frame_holdable`); anything else is refused before a port call or fails the image decode. The record layout (36 bytes), image size (596 bytes) and schema are unchanged, so the NVS budget is unchanged. `ir.list` and `ir.send` behave as before: the list shows no payload, and a send names a record ID only. Muse permission defaults to off, as for every record.
### 6.2 Send path
`amusant_ir_send` with a reference: refused with `UNSUPPORTED` before any port call when the image has no long frames (the port hook `tx_send_long` is NULL in every variant but `BetaRail`), `INVALID` for repeats other than 0 or a malformed reference. Otherwise the usual leases, rail claim, `tx_open`, then `tx_send_long(ref, AMUSANT_IR_TX_LONG_TIMEOUT_MS)`, then the usual cleanup. Broker, lease, rail retry, fault latch and ADR-6 semantics are unchanged. The TX wait for a long frame is 1,500 ms (the frame is 536.5 ms on air including the 100 ms gap); NEC keeps 1,000 ms.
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
`CONFIG_AMUSANT_IR_PRESETS`, default `n`, depends on `AMUSANT_IR_STORE` and `AMUSANT_TOOLS`. Only `config/sdkconfig.muse-amusant-v2-rail` sets it, so only `BetaRail` has it. With it off neither `amusant_ir_presets.c` nor `amusant_ir_long.c` is built, the port hook is NULL, and the menu row does not exist. The link rules count `amusant_preset_*` and `amusant_long_*` symbols together: BetaRail must link some, every other variant none.
## 7. Planned next (not in this change)
On-device NEC interval-decoding learn: since the receive path is degraded but usable for pulse-distance protocols, a learn mode that decodes NEC from pulse intervals on the device is planned as the next step. Not implemented here.
## 8. Tests (local, worktree)
- Host C: 9 programs PASS, including the new `amusant_long_test` (2,253 checks: table and reference checks, the encoder's 346-pair timeline for ON and OFF with bit order, carrier per protocol, a failure injected at each of the 8 encoder/RMT/alloc steps with cleanup checked, and `amusant_ir_send` with a reference) and the extended `amusant_presets_test` (10,240 checks: NEC frames for IR TEST and TV POWER, the Add preset flow for the new entries, reference records created, reloaded, resolved and sent, Muse off by default).
- Python: regenerate-and-compare (`FirmwareTableTests`), gate and link rules for the presets and the long-frame code (BetaRail only), the long-frame no-input-path check, the POSIX portability guard and `BleAllowListTests` unchanged. Counts are in the commit message of the test commit and the run log.
- Secret scan (generic checks, whole tree and each commit) and the privacy grep: see the run report.
## 9. Build evidence
| Variant | Commit | Result |
| --- | --- | --- |
| BetaRail (image BetaRail-tx2) | 7238894 | Built and flashed by the owner; hardware results in section 10. |
| Beta | not built | NOT RUN (absence of the preset and long-frame code is shown by the rules and tests only) |
## 10. Hardware evidence and limits
Image `BetaRail-tx2`, built from 7238894, bare StickS3 on USB. One session, 7 sends on the device:
| # | Path | Send | Target |
| --- | --- | --- | --- |
| 1-2 | Device menu (Tools) | TV POWER twice (on, then off) | TV with an NEC remote (InFocus) |
| 3-4 | Device menu (Tools) | AC ON, AC OFF | Hitachi A/C (RF09T1 remote family) |
| 5 | Muse `ir.send`, authorized on the device | TV off | same TV |
| 6-7 | Muse `ir.send`, authorized on the device | A/C on, A/C off | same A/C |

- **Results (VERIFIED on the device):** all 7 sends actuated the target. AC ON beeped and set COOL 26 C with fan AUTO. AC OFF turned the A/C off. Muse reported completion for each of its 3 sends.
- **Counters:** `sent` went from 10 to 17. `send_failed`, `rejected` and `rate_limited` stayed at 0.
- **Rail and memory:** no reset during the session. After the sends the rail was released: state off, `rail_claims` 0, leases empty, `rail_fault` false. The internal and DMA heap minimums did not change.
- **Open observation:** the boot of this session had reset reason brownout, about 37 minutes before the capture. The cause is unknown. One earlier brownout was seen after a previous flash. Not explained; not shown to be related to IR.
- **Known limit:** the menu send path does not log a line per preset sent. A later PR adds it.
- **Other limits:** AOC POWER/MUTE gave no response on the InFocus TV. The A/C was tested with one unit and one remote family; other Hitachi models are not covered.
## 11. Owner test plan
1. Back up, flash the `BetaRail` image, bare StickS3 on USB, nothing on Grove or Hat.
2. `Tools > IR remote > Add preset > IR TEST > Yes`; Test send while watching the LED through a phone camera (flash expected).
3. Add TV POWER; aim at the InFocus TV from 1-2 m; Test send. Expected: the TV toggles power. Repeat 3 times.
4. Add AC ON and AC OFF; aim at the Hitachi A/C indoor unit from 1-3 m; Test send AC ON (expected: beep and start in cool, 26 C, fan auto), wait 30 s, Test send AC OFF.
5. Optional: allow Muse for one record on the device, send it by `ir.send`, then turn Muse off again.
6. Restore the backup if needed. Record results (no identifiers) outside the repository.
