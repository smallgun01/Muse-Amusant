# Requirements Document

## Introduction

**Feature:** Jellii Unleashed — Amusant v2, an AI-augmented pocket multitool\
**Target:** M5Stack StickS3 (K150), ESP32-S3, Muse-Amusant\
**Spec revision:** 1.2 | 2026-12-23 | Requirements-first Feature Spec (1.0 of 2026-12-13, amended: see "Owner decisions and release scope")

Turn Jellii from a Muse voice endpoint into a useful offline multitool with an optional AI control plane. Preserve the working Muse companion experience. Reuse upstream Muse Gadget SDK mechanisms, provide one implementation of each hardware operation, and make local UI and authorized Muse requests share it. Prioritize a demonstrable IR vertical slice, then motion tools, the hedgehog, and bounded offline automation. (Scope change, owner 2026-12-23: the offline automation is cancelled and the motion tools are deferred; see "Owner decisions and release scope".) Do not rebuild a phone app or compete on native live voice.

This is a staged spec, not permission to execute every stage. Start with Foundation (tasks 1–3) and the IR slice (tasks 4–7), observing the checkpoints in `tasks.md`. Later mandatory requirements describe the intended v2 target; they are not claims of completed work or authorization to bypass checkpoints. Stretch features are explicitly opt-in.

## Glossary

- **Jellii:** the owner's existing StickS3, with a custom hedgehog face.
- **Muse:** the existing paired Muse agent and its supported Gadget SDK Link channel; Fluffy is the owner's agent persona. Muse may reason and request actions but is not required for offline operations.
- **Native tool:** firmware-compiled local tool using the existing LVGL display/input stack, not an independent firmware or WASM app.
- **Capability:** a bounded, typed operation or sensor exposed by a driver/service; independent of local UI or network callers.
- **Action broker:** common validation, authorization, arbitration and dispatch layer for local UI, local rules and Muse Link. A successful IR transmission does not establish appliance state.
- **Profile:** a locally selected operating context defining allowed inputs, active modules and rules. It does not grant new permissions.
- **NVS:** nonvolatile settings storage; not unlimited filesystem storage. A stored IR signal belongs to a local owner-approved appliance profile.
- **Gate:** a measured, documented checkpoint. BLOCKED and NOT RUN are distinct from PASS. An independent reviewer and the owner accept each gate before work crosses it.
- **Baseline:** an unmodified, pinned upstream build and, where measurable, the current v1 hardware configuration. Historical data is not a new measurement.

## Scope and priorities

| Stage | Priority | Outcome |
|---|---|---|
| G0 Foundation | P0 | Reproducible pinned build, rollback plan, resource/feature audit, common seams |
| G1 IR vertical slice | P0 | Learn NEC, save/reload, local TX, native UI, authorized Muse list/send using same driver |
| G2 Motion and companion | P0/P1 | BMI270, level/gesture tools, local hedgehog reactions, native timer, preserved Muse companion. Status 2026-12-23: companion done (task 10); native timer CANCELLED (task 9); BMI270 tools DEFERRED pending task 22 (tasks 8, 11, 12) |
| G3 Actions and profiles | P1 | CANCELLED 2026-12-23 (owner; tasks 13, 14, 15). Original outcome: bounded local rules, profile-aware dispatch, simple scenes; no arbitrary code |
| G4 Expansion | P2, separately authorized | BLE HID, one Grove sensor, temporary WASM feasibility; not release blockers. Status 2026-12-23: HID and the sensor DEFERRED (tasks 16, 17, 19); WASM CANCELLED (task 18) |

## Owner decisions and release scope

Recorded after the G1 checkpoint (no private data). The acceptance criteria below stay as written, except where one is marked as amended.

