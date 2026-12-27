# Jellii Unleashed (Amusant v2): checkpoint G1 record (IR on hardware, Muse end-to-end, v1 companion parity)

Status 2026-12-22. This is a redacted record. The raw serial logs hold the Wi-Fi name, BSSID, vm_id and device ids, stay in the git-ignored `.cache/v2/evidence/session/` and are never committed. Only `summarize.py`-style facts are kept here. Backups and the owner's device-identity record stay outside the repository. This file replaces the longer operator runbook of the development branch; the tools are in [`session-toolkit.md`](session-toolkit.md). Independent review: [`gate-g1-review.md`](gate-g1-review.md), scope [`gate-g1-review-scope.md`](gate-g1-review-scope.md).

## 0. Evidence labels

Used the same way in every section:

| Label | Meaning |
| --- | --- |
| VERIFIED | Read in a captured log, a hash check or a measurement that is kept in the (private) evidence, or checked by a test. The owner's watching alone is never VERIFIED |
| OWNER-REPORTED | Observed by the owner (the appliance reacted, the screen showed something, a flash script printed `RESULT: PASS`) and not captured in a log that was read |
| INFERRED | Derived from a schematic, a datasheet, a source reading or reasoning; not measured |
| UNRESOLVED | Seen, cause not found |
| NOT RUN / NOT MEASURED | Not done |

A result with two parts carries one label per part, for example "the appliance reacted (OWNER-REPORTED), the counters rose (VERIFIED in the diag)".

## 1. Verdict

**G1 PASS for TX and for Muse send. RX learn is DEGRADED (hardware) and deferred to a follow-up; it is NOT CLOSED.** Nothing here claims that learning works.

