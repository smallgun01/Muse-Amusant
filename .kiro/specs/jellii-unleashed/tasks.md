# Implementation Plan

Feature: **Jellii Unleashed** (Amusant v2). Read `requirements.md` and `design.md` before starting. Checkboxes show the state at 2026-12-23. **The v2 goal is Muse's home-appliance IR bridge and the v2 scope is frozen (owner, 2026-12-23).** Tasks 1-7, 10 and 22 are done (G1 PASS for transmit presets and Muse `ir.send`; RX learn is NOT CLOSED and is carried by follow-up task 20). Tasks 8, 9, 11, 12, 13, 14, 15 and 18 are CANCELLED. Tasks 16, 17 and 19 are OUT OF v2 SCOPE (candidates for a future v3). The v2 work that remains is tasks 20 (NEC learn by interval decoding), 23 (external IR receiver), 21 (external Grove IR emitters) and 24 (learned long frames stored on the device), all IR and all owner bench sessions; they are new or pending and not started. Cancelled and out-of-scope tasks keep their text and carry a status line, and are marked optional (`- [ ]*`) so that batch queueing skips them; see "Scope decision (owner, 2026-12-23)" and "Final scope decision (owner, 2026-12-23)" below. Requirement references are acceptance-criterion numbers from `requirements.md`.

**Execution policy:** Run tasks individually, in dependency order. Do not choose Run All across a gate. The gate tasks (3 and 7) require owner acceptance and independent review (gates 12 and 15 are cancelled and gate 19 is out of v2 scope, owner 2026-12-23); a missing device, toolchain, measurement or authorization is BLOCKED/NOT RUN, not PASS. An owner may explicitly authorize continuing *offline implementation only* after an unavailable physical test; this is not hardware acceptance or permission to execute a later physical/external action. Tasks 16, 17 and 19 are out of v2 scope and are not executed (owner, 2026-12-23: v2 scope frozen; task 18 is cancelled). Within an approved scope, implement and test autonomously; do not ask about routine reversible coding choices.

**No external actions:** Local source edits, local branch/worktree preparation, read-only upstream inspection, and local builds/tests within the approved phase are permitted. Never push, open PRs, trigger/re-run Actions, merge, publish, request new access, change partition geometry, erase or flash hardware without the owner's explicit approval of that operation. Never spend credits merely to exhaust a balance; report actual usage if Kiro exposes it and stop before any limit/extra paid usage. Do not claim any unobserved usage or estimate as fact. Never copy SDK tokens, private backups or serial secrets into reports or chats.

**Lean execution policy (owner-approved 2026-12-14).** Goal: about 10x faster without weakening any safeguard. Where this section and the policy above differ, this section applies; everything above that it does not mention still holds.
- *Hard invariants (unchanged):* no push, PR, CI, merge or publish; no device write, flash or erase without the owner's explicit approval of that operation (the owner runs flash commands); a fresh backup before any flash; v1 files unchanged; feature gates default off and off-builds link no feature code; ADR-6 PMIC lock; EXT_5V rail default off; host tests and post-build checks pass before every commit; no secrets in the repo (automated scan before every commit).
- *Docs:* one evidence file per gate (`docs/v2/gate-gN.md`), plus one design doc per feature. No per-phase docs. Evidence labels (VERIFIED, INFERRED, UNRESOLVED, NOT RUN) only for hardware and measurement claims. Task notes about one page at most.
- *Review:* independent review only at gates, scoped to the diff since the previous gate.
- *Firmware builds:* at most one build per pair of non-gate tasks (task 5 has no build; task 6 builds the IR-on + UI + Muse variant once); the full feature-off/on matrix only at gate tasks. Between builds, `scripts/v2/compile_check.py` may compile changed sources against the last build's flags. Host tests run in every task.
- *Hardware:* one prepared owner session per gate: a single flash script and a single capture/checklist script.
- *Flow:* non-gate tasks run back to back without stopping for the owner; stop only at gates, on a failure, or when an owner approval is required.
- *Secret scan:* one script, `python scripts/v2/scan_secrets.py`, run once on the staged files before each commit (private values come from the git-ignored `.cache/v2/private-identifiers.txt`).