- **Release scope (owner, 2026-12-15).** This release is G1 (tasks 4-7) plus companion parity (task 10) and one combined acceptance gate. Task 7 became that combined gate (IR and v1 companion parity in one owner-attended hardware session); its record is `docs/v2/gate-g1.md`. The separate G2 gate (task 12) is not used for this release.
- **Deferred, not started (HISTORY, superseded on 2026-12-23 by the decisions below: 9, 13, 14, 15 and 18 are cancelled):** tasks 8, 9 and 11 (motion service, Motion Lab and timer, motion and timer Muse commands), tasks 13-15 (profiles, rules, scenes; G3) and the optional tasks 16-19 (G4). Requirements 7, 8.1-8.4 and 9, and the G2/G3 parts of requirements 2, 5 and 6, describe the intended v2 target and are not claims of completed work. Requirement 8.5 and 8.6 (companion patches, agent status) are covered by task 10.
- **Amendment A, owner-approved 2026-12-21: built-in long-frame transmit presets.** Criterion 4.8 (added below) allows built-in, fixed, offline-generated long-frame presets (for example a Hitachi AC344 air-conditioner frame). They can be sent only from the device menu or by an authorized Muse `ir.send` of a stored record (Muse permission default off). They are never remote-supplied waveforms, and nothing sweeps. This narrows the "air-conditioner state frames are stretch investigations" sentence of 4.2 for built-in presets only. Wording is kept consistent with `docs/v2/ir-tx-presets.md` section 5 and `AGENTS.md` invariant 5.
- **G1 result against this spec** (`docs/v2/gate-g1.md`): transmit of built-in presets and Muse `ir.send` PASS on hardware (tested on image `BetaRail-tx2` (commit `7238894`); evidence grade: the appliance reaction is OWNER-REPORTED and the log counters (`sent` 10 to 17, `send_failed` 0, rail released, no reset) are VERIFIED, as defined in `docs/v2/gate-g1.md` section 0. The merged PR #7 head (`BetaRail-tx3`, `279d264`) has offline verification only (host tests and build) and no hardware run; see `docs/v2/ir-tx-presets.md` section 10); criterion 4.6 is **not met for learning**: the on-board receiver path is degraded (short end-of-mark pulses, so standard NEC learn fails on the tested unit), so three learn attempts and a learned-signal replay were not demonstrated. RX learn stays NOT CLOSED.
- **Follow-up (pending, separate PR on another branch):** on-device NEC learning by decoding pulse intervals. Until it is merged and run on the device, learn stays NOT CLOSED.
- **Scope decisions after the G1 release (owner, 2026-12-23).** They supersede the "Deferred, not started" bullet above where the two differ. Nothing was deleted from `tasks.md`; a cancelled or deferred task keeps its text and a status line. The reasons are the owner's, paraphrased.

| Task | Decision | Reason |
|---|---|---|
| 9 Motion Lab, timer, pet | CANCELLED | Two buttons give too little to play with, and a phone timer is better. |
| 13 Profiles and rules | CANCELLED | Rules are left to Muse. |
| 14 Scenes | CANCELLED | Scenes are left to Muse. Muse can already call `ir.send` several times in sequence. |
| 15 Gate G3 | CANCELLED | Its basis (13 and 14) is cancelled. |
| 18 Temporary WASM app | CANCELLED | No use case. |
| 8 BMI270 motion service | DEFERRED, decision pending | Waits for new task 22. If the device cannot push events to Muse, 8, 11 and 12 will likely be cancelled. |
| 11 Motion and timer Muse commands | DEFERRED, decision pending | Same as task 8. |
| 12 Gate G2 | DEFERRED, decision pending | Same as task 8; it gates 8 and 11. |
| 16 BLE HID | DEFERRED | Findings are in the design ("BLE HID findings (task 16)"). |
| 17 One Grove sensor | DEFERRED | The owner is still deciding. |
| 19 Gate G4 | DEFERRED | Depends on 16 and 17. |

  Requirements 7, 8.1-8.4 and 9, and the G2 and G3 parts of requirements 2, 5 and 6, describe a target that is now cancelled (tasks 9, 13, 14, 15) or deferred pending task 22 (tasks 8, 11, 12). Requirement 11.1 (BLE HID) and 11.2 (one Grove sensor) are deferred, and 11.3 (WASM) is cancelled. They stay as written for traceability and are not claims of planned work.
- **New task 21 (owner, 2026-12-23): external IR emitters on the Grove port.** Requirements 4.9 to 4.13. The owner reports that the built-in emitter reaches about 5 m and has to be aimed (OWNER-REPORTED). Two externally mounted emitter modules would let the StickS3 stay in one place. This is an owner purchase of two modules; "No external hardware purchase is required for G0-G3" below describes the original G0-G3 scope and does not apply to this task. Receive on the Grove port is out of scope (4.12).
- **Amendment B, owner-approved 2026-12-23 (task 24): learned long frames.** Criteria 4.16 to 4.19. The owner approves learning A/C-style long frames from the owner's own remote through the external receiver (task 23), storing them on the device, and sending them from the menu or by an authorized Muse `ir.send` of the stored record. It narrows the sentence of 4.2 about air-conditioner state frames and the "no remote-supplied waveforms or bytes" rule of 4.8 only for frames that the device captured itself, locally, during an owner-initiated learn. It adds no remote path: 4.7 and the remote rules of 4.8 are unchanged. `AGENTS.md` invariant 5 and `docs/v2/ir-tx-presets.md` section 5.1 carry the same wording. Spec only: nothing is built.
- **New task 23 (owner, 2026-12-23): external IR receiver.** Requirements 4.14 and 4.15. One CIRCUS Pi IR receiver module on Hat2 `3V3_L2` and Grove G10. It gives a clean 3.3 V demodulated signal for standard NEC learning and is the instrument that checks the waveform of the emitters of task 21 (4.13). This is an owner purchase of one module. It does not change AGENTS invariants 4 and 11.
- **New task 22 (owner, 2026-12-23): investigation, can the device push events to Muse?** Requirement 12 (a stub). It asks whether a gadget can send an unsolicited event that Muse receives and can act on, for example "picked up" making Muse offer to turn the TV on. Its answer decides tasks 8, 11 and 12. This change only adds the task and the stub; the investigation and its document, `docs/v2/muse-device-events.md`, are not part of it.

Out of scope unless separately approved: hardware replacement, OTA rollout, repartitioning, permanent WASM installation, arbitrary remote shell/keyboard execution, continuous audio capture, public publishing, commercial claims, unapproved external integrations, server-side protocol bypasses, and replacement of the existing Muse voice path. No NFC/RFID/sub-GHz capabilities are implied. No external hardware purchase is required for G0–G3. IR is for the owner's authorized consumer appliances, not access-control systems. Do not scan or control third-party devices.

## Requirements

### Requirement 1: Reproducible and reversible firmware foundation (G0)

**User Story:** As the owner, I want a reproducible experimental firmware while preserving the stable v1, so I can explore safely without losing a working device.

#### Acceptance Criteria

1. WHEN development begins, THE SYSTEM SHALL record repo/branch status, source revision, upstream SHA, ESP-IDF version, dependency locks, patch order, configuration and build commands in an audit report; it SHALL preserve uncommitted work and stable v1.
2. THE SYSTEM SHALL use a pinned upstream commit and deterministic patch/overlay workflow compatible with the current patch-based repository; it SHALL preserve existing upstream attribution and dependency licenses.
3. WHEN building with Amusant features disabled, THE SYSTEM SHALL retain the upstream StickS3 profile and avoid new runtime tasks, registrations and peripheral initialization from those features.
4. WHEN a baseline or new feature build runs, THE SYSTEM SHALL use local tooling only, report signed application binary size and app slot size, and keep the existing dual-OTA partition layout and Secure Boot/signing assumptions intact.
5. BEFORE an owner-approved flash, THE SYSTEM SHALL document the actual device flash map, current image/config, recoverable backups, applicable signing/flash-encryption constraints, and a concrete restoration procedure; it SHALL NOT claim backup restoration is verified until demonstrated.
6. IF a required build, physical test, independent review, or authorization is unavailable, THEN THE SYSTEM SHALL mark the checkpoint BLOCKED or NOT RUN with evidence and SHALL NOT publish, push, trigger CI, flash, erase, repartition, or merge as a workaround.

### Requirement 2: Resource admission and observability (G0–G3)

**User Story:** As a developer, I want measured resource headroom, so new capabilities do not break Wi-Fi, BLE, Link or audio.

#### Acceptance Criteria

1. WHEN queried from a bounded local diagnostic interface, THE SYSTEM SHALL report signed app bytes/slot/free bytes, free and largest contiguous internal 8-bit heap, free and largest DMA heap, free/largest PSRAM, minimum free values, active module leases, feature flags, Link state, reset cause and measurement timestamp; unsupported measurements SHALL be marked unavailable.
2. WHEN enabling a feature, THE SYSTEM SHALL record before/after/peak and after-cleanup metrics for boot, pairing/reconnect, idle, PTT recording/playback where applicable, tool active, and tested transitions; host/simulator observations SHALL be labeled separately from hardware measurements.
3. THE SYSTEM SHALL preserve the upstream Link registration reserve (verify its exact allocator/capability and 16 KiB threshold at the chosen SHA); it SHALL target at least 512 KiB free app-slot capacity and 32 KiB free DMA heap at stable connected idle. IF a target is missed, THEN THE SYSTEM SHALL flag the shortfall for owner review rather than silently relax it.
4. IF a resource lease, bounded allocation, or admission check fails, THEN THE SYSTEM SHALL return a stable error, release acquired resources, and preserve Muse availability without rebooting or retrying indefinitely.
5. WHEN a feature exits, is cancelled, times out, or is preempted, THE SYSTEM SHALL release its transient buffers, channels, task handles and power claims; a 30-cycle open/close soak SHALL show no monotonic resource leak beyond an explicitly measured noise band and no unexplained resets.
6. WHEN comparing power, THE SYSTEM SHALL record USB/battery mode, display brightness, radio state, sampling rate, test duration, instrument/method and uncertainty. It SHALL keep unused modules off by default and flag a repeatable idle-current increase above 10% for review; if measurement equipment is unavailable, power acceptance remains NOT RUN.
7. WHEN a new feature extends `link.register`, THE SYSTEM SHALL measure the actual serialized registration and remain within the upstream 8192-byte limit, targeting at most 7168 bytes for future growth. It SHALL not disable an unrelated feature silently to fit.

### Requirement 3: Shared native capability and safe resource ownership (G0–G3)

**User Story:** As a developer, I want a single hardware implementation with explicit lifetime, so the local menu and Muse cannot fight over peripherals.

#### Acceptance Criteria

1. THE SYSTEM SHALL route local UI, local rule actions and authorized Muse requests through the same typed capability service, input validation and resource arbitration. It SHALL reuse upstream drivers, UI and registry where practical; it SHALL NOT build an unneeded parallel generic device registry.
2. WHEN hardware is requested, THE SYSTEM SHALL acquire bounded, explicit leases for required resources, use the existing board-owned I2C bus and PMIC interfaces, and release leases on every path; it SHALL NOT reinitialize or delete the board-owned bus or manipulate shared PMIC registers from independent owners.
3. WHEN a pairing/confirmation prompt, call, recording, playback or shutdown conflicts with a tool, THE SYSTEM SHALL follow upstream safety/interaction priority; it SHALL reject or cancel the conflicting action and restore state without falsely acknowledging completion.
4. WHEN a request crosses an asynchronous task boundary, THE SYSTEM SHALL copy inputs, bound queues and deadlines, prevent stale-session completion, and issue at most one terminal result. UI callbacks and Link handlers SHALL NOT block on I/O.
5. WHEN a module is unavailable or disabled, THE SYSTEM SHALL not advertise that capability as operational and SHALL return `unsupported` or `unavailable` if asked; a missing sensor SHALL not prevent companion boot.

### Requirement 4: IR learning and replay for owned appliances (G1)

**User Story:** As the owner, I want to learn a remote control and operate my TV or similar appliance without needing a network connection.

#### Acceptance Criteria

1. WHEN the owner explicitly enters a physical IR learning flow, THE SYSTEM SHALL enable IR power for a bounded session, arbitrate speaker/audio conflicts, capture and validate an NEC frame using ESP-IDF RMT, and expose a preview before saving. The initial timeout target is 10 seconds, with cancel available.
2. IF the frame is unsupported, incomplete, noisy, oversized, or the session is cancelled/times out, THEN THE SYSTEM SHALL refuse persistence and transmission, report the reason and restore power/audio state. Raw unknown protocols and air-conditioner state frames learned from a remote are stretch investigations, not G1 support claims (built-in presets: see 4.8; learned long frames, owner-approved 2026-12-23: see 4.16 to 4.19).
3. WHEN a valid frame is saved, THE SYSTEM SHALL store it under a stable local ID in a bounded versioned record with explicit integrity checking; list, overwrite and delete operations SHALL require local intent, and invalid/full storage SHALL not corrupt unrelated settings or prior committed records.
4. WHEN a saved frame is selected offline, THE SYSTEM SHALL transmit only the selected validated record, return `sent` only after the RMT operation succeeds, and distinguish `sent` from confirmed appliance state; requests for a nonexistent or damaged record SHALL not transmit.
5. WHEN IR is idle, THE SYSTEM SHALL release RMT channels and IR/EXT_5V claims unless another legitimate owner holds the shared rail. During RX the amplifier SHALL be off as required by the board; no backfeed risk or uncontrolled power sourcing is allowed.
6. WHEN completing G1 hardware verification, THE SYSTEM SHALL demonstrate at least one owner-provided NEC remote: three successful independent learn attempts, persistent save/reboot/load, ten local replays observed by the owner/test receiver, and cancellation/failure recovery. If no compatible test remote is available, the gate remains BLOCKED.
7. THE SYSTEM SHALL reject blind protocol/address sweeps, arbitrary remote pulse trains, access-control use and unbounded repeat commands; no remote learning/deletion endpoint is exposed in G1.
8. *(Owner-approved amendment, 2026-12-21.)* THE SYSTEM MAY transmit built-in, fixed, offline-generated long-frame presets: a protocol id plus a fixed byte payload compiled into the image, held by a stored record as a reference only. Such a preset SHALL be sendable only from the device menu or by an authorized Muse `ir.send` of a stored record whose Muse permission the owner turned on (default off). THE SYSTEM SHALL NOT accept waveforms, bytes or timings from a remote party (learned long frames, which the device captures itself, are covered by 4.16 to 4.19) and SHALL NOT sweep protocols, addresses or payloads. A reference that the running image does not have SHALL be refused as `unsupported` before any lease or rail claim. A send SHALL still be reported as `sent`, never as appliance state. The feature gate SHALL default off and SHALL depend on the EXT_5V rail switch.
9. *(Owner-requested, 2026-12-23; task 21.)* WHERE the build enables `CONFIG_AMUSANT_IR_EXT_TX`, THE SYSTEM MAY drive one or more external IR emitter modules on the StickS3 Grove port, for the owner's own appliances. The gate SHALL default off and SHALL depend on the EXT_5V rail switch (`CONFIG_AMUSANT_IR_RAIL_ALLOWED`). The gate SHALL be enabled only in `config/sdkconfig.muse-amusant-v2-rail`, which already allows the rail, so only the `BetaRail` variant has it. No new variant is added, and `AGENTS.md` invariant 4 (only `BetaRail` sets the rail) and invariant 11 (one variant contract in `config/v2/sources.json`) are unchanged. The gate's symbol rules and tests are added in the firmware PR, together with the Kconfig entry. The output SHALL be one Grove signal GPIO chosen at build time (GPIO9 or GPIO10). THE SYSTEM SHALL NOT offer a runtime pin selection or a generic pin write. A build with the gate off SHALL link no code for it and SHALL leave both Grove signal pins untouched.
10. WHEN a send is admitted (a built-in preset, a NEC record, a built-in long frame, or an authorized Muse `ir.send` of a stored record), THE SYSTEM SHALL drive the same waveform on the built-in LED and on the external pin together. There SHALL be no per-record routing. The external pin SHALL carry nothing that the built-in LED does not carry, so 4.7 and 4.8 apply unchanged: no remote-supplied waveform, no sweep.
11. THE SYSTEM SHALL hold the external pin low (or in a state that keeps the emitter off) outside a send, SHALL connect it to the carrier only while EXT_5V is claimed and the transmit channel is open, and SHALL disconnect it and drive it low on every path (success, error, timeout, cancel, preemption). The existing lease, rate-limit and rail rules (ADR-6, 3.2, 4.5) SHALL apply unchanged, with no new rail logic: the modules are powered from the Grove 5 V pin, which is the EXT_5V rail, so they have power only while a send holds the rail. Only passive load modules may be attached to the Grove port while the gate is on; no external 5 V source or battery-backed device. A missing or unplugged module SHALL NOT change what the firmware does or reports (`sent` still means the RMT operation succeeded, 4.4).
12. THE SYSTEM SHALL NOT configure the external emitter pin (4.9) as an input or an RMT RX source, and the task 21 code SHALL NOT receive on any Grove pin. Receive on a Grove pin exists only through the separate gate of 4.14 (task 23), on GPIO10. The built-in receiver stays available and is the fallback for learning (task 20).
13. WHEN completing the hardware check of the external emitters, THE SYSTEM SHALL record the result of each part (a) to (d) as PASS, FAIL, NOT RUN or NOT MET, and SHALL NOT report the requirement as met unless all four pass. The owner has no logic analyzer and no oscilloscope, so the instruments are the PMIC reads of the device, the external receiver of task 23 (4.14) and an owner multimeter.
    - (a) Actuation. With the built-in LED covered, each external emitter alone, fixed in front of its appliance (the TV, the air conditioner) with the StickS3 not aimed at them, actuates that appliance, from the device menu and from an authorized Muse `ir.send`.
    - (b) Waveform equivalence. With the external receiver, capture the output of each emitter on its own (the built-in LED with the external emitters covered, and each external emitter with the other emitters covered) for a NEC frame and for the built-in AC344 long frame, and compare the decoded frame and the timings with the frame that was sent. NEC: the decoded address and command equal the sent record. AC344: all 43 bytes equal, LSB first. Timings: each mark and space within the larger of 20 % and 150 us of its nominal value (NEC header 9000/4500, bit mark 560, space 560 or 1690; AC344 header 3300/1700, bit mark 400, space 500 or 1250), and the gap after an AC344 frame about 100 ms (80 to 120 ms) where the capture shows it. The tolerances are fixed in the run record before the run and are not widened afterwards to pass. The capture is of the demodulated envelope: it does not measure the carrier frequency or duty, which stay unmeasured. A pass of (b) also closes the open observation "A/C waveform NOT MEASURED" (`docs/v2/gate-g1.md` section 6, `docs/v2/ir-tx-presets.md` 10.2) for the device-side encoder.
    - (c) If (b) cannot run (no external receiver, task 23 not done, no usable capture), the requirement stays NOT MET and is recorded as such. A pass of (a) and (d) does not replace (b).
    - (d) Rail load. During every send of the session, the firmware samples `vout5_mv` (the 5VOUT ADC of the PMIC, `amusant_board_pmic_snap_t`; read only, under the board lock, ADR-6) repeatedly from the moment the rail is on until just before it is released, at most 20 ms apart, and keeps the minimum and the number of samples. In a session of at least 10 sends, from the menu and from Muse, that includes at least 3 AC344 long frames: the minimum is at least 4.6 V on every send, the reset cause shows no `reset:brownout`, and the reported sample count is greater than 0 on every send (a send with no sample is a failed measurement, not a pass). The 4.6 V threshold is 0.28 V below the vendor's own loaded figure for the Grove port (4.88 V at 0.38 A) and well above the 3.3 V lower end of the modules' supply range; it flags a load beyond the vendor's loaded point and is not a module limit. If the sampling cannot run during a send (the reads change the waveform seen in (b), or the lock cannot be taken), the owner measures the Grove 5 V pin against ground with a multimeter in min-hold mode over the same session, with the meter's response time recorded, and the same 4.6 V limit applies; with neither measurement, (d) is NOT MET. Module count and the measured drop or current are recorded.
    Until then the feature is NOT RUN, not PASS. The existing `vout5_mv` readings are taken only around an RX learn, not during a send; the sampler is part of task 21 (`design.md`, sections 8.5 and 8.10).
14. *(Owner-requested, 2026-12-23; task 23.)* WHERE the build enables `CONFIG_AMUSANT_IR_EXT_RX`, THE SYSTEM MAY receive IR on one external receiver module (a 38 kHz demodulating module, 3.3 V supply) wired to the Grove white pin, GPIO10, with its signal line only. The module SHALL be powered from the Hat2 `3V3_L2` pin, never from the Grove 5 V pin while its signal line is on a GPIO (its output idles at its own supply voltage, and 5 V would exceed the GPIO limit). The gate SHALL default off and SHALL be enabled only in `config/sdkconfig.muse-amusant-v2-rail` (`BetaRail` only, no new variant; `AGENTS.md` invariants 4 and 11 unchanged). GPIO10 SHALL be an input of an RMT RX channel only (no pull or the internal pull-up, as the bench shows) and SHALL never be configured as an output. When the gate of 4.9 is also on, the emitter SHALL use GPIO9 and the build SHALL fail if the two pins are equal. A build with the gate off SHALL link no code for it and SHALL leave GPIO10 untouched.
15. WHEN the owner starts a learn from the external receiver (local button or wired bench), THE SYSTEM SHALL apply 4.1, 4.2, 4.3 and 4.7 unchanged (bounded session, preview, validation, local save, no sweep, no remote waveform), decode standard NEC from the demodulated signal, and clean up on every path. The external receiver needs no EXT_5V claim if `3V3_L2` is powered by the board (design section 10.5 states what is and is not verified), so the learn SHALL make no rail claim. The speaker-amplifier exclusion of 4.5 stays in force for the external receiver until a bench run shows it is not needed. The user guidance for learning with either receiver SHALL say to keep the emitter (the remote) and the receiver at least 30 cm apart and aligned (vendor guidance, design section 10.7). The hardware acceptance is the five learn conditions of 4.6 and of task 20, through the external receiver, with the number of presses per learn recorded. Until then the feature is NOT RUN, not PASS. The built-in receiver and interval decoding (task 20) stay the fallback.
16. *(Owner-approved amendment, 2026-12-23; task 24.)* WHERE the build enables the learned-long-frame gate (default off, `BetaRail` only, depends on the external receiver gate of 4.14), THE SYSTEM MAY learn a long frame (for example an air-conditioner state frame) from the owner's own remote. The capture SHALL come only from the device's own receiver during a local, owner-initiated learn (a device button or the wired bench). Muse and every other remote party SHALL NOT start a learn, upload a waveform, or supply bytes or timings. The device SHALL validate the capture before it keeps anything: the receiver is a 38 kHz demodulating module, so only protocols whose carrier is 38 kHz are accepted (the protocol table holds the carrier); every mark and space within the plausible range of the protocol; a maximum duration (1 s capture window, about 540 ms for the AC344 frame); a maximum number of mark and space pairs (400, the AC344 frame has 346); and the protocol's own length and checksum where it has one. The first step SHALL store protocol-decoded bytes for known protocols (AC344: 43 bytes). A bounded raw-timing record is NOT approved by this amendment and needs a separate owner decision.
17. THE SYSTEM SHALL store a learned long frame in the existing bounded store (`ir-store-ui.md`), with a cap per record (at most 64 payload bytes) and in total (at most 4 learned records of the 16), under the existing rules of 4.3 (local intent for save, overwrite and delete, integrity check, a full or invalid store corrupts nothing) and the existing reserve rule for NVS entries. The record is owner data: the owner wipe seam clears it, and `ir.list` shows no payload.
18. THE SYSTEM SHALL send a learned long frame only from the device menu or by an authorized Muse `ir.send` of the stored record, whose Muse permission defaults to off. The send goes through the same broker, leases, rate limit and rail rules as every send (4.4, 4.5, ADR-6), once and without repeat, is reported as `sent` and never as appliance state, and reaches the external emitters of 4.10 when those are enabled. A protocol that the running image cannot encode SHALL answer `unsupported` before any lease or rail claim. There SHALL be no sweep and no edit of the stored bytes by a remote party.
19. WHEN the store holds a learned long-frame record, firmware that has this change SHALL skip an unknown record kind per record (hidden, kept byte for byte on rewrite), as for 4.8 references. Released firmware from before PR #7 marks such a store damaged, so the owner SHALL delete the learned records before a rollback to it (`ir-tx-presets.md` section 6.6, procedure unchanged). Hardware acceptance (task 24): learn the Hitachi air-conditioner ON and OFF frames from the owner's own remote through the external receiver, store them, send them from the menu and from an authorized Muse `ir.send` (permission on), and the air conditioner actuates; the learned bytes are compared with the generator's bytes for the same settings (`scripts/v2/ir/hitachi_ac344.py`) and every difference is listed. Until then the feature is NOT RUN, not PASS.

### Requirement 5: Native tool launcher and local UX (G1–G3)

**User Story:** As the owner, I want a tiny, easy-to-navigate tool menu that does not interfere with Muse.

#### Acceptance Criteria

1. WHEN on the normal face, THE SYSTEM SHALL preserve front-button PTT and existing side-button menu behavior. The menu SHALL offer a single Tools entry when enabled, using the existing Muse menu/view mechanism.
2. WHEN a native tool is open, THE SYSTEM SHALL provide visible two-button controls, consistent Back/Exit, bounded scrolling and no touch-only requirement. The exact exit gesture SHALL be verified against upstream `muse_app_view` button ownership; it SHALL not accidentally trigger PTT or confirm pairing.
3. WHEN returning to the face, THE SYSTEM SHALL restore original input routing and avoid replaying consumed button edges. Pairing/consent prompts SHALL retain priority and require the same physical interaction as upstream.
4. WHEN Wi-Fi, BLE or Muse is disconnected, THE SYSTEM SHALL keep local IR, level, timer and other locally enabled tools usable without network requests. (Level and timer tools are cancelled or deferred as of 2026-12-23; the rule applies to the tools that exist.)
5. WHEN using a tool on the 135×240 non-touch display, THE SYSTEM SHALL fit controls and feedback without clipping, and SHALL display clear busy/timeout/offline/resource errors. G2 SHALL restore or provide equivalent Traditional Chinese and English caption support without blank glyph regression.
6. WHEN an active tool is preempted, THE SYSTEM SHALL clean up its resources and return to the appropriate upstream view, with no dangling LVGL objects or callback references.

### Requirement 6: Official Muse integration (G1 onward)

**User Story:** As the owner, I want Fluffy to use Jellii's real hardware abilities from Muse, without an extra relay or unsupported API.

#### Acceptance Criteria

1. WHEN the paired device connects and relevant features are enabled, THE SYSTEM SHALL advertise only supported typed commands through the upstream `link.register` mechanism and SHALL describe their contracts in `device.guide` (UTF-8 guide <=4096 bytes); it SHALL preserve the official StickS3 gadget identity and existing session authorization.
2. WHEN a valid authorized `ir.list` request arrives, THE SYSTEM SHALL return only bounded metadata for owner-approved saved signals. WHEN `ir.send` is requested, THE SYSTEM SHALL resolve the saved ID, require the local remote-control opt-in and per-record authorization, enforce resource/rate limits and dispatch through the same service as local UI.
3. IF remote control is disabled, a request is malformed, a device is busy, a record is missing, a request is expired/replayed, or a session changes before dispatch, THEN THE SYSTEM SHALL deny or safely cancel the operation and SHALL not produce a physical side effect; duplicate delivery within the supported deduplication window SHALL not send twice. Already-started physical effects cannot be undone and SHALL be reported accurately.
4. WHEN returning a command result, THE SYSTEM SHALL use the upstream Link result envelope and a clear success/failure description; an async handler SHALL send one result for its valid session generation, and SHALL not leak secrets, raw IR timings or private identifiers in logs.
5. WHEN completing the G1 end-to-end test, THE SYSTEM SHALL demonstrate an owner-issued request from the paired Muse App to list and send a saved IR command; no protocol impersonation, alternate identity, direct VM API or additional MCP/Relay service is needed. If Muse cannot discover or invoke the command, the local slice may be demonstrated but the Muse gate remains BLOCKED.
6. *(Deferred pending task 22; the timer part is cancelled with task 9.)* WHEN G2 adds motion or timer integration, THE SYSTEM SHALL expose bounded read/status operations and validated timer control only after the owner opts in; it SHALL not stream continuous sensor data to Muse or invent device-to-agent push APIs.
7. *(CANCELLED 2026-12-23, tasks 13 and 14.)* WHEN G3 adds rules, THE SYSTEM SHALL allow Muse to request only a bounded proposal or explicitly enabled named action/scene; autonomous changes to permissions, profile activation, physical controls or persistent rules SHALL require local confirmation and SHALL not be authorized merely by guide text.

### Requirement 7: Motion tools and gestures (G2)

**User Story:** As the owner, I want to use Jellii as a level, motion sensor and gesture controller.

> Status 2026-12-23: DEFERRED pending task 22 (tasks 8, 11, 12). The criteria below stay as written and are not planned work.

#### Acceptance Criteria

1. WHEN a motion tool starts, THE SYSTEM SHALL initialize the BMI270 on the existing I2C bus at its verified address, reuse the upstream adapter where feasible, and report calibrated screen-relative acceleration and angular velocity with documented units, axes and timestamps.
2. WHEN reading a stationary device, THE SYSTEM SHALL show a usable roll/pitch level and stale/unavailable indicators; six static orientations and a known level/reference SHALL be checked with documented error (target <=3 degrees for stationary roll/pitch after calibration). Absolute yaw/compass heading is not promised without a magnetometer.
3. WHEN enabled in a supported profile, THE SYSTEM SHALL identify shake, face-up/down and double-tap where supported, with debouncing, cooldown and repeat suppression. On a documented 10-trial test for each supported gesture, the target is >=9 detections and no unintended external action; report false positives separately.
4. WHEN all motion consumers close or a profile disables motion, THE SYSTEM SHALL enter the documented low-power state. Concurrent clients SHALL not independently stop another client's sensor.
5. IF the sensor fails its probe, bus operation, or calibration, THEN THE SYSTEM SHALL show `unavailable`/`uncalibrated`, preserve Muse and other tools, and avoid endless reinitialization.
6. WHEN the optional step-counter view is enabled, THE SYSTEM SHALL report sensor-derived steps, reset semantics and limitations; validate a manual count before describing accuracy. Motion-based wake from sleep is a separate feasibility test, not assumed to work.

### Requirement 8: Companion, hedgehog and timer (G2)

**User Story:** As the owner, I want Jellii to remain my recognizable companion while adding offline interaction and a useful timer.

> Status 2026-12-23: criteria 8.5 and 8.6 (companion patches, agent status) are done in task 10. Criteria 8.1 to 8.4 (pet reactions, local timer) belong to cancelled task 9 (and deferred task 8 for the gestures) and are not planned work; they stay as written.

#### Acceptance Criteria

1. WHEN disconnected or idle, THE SYSTEM SHALL allow local hedgehog reactions to enabled gestures without calling an LLM, while preserving the existing avatar's recognizable identity.
2. WHEN Muse is listening, thinking, working, speaking or displaying an error/confirmation, THE SYSTEM SHALL prioritize upstream interaction state over pet effects; it SHALL not claim a reply was spoken or a task finished if only a local animation ran.
3. WHEN an owner starts a local timer, THE SYSTEM SHALL support start/pause/resume/cancel, bounded duration (1–7200 seconds), remaining-time display, and a local visual alert at completion. Audio alerts SHALL respect current audio ownership and settings; a conflict SHALL fall back to visual feedback.
4. WHEN a timer runs without connectivity or through supported light-sleep transitions, THE SYSTEM SHALL derive time from a monotonic deadline and complete at most once; it SHALL document reboot/deep-sleep behavior and not silently replay expired alarms on boot.
5. WHEN restoring v1 features, THE SYSTEM SHALL evaluate Noto TC, hedgehog, lazy-BLE, ElevenLabs and playback lifecycle patches individually against the chosen upstream revision. Preserve PTT, pairing, Chinese/English captions, existing working reply behavior, and setup/security semantics; removal of a working capability requires explicit owner acceptance or a verified equivalent.
6. WHEN evaluating upstream agent status (#661), THE SYSTEM SHALL distinguish main-chat status, stale/disconnected data and local pet state; it SHALL document board support and subscription limits and SHALL not label inferred external-agent progress as actual.

### Requirement 9: Bounded local Actions, Rules and Profiles (G3)

**User Story:** As the owner, I want to combine hardware triggers with useful actions while preventing accidental or unauthorized execution.

> Status 2026-12-23: CANCELLED (owner; tasks 13, 14, 15). Rules and scenes are left to Muse. The criteria below stay as written for traceability and are not planned work.

#### Acceptance Criteria

1. WHEN a locally approved rule is active in the selected profile and its event occurs, THE SYSTEM SHALL evaluate a bounded typed trigger and action with no network dependency or arbitrary code execution; supported initial examples are face-down -> pause timer, shake -> pet reaction, and a deliberate button -> approved named IR action.
2. THE SYSTEM SHALL provide at least Companion, Home, Office and Developer profiles, with deterministic module and permission configuration; Sleep and Outdoor are optional presets. On boot, it SHALL default to a safe profile with remote physical actions disabled unless the owner deliberately enables the approved policy.
3. WHEN a rule is created/updated, THE SYSTEM SHALL validate trigger/action IDs, parameters, cooldown, enabled state, scope and schema version, require physical confirmation for persistent or physical side effects, and enforce maximum rule/scene/action counts.
4. IF a rule is invalid, stale, recursive, over quota, or conflicts with current mode, THEN THE SYSTEM SHALL fail closed; queues SHALL be bounded, rule-generated events SHALL not recursively trigger new rules in v2, and an emergency local disable SHALL be available.
5. WHEN configuration is saved/reloaded, THE SYSTEM SHALL preserve the last committed valid record, reject corrupt/unknown schema, apply no actions while restoring, and use bounded storage and write rates.
6. WHEN a named multi-action scene is run, THE SYSTEM SHALL require explicit owner approval of the stored sequence, execute sequentially within a bounded deadline, stop on failure and report partial completion without blind retries or claiming physical rollback.

### Requirement 10: Security, privacy and lifecycle (All stages)

**User Story:** As the owner, I want a device that is safe to use and safe to publish later without exposing credentials or private household data.

#### Acceptance Criteria

1. THE SYSTEM SHALL keep credentials, SDK tokens, BLE bonds, raw flash backups, personal remote names/codes and private serial captures out of Git, artifacts intended for sharing, and logs; it SHALL reuse the existing local token provisioning path and redact before sharing evidence.
2. WHEN a device is unpaired, owner-reset or reassigned, THE SYSTEM SHALL clear all Amusant owner-specific records and permissions using upstream owner-data lifecycle hooks; it SHALL fail closed if cleanup fails and SHALL not expose a previous owner's data.
3. WHEN a malformed command, corrupt storage record, oversized payload, task failure, low-memory state or resource conflict occurs, THE SYSTEM SHALL fail safely and retain the pairing, confirmation and emergency exit safeguards provided by upstream.
4. THE SYSTEM SHALL avoid unauthorized external writes, new permissions, dependency upgrades outside the pinned scope, unattended actuation, and public release; Kiro SHALL ask the owner before any physical flash/erase, push/PR, CI trigger, merge, repartition, publication or budget expansion.
5. WHEN a checkpoint is reviewed, THE SYSTEM SHALL provide source diff, exact build/test commands, redacted output, requirement traceability, known risks, rollback and PASS/FAIL/BLOCKED/NOT RUN statuses; independent review SHALL not be replaced by self-review.

### Requirement 11: Optional expansion feasibility (G4, opt-in only)

**User Story:** As the owner, I want to explore new capabilities without sacrificing a stable core.

#### Acceptance Criteria

1. *(DEFERRED, task 16.)* WHEN explicitly authorized to explore BLE HID, THE SYSTEM SHALL reuse upstream opt-in HID support where feasible, test with the owner's paired computer, permit only approved presentation/media keys in an explicit controller profile, and avoid arbitrary keyboard text, scripts, credential input or bypass of OS pairing. It SHALL report connection coexistence and heap deltas.
2. *(DEFERRED, task 17; see the Grove pin plan in `design.md`, section 8.)* WHEN an owner-selected Grove sensor is available and authorized, THE SYSTEM SHALL verify electrical requirements, address and pins, isolate power ownership, and report readings through upstream `sensors.read` where applicable; it SHALL not implement generic blind bus probing or unbounded GPIO control.
3. *(CANCELLED 2026-12-23, task 18.)* WHEN WASM feasibility is authorized, THE SYSTEM SHALL evaluate `MUSE_WASM_APPS` separately using pinned upstream, existing 8 MiB partitions and actual heap; it SHALL test one temporary benign app if supported, respecting upstream app admission/permissions and BLE-command incompatibility. It SHALL not promise persistent installs or change partition layout.
4. IF a stretch capability violates a resource/compatibility gate, THEN THE SYSTEM SHALL keep it disabled and report why; the core release SHALL not depend on it.

### Requirement 12: Device-initiated events to Muse (investigation, task 22)

**User Story:** As the owner, I want to know whether the device can tell Muse that something happened, so that I can decide whether the motion and timer tasks (8, 11, 12) are worth keeping.

This is a stub. It asks a question and does not describe a feature to build.

#### Acceptance Criteria

1. THE SYSTEM SHALL answer, from the pinned SDK and protocol documents only, whether a gadget can send an unsolicited event that Muse receives and can act on, or whether the gadget is only called through `commands_v2`. The answer SHALL cite files and lines and label each claim VERIFIED, INFERRED or UNVERIFIED.
2. THE SYSTEM SHALL give a recommendation for tasks 8, 11 and 12 (cancel, keep deferred, or rescope) and record the owner's decision.
3. THE SYSTEM SHALL do the investigation without firmware changes, hardware access or a new toolchain, and SHALL NOT invent a device-to-agent push API (6.6).

## Success definition

The first meaningful result is a reversible, measured G1 vertical slice: a real learned NEC command can be saved and replayed locally offline, then called from the owner's Muse App through the same service. The v2 beta adds measured motion tools (deferred pending task 22, 2026-12-23), the recognizable companion (done, task 10), local timer (cancelled 2026-12-23, owner) and bounded profile rules (cancelled 2026-12-23, owner). That last sentence is the original text, kept as history. No hardware-dependent acceptance can be marked passed using only a build or a mock. A failed or blocked feature is a valid experiment outcome, not permission to bypass a gate.