| Area | Result | Where |
| --- | --- | --- |
| IR transmit on hardware | **PASS** (7 of 7 sends actuated the appliance: OWNER-REPORTED. Counters, rail released and no reset during the sends: VERIFIED in the bench status and the log) | section 4.7, [`ir-tx-presets.md`](ir-tx-presets.md) section 10 |
| Muse end-to-end (`ir.send` of built-in presets, permission default off) | **PASS** for send (3 Muse sends actuated). `ir.list` behaviour in section 4.5 | sections 4.5, 4.7 |
| IR receive and learn | **DEGRADED (hardware).** The standard NEC learn fails on this unit. Raw dump plus offline interval decoding recovered the TV code | section 4.6, [`ir-raw-dump.md`](ir-raw-dump.md) |
| v1 companion parity | PASS in Session A on the combined-tree `Beta` image, with partial and not-run items | sections 4.1-4.4, [`companion-beta.md`](companion-beta.md) |
| Open observations | Brownout **UNRESOLVED**; A/C waveform **NOT MEASURED** at G1 (encoder envelope later closed by Task 21 `4.13(b)`, PR #12 `e308569`) | section 6 |

RX/learn follow-up: on-device interval-merge learning is in progress on a separate branch. It needs about 8 to 10 presses in dim light and will be a separate PR. Until it is merged and run on the device, learn stays NOT CLOSED. **Post-G1 update (2026-12-27):** external NEC RX (`PR #13`, `8eeb495`, [`ir-ext-rx.md`](ir-ext-rx.md)), external TX + `4.13(b)` (`PR #12`, `e308569`, [`ir-ext-tx.md`](ir-ext-tx.md)), and learned AC344 long frames (`PR #15`, `460dd11`, [`ir-learn-long.md`](ir-learn-long.md)) are now merged and verified on hardware on `BetaRail`.

## 2. Bench rules and safety

Bare StickS3, USB cable only, nothing on Grove or the Hat, no other program on the serial port. The IR LED draws about 0.3 A peak from the 5 V rail while sending (INFERRED, [`ir-service.md`](ir-service.md) 2.1). Abort at once (unplug USB, then restore, [`restore-test.md`](restore-test.md)) on smell, a hot enclosure, screen flicker or brownout, a boot loop (more than two resets in a minute), the device not enumerating, or the rail staying on after a learn or send. The rail is judged by `rail_claims` (must be 0) and `rail_fault` (must be false) in `>amusant.ir status`. The `state` field is the IR service state and goes back to `off` even when a rail release failed. **Bench rule (review S6):** no power-off, nap or menu exit while a learn or send is running, and read `rail_claims` 0 and `rail_fault` false before unplugging USB. What clears the rail on reset, panic and brown-out is in [`ir-service.md`](ir-service.md) 7.1.

Every flash follows [`session-toolkit.md`](session-toolkit.md): a fresh double-read backup, `Flash-Image.ps1` with pinned hashes, typed `FLASH`. Pairing: the Beta and BetaRail flashes kept the pairing (`setup=done`, no re-pair; sections 4.2 and 4.5), because `Flash-Image.ps1` never writes NVS. That is the only measurement; a re-pair after another image is not ruled out. A restore of a paired backup may need pairing again if the server has revoked the device (G0 R13 is open, [`gate-g0.md`](gate-g0.md) 7.2).

## 3. Images and numbers

Two generations of images appear in this record.

| Image | Tree | Role | App SHA-256 (short) |
| --- | --- | --- | --- |
| `Beta` (rail not allowed) | combined development tree, 2026-12-15 | Session A (section 4.1-4.4). HISTORICAL: a different tree from the merged PRs | `278a3058` |
| `BetaRail` (Beta plus `AMUSANT_IR_RAIL_ALLOWED=y`) | combined tree, 2026-12-15 | Session B (section 4.5). HISTORICAL | `82629120` |
| `BetaRail-rx1`, `-rx2`, `-rx3`, probe `IrRxProbe` | combined tree, 2026-12-17 | Receive debugging (section 4.6) | rx3 `30f2c3b8` |
| `BetaRail-tx1`, `-dump1`, `-tx2` | PR #7 branch, commits `0c35d66`, `217b5a3`, `7238894` | TX and raw dump on hardware (section 4.7) | tx2 `601837ad` |
| `BetaRail-tx3` | merged PR #7 head `279d264` | Built, not flashed (`ir-tx-presets.md` 9, 10.4) | `650aa1a9` |

Combined-tree images: signed app 3,411,968 B in a 4,063,232 B slot (651,264 B free, 636 KiB), partition table unchanged, otadata identical, signature and link checks PASS. The partition table is `67b8fece16bf24b7...` (3,072 B). The three small files of the flash command are capped by `Flash-Image.ps1` (bootloader 0x10000, partition table 0x1000, otadata 0x2000) and their SHA-256 must be given by the operator. Take them from the build report of the image being flashed.

### 3.1 Unsigned sizes and per-component deltas (Anya's note on PR #7)

The 4 KiB-aligned signed sizes hide small changes: every image above has the same signed size. These are the unsigned figures. Source: `idf.py size` ("Total image size" and the memory-type summary) and `summary.json` in the git-ignored `.cache/v2/evidence/BetaRail-tx2-build/`, `BetaRail-tx3-build/` and `Beta/` of the PR #7 worktree, read only; no build was started for this record. The PR #6 row is from [`companion-beta.md`](companion-beta.md) (an independent build of an earlier tree, so the deltas also include any other change between those trees).

| Image | Total image (unsigned content) | Flash code | Flash data | DIRAM |
| --- | --- | --- | --- | --- |
| PR #6 `BetaRail` (before presets) | not recorded there | 1,686,860 B | 1,542,700 B | 169,609 B |
| `BetaRail-tx2` (`7238894`) | 3,367,773 B | 1,692,028 B | 1,543,916 B | 169,657 B |
| `BetaRail-tx3` (`279d264`) | 3,368,001 B | 1,692,240 B | 1,543,932 B | 169,657 B |
| `Beta` at `279d264` (rail off) | 3,362,281 B | 1,687,704 B | 1,542,748 B | 169,641 B |

- BetaRail, PR #6 to tx3: flash code +5,380 B, flash data +1,232 B, DIRAM +48 B. tx2 to tx3: +228 B in the total image (code +212, data +16).
- `BetaRail-tx3` against `Beta` at the same commit (the rail gate and what it keeps in): code +4,536 B, data +1,184 B, DIRAM +16 B.
- The unsigned `.bin` is 3,407,872 B (52 x 64 KiB) for every image because the tool pads it to 64 KiB. Signed size is that plus one 4 KiB signature sector (3,411,968 B). By content, the `BetaRail-tx3` image leaves 4,063,232 - 3,368,001 = 695,231 B in the slot, against the 651,264 B of the aligned figure. Both clear the 512 KiB target.
- Per-component sizes (`idf.py size-components`, `size-components.json`) exist in the same evidence folders. They were not tabulated because the PR #6 build has no matching file here, so a per-component delta would compare unlike trees. Compare two builds of one tree with `scripts/v2/v2_tools.py compare`.

## 4. Results

### 4.1 Session A progress (2026-12-16, Beta image, USB only)

Backup A, restore dry run and the capture tooling worked as designed. Before the flash, a 20 s capture showed `setup=done wifi=up ws=up ble=off` and one `@amusant.diag` (reset poweron, link connected, `leases` empty; internal heap free 37,095 B, largest 20,480 B, DMA free 29,715 B). `Restore-Image.ps1 -DryRun` passed for the fresh backup and for the earlier Diag image (`check_image.py` PASS). The two reads of the backup were equal (VERIFIED).

### 4.2 Session A boot capture (tag `a-boot-20261216-080807`, 270 s)

| Item | Result |
| --- | --- |
| Beta flash | `RESULT: PASS`, otadata equal to the build (OWNER-REPORTED; the capture cannot show it). Running image is Beta (compile time in the image, VERIFIED) |
| Pairing | `setup=done` from the first heartbeat, credentials found in NVS, no re-pair needed (VERIFIED) |
| Link | `link.register` 3,372 B sent and acked, boot to ack 6.0 s (VERIFIED) |
| PTT | held press about 1.0 s: reply text and audio played, no error (VERIFIED). `@tts skipped=not_configured` as expected without a key |
| Lazy BLE | `ble=off` on 50 of 50 heartbeats, including after a menu power-off and power-button boot (VERIFIED) |
| Heap at Link-up | internal 77K/58K (free/largest), min-ever 68K; DMA 69K/58K. G0 Diag reference: internal 36-37K/20K, DMA 28-29K/20K. The gain is consistent with BLE off (INFERRED, not isolated) |
| Warnings | `device token maintenance blocked; another setup operation is active` on both boots; `disconnected reason=202` once. No panic, brownout, watchdog, `denied` or rail line |

### 4.3 Chinese PTT, post-PTT diag and IR refusal (tags `a-zh-...`, `a-zh-after-...`, `a-ir-...`)

Held Chinese turns, replies and an interrupt were VERIFIED in the logs (release to ack +0.5 to +0.7 s). Display, paging and faces are OWNER-REPORTED PASS. U+9F98 renders; U+30EDE (CJK Ext. G) shows the placeholder box, accepted (the font covers Big5 Han only, INFERRED from the generator). `@amusant.diag` before and after three turns was identical (no drift). On Beta the IR service reported `rail_allowed` false, `rail_claims` 0, `rail_fault` false and no rail, PMIC or IR lines; the owner saw Learn refused three times (OWNER-REPORTED).

### 4.4 Session A wrap-up (tag `a-cycles2-20261216-123800`)

Two menu Wi-Fi off/on reconnects were VERIFIED: Link back in 2.1 to 2.3 s after Wi-Fi off, no reboot, no panic, `ble=off` on 44 of 44 heartbeats. A reply cut by Wi-Fi off ended with `turn failed` (expected). The ten reconnect and PTT cycles of the first attempt are OWNER-REPORTED only: that capture lost the port for about 8 min and needed a USB re-plug (cause UNRESOLVED, host side). Heap showed no drift inside a capture; the lifetime minima fell about 8 K between two captures (not located, UNRESOLVED, far above the Link reserve).

| Item | Result |
| --- | --- |
| Hedgehog, CJK captions, paging, lifecycle faces | PASS (OWNER-REPORTED display; PTT path VERIFIED) |
| Lazy BLE, DMA against G0 | PASS (94 of 94 heartbeats `ble=off`) |
| #661 status support | PARTIAL (OWNER-REPORTED): correct after a (re)subscribe, no live update when the stream had been idle. Follow-up, not a blocker |
| ElevenLabs optional path | NOT RUN (no key) |
| Rail refused on Beta | PASS (refusal OWNER-REPORTED, no actuation VERIFIED) |

Session A outcome: GO for Session B (rule: parity checks and the Beta rail refusal pass, no abort condition).

### 4.5 Session B, part 1: BetaRail, no remote (2026-12-16)

`Flash-Image.ps1` `RESULT: PASS` for BetaRail, otadata equal to the build (OWNER-REPORTED, as for Beta in 4.2), no re-pair needed (the script never writes NVS). VERIFIED in the logs: `rail_allowed` true, `rail_claims` 0, `rail_fault` false at start. During a learn the diag showed `leases` `ir_rx`, `rail_5v`, `audio_excl`; afterwards `leases` empty, `rail_claims` 0. About 20 Learn, Cancel and Exit cycles (target 30) ended with `rail_claims` 0, no reboot and DMA free within 508 B of idle. Learn refused with `busy` during a reply (OWNER-REPORTED), `amp_preempts` 0.

Muse on that image, **what the record kept for `ir.list`:**

- With the Muse access switch off, `ir.list` returned a 185 B control reply (disabled).
- After the owner enabled access in Tools (`Muse IR access ON (this boot only)`), `ir.list` returned a 103 B reply: an empty list, because no record could be learned (section 4.6).
- For an unlisted id, Muse called `ir.list` again and not `ir.send`; once forced to call `ir.send` with an unknown id, the reply was 123 B (not found), `sent` 0, `send_failed` 0, `rail_claims` 0.
- Muse's spoken answers are OWNER-REPORTED.

That empty `ir.list` is superseded by the built-in presets (section 4.7): with presets stored, `ir.list` lists them and `ir.send` actuates.

### 4.6 IR receive: BLOCKED for standard NEC learn, DEGRADED (2026-12-17)

Images `BetaRail-rx1` to `-rx3` and an isolation probe (a separate diagnostic app with no Wi-Fi, BLE, audio or display; it is not part of this repository) were used. Logs stay private.

| Item | Result |
| --- | --- |
| `rx3` normal room | 6 of 6 learns hit the 16-reject cap; low pulses in the printed symbols 29-1771 us (median 146 us) (VERIFIED) |
| `rx3` dark room | 63 captures, every one a single low of 63-396 us, then idle: no 9 ms leader, no second symbol (VERIFIED) |
| Probe, no pull (official example config) | 60 s of the remote pressed about every 2 s (OWNER-REPORTED): `gpio=0`, 0 edges, 0 captures (VERIFIED) |
| Probe, internal pull-up | idle high, 84-108 edges/s while pressing, 1,606 captures, single lows mostly 2.4-4.3 ms, no NEC decode (VERIFIED) |
| Rail and pin | about 5.1 V during RX, `rail_claims` 0 afterwards (VERIFIED) |

**Cause (INFERRED, schematic values and datasheet typicals).** The receiver output reaches GPIO42 through a 10 k / 20 k divider and idles near 1.7 V with no pull, below the ESP32-S3 input-high threshold, so the pad reads 0. With the internal pull-up it idles near 2.0 V, a marginal high, and marks merge into 2 to 4 ms lows. The built-in receiver path therefore delivers only short (about 80 us) end-of-mark pulses on this unit, and the standard NEC learn fails. Our firmware is ruled out (the probe behaves the same); ambient noise is ruled out (the line is quiet with no remote). Unit-to-unit variance is INFERRED, not tested. Details: [`ir-service.md`](ir-service.md) section 13.

**What works instead.** The raw dump ([`ir-raw-dump.md`](ir-raw-dump.md)) plus offline interval decoding recovered the TV code ([`ir-tx-presets.md`](ir-tx-presets.md) section 3). On-device interval-merge learning is in progress on a separate branch (about 8 to 10 presses in dim light) and will be a separate PR. **Status at G1: NOT CLOSED, follow-up.** The earlier judgement "the remote is not NEC" is INVALID, because the receive path was broken. **Post-G1 update (2026-12-27):** external NEC RX (task 23, `PR #13` `8eeb495`) and learned AC344 long frames (task 24, `PR #15` `460dd11`) replaced the blocked built-in RX path on `BetaRail` ([`ir-ext-rx.md`](ir-ext-rx.md), [`ir-learn-long.md`](ir-learn-long.md)); the built-in receiver remains degraded hardware.

### 4.7 TX presets on hardware (2026-12-21)

Image `BetaRail-tx2`, built from `7238894`. Seven sends to an InFocus TV (NEC) and a Hitachi A/C (AC344), four from the device menu and three by authorized Muse `ir.send` (the record's Muse permission was allowed on the device; the default is off). All seven actuated the target (OWNER-REPORTED: the owner watched the appliance). Counters (VERIFIED in the bench status and the log): `sent` 10 to 17, `send_failed` 0; rail released (`rail_claims` 0, `rail_fault` false, leases empty); no reset during the sends. The table of the seven sends, the flash accounting and the limits are in [`ir-tx-presets.md`](ir-tx-presets.md) sections 10.1 and 10.4 and are not repeated here. The merged PR #7 head (`BetaRail-tx3`) was built and checked offline; this record has no hardware run of it.

Never claim appliance state from a transmission alone: each result above is the owner watching the appliance.

## 5. Local evidence (host)

| Item | Result |
| --- | --- |
| Python suite (`python -m unittest discover -s tests/v2 -p "test_*.py"`) and host C tests (`python tests/v2/run_host_c_tests.py`) | Counts are in the PR #8 description; session toolkit tests in `tests/v2/test_session_tools.py` and `tests/v2/test_session_hardening.py` |
| Toolkit dry runs and negative cases (stale backup, wrong app hash, wrong backup hash, repo-local backup folder, oversized or wrong-hash small files) | Recorded on the development branch, 2026-12-15, and not re-run for this record. On this branch: Python and static tests run on CI; the `-DryRun` tests of the three scripts run on Windows PowerShell only (VERIFIED locally, skipped on CI); see [`session-toolkit.md`](session-toolkit.md) "What the tests cover". The real esptool path is OWNER-REPORTED (sections 4.2, 4.5) |
| Schematic and PMIC read | [`ir-service.md`](ir-service.md) 2.1; GPIO46 safe; residual: GPIO42 idle level, LED current |

## 6. Open observations and known issues

| Item | Status |
| --- | --- |
| Brownout | **UNRESOLVED.** Two brownout boots on record: after the `BetaRail-tx1` flash, and the boot before the `tx2` session (about 88 minutes after that flash). The `dump1` boot reported `poweron`. No serial log of the second boot exists. Not shown to be related to IR. Details: [`ir-tx-presets.md`](ir-tx-presets.md) 10.3 |
| A/C waveform | **NOT MEASURED** at G1 (no analyzer or independent receiver). The A/C responded to the requested settings, and the generator matches the host reference expander. Details: `ir-tx-presets.md` 10.2. **Post-G1 update (2026-12-27):** encoder envelope closed by Task 21 `4.13(b)` (`BetaRail-extio4`, PR #12 `e308569`, 24/24 PASS; [`ir-ext-tx.md`](ir-ext-tx.md)); carrier frequency/duty and same-send synchrony remain **UNVERIFIED** |
| RX learn | NOT CLOSED, section 4.6 |
| `Flash-Image.ps1` has no chip identity check | Backup and hash gates exist; `Restore-Image.ps1` checks identity. Tracked, [`session-toolkit.md`](session-toolkit.md) |
| Muse reply audio on the StickS3 without ElevenLabs | Investigation open (the playback path runs, 26.0 s of audio, progress to complete) |
| #661 status stream | Follow-up (re-subscribe after the stream closes) |
| USB port loss (host side) | COM5 vanished three times in Session A; cause UNRESOLVED. If it disappears during a session, do not learn or send until the capture is back and `rail_claims` reads 0 |
| Review items S6, S9, S10 | Tracked, see [`gate-g1-review.md`](gate-g1-review.md); bench rule above |
| Rollback | Restore from a verified backup, [`restore-test.md`](restore-test.md) |