**Scope decision (owner, 2026-12-15).** This release = G1 (IR: tasks 4–6) + task 10 (rebase the necessary v1 companion patches: hedgehog avatar, Noto TC font, PTT/reply path, lifecycle; evaluate #661 status support) + ONE combined acceptance gate. That gate replaces the separate G1 gate (task 7) and G2 gate (task 12) for this release: one owner-attended hardware session covering IR and v1 parity (evidence in `docs/v2/gate-g1.md`).
- *DEFERRED until after this release is used (kept, not deleted). HISTORY: superseded on 2026-12-23 (see the next decision): tasks 9, 13, 14, 15 and 18 are now CANCELLED, tasks 8, 11 and 12 waited for task 22 and were then cancelled, and tasks 16, 17 and 19 are out of v2 scope (see "Final scope decision" below).* Original list: tasks 8, 9, 11 (motion service, Motion Lab/timer, motion/timer Muse commands); tasks 13–15 (profiles, rules, scenes; G3); optional tasks 16–19.
- *Dependency change for this release:* task 10 depends on 6 (not 7).
- *Reduced scope, as delivered (2026-12-23):* the release covers G1 IR plus companion parity. Task 7 became the combined gate, recorded in `docs/v2/gate-g1.md`: IR transmit of built-in presets and Muse `ir.send` PASS on hardware (tested on image `BetaRail-tx2` (commit `7238894`); evidence grade: the appliance reaction is OWNER-REPORTED and the log counters (`sent` 10 to 17, `send_failed` 0, rail released, no reset) are VERIFIED, as defined in `docs/v2/gate-g1.md` section 0. The merged PR #7 head (`BetaRail-tx3`, `279d264`) has offline verification only (host tests and build) and no hardware run), v1 companion parity PASS with partial items, and RX learn DEGRADED (hardware) and NOT CLOSED. Interval-decode NEC learning is a follow-up (task 20). The owner approved built-in, fixed, offline-generated long-frame transmit presets (requirements 4.8; `docs/v2/ir-tx-presets.md`).
- *Repository state:* the G1 work is on `main`, merged through owner-opened pull requests. The agent never pushes or opens a PR.

**Scope decision (owner, 2026-12-23), after the G1 release.** Recorded in `requirements.md` ("Owner decisions and release scope"). It supersedes the "DEFERRED until after this release" bullet above where the two differ. Nothing is deleted: a cancelled task keeps its text and is marked `- [ ]*`, a deferred task keeps `- [ ]` and its text, and only its status line (and, where it named a cancelled task, its dependency line) changed.
- *CANCELLED:* task 9 (two buttons give too little to play with, and a phone timer is better), task 13 (rules are left to Muse), task 14 (scenes are left to Muse, which can already call `ir.send` several times in sequence), task 15 (its G3 basis is cancelled) and task 18 (no use case).
- *DEFERRED, decision pending (HISTORY, superseded by the final scope decision below):* tasks 8, 11 and 12 waited for the outcome of new investigation task 22; if the device could not push events to Muse they would likely be cancelled. Task 16 (BLE HID) was deferred, with findings in `design.md`. Task 17 (one Grove sensor) was deferred; the owner was still deciding. Task 19 was deferred and depends on 16 and 17.

**Final scope decision (owner, 2026-12-23).** Recorded in `requirements.md` ("Owner decisions and release scope"). It supersedes the decisions above where they differ. Nothing is deleted: the text of every task is kept.
- *New v2 goal:* **Muse's home-appliance IR bridge.** The StickS3 stays in one place and lets Muse control the owner's appliances over IR. The local UI is the setup, consent and fallback console: learning, Muse permission (default off), local confirmation, and menu send when offline. The Muse voice companion (task 10) stays. The owner's reasons, paraphrased: it is a personal hobby project; BLE or Wi-Fi control of smart devices is better done by the Muse phone app itself than by the ESP32; and the owner has few smart devices.
- *CANCELLED:* tasks 8, 11 and 12. Task 22 found no supported device-to-Muse event path in the pinned SDK (`6649734`) and the v2 configuration (the Muse server side is UNVERIFIED) (`docs/v2/muse-device-events.md`), and the StickS3 stays stationary under the new goal, so motion sensing has little use.
- *OUT OF v2 SCOPE:* tasks 16 (BLE HID), 17 (Grove sensor) and 19 (G4 report). The v2 scope is frozen here; the owner said that later ideas go into a v3. These three tasks are marked `- [ ]*` so that batch queueing skips them. The owner confirmed on 2026-12-23 that tasks 16, 17 and 19 are out of v2 scope and frozen ("stop here, open v3 after").
- *REMAINING v2 WORK:* tasks 20, 23, 21 and 24, in file order.
- *DONE:* task 22 (its done-when, the owner's decision for tasks 8, 11 and 12, is met).

## G0 — Foundation (start here)

- [x] 1. Audit repository, SDK candidate and reversible build workflow
  - Dependencies: none.
  - Read existing repo instructions, README(s), `docs/upstream-differences.md`, build scripts, overlays, five patches, tests and CI config; inspect actual `git status`, branch and HEAD. Preserve dirty work; if branch or worktree changes could disturb it, stop for the owner.
  - Verify v1 pin `55cbf4822976592002ee05579fca5eb1f79c676b` and candidate `6649734181e019e242607db6569e344e70c6f59a`; inspect the exact SDK seams listed in design, ESP-IDF version, dependency manifests/locks, partition CSV, SDK token/signing/owner-state behavior, RMT and vendor docs. Do not silently move to latest main or install a different toolchain.
  - Record evidence and candidate risk register in `docs/v2/foundation-audit.md`, including hardware and baseline assumptions, potential circular component dependencies, ID migration, native view and BMI270 gates. Record rollback plan, backup location only locally (no raw backup in repo), actual device availability, and local tools available.
  - Prepare an isolated local experimental branch/worktree (suggest `feat/jellii-unleashed`); stable v1 and remote refs unchanged. If actual workspace cannot be safely isolated, report BLOCKED; no destructive checkout.
  - Deliverable: audited input manifest, architecture decision records and explicit unresolved items. No firmware edits beyond agreed preparation.
  - _Requirements: 1.1, 1.2, 1.5, 1.6, 2.3, 3.1, 8.5, 10.1, 10.4_

- [x] 2. Implement deterministic v2 preparation, feature flags and diagnostic baseline
  - Dependencies: 1.
  - Choose one canonical overlay/patch strategy and preserve v1 entry point. Pin all sources, apply seam patches with checks, use a dedicated ignored build directory and reproducible configuration. Add minimal native feature gates default off; ensure no WAMR/HID/external drivers linked in core by accident.
  - Build unmodified candidate and feature-off v2 locally (ESP-IDF 6.0.3 or owner-reviewed exact compatible environment); capture signed binary/slot, component sizes and config hash. Compare to historical logs only as labeled context. Reuse local build cache without stale sdkconfig reuse; never trigger CI. If compiler unavailable, provide exact commands and mark builds NOT RUN.
  - Implement a bounded diagnostic snapshot (heap capabilities/free/largest/minimum, app size, flags, leases, reset cause, Link status). Prefer existing `device.health`/serial facilities for shared values; do not change its environmental-sensor contract. Add wired-only developer diagnostics, sanitization, no raw secrets; no new permanent background sampling task.
  - Unit test formatting/limits and feature-off registration. Document actual serialized register size and baseline sample method; compile only once per changed config where practical.
  - Deliverable: deterministic local build entry, source manifest, build and diagnostics evidence, unit test results; v1 unchanged.
  - _Requirements: 1.2, 1.3, 1.4, 2.1, 2.2, 2.3, 2.7, 3.5, 10.1, 10.4_

- [x] 3. Checkpoint G0 — foundation and resource review
  - Dependencies: 1, 2.
  - Produce `docs/v2/gate-g0.md` with diff, exact commands/config, signed bin and actual partition budget, toolchain, baseline evidence, proposed patch disposition and candidate risks; document rollback prerequisites and status (including whether restore tested).
  - If owner authorizes read-only serial baseline, collect current v1 boot/idle/Link/PTT metrics with no writes. If owner separately approves a specific candidate flash after backup/restore preparation, collect candidate baseline and verify boot, Link registration, pairing/reconnect, PTT; document any expected re-pair migration. Do not flash automatically.
  - Record power method, missing hardware/measurement, known server-side voice limits, and observed rather than assumed capability/allocator checks. Obtain independent review and owner approval for G1. If hardware evidence is missing, explicitly distinguish G0 local-code authorization from physical acceptance.
  - Deliverable: PASS/FAIL/BLOCKED/NOT RUN matrix; measured baseline where available; explicit owner decision before next phase.
  - _Requirements: 1.1–1.6, 2.1–2.7, 10.4, 10.5_

## G1 — IR vertical slice (first end-to-end milestone)

- [x] 4. Implement common broker, board resource leases and IR NEC service
  - Dependencies: 3 (owner authorization for G1, with any limitations recorded).
  - Add only the typed broker/policy/lease pieces used by IR now, extensible for motion/timer later. Reuse board-owned PMIC/I2C, create narrow rail/audio coordination seam. Verify actual board GPIO46 TX / GPIO42 RX, RMT channel use, EXT_5V topology, amp-off RX requirement and upstream audio ownership. Default rail off; require safe bench topology; no blind hardware access.
  - Implement nonblocking NEC learn/cancel/validate/transmit state machine, finite deadlines/queue, lazy RMT acquisition and cleanup on every failure. Separate driver result from appliance state, reject repeat-only/malformed/non-NEC input, bound signal/repeat parameters. No blind address sweep.
  - Add synthetic NEC host fixtures, malformed/property cases, fake PMIC/RMT/allocations, failure injection at every lease acquisition, contention tests, cancellation and cleanup. Validate bounded memory/queue behavior and no physical call when denied. Host tests must not exercise real appliances.
  - Build locally with IR off/on, measure signed app and component deltas, check registration still fits, record RAM/power risks before physical tests.
  - Deliverable: IR service and board integration, host tests, documented ownership/state machine, local build/size report.
  - _Requirements: 2.3–2.5, 3.1–3.5, 4.1, 4.2, 4.4, 4.5, 4.7, 10.3_

- [x] 5. Implement persistent learned-signal store and native Tools / IR UI
  - Dependencies: 4.
  - Inspect NVS capacity and overhead without exposing owner data. Implement versioned bounded signal store, stable IDs, local confirmation for save/overwrite/delete, checksum and committed generation/recovery, per-record remote permission default off. Register owner-data wipe seam; refuse access after failed wipe. No new filesystem or partition.
  - Add a single Tools entry to upstream two-button menu; evaluate native-only `MUSE_APP_VIEW` selection without WAMR or unrelated Run apps setting. Reuse upstream LVGL/input ownership; no extra display engine. Build IR learn/preview/save/list/send/cancel screens and explicit local exit; provide safe wired bench diagnostics, not a remote bypass.
  - Add host tests for corrupt/full storage, interrupted commit simulation, unpair/reset wipe, UI button routing, stale events, preemption, feature disabled and offline operation. Use simulator for layout if available; do not claim physical acceptance from it.
  - Build locally, measure NVS bounds/Flash changes, verify pairing prompt priority and original home PTT logic by static/host tests.
  - Deliverable: offline native IR experience, bounded storage, tests and build evidence. No device flashing in this task.
  - _Requirements: 1.3, 2.4, 3.1–3.3, 4.1–4.5, 4.7, 5.1–5.6, 10.1–10.3_

- [x] 6. Connect authorized Muse IR commands to the same service
  - Dependencies: 4, 5.
  - Add feature-gated `ir.list` and `ir.send(id)` to real upstream `build_register_json()` and `on_ws_command()` seams. Preserve official board identity, pairing proof and registration security. Use compact schema/guide, validate all input, bounded authorized metadata and no remote learn/delete/raw timings.
  - Add local explicit remote opt-in and per-record allow-list, default disabled on boot, session generation/expiry checks, bounded deduplication and rate limit. Remote request and local UI must call same broker/driver; stale queued work must not execute. Never hold Noise task waiting on hardware; one async completion per valid request.
  - Host tests: registered names match dispatch, disabled features absent, malformed JSON/oversize, permission off, unknown ID, busy, duplicate, stale/disconnect, queue full, cleanup; check TX counter stays zero for rejected requests. Verify actual serialized registration <=8192 bytes (target <=7168) and UTF-8 guide <=4096 bytes.
  - Deliverable: official SDK command adapter, updated guide and test evidence. No extra relay, no Muse App invocation until authorized.
  - _Requirements: 2.7, 3.1, 3.3–3.5, 4.4, 4.7, 6.1–6.4, 10.1–10.3_

- [x] 7. Checkpoint G1 — real offline IR and Muse end-to-end validation
  - Status: DONE as the combined gate for this release, with a recorded limitation. Evidence and verdict: `docs/v2/gate-g1.md` (independent review: `docs/v2/gate-g1-review.md`). PASS: IR transmit and Muse `ir.send` of built-in presets (image `BetaRail-tx2`, `7238894`: appliance reaction OWNER-REPORTED, log counters VERIFIED; merged head `BetaRail-tx3`, `279d264`, offline verification only), v1 companion parity (with partial and not-run items listed there). NOT CLOSED: RX learn (hardware receive path degraded), carried by task 20. NOT MEASURED: A/C waveform. UNRESOLVED: brownout observation.
  - Dependencies: 4, 5, 6.
  - Run all G1 host tests/local build and compare feature-off/on signed app size, registration/guide sizes, RAM/PSRAM evidence. Confirm unchanged partition table and owner lifecycle behavior. Produce flash manifest, restore plan, secure-token handling and independent pre-flash review; ask owner for exact flash authorization.
  - With owner-approved firmware and safe bare StickS3 bench, verify boot, pairing/Link, actual rail/amp behavior, NEC remote learning (3 independent captures), cancellation/timeout, save/reboot/load and 10 observed local replays. Demonstrate same operation offline, reconnect, then owner-issued `ir.list` / `ir.send` from Muse App. Verify disabled permissions, invalid ID, busy/timeout and disconnect do not actuate. Never claim TV state from TX alone. Confirm PTT and other enabled existing capabilities; if baseline features have not yet been restored, label G1 as experimental, not a replacement v1 release.
  - Capture boot/idle/record/playback/IR active/cleanup heap snapshots, 30 tool enter/exit cycles, 10 reconnect/PTT cycles where feasible, power comparison if equipment available. No destructive flash/power interruption tests without separate consent. Record real test limitations.
  - Publish only local redacted gate evidence (`docs/v2/gate-g1.md`), unresolved blockers, independent reviewer findings and owner decision. No remote publishing. G2 requires owner acceptance or explicit offline-only exception.
  - Deliverable: first vertical slice demo and reproducible evidence matrix, or clearly isolated blocked local/remote results.
  - _Requirements: 1.4–1.6, 2.1–2.7, 3.1–3.5, 4.1–4.7, 5.1–5.6, 6.1–6.5, 10.1–10.5_

## Follow-up after the G1 release
- [ ] 20. Follow-up: on-device NEC learn by interval decoding
  - Status: PENDING, in progress on a separate branch; not part of the merged G1 work. Separate PR.
  - Dependencies: 4, 5, 7 (IR service, store and UI, combined gate). No cancelled or out-of-scope task (8, 9, 11-19) is a prerequisite.
  - Context: the on-board receiver path delivers short end-of-mark pulses on the tested unit, so the standard NEC learn fails (`docs/v2/gate-g1.md` section 4.6, `docs/v2/ir-service.md` section 13). Pulse-distance codes can be recovered from the intervals between pulses (`docs/v2/ir-tx-presets.md` section 3). Decode NEC from pulse intervals on the device, combine several presses, keep the existing preview, local save confirmation, bounds and cleanup. No blind sweep, no remote-supplied waveform.
  - Hypothesis to test (UNVERIFIED, owner 2026-12-23): the vendor page tells users to keep the transmitter (the remote) and the receiver at least 30 cm apart, and says that a shorter distance can give abnormal reception (`design.md` section 10.7). The owner's built-in learn tests were at about 8 to 10 cm and touching, so the distance may explain some of the failures. It cannot explain all of them: the rx1 run in `docs/v2/ir-service.md` section 13 included 30 cm and still failed. Test learning at 30 cm or more and at about 10 cm and record the result for each distance. The learn screen prompt on the task 20 branch (not in this tree) says "~10cm" and may have to change to about 30 cm after the owner's test; nothing on that branch is edited by this spec change.
  - Done when, on hardware and recorded in `docs/v2/gate-g1.md` or a successor record (requirement 4.6, with 4.1-4.4, 4.7 and 4.8):
    - on-device learn success: three independent learn attempts of an owner-provided NEC remote, save/reboot/load and ten observed replays of a learned NEC record;
    - on-device cancel: the learn ends, leases and EXT_5V are released (`rail_claims` 0, `leases` empty) and the amplifier and audio state are restored;
    - on-device timeout and failure recovery: a timeout, noise or a bad frame gives a clear UI result, nothing is saved, and the next learn works;
    - non-NEC input is reported as unsupported, with no save and no replay (requirement 4.2);
    - feature gates stay default off (requirement 4.8 and `AGENTS.md` invariants 4 and 5).
    Until all five are shown, learn stays NOT CLOSED.
  - _Requirements: 4.1-4.4, 4.6, 4.7, 4.8_
- [ ] 23. Follow-up: external IR receiver on Hat2 3V3 and Grove G10
  - Status: **merged via PR #13 (`8eeb495`)**; **core bench verified (2026-12-26, [`ir-ext-rx.md`](../../../docs/v2/ir-ext-rx.md))**; checkbox stays open for remaining NOT RUN items. **Image attribution:** bench runs were collected on `BetaRail-extio3` (`02b387a`, `muse-gadget.bin` SHA-256 `8e8f797feaad3f13ae8423d6b11e23cfc5fb27795dce7aa47c36cb9a1c71d3b9`), which also carries task 21 `EXT_TX`; the standalone RX-only split in PR #13 (`b1072f3`) had offline host/Python verification only (no separate RX-only build). Idle 10 s (`g10_open=1 g10_close=1 toggles=0 rail_held=0`), 1-press NEC learn at 30 cm / 50 cm / 100 cm, cancel, and Hitachi AC344 long-frame rejection (`unsupported`) passed. Capture-only raw dump on G10 (`>amusant.ir dump ext <5..60>`, `AMUSANT_IR_EXT_DUMP`) produced the Task 24 go/no-go record (`GO`). Task 21 external emitters and `sendcap` were merged in PR #12 (`e308569`, `BetaRail-extio4` `5c75db0`). Still NOT RUN: multimeter readings (steps 1, 2, 13; wired by housing silkscreen, owner-accepted risk), ~10 cm contrast, learn with speaker amp active (`busy`), full 10x replay checklist, non-rail gate-off check.
  - Dependencies: 4, 5, 7 (IR service, store, UI and the combined gate). Not task 20: the built-in receiver with interval decoding stays the fallback.
  - Goal: learn NEC remotes with a clean demodulated signal (standard decode in one or two presses, a target and not a result), and give the owner the instrument for the waveform check of task 21.
  - Hardware: one CIRCUS Pi IR receiver module (icshop SKU 368112100006; IRM-3638N3, 38 kHz, 3.3-5 V; silkscreen S1, V, G; the board also shows R1 to R3, C1, C2 and an indicator LED D1 with R1, values unreadable from the photo). Wiring: V to the StickS3 Hat2 pin 13, `3V3_L2`; G to GND; S1 to the Grove yellow pin (owner-verified Seeed cable; always trace by `PORT.A` pinout), G10. The module's S1 is pulled up to its own V, so a 3.3 V supply keeps the signal at or below 3.3 V and is safe for the ESP32-S3 GPIO. Never power it from the Grove 5 V pin while S1 is on a GPIO (a Schottky diode with a GPIO pull-up is the documented alternative, `design.md` section 10.3). Pin 13 sits between BAT (pin 11) and 5V_IN (pin 15): measure 3.3 V between pin 13 and GND with the multimeter before connecting. Pin map source: the M5Stack StickS3 page; schematic findings, with UNVERIFIED items (the current limit of `3V3_L2`, which end of the header is pin 1): `design.md` section 10.5.
  - Scope: a build-time gate `CONFIG_AMUSANT_IR_EXT_RX` (default n, enabled only in `config/sdkconfig.muse-amusant-v2-rail`, so `BetaRail` only; no new variant, and `AGENTS.md` invariants 4 and 11 are unchanged); GPIO10 is an RMT RX input only, never an output; standard NEC decode; no EXT_5V claim for the external receiver (ADR-6 is involved only through the amplifier exclusion, which is kept until a bench run shows it is not needed, and through the send half of the capture run of task 21); local, owner-initiated learn only; no remote learn. Pin plan shared with task 21: this gate owns G10 only and never touches G9, the emitter gate owns G9 only, and a build-time assertion checks that the two fixed pins differ (`design.md` section 8.11). Task 17 (Grove sensor) conflicts with this plan.
  - User guidance (both receivers): keep the remote and the receiver at least 30 cm apart and aligned (vendor guidance, `design.md` section 10.7).
  - Done when (requirements 4.14 and 4.15; hardware items recorded in `docs/v2/gate-g1.md` or a successor record):
    - gate and pin: the gate is default n and `BetaRail` only; a build with it off links no code for it and leaves GPIO10 untouched; GPIO10 is only ever an input and the gate never touches GPIO9; the two fixed pins differ by a build-time assertion; the pin states of the four gate combinations (`design.md` section 8.11) have one host test and one config-rule test each; `v2_tools.py check_config` rejects the gate outside the rail overlay;
    - no rail and no remote: a host test shows that an external-receiver learn makes no EXT_5V claim or lease and that no remote request can start it;
    - wiring check recorded: the multimeter reading of pin 13 against GND, the Hat2 pin-1 end, and the measured `3V3_L2` with the firmware running (this settles the "on while active" inference of design section 10.5);
    - on hardware, through the external receiver, the five learn conditions of task 20 (three independent learns of an owner-provided NEC remote with the presses per learn recorded, save/reboot/load and ten replays; cancel with cleanup; timeout and failure recovery; non-NEC reported as unsupported; gates default off);
    - distance: a learn at about 10 cm and at 30 cm or more, result recorded for each;
    - amplifier: one learn with the amplifier on, result recorded (the exclusion may be relaxed only with this evidence);
    - power: the idle current with and without the module, or NOT RUN if no meter is available (requirement 2.6).
  - _Requirements: 4.3, 4.5, 4.7, 4.14, 4.15_

- [ ] 21. Follow-up: external IR emitters on the Grove port
  - Status: **merged via PR #12 (`e308569`)**; **bench updated (2026-12-27, `BetaRail-extio4` `5c75db0`, [`ir-ext-tx.md`](../../../docs/v2/ir-ext-tx.md))**; checkbox stays open (`4.13(b)` **PASS**, `4.13(a)` IN PROGRESS, `4.13(c)` N/A, `4.13(d)` NOT MET — **owner waiver 2026-12-27** for PR #12 merge, follow-up multimeter min-hold still tracked). R1-1 cold-boot `sendcap ir7` auto-load verified on hardware. Full 6-cell `4.13(b)` matrix passed **24/24** (built-in LED, Emitter A, Emitter B × NEC `ir7` 34/34 & AC344 `ir5` 346/346, 3 sampled + 1 `nosample` each, `fails=0`, `worst` within `-106..+101 us`). 1-emitter TV range ~5-6 m; 2 emitters controlled TV & A/C (Menu TV/A/C OK, Muse `ir.send` TV OK). Still open: Muse `ir.send` AC344, per-emitter isolation (`4.13(a)`), and multimeter min-hold for `4.13(d)` (PMIC `0x26` ADC too slow to exclude transient droop on every send).
  - Dependencies: 4, 5, 7 (IR service, store, UI and the combined gate), 23 (the external receiver, the only instrument for the waveform check of requirement 4.13(b); the owner has no logic analyzer or oscilloscope). Not task 20: learning keeps using the built-in receiver.
  - Problem (OWNER-REPORTED, not measured here): the built-in emitter reaches about 5 m and has to be aimed, so the owner must point the StickS3 at the TV or the air conditioner.
  - Goal: the StickS3 stays in one place, and fixed external emitters sit in front of each appliance's IR window, at first two (the TV and the air conditioner). The owner plans two CIRCUS Pi IR transmitter modules (icshop SKU 368112100007; 3.3-5 V, 3 mm LED, 36 degrees), wired to the Grove port with a Grove-to-Dupont cable and Dupont extensions. Wiring, signal path, pin and power facts, and the unverified items are in `design.md`, section 8.
  - Scope: a build-time gate `CONFIG_AMUSANT_IR_EXT_TX` (default n, depends on `AMUSANT_IR_RAIL_ALLOWED`, enabled only in `config/sdkconfig.muse-amusant-v2-rail`, so `BetaRail` only; no new variant, and `AGENTS.md` invariants 4 and 11 are unchanged); GPIO9 only, a fixed pin with no build-time or runtime choice (GPIO10 belongs to the gate of task 23 and this gate never touches it, `design.md` section 8.11), used as an output only; every send goes out on the built-in LED and the external pin together; no per-record routing, no runtime pin selection, no generic pin write, no RX on the emitter pin. Learning stays on the built-in receiver (task 20), or uses the external receiver of task 23 on GPIO10. The 3.3 V-safe external receiver is task 23. The M5Stack Unit IR (U002) is rejected for RX (design section 8.8).
  - Done when (requirements 4.9-4.13; hardware items recorded in `docs/v2/gate-g1.md` or a successor record):
    - gate and pin: `CONFIG_AMUSANT_IR_EXT_TX` is default n and depends on the rail switch; a build with it off links no code for it and leaves GPIO9 untouched; `v2_tools.py check_config` rejects the gate without the rail in every variant; the gate owns GPIO9 only, a fixed pin, and never touches GPIO10; the pin states of the four combinations of this gate and the task 23 gate (`design.md` section 8.11, including boot and every error path) have one host test and one config-rule test each (requirements 4.9, 4.14);
    - send behavior: a send of a preset, a NEC record, a long frame and an authorized Muse `ir.send` drives the built-in LED and the external pin from one transmission, the same encoded sequence with no per-record routing (same-send synchrony is not tested and is recorded UNVERIFIED, requirements 4.10 and 4.13), shown by host tests of every send path (requirement 4.10);
    - safe states: the pin is low from boot and outside a send (also during a built-in-receiver learn, which powers the modules) and is connected to the carrier only while EXT_5V is claimed and the TX channel is open; it is disconnected and driven low on success, error, timeout, cancel and preemption; the existing lease, rate and rail rules (ADR-6) are unchanged and no rail logic is added (requirement 4.11);
    - no receive on the emitter pin: the code never configures the emitter pin as an input or an RMT RX source (requirement 4.12; receive on GPIO10 belongs to task 23's own gate);
    - send-time sampler (host tests with a fake PMIC port, fake clock and a fake second holder of the board lock, `design.md` sections 8.5 and 8.9): every send path takes timestamped samples; the reported maximum gap covers rail-on to the first sample, consecutive samples and the last sample to rail-off, and is at most 20 ms with the 10 ms schedule and a lock wait of up to 5 ms; a lock held for 15 ms makes the maximum gap exceed 20 ms and the send a failed measurement; the minimum and the count are reported; a failed read adds no sample and does not change `sent`; the sampler stops before the rail release;
    - hardware acceptance (requirement 4.13). The owner has no logic analyzer and no oscilloscope. Each part is recorded as PASS, FAIL, NOT RUN or NOT MET, and the task is not done unless all four pass:
      - (a) actuation: with the built-in LED covered, each external emitter alone, fixed in front of its appliance with the StickS3 not aimed at them, actuates it from the menu and from an authorized Muse `ir.send`;
      - (b) waveform equivalence, with the external receiver of task 23 at 30 cm or more (`design.md` section 8.10): the output of each emitter on its own (the built-in LED, then each external emitter, the others covered) is captured for a NEC frame and the AC344 frame and compared with the frame that was sent: NEC address and command equal; AC344 all 43 bytes equal, LSB first; marks and spaces within the larger of 20 % and 150 us of nominal (NEC 9000/4500, 560, 560/1690; AC344 3300/1700, 400, 500/1250), gap about 100 ms where visible; tolerances fixed before the run. The carrier frequency and duty stay unmeasured, and so does same-send synchrony of the paths (recorded UNVERIFIED; the scope of (b) is the envelope of each path, one path per send, `design.md` section 8.10). This closes the "A/C waveform NOT MEASURED" observation of `docs/v2/gate-g1.md` section 6 for the encoder;
      - (c) if (b) cannot run, the requirement stays NOT MET and is recorded as NOT MET. It does not silently pass on (a) and (d);
      - (d) rail load: `vout5_mv` sampled during every send with a timestamp per sample (design section 8.5); every send of a session of at least 10 sends with at least 3 AC344 long frames reports a sample count above 0, a maximum gap of at most 20 ms (rail-on to the first sample, between samples, last sample to rail-off) and a minimum of at least 4.6 V, and the reset cause shows no `reset:brownout`; a send with a gap over 20 ms is a failed measurement, NOT MET and never a silent pass; the fallback is an owner multimeter in min-hold mode on the Grove 5 V pin, and with neither measurement (d) is NOT MET; the module count and the measured drop or current are recorded.
  - _Requirements: 4.7, 4.8, 4.9-4.13 (the receiver for 4.13(b): 4.14, 4.15)_

- [x] 22. Investigation: can the device push events to Muse?
  - Status: DONE (owner decisions 2026-12-23: 8, 11 and 12 cancelled). The document is `docs/v2/muse-device-events.md`. Finding: no supported device-to-Muse event path in the pinned SDK (`6649734`) and the v2 configuration; the Muse server side is UNVERIFIED.
  - Dependencies: 6, 7 (the Muse command adapter and the combined gate record). No cancelled or out-of-scope task is a prerequisite.
  - Question: in the pinned SDK and protocol, can a gadget send an unsolicited event that Muse (the agent or the server) receives and can act on, for example "picked up" making Muse offer to turn the TV on? Or is the gadget only called through `commands_v2`, with Muse always the caller?
  - Pointers (starting points, not findings): `protocols/DEVICE.md` describes a `capabilities.devices[].events` field in `device.guide` (its text says that describing events does not read sensors or operate hardware); the talk key starts a conversation; `esp32/main/noise_control.cpp` (the Link and Noise control code, `build_register_json`, `noise_ctrl_send_command_result`, `noise_ctrl_req_open`); the other files under `protocols/`; `esp32/AGENTS.md` (Adding a command).
  - Method: read-only reading of `protocols/*.md`, the link and noise control code and `build_register_json`. Also check what a held or short talk key sends and whether a gadget can attach any text, state or event to it. No hardware, no flash, no new toolchain.
  - Deliverable: `docs/v2/muse-device-events.md` with the answer, file and line citations, a confidence statement, what stays UNVERIFIED (anything that needs the real Muse server), and a recommendation for tasks 8, 11 and 12 (cancel, keep deferred, or rescope). Requirement 6.6 stays in force: the investigation looks for an existing supported mechanism and does not invent a device-to-agent push API.
  - Done when the document exists with the answer and the recommendation, the claims are labeled VERIFIED (read in a cited file), INFERRED or UNVERIFIED, and the owner has made the decision for tasks 8, 11 and 12.
  - _Requirements: 6.6, 12.1-12.3_

- [x] 24. Follow-up: learned long frames stored on the device
  - Status: **DONE — merged via PR #15 (`460dd11`, 2026-12-27); implemented & formally bench verified on `BetaRail-learnlong1` `1eeae9b` ([`ir-learn-long.md`](../../../docs/v2/ir-learn-long.md)).** Go/no-go verdict `GO` (2026-12-26). Store schema 1→2 backwards-compatible upgrade (`records: 5 -> 9`, `unusable: 0`; rollback requires restoring pre-upgrade backup — deleting learned records alone does not downgrade `buf[4]`), slot reclamation (`ir8..ir11` deleted → `ir12..ir15` saved, `gen:29`), 8/8 AC344 external learns (`rail_held=0`), cold-boot NVS readback, formal 26°C owner-confirmed A/C actuation (Menu `ir12` ON, Muse `ir.send` `ir13` OFF — 2/2 PASS; plus earlier 25°C pre-test 3/3 PASS) all passed. Formal 4.19 (26°C, `ir12..ir15`): **C1 PASS**, **C2 PASS** (owner-approved 2026-12-27 narrow RF09T1 live clock exception for `(39,40)/(41,42)`, verified +42 min offset across 6 captures / ~20.6 h), **C3 PASS**, **C4 PASS (`diffs=[]` on all 4 frames)**, **C5 recorded**.
  - Dependencies: 23, 5 (the external receiver, and the bounded store; 4 and 7 follow through them).
  - Goal: learn the air-conditioner ON and OFF frames from the owner's own remote, keep them on the device, and send them from the menu and from Muse, so the owner does not depend on the built-in table.
  - Scope (requirements 4.16 to 4.19, `design.md` section 11): the build-time gate `CONFIG_AMUSANT_IR_LEARN_LONG` (default n; depends on `AMUSANT_IR_EXT_RX` and `AMUSANT_IR_STORE`; enabled only in `config/sdkconfig.muse-amusant-v2-rail`, so `BetaRail` only, no new variant); capture only from the device's own receiver during a local, owner-initiated learn; protocol-decoded bytes for known protocols first (AC344: 43 bytes, against about 1.4 KB for a raw frame of 346 pairs); a bounded raw record is not approved; validation on capture (38 kHz carrier, timing ranges, at most 1 s, at most 400 pairs, length and checksum); at most 64 payload bytes per record and 4 learned records in total; send only from the menu or an authorized Muse `ir.send` of the stored record (permission default off); no remote learn, no remote bytes or timings, no sweeps; unknown kinds are skipped per record, and rolling back to any schema-1 firmware requires restoring the pre-upgrade flash backup or wiping and re-learning (the `868 B` schema-2 blob triggers `ESP_ERR_NVS_INVALID_LENGTH` → `AMUSANT_INVALID` → `AMUSANT_STORE_DAMAGED` before `buf[4]` is checked, and deleting learned records does not shrink the blob or downgrade `buf[4]`).
  - First step (go/no-go, before any task 24 firmware; `design.md` section 11.7): capture the owner's ON and OFF frames through the external receiver as a wired bench raw dump, decode them offline and compare the bytes with the built-in AC344 table. If the learned ON and OFF bytes equal the built-in presets, task 24 only adds value for other settings (temperatures, modes, fan, swing); the owner records GO or NO-GO with the reason. This go/no-go is a scope decision, separate from the 4.19 pass/fail. No other task 24 work starts before that record.
  - Done when (hardware items recorded in `docs/v2/gate-g1.md` or a successor record):
    - the go/no-go record of the first step exists (owner decision, GO);
    - host tests as in `design.md` section 11.6 pass (validation refusals, caps, same send path as built-in frames, permission, no remote learn, unknown-kind skip, wipe);
    - on hardware: the Hitachi ON and OFF frames are learned from the owner's RF09T1 remote through the external receiver, stored, sent from the menu and from Muse with the permission on, and the air conditioner actuates each time;
    - the learned bytes pass the decision procedure of requirement 4.19, for ON and OFF: checks C1 to C4 pass in order (the first failing check decides) and the C5 differences are recorded without changing the result; no other rule in this task defines pass or fail;
    - the gate is default off, `v2_tools.py check_config` rejects `CONFIG_AMUSANT_IR_LEARN_LONG` without `AMUSANT_IR_EXT_RX` or `AMUSANT_IR_STORE` and outside the rail overlay, and `AGENTS.md` invariant 5 (edited in this change) matches the shipped behavior.
  - _Requirements: 4.3, 4.4, 4.7, 4.8, 4.16-4.19_

## G2 — Motion, Jellii Life, timer and companion

> Status 2026-12-23: task 10 is done. Tasks 8, 9, 11 and 12 are CANCELLED (owner; 8, 11 and 12 after task 22 found no supported device-to-Muse event path in the pinned SDK (`6649734`) and the v2 configuration (the Muse server side is UNVERIFIED)). The text below is kept as history.

- [ ]* 8. Port BMI270 adapter and implement motion service
  - Status: CANCELLED (owner, 2026-12-23): task 22 found no supported device-to-Muse event path in the pinned SDK (`6649734`) and the v2 configuration (the Muse server side is UNVERIFIED) (`docs/v2/muse-device-events.md`), and under the new goal (Muse's home-appliance IR bridge) the StickS3 stays stationary, so motion sensing has little use. Not started; the task text below is kept for the record.
  - Dependencies: 7 (owner authorization for G2), 22 (the decision gate; done, and the owner decided to cancel; tasks 11 and 12 follow through 8).
  - Inspect and reuse upstream `bmi270_device`, `imu_events` and `capabilities_registry` gates/dependencies; add StickS3 board registration with existing bus, verified address and axis/sign mapping. Resolve optional vendor component compatibility with ESP-IDF pin, no wholesale driver rewrite. Maintain feature-off dependency isolation and safe shared I2C/PMIC/audio behavior.
  - Implement bounded lazy-start/stop, timestamped six-axis snapshot, roll/pitch and stale status, reference-counted consumers, supported gesture events/cooldowns. Absolute compass heading is out of scope; step counter and wake gestures only if verified. Do not enable always-on IMU by default.
  - Host tests for coordinate transforms, sensor failures, concurrent consumers, gesture hysteresis/false triggers, stale data, dependency gating. Local build with module off/on, record actual deltas and potential sensor sampling/power tradeoffs.
  - Deliverable: reusable motion service, tested adapter and measured compile evidence.
  - _Requirements: 1.3, 2.2–2.6, 3.1–3.5, 7.1–7.6, 10.3_

- [ ]* 9. Add native Motion Lab, local timer and pet interactions
  - Status: CANCELLED (owner, 2026-12-23): two buttons give too little to play with, and a phone timer is better. Not started; the task text below is kept for the record.
  - Dependencies: 8, 5.
  - Extend existing Tools menu with level/sensor view, monotonic countdown timer and developer diagnostic view. Keep controls usable with two buttons and 135x240 display. Use existing app view and lock/cleanup contract. Add local idle pet reactions to approved gestures only; don't shadow pairing, active Muse states or error/captions.
  - Timer: start/pause/resume/cancel, 1–7200 s, one-shot visual expiry, optional safe audio fallback; documented reset/light sleep semantics. No automatic appliance actions from timer. Introduce narrow event dispatcher for only the local consumers needed; don't replace upstream registry or invent cloud event push.
  - Tests for timer invariants, event coalescing/bounds, button leakage, mode transitions, offline use, preemption and render layout. Make real hardware tests explicit in G2 checkpoint; compile and size locally.
  - Deliverable: usable native tools and gesture/pet logic with host/simulator evidence.
  - _Requirements: 2.4–2.5, 3.1–3.4, 5.1–5.6, 7.2–7.5, 8.1–8.4, 10.3_

- [x] 10. Rebase necessary v1 companion patches and validate upstream status support
  - Status: DONE. Port notes and decision matrix: `docs/v2/companion-beta.md`; hardware parity in `docs/v2/gate-g1.md` sections 4.1-4.4.
  - Dependencies: 7. (When written, this task also said to coordinate with 8 and 9 on the same source tree; that no longer applies: 8 and 9 are cancelled.)
  - Evaluate all five v1 patches individually. Preserve Noto TC and licenses, recognizable hedgehog, PTT and working reply path; keep optional ElevenLabs with existing secure provisioning or document verified equivalent/seek owner acceptance of removal. Rework lifecycle patch only as needed. Evaluate lazy-BLE with same-revision A/B and actual heap; do not remove solely because #447 merged.
  - Inspect #661 main-chat agent status and candidate board support; map only documented states, distinguish stale/disconnected/unknown, record subscription limit. No unsupported live voice workaround, cross-agent tracking claim or identity spoofing.
  - Test existing host regressions, glyphs/pagination, lifecycle distinctions, feature flags; compare signed app and memory measurements. Build an integrated beta candidate locally, report what is intentionally omitted and why. If #661 cannot operate on StickS3, treat as deferred rather than fake data.
  - Deliverable: per-patch decision matrix and integrated companion baseline; independent reviewer can inspect diffs.
  - _Requirements: 1.2–1.4, 2.2–2.3, 5.5, 8.1–8.2, 8.5–8.6, 10.1–10.4_

- [ ]* 11. Expose bounded motion/timer capability to Muse
  - Status: CANCELLED (owner, 2026-12-23): task 22 found no supported device-to-Muse event path in the pinned SDK (`6649734`) and the v2 configuration (the Muse server side is UNVERIFIED) (`docs/v2/muse-device-events.md`), and the StickS3 stays stationary under the new goal. Its timer commands also relied on cancelled task 9. Not started; the task text below is kept for the record.
  - Dependencies: 8, 10, 6 (task 9 cancelled 2026-12-23).
  - Add `motion.read`, `timer.start`, `timer.status` only after owner opt-in and local service availability; reuse existing broker and Link async result contracts. Validate numeric/type/range, stale sensor state and timer busy; no continuous telemetry or arbitrary actuation. Keep serialized registration/guide within budget.
  - Host regression of all G1 paths plus new methods, unavailable features, reconnect/session changes, timer state and consent. Local build and resource report.
  - Deliverable: bounded native service adapters and command matrix.
  - _Requirements: 2.7, 3.1–3.5, 6.1–6.4, 6.6, 7.1, 8.3–8.4, 10.3_

- [ ]* 12. Checkpoint G2 — measured companion and motion beta
  - Status: CANCELLED (owner, 2026-12-23): its basis, tasks 8 and 11, is cancelled (task 22 found no supported device-to-Muse event path in the pinned SDK (`6649734`) and the v2 configuration (the Muse server side is UNVERIFIED), and the StickS3 stays stationary under the new goal). Not started; the task text below is kept for the record.
  - Dependencies: 8, 10, 11 (task 9 cancelled 2026-12-23).
  - Run integrated local build and host regression. Compare resource gate results, v1 patch feature parity, guide/registration, heap/PSRAM and soak. Prepare independent pre-flash review and obtain owner consent for actual firmware installation.
  - On real device, test six static orientations, known level (target <=3 degrees roll/pitch), 10 trials per enabled gesture (target >=9 detections, record false positives), step count only if enabled, sensor shutdown, shared bus with audio/power, offline timer/light sleep, gesture pet priority, Chinese/English captions and PTT/replies, original and new menu/exit, authorized Muse motion/timer calls, G1 IR regression.
  - Verify #661 only if supported and account/session allows; preserve limitations. Record power delta, 30 open/close and 10 reconnect/PTT cycles, actual lowest heap and failures; no mock substituted for hardware. Review patch removals and any functionality gaps with owner.
  - Deliverable: `docs/v2/gate-g2.md`, independent review and explicit owner decision; G3 cannot silently proceed.
  - _Requirements: 2.1–2.7, 3.1–3.5, 5.1–5.6, 6.6, 7.1–7.6, 8.1–8.6, 10.1–10.5_

## G3 — Composable local actions, rules and profiles

> Status 2026-12-23: the whole group is CANCELLED (owner): tasks 13, 14 and 15. The tasks are marked optional (`- [ ]*`) and are never executed. The text below is kept as history.

- [ ]* 13. Implement bounded profile/rule store and event-action execution
  - Status: CANCELLED (owner, 2026-12-23): rules are left to Muse. Not started; the task text below is kept for the record.
  - Dependencies: 12 (owner authorization for G3).
  - Add typed profiles (Companion/Home/Office/Developer), safe boot defaults and emergency local disable. Reuse broker/event dispatcher and versioned storage. Validate bounded trigger/conditions/actions, quotas, cooldown, permission, no recursion, no remote policy mutation. Introduce only initial rules: face-down pauses running timer, shake reacts with pet, deliberate button runs locally approved saved IR action. No gesture-triggered appliance activation by default.
  - Build minimal native configuration/confirmation UX: fixed presets or bounded selector, not a general scripting editor. Persist locally confirmed rules only, never apply physical actions on config load. Clear owner data on reset/unpair.
  - Unit/property tests for validation, malformed/oversized inputs, queue saturation, profile transitions, recursion/cooldown, storage corruption, emergency disable and no unauthorized physical side effects. Local build with measured resource delta.
  - Deliverable: offline deterministic local rule engine and profiles, bounded data model and tests.
  - _Requirements: 2.3–2.5, 3.1–3.5, 9.1–9.5, 10.1–10.3_

- [ ]* 14. Implement approved named scenes and optional Muse scene invocation
  - Status: CANCELLED (owner, 2026-12-23): scenes are left to Muse, which can already call `ir.send` several times in sequence. A device-guide sentence is a possible firmware follow-up (see `design.md`, "Muse composes scenes"). Not started; the task text below is kept for the record.
  - Dependencies: 13, 6.
  - Support locally approved bounded sequences (initial max 4 scenes, 4 actions each) and per-scene permission. Execute through broker sequentially with bounded deadline, stop on error, accurate partial completion and no blind retry. Add `scene.run` only if justified and explicitly enabled; optional proposal flow cannot change policy or persist without physical confirmation. No arbitrary scripting/remote rule creation.
  - Test partial completion, busy/expired/disconnected requests, deduplication, disabled features, profile mismatch and rejection paths. Check full registration/guide size, storage and signed app size.
  - Deliverable: composable named scenes with shared local/Muse service and clear fail-safe results.
  - _Requirements: 2.7, 3.1–3.5, 6.3–6.4, 6.7, 9.3–9.6, 10.3_

- [ ]* 15. Checkpoint G3 — v2 beta acceptance and handoff
  - Status: CANCELLED (owner, 2026-12-23): its basis, the G3 tasks 13 and 14, is cancelled. Not started; the task text below is kept for the record.
  - Dependencies: 13, 14.
  - Run full local build/host matrix and prior regression suite. Verify actual resource budgets, feature flags, NVS integrity/owner wipe, signed binary/partition, permissions, no secrets, deterministic build docs and known limitations. Independent pre-flash review; request explicit flash consent if needed.
  - Owner-approved hardware test: offline local rules/profile switch, no unintended actuation, emergency disable, scene partial failure and actual Muse authorized invocation; verify companion/IR/IMU/timer regression, power/heap/registration stability. Document any blocked tests. Produce operator guide (two-button navigation, learn/send, local vs remote policy, how to disable/recover) and maintainers' architecture/patch guide.
  - Deliverable: `docs/v2/gate-g3.md`, redacted evidence, independent review, owner acceptance, release candidate status only if accepted. No push/PR/merge/public release without separate authorization.
  - _Requirements: 1.1–1.6, 2.1–2.7, 3.1–3.5, 4–10_

## G4 — Optional expansion (DO NOT start without separate owner approval)

> Status 2026-12-23: task 18 (WASM) is CANCELLED. Tasks 16, 17 and 19 are OUT OF v2 SCOPE (owner, confirmed 2026-12-23; v2 scope frozen; candidate for v3).

These tasks were deliberately optional, not core-beta dependencies. HISTORY: they were to be selected one at a time after G3 resource review, with separate feature flags and the same gate discipline. They are now out of v2 scope and are not executed; a future v3 may take them up with a new owner decision.

- [ ]* 16. Optional: BLE HID presentation/media controller feasibility
  - Status: OUT OF v2 SCOPE (owner, confirmed 2026-12-23; v2 scope frozen; candidate for v3). Not started. Findings from reading the pinned SDK are in `design.md` ("BLE HID findings (task 16)"); revisit only on a new owner decision.
  - Dependencies: 7 and explicit opt-in for HID (task 15 cancelled 2026-12-23; the G1 combined gate is the baseline).
  - Inspect upstream HID profile and coexistence constraints. Add explicit controller mode for approved presentation/media keys only, paired owner's computer; no arbitrary text/scripts or hidden injection. Evaluate connection lifecycle, heap/DMA, no accidental PTT, emergency exit and release all keys on exit. Optional tilt gesture only after owner confirms, with bounded repeat and no key leakage.
  - Host/local build first; physical pairing and input testing only with owner consent. Record actual supported combinations and disable if budget/compatibility fails.
  - _Requirements: 2.2–2.7, 3.1–3.5, 10.3–10.5, 11.1, 11.4_

- [ ]* 17. Optional: one Grove sensor feasibility
  - Status: OUT OF v2 SCOPE (owner, confirmed 2026-12-23; v2 scope frozen; candidate for v3). Not started. Note: tasks 21 and 23 use both Grove signal pins (G9 as the external emitter output, G10 as the external receiver input; `design.md` sections 8.3 and 10), so this task conflicts with them and would need a new pin plan.
  - Dependencies: 7, actual owner-selected sensor and explicit opt-in (task 15 cancelled 2026-12-23).
  - Verify electrical compatibility, address, GPIO9/10 or chosen safe interface, 5V direction and concurrent IR/rail behavior; implement only the selected sensor with bounded data age, existing `sensors.read` for environmental readings. No blind scanning, generic pin writes or new hardware purchase by agent.
  - Host/local build first; actual sensor read and power/heap test only with owner consent; document unavailable hardware and fail-closed behavior.
  - _Requirements: 2.2–2.7, 3.1–3.5, 10.3–10.5, 11.2, 11.4_

- [ ]* 18. Optional: temporary WASM app feasibility
  - Status: CANCELLED (owner, 2026-12-23): no use case. Not started; the task text below is kept for the record.
  - Dependencies: 15 (itself cancelled) and explicit opt-in for WASM. Cancelled together with 15.
  - Build separate feature configuration with upstream WAMR/app support and current 8 MiB partition table, check actual Kconfig incompatibilities, signed app/heap, app admission and registration length. Do not silently disable a working BLE feature. If feasible and separately authorized, test one benign temporary hello/timer app with supported API and permissions; verify cleanup and restart behavior. No persistent install/files claim, no repartitioning, no generated arbitrary physical-control app.
  - Record resource/UX tradeoff and GO/NO-GO; default core unaffected.
  - _Requirements: 1.3–1.4, 2.2–2.7, 3.1–3.5, 10.3–10.5, 11.3–11.4_

- [ ]* 19. Checkpoint G4 — optional experiment report
  - Status: OUT OF v2 SCOPE (owner, confirmed 2026-12-23; v2 scope frozen; candidate for v3): depends on tasks 16 and 17, which are out of v2 scope. Not started.
  - Dependencies: owner-approved subset of 16-17 (task 18 cancelled 2026-12-23); do not require unapproved tasks.
  - Summarize feature-specific baseline vs delta, explicit configurations, risks, tests and independent review. Keep unsupported options disabled. Request owner decisions separately for inclusion in beta, external publishing, additional hardware/flash layout changes or other expansion. No automatic release.
  - _Requirements: 1.6, 2.1–2.7, 10.4–10.5, 11.1–11.4_

## Evidence template (use for each gate)

```text
Gate / date / local branch / repo HEAD / upstream SHA / toolchain:
Config and source hashes, feature flags, partition layout:
Build commands + signed bin bytes / slot / free; registration/guide bytes:
Host test command + result; simulator evidence (if any):
Hardware identity (redacted) / setup / owner-approved operation:
Metric snapshots (boot, reconnect, idle, PTT, active, exit):
Power setup / delta / uncertainty or NOT RUN:
Acceptance IDs: PASS / FAIL / BLOCKED / NOT RUN + evidence path:
Known issues / regression / risk / rollback evidence:
Independent reviewer (separate agent/session) + findings/disposition:
Owner decision / allowed next scope / blocked actions:
```

A task checkbox only means its defined work and evidence are complete; do not mark missing physical tests or independent reviews complete. Prefer a small, passing, inspectable slice over a larger unverified codebase. Deadline and available Kiro credits do not waive acceptance gates.

## Task Dependency Graph

Derived strictly from each task's "Dependencies:" line. **Every task executes serially, one at a time, in dependency order; there is no parallel execution** (all tasks share one SDK worktree, firmware resources and physical hardware). Each wave contains exactly one task. Waves are listed in the order of this file (the validator needs each task's wave to come after the tasks above it and before the tasks below it), and every dependency of a task is in an earlier wave. The file order is therefore: G0 (1-3), G1 (4-7), the follow-up group (20, 23, 21, 22, 24), then G2 (8-12), G3 (13-15) and G4 (16-19). The follow-up group sits above G2 because task 22 was the decision gate for tasks 8, 11 and 12 (now cancelled): task 8 depends on 22, and 11 and 12 follow through 8. Tasks 20, 23 and 21 need 4, 5 and 7 (task 21 also needs 23: its waveform check uses the external receiver), task 22 needs 6 and 7, and none of them waits for, or blocks, the out-of-scope tasks 16, 17 and 19. Gate checkpoints 3 and 7 required owner acceptance and independent review before any later wave started (gates 12 and 15 are cancelled and gate 19 is out of v2 scope). Tasks 16, 17 and 19 are out of v2 scope and are skipped, not executed.

**Cancelled tasks (owner, 2026-12-23): 8, 9, 11, 12, 13, 14, 15, 18. Out of v2 scope (owner, 2026-12-23): 16, 17, 19.** They stay in this file with a status line, are marked optional (`- [ ]*`) so that batch queueing skips them, and appear in the table (kind CANCELLED or OUT OF v2 SCOPE) and in the JSON, each in its file-order wave; they are never executed. No remaining task (20, 23, 21, 24, and the done tasks 1-7, 10 and 22) depends on a cancelled or out-of-scope task. A cancelled or out-of-scope task may still list a cancelled or out-of-scope dependency (8 lists 22 and 7, 9 lists 8, 11 lists 8, 12 lists 8 and 11, 19 lists 16 and 17), because it is not executed.

| Wave | Task | Depends on | Kind |
|------|------|------------|------|
| 0 | 1 | none | core |
| 1 | 2 | 1 | core |
| 2 | 3 | 1, 2 | owner-acceptance gate G0 |
| 3 | 4 | 3 | core |
| 4 | 5 | 4 | core |
| 5 | 6 | 4, 5 | core |
| 6 | 7 | 4, 5, 6 | owner-acceptance gate G1 |
| 7 | 20 | 4, 5, 7 | follow-up, separate PR (pending); cancelled and out-of-scope tasks are not prerequisites |
| 8 | 23 | 4, 5, 7 (not 20) | follow-up, merged via PR #13 (`8eeb495`); core bench PASS, multimeter/optional items NOT RUN; BetaRail only; fallback is 20 |
| 9 | 21 | 4, 5, 7, 23 (not 20) | follow-up, merged via PR #12 (`e308569`); `4.13(b)` PASS, `4.13(a)/(d)` follow-up open (owner waiver); BetaRail only |
| 10 | 22 | 6, 7 | investigation, read-only, no firmware, done (owner 2026-12-23); its outcome led to the cancellation of 8, 11 and 12 |
| 11 | 24 | 23, 5 | follow-up, **DONE** — merged via PR #15 (`460dd11`), formally bench verified (`ir-learn-long.md`); BetaRail only |
| 12 | 8 | 7, 22 | CANCELLED (owner, 2026-12-23) |
| 13 | 9 | 8, 5 | CANCELLED (owner, 2026-12-23) |
| 14 | 10 | 7 | core, done |
| 15 | 11 | 8, 10, 6 | CANCELLED (owner, 2026-12-23) |
| 16 | 12 | 8, 10, 11 | CANCELLED (owner, 2026-12-23); was owner-acceptance gate G2 |
| 17 | 13 | 12 | CANCELLED (owner, 2026-12-23) |
| 18 | 14 | 13, 6 | CANCELLED (owner, 2026-12-23) |
| 19 | 15 | 13, 14 | CANCELLED (owner, 2026-12-23); was gate G3 |
| 20 | 16 | 7 + explicit HID opt-in | OUT OF v2 SCOPE (owner, confirmed 2026-12-23; v2 scope frozen; candidate for v3) |
| 21 | 17 | 7 + owner-selected sensor + opt-in | OUT OF v2 SCOPE (owner, confirmed 2026-12-23; v2 scope frozen; candidate for v3) |
| 22 | 18 | 15 + WASM opt-in | CANCELLED (owner, 2026-12-23) |
| 23 | 19 | owner-approved subset of 16-17 | OUT OF v2 SCOPE (owner, confirmed 2026-12-23; v2 scope frozen; candidate for v3); was owner-acceptance gate G4 |

```json
{
  "waves": [
    { "id": 0, "tasks": ["1"] },
    { "id": 1, "tasks": ["2"] },
    { "id": 2, "tasks": ["3"] },
    { "id": 3, "tasks": ["4"] },
    { "id": 4, "tasks": ["5"] },
    { "id": 5, "tasks": ["6"] },
    { "id": 6, "tasks": ["7"] },
    { "id": 7, "tasks": ["20"] },
    { "id": 8, "tasks": ["23"] },
    { "id": 9, "tasks": ["21"] },
    { "id": 10, "tasks": ["22"] },
    { "id": 11, "tasks": ["24"] },
    { "id": 12, "tasks": ["8"] },
    { "id": 13, "tasks": ["9"] },
    { "id": 14, "tasks": ["10"] },
    { "id": 15, "tasks": ["11"] },
    { "id": 16, "tasks": ["12"] },
    { "id": 17, "tasks": ["13"] },
    { "id": 18, "tasks": ["14"] },
    { "id": 19, "tasks": ["15"] },
    { "id": 20, "tasks": ["16"] },
    { "id": 21, "tasks": ["17"] },
    { "id": 22, "tasks": ["18"] },
    { "id": 23, "tasks": ["19"] }
  ]
}
```
