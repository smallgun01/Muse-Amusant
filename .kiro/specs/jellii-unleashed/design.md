# Design Document

> **v2 goal and scope (owner, 2026-12-23):** the goal is Muse's home-appliance IR bridge, and the v2 scope is frozen at tasks 20, 23, 21 and 24 (IR). Tasks 8, 9, 11-15 and 18 are cancelled; tasks 16, 17 and 19 are out of v2 scope. The motion, timer, pet, rule, scene, profile, HID and sensor parts of this design are history, not plans. See `requirements.md`, "Owner decisions and release scope".

## Overview

**Jellii Unleashed / Amusant v2** adds native hardware tools to the existing Muse Gadget SDK on StickS3. The firmware remains a single image. Local tools do not call an LLM or depend on the network; Muse is an optional authorized caller. Preserve the v1 baseline and build the feature in small, measured slices. This is a proposed technical design; Kiro must verify every cited seam against the actual checkout before implementation. Changes to the scope, board, partition table, authorization policy, toolchain or upstream pin require a recorded decision and owner approval.

### Architecture decisions

| Decision | Rationale |
|---|---|
| Native tools first, one firmware | Avoid WASM storage/runtime dependency; keep working Muse UX and exploit existing LVGL/input stack. |
| Existing patch/overlay repository | Muse-Amusant carries configuration, scripts and patches, not a vendored SDK. Keep reproducible preparation and a small upstream integration delta. |
| Fixed upstream candidate | Use `6649734181e019e242607db6569e344e70c6f59a` (observed 2026-12-11), not floating main. If the candidate is unavailable, report rather than silently substitute. |
| Reuse upstream capability adapter and app view | Port only the board-specific pieces; avoid a second parallel registry or display/input stack. |
| One action broker | Same validations and device services for local UI, local rules and Muse. Local-only management is deliberately not remotely callable. |
| No repartitioning/automatic OTA | Preserve two app slots and known rollback geometry. NVS is bounded; evaluate storage capacity before adding data. |
| Measurement before feature growth | Signed binary, internal heap, DMA and PSRAM are independent constraints. Use hardware evidence, not a mock, to accept each gate. |
| Avoid gratuitous infrastructure | No extra MCP, Relay, server, mobile app, persistent cloud dependency or alternate Muse identity. |

## As built and merged (G1, 2026-12-23)

**Canonical source.** The documents under `docs/v2/` are canonical for implementation detail. This design summarizes them and links to them. Where this design and one of those documents differ, the document wins.

**Hardware evidence for the transmit result:** Tested on image `BetaRail-tx2` (commit `7238894`); evidence grade: the appliance reaction is OWNER-REPORTED and the log counters (`sent` 10 to 17, `send_failed` 0, rail released, no reset) are VERIFIED, as defined in `docs/v2/gate-g1.md` section 0. The merged PR #7 head (`BetaRail-tx3`, `279d264`) has offline verification only (host tests and build) and no hardware run.

This section records what the merged code does where the proposals below differ or add detail. It links to the docs on `main` instead of repeating them; where the text below disagrees with this section or with those docs, they win. Scope: G1 IR plus companion parity (tasks 4-7 and 10). Tasks 8, 9, 11, 12, 13, 14, 15 and 18 are cancelled and tasks 16, 17 and 19 are out of v2 scope (owner, 2026-12-23; see "Scope changes after G1" below), so the motion, timer, rule and scene parts of this design are proposals and history, not plans. Task 7 became the combined gate, recorded in [`gate-g1.md`](../../../docs/v2/gate-g1.md).

| Topic | As built | Where |
|---|---|---|
| Layout and variants | `config/v2/sources.json` declares the variants (`Upstream`, `FeatureOff`, `Diag`, `IrOn`, `IrTools`, `IrMuse`, `Beta`, `BetaRail`) and the seam patches 0001-0011. Source overlay `components/amusant/`, patches in `patches/v2/`, scripts in `scripts/v2/`, tests in `tests/v2/`. Build with `scripts\v2\Invoke-AmusantBuildAwake.ps1` | [`build-baseline.md`](../../../docs/v2/build-baseline.md), `AGENTS.md` invariant 11 |
| IR service and leases | Broker, lease manager and NEC state machine as designed; one IR transaction at a time, 1 transmission per second, start deadline 5 s | [`ir-service.md`](../../../docs/v2/ir-service.md) |
| Store and Tools UI | Two-slot store, 16 records of 36 bytes, 596-byte image, generation-based commit, CRC-32; native Tools menu without `MUSE_APP_VIEW` | [`ir-store-ui.md`](../../../docs/v2/ir-store-ui.md) |
| Muse commands | `ir.list` and `ir.send`, opt-in off at every boot, per-record permission, per-boot deduplication cache | [`ir-muse.md`](../../../docs/v2/ir-muse.md) |
| Long-frame presets (Amendment A) | Built-in fixed frames (Hitachi AC344, ids 1 and 2, up to 8 ids), `BetaRail` only. Encoder: ESP-IDF composite RMT encoder (header copy encoder, payload bytes encoder, stop copy encoder with the gap), a 43-byte payload copy in internal RAM, no symbol buffer, no DMA | [`ir-tx-presets.md`](../../../docs/v2/ir-tx-presets.md) sections 5-6 |
| Long-ref store records | A long-frame record holds a reference only (variant 3, protocol and frame id in the address field), never the bytes. Record layout, image size and NVS budget are unchanged | `ir-tx-presets.md` 6.1 |
| Validate before acquire | A send with a long reference is checked before any lease, EXT_5V or hardware call: no encoder in the image, or a well-formed reference this image does not have, answers `UNSUPPORTED`; repeats other than 0 answer `INVALID`. A malformed reference is an invalid NEC frame | `ir-tx-presets.md` 6.2 |
| Unknown records | The store skips an unknown record kind or frame variant per record (hidden, counted as `unusable`, kept byte for byte on rewrite) instead of failing the whole image. Released firmware (before this change) treats one such record as a damaged slot; the rollback procedure is in section 6.6 of that document | `ir-tx-presets.md` 6.6 |
| Gate dependency | `AMUSANT_IR_PRESETS` depends on `AMUSANT_IR_STORE && AMUSANT_TOOLS && AMUSANT_IR_RAIL_ALLOWED`; only `BetaRail` sets it. `check_config` rejects presets without the rail in every variant | `ir-tx-presets.md` 6.5, `AGENTS.md` invariants 4 and 5 |
| Raw dump | `>amusant.ir dump <seconds>`, BetaRail, wired console only (no BLE allow-list entry), prints raw timings for offline analysis; nothing is decoded on the device | [`ir-raw-dump.md`](../../../docs/v2/ir-raw-dump.md) |
| RX hardware limit | On the tested unit the receiver output idles in the undefined input band, so marks arrive as short (about 80 us) end-of-mark pulses and the standard NEC learn fails. Interval decoding offline recovers pulse-distance codes. On-device interval-decode learn is a follow-up | `ir-service.md` section 13, `gate-g1.md` 4.6 |
| Session toolkit | `scripts/v2/session/`: double-read backup, guarded flash of four named files, listen-only capture, redacted summary. The owner runs flash commands | [`session-toolkit.md`](../../../docs/v2/session-toolkit.md) |
| Companion parity | Five v1 patches ported as seam patches 0007-0011 behind `CONFIG_AMUSANT_COMPANION_*`, in `Beta` and `BetaRail` | [`companion-beta.md`](../../../docs/v2/companion-beta.md) |
| CI | `.github/workflows/v2-host-tests.yml` runs the Python suite, host C tests and the generic secret scan for v2 paths; `build-sticks3.yml` ignores v2-only changes | `AGENTS.md` |

## Evidence and baseline

### Source revisions and build history

- Project: `smallgun01/Muse-Amusant`, v1 main observed at `32256b6d`; recheck the actual workspace HEAD and dirty state. Current v1 pins upstream `55cbf4822976592002ee05579fca5eb1f79c676b`.
- Candidate upstream: `facebookincubator/muse-gadget-sdk` at `6649734181e019e242607db6569e344e70c6f59a`, not a claim about today's latest. Upstream CI log shows successful StickS3 compile on 2026-12-11; SDK documented ESP-IDF 6.0.3. Verify exact CI/toolchain/component locks before building.
- Existing repo `scripts/Build-StickS3.ps1`, `config/sdkconfig.muse-amusant-*`, `patches/`, `tests/`, `.github/workflows/build-sticks3.yml` define the current build contract. Inspect instead of replacing them wholesale. Existing CI may skip build for documentation changes; use the actual full-build log cited below, not a green skipped job.

| Historical signed application binary | Bytes | KiB | Free in 3968 KiB slot |
|---|---:|---:|---:|
| v1 integrated five patches, 2026-11-14 | 3,215,360 (`0x311000`) | 3140 | 828 KiB / 20.9% |
| Upstream candidate native StickS3, 2026-12-11 | 2,297,856 (`0x231000`) | 2244 | 1724 KiB / 43.4% |

These are DIFFERENT revisions/configurations. Their 896 KiB difference is not the cost of the five patches. The integrated v2 binary is unknown; build A/B with identical revision/settings to attribute deltas. Use signed `.bin` (including padding/signature), not `idf.py size` or artifact ZIP size, for the app-slot gate. Existing CI builds intentionally omit secret SDK tokens; successful compilation is not proof of device registration.

### Flash layout (8 MiB)

Both pinned and candidate `esp32/partitions_muse_8mb.csv` define `nvs` at `0x11000` (48 KiB), `otadata` at `0x1D000` (8 KiB), `phy_init` at `0x1F000` (4 KiB), `ota_0` at `0x20000` and `ota_1` at `0x400000` (each `0x3E0000` = 3968 KiB), `prod_data` at `0x7E0000`, `prod_bak` at `0x7E1000` (each 4 KiB). Verify real hardware partition table; do not assume the untouched tail is a storage partition. The 8 MiB table has no `apps`, `files` or `mg_queue` partition. Do not use the unused OTA slot as a filesystem or arbitrary storage.

### Runtime history

v1 lazy-BLE patch improved one unit's largest contiguous internal block from ~7 to ~38 KiB and total free DMA from ~12 to ~47 KiB; registration and voice notes worked on that unit. This is historical, not a guarantee on v2. The candidate board overlay includes upstream #447's PSRAM setup-task stacks and `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=1024`; test against Link's actual 16 KiB DMA reservation check before retiring lazy-BLE. 8 MiB PSRAM is installed capacity; runtime free PSRAM is unknown. ESP32-S3 has 512 KiB on-chip SRAM total, not 512 KiB free allocatable heap. Executable/rodata in PSRAM, caches, radios and drivers have costs.

### Hardware map and constraints

| Resource | Verified reference / initial assumption | Design implication |
|---|---|---|
| MCU / memory | ESP32-S3-PICO-1-N8R8, 8 MiB flash + 8 MiB octal PSRAM | Preserve board config; no hardware change |
| Display / controls | 135×240 non-touch, front KEY1 GPIO11, side KEY2 GPIO12 | Existing Muse LVGL/menu/view; no touch-only UI |
| IR | TX GPIO46, RX GPIO42 | ESP-IDF RMT, verify GPIO mode/polarity, waveform and board revision against vendor example |
| Shared I2C | SDA GPIO47, SCL GPIO48; BMI270 0x68, M5PM1 0x6E, ES8311 0x18 | Use existing native bus; coordinate transactions, don't delete/recreate it |
| EXT_5V | PMIC register `0x06`, bit 3 in candidate; IR and external expansion share rail | Default output off; reference-count/lease, never enable against external 5V source; verify direction and load before use |
| Speaker amplifier | M5PM1 GPIO3; board source PMIC speaker state; vendor IR RX requires amp off | Coordinate through audio owner; restore desired state, not an obsolete snapshot |
| Grove | GPIO9/10, GND and 5V | Optional sensor (task 17, out of v2 scope) or, for task 21, one pin as an emitter output (section 8); electrical/pin/bus checks before attach |
| HAT2 | Multiple exposed pins including Boot/power pins | No blind GPIO access or assumed universal compatibility |
| Battery | Small integrated battery (vendor nominal 250 mAh) | Record actual operating conditions; no battery life promises |

Use vendor docs and hardware test to verify PMIC behavior, IR RX/audio restriction, RMT timing and IMU axis orientation. GPIO and rail ownership is a board concern, not a public Muse command. Do not connect external supply while the shared output is enabled. For the first IR bench use a bare StickS3 with no Grove/HAT attachments; an unknown power topology must fail closed. Do not drive PMIC registers directly from the UI or a remote request.

## Architecture

```mermaid
flowchart TD
    UI[Native tools / Muse face] --> Broker[Amusant action broker]
    Link[Official Muse Link adapter] --> Broker
    Rules[Bounded local rules] --> Broker
    Broker --> Policy[Profile and permission policy]
    Broker --> RM[Resource / lifecycle manager]
    Broker --> IR[IR service]
    Broker --> Motion[Motion service]
    Broker --> Timer[Monotonic timer service]
    Broker --> Pet[Hedgehog presentation]
    IR --> Board[StickS3 board-owned power / buses]
    Motion --> Board
    RM --> Board
    Motion --> Events[Bounded event dispatcher]
    Timer --> Events
    Events --> Rules
    Events --> UI
    Store[Versioned bounded NVS store] --> IR
    Store --> Policy
    Store --> Rules
    Registry[Upstream capability registry] -. reuse / adapter .-> Motion
    WASM[Optional upstream WASM runtime] -. later, opt-in .-> Registry
```

WASM is not part of the initial linked image. The broker is a small typed dispatcher, not a dynamic scripting engine. Event callbacks and UI code must never own device drivers or network session state. Introduce abstractions only when used by the current slice; no speculative plugin framework before IR works end-to-end.

### Repository integration and layout

The following are proposed paths in the project and prepared upstream tree, respectively. Adapt to existing build scripts after reading root instructions, do not create a nested competing repo or discard an existing worktree.

```text
Muse-Amusant/                       # existing patch-based repo
  .kiro/specs/jellii-unleashed/      # this spec
  config/sdkconfig.muse-amusant-v2   # new overlay, feature flags default off
  patches/v2/                       # pinned integration patches, ordered
  components/amusant/               # optional source overlay kept in this repo
  scripts/                          # extend deterministic local preparation/build
  tests/                            # host tests/fakes; no real credentials
  docs/v2/                          # architecture decisions, redacted gates
  <ignored-work-dir>/upstream/      # prepared SDK checkout, not committed
    esp32/components/amusant/       # materialized component
    esp32/components/muse/          # limited upstream UI/board/registry seams
    esp32/main/                     # registration + dispatch + owner cleanup seams
```

Choose ONE canonical source strategy: either source overlay plus small upstream seam patches (preferred for readable code) or a deterministic ordered patch series containing the component. Do not maintain two copies. Record the exact commit and hashes, preserve v1 build entry point, make `git apply --check` and materialization idempotent, keep output/SDK worktree ignored. Use existing Windows PowerShell/ESP-IDF 6.0.3 support if available; don't introduce a new toolchain without a reason. Add local `build`, `size`, `size-components` and host test instructions. The only CI additions are `.github/workflows/v2-host-tests.yml` (host tests, no firmware build) and the `paths-ignore` entries of `build-sticks3.yml` for v2-only changes; no CI builds firmware for v2. Avoid parallel jobs touching the same prepared tree or sdkconfig. (As built, the paths differ from this sketch; see "As built and merged".)

### Upstream integration seams to inspect

| Source at candidate revision | Intended integration |
|---|---|
| `esp32/devices/sdkconfig.muse-m5stack-sticks3` | Existing board/power/memory setup, official model ID; preserve |
| `esp32/components/muse/boards/board_m5stack_sticks3.c` | Narrow board-owned API for EXT_5V, amp/audio cooperation, existing `s_i2c`; verify locking/lifetime |
| `esp32/components/muse/boards/bmi270_device.c/.h/.md` and `imu_events.c` | Reuse lazy BMI270 driver and well-known fields/events; extend selector/CMake/board registration only as needed |
| `esp32/components/muse/Kconfig`, `esp32/components/muse/CMakeLists.txt` | Feature gating, optional dependency resolution, `MUSE_APP_VIEW`, `CAPABILITIES_REGISTRY`; check component dependencies |
| `esp32/components/muse/muse_menu.c`, `muse_input.c`, `muse_app_view.h/.c` | Tools entry, shared full-screen view and existing input dispatch; native view must work without WAMR |
| `esp32/main/noise_control.cpp` | `build_register_json()`, bounded advertised commands; official identity remains unchanged |
| `esp32/main/app.c`, `main/Kconfig.projbuild`, `main/CMakeLists.txt` | `on_ws_command()` adapter, feature flags, async result path |
| `esp32/main/owner_data.c` | Owner lifecycle wipe hooks; fail closed on wipe failure |
| `esp32/components/capabilities_registry/include/capabilities_registry.h` | Existing typed devices; single listener currently, add narrow fan-out only when needed |
| `esp32/components/muse_apps/` | Future feasibility only; no dependency in default v2 core |

`MUSE_APP_VIEW` is currently a hidden Kconfig flag selected by `MUSE_WASM_APPS`; verify native-only selection doesn't link WAMR or introduce hidden settings dependencies. Existing `ITEM_APPS` is gated by Run apps; add a separate Tools path, don't expose native tools only when WASM is on. If the dependency graph makes a standalone view impractical, a small upstream-native LVGL view adapter is the fallback, not a second display engine. Document tradeoffs first. `CAPABILITIES_REGISTRY` is presently apps-oriented; verify build gating when enabling for native BMI270 use. Do not automatically interpret registry descriptors as direct Muse-callable commands.

## Components and Interfaces

All names below are proposed project interfaces, not existing SDK API names. Kiro may refine them while preserving contracts and requirement IDs. Use ESP-IDF C/C++ conventions and explicit ownership. Avoid dynamic allocation on interrupt paths and blocking I/O on LVGL/Noise tasks.

### 1. Action broker / policy / leases

```c
// Conceptual C interface: refine in implementation, not a drop-in header.
typedef enum { SRC_LOCAL_UI, SRC_LOCAL_RULE, SRC_MUSE, SRC_BENCH } action_source_t;
typedef enum { ACT_IR_LIST, ACT_IR_SEND, ACT_MOTION_READ,
               ACT_TIMER_START, ACT_TIMER_STATUS, ACT_TIMER_PAUSE,
               ACT_PET_REACT, ACT_SCENE_RUN } action_kind_t;
typedef enum { OK, SENT, INVALID, NOT_FOUND, DENIED, BUSY, TIMEOUT,
               UNAVAILABLE, RESOURCE_LOW, IO_ERROR, UNSUPPORTED } action_status_t;
// Request owns validated typed arguments, monotonic expiry, origin, request ID and session generation.
// Reply owns typed result; never contains secrets or unverifiable physical state.
```

Admission order: check feature availability -> schema/size -> origin and session -> owner/profile/per-record policy -> deduplication/rate/deadline -> resource lease -> execute -> release -> one terminal result. Use a bounded worker queue (initial cap 8 requests, one active IR transaction); no unbounded per-request task creation. For duplicate requests, consult a bounded cache keyed by session generation + request ID (initial cap 32 entries, target 60s window; retain in-flight entries); reject ambiguous replays when identity/expiry cannot be established. Do not claim global exactly-once across disconnect or reboot. A reconnect invalidates queued stale requests; physical effects already started may be irreversible, so log the real outcome without retry. Rate limit IR to a proposed 1 transaction/s, bursts only if later tested and approved. No arbitrary command strings or addresses. Errors return stable codes and brief user-readable messages through upstream envelope.

Resource manager owns explicit leases for IR TX/RX/RMT, shared rail, audio exclusion, motion consumer, and UI mode. Use a small lock protecting state/lease accounting; don't hold it while blocking on I2C, driver I/O or LVGL. Document lock order and all cancellation/cleanup paths. Board owner serializes PMIC read-modify-write and arbitrates desired amp/rail state. Physical consent, call/record/playback and shutdown outrank conflicting optional tools. IR returns busy or cancels instead of muting an ongoing Muse conversation unexpectedly. Never allocate peripheral channels speculatively at boot. If another rail consumer exists, release only this lease; if the external power topology is unsafe/unknown, deny IR.

### 2. IR service and bounded store

State: `OFF -> ACQUIRING -> RX_LEARN or TX_SEND -> VALIDATE/COMPLETE -> CLEANUP -> OFF`. Failure/cancel/timeout/preemption from any active state goes to CLEANUP. Only local physical learning/confirmation can persist. TX accepts an opaque saved ID, not raw pulses from remote input. Bench commands are wired-only dev profile, feature-gated, and cannot bypass confirmation for saving/actuation; no unauthenticated serial-over-BLE access. Learning is NEC only; explicitly determine standard vs extended variant and repeat semantics using reference tests. Do not treat a repeat frame as a new learned command. Anything else that is learned or typed (including most AC remotes) is unsupported, not an excuse for blind replay. The one exception is Amendment A (requirements 4.8): built-in, fixed, offline-generated long-frame presets, sent from a stored reference only (see "As built and merged"). A second exception is Amendment B (requirements 4.16 to 4.19, task 24, owner-approved 2026-12-23, merged in PR #15 `460dd11`): a long frame that the device itself learned through its own receiver, stored as decoded bytes (section 11).

```mermaid
sequenceDiagram
    actor U as Owner
    participant UI as Local IR Tool
    participant B as Broker
    participant R as Board lease manager
    participant I as RMT / IR driver
    participant S as NVS store
    U->>UI: Enter Learn (physical action)
    UI->>B: Begin bounded RX
    B->>R: Request IR rail / audio exclusion
    R-->>B: Granted or Busy/Denied
    B->>I: Capture one NEC frame (10s timeout)
    I-->>B: Valid frame or error
    B->>I: Stop and release channel
    B->>R: Release lease / restore desired state
    B-->>UI: Preview or failure
    U->>UI: Confirm save
    UI->>S: Commit validated record
    S-->>UI: Saved ID or storage error
```

Store model: schema version, stable short ID (not a household identifier), display label (bounded UTF-8, initially <=24 bytes; validate UI truncation), protocol enum, validated NEC address/command representation or a long-frame reference (Amendment A) or learned long-frame bytes (Amendment B, section 11; schema 2, `868 B` with `CONFIG_AMUSANT_IR_LEARN_LONG=y`), local remote-allowed bit (default false), integrity checksum/version. Proposed initial limit 16 records, <=128 serialized bytes per record, plus index metadata (as built: 16 records of 36 bytes, 596-byte image); derive actual NVS page overhead, reserve at least half of measured available entries or an owner-reviewed bound, and refuse writes before impacting upstream NVS. Use a dedicated owner namespace, validate on read, commit via a versioned generation/single-blob or other demonstrated power-loss-safe scheme (NVS multi-key commit is not assumed transactional). Verify corrupt/full/power-loss recovery with fakes; hardware interrupted writes only with explicit consent. No continuous logging to Flash. If space is insufficient, reduce count with review, not repartition. Never put raw learned records or actual household labels in Git/test fixtures. Local deletion/overwrite is explicit. Clear owner records and remote-allowed bits on unpair/reset with fail-closed tombstone or equivalent if erase fails.

### 3. BMI270 motion service

> Status 2026-12-23: CANCELLED (owner; tasks 8, 11, 12, after task 22 found no supported device-to-Muse event path in the pinned SDK (`6649734`) and the v2 configuration (the Muse server side is UNVERIFIED)). Kept as history, not a plan.

Use the upstream `bmi270_device` adapter and `imu_events` if possible. The candidate documents Espressif `bmi270_sensor` 0.4.1 with `i2c_bus` 1.5.2 and `cmake_utilities` 0.5.3 in its optional dependency gate; inspect exact manifest and compatibility. Extend the board selector for StickS3; do not copy StopWatch axis/sign mapping without verifying the vendor axes and six-face tests. Preserve the board's existing I2C master bus. Lazy init on first consumer, 25–50 Hz UI sampling target, existing adapter's internal rate may differ; derive effective rates and measure. Use screen-relative units (g, degrees/s), timestamp and data age. Prefer upstream orientation output; roll/pitch from calibrated gravity at rest, no absolute heading or drift-free yaw claim. Gesture recognition uses bounded windows/cooldown, enable per profile; face-down stable for ~500 ms is a proposed starting threshold, not calibrated performance. Validate shake/double-tap/face direction with physical tests and report false positives. Use reference-counted consumers and suspend sensors when none remain. Registry currently supports one listener; for local consumers use a narrow dispatcher, preserve WASM listener semantics if later enabled, not competing registrations. Step counting optional; no automatic IMU wake until PMIC interrupt and wake/power path verified.

### 4. Native UI, Pet and local timer

> Status 2026-12-23: the IR screens are built (tasks 5, 6). The Motion, Timer and Pet parts are CANCELLED (tasks 8 and 9); they are kept as history, not a plan.

Home is still the Muse hedgehog face. Side press opens existing menu; add Tools entry and use existing selection semantics. Native screens: IR (list/learn/preview/confirm/send), Motion (roll/pitch, sensor status), Timer (start/pause/resume/cancel), Developer (resource snapshot); optional Pet controls. On 135×240 no-touch UI, provide concise labels and explicit focus. `muse_app_view_open/close`, root/lock, input and exit callbacks, `muse_app_view_talk_to_muse()` are candidate seams; verify actual Kconfig/linking and reserved pairing interaction. Upstream app view supports holding primary ~2s to exit unless PTT ownership is reassigned; avoid modifying global key behavior. Each tool owns a small state machine and hands off button edges exactly once. UI callbacks enqueue work and return; worker posts results back to LVGL under proper lock. All exit paths cancel active operations, detach callbacks and destroy only owned UI objects. Test real buttons; simulator if suitable tests layout but not hardware.

Pet is a local overlay/state producer, not an alternative Muse lifecycle. Priority: pairing/consent, call and error as upstream dictates, active Muse listening/thinking/working/speaking/captions, then idle pet gestures; exact ordering validated against upstream. Local animation must never masquerade as a remote completion. Candidate #661 reports main-chat status on supported boards; verify StickS3 eligibility and 10-minute idle subscription behavior rather than assuming permanent agent monitoring or cross-agent status. Preserve original hedgehog assets/attribution and caption pagination.

Timer: monotonic deadline, 1–7200 s, explicit pause stores remaining duration, resume computes new deadline. Expiry transition is one-shot; on light sleep, recompute remaining with validated monotonic source. On reboot/deep sleep reset timer to idle, display no false completion (document if upstream timer source differs). Use existing display/audio facilities; visual alert if audio resource busy. Initial profiles may use face-down to pause only when timer is running and rule explicitly enabled. No timer alarms actuate physical equipment automatically in core.

### 5. Official Muse command adapter

> Status 2026-12-23: only `ir.list` and `ir.send` are built. `timer.start` and `timer.status` depended on cancelled task 9, `scene.run` on cancelled tasks 13 and 14, and `motion.read` is CANCELLED with task 11. Those rows are history.

Follow upstream `esp32/AGENTS.md` section Adding a command: advertise same name in `build_register_json()`; handle in `on_ws_command()`, validate presence/type/size/range (registration schemas are not automatic validation), use `command_error` or `{ "ok": true, "payload": ... }`. Slow operations use owned task inputs, `_async` result marker and `noise_ctrl_send_command_result()` exactly once for the correct generation, with request/session lifetime rules. Consult actual function signatures and return conventions. Link identity remains official `device_family: gadget`, board model ID unchanged. Register enabled commands only, measure serialized length including all existing commands. Guide <=4096 UTF-8 bytes; do not embed owner info, secrets, remote names/codes or override Muse rules. Return bounded metadata; no raw pulses or direct PMIC/GPIO tools. Candidate external app status may change; real server discovery/invocation must be separately tested.

Proposed initial command surface (add only as each capability passes its gate):

| Command | Args | Success payload (illustrative) | Policy |
|---|---|---|---|
| `ir.list` | none | `{records:[{id,label,protocol}],count}` | paired session + local discovery opt-in, only records approved for Muse; bounded response |
| `ir.send` | `id`: string, <=24 ASCII chars | `{id,status:"sent",appliance_state:"unknown"}` | paired session, current locally armed policy, approved record, lease/rate/deadline; never blindly retry. A record holding a long-frame reference is sent by the same command and never carries bytes from the caller |
| `motion.read` | none | `{accel_g:[...],gyro_dps:[...],age_ms,...}` | G2; opt-in, one bounded snapshot, stale flag/error |
| `timer.start` | `seconds`: integer 1..7200 | `{state:"running",remaining_s}` | G2; explicit owner opt-in, reject if existing timer active |
| `timer.status` | none | `{state,remaining_s}` | G2; opt-in, bounded |
| `scene.run` | `id`: approved scene | `{status,completed_count,...}` | G3; explicit local opt-in per scene, execution bounded and no inferred appliance state |

Avoid adding timer/pet/proposal commands until a real use justifies the registration bytes; API changes require design/requirements traceability. No remote learning, deletion, arbitrary IR timings, GPIO writes, command shell, permission changes or persistent rule activation. `sensors.read` is the existing recommended upstream command for environmental sensors; use it for optional Grove instead of a board-specific duplicate. Use upstream `device.health` for Link health; do not overload it with environmental sensor values. No device-to-Muse event push is assumed: local event engine works offline, on-demand reads are the first integration. Future proposals may use a local confirmation view, not arbitrary AI code execution.

```mermaid
sequenceDiagram
    actor Owner
    participant M as Muse App / Agent
    participant L as Official Link session
    participant B as Action broker
    participant I as IR service
    Owner->>M: Request saved appliance action
    M->>L: ir.list / ir.send(id)
    L->>B: Validated session context + request
    B->>B: Opt-in, per-record permission, dedup, lease
    alt Denied/busy/stale
        B-->>L: Stable error, no TX
    else Admitted
        B->>I: Execute saved NEC record
        I-->>B: sent or hardware error
        B-->>L: One terminal result
    end
    L-->>M: Result (appliance state unknown)
    M-->>Owner: Signal sent, not confirmed TV state
```

### 6. Profiles, rules, scenes (after G2 acceptance)

> **Cancelled 2026-12-23 (tasks 13, 14, 15).** Rules and scenes are left to Muse. The text below is kept as history and is not a plan. See "Scope changes after G1".


Keep a tiny typed rule table, not a general interpreter. Proposed maximums: 8 rules total, 4 profiles in first version, 4 named scenes of at most 4 actions, event queue depth 16, bounded execution <=5 seconds per scene unless separately reviewed, cooldown >=1 second for physical actions. Local rules may contain trigger enum, profile, enabled bit, typed condition, action enum/argument, cooldown, schema version and integrity metadata. Store only validated configurations via the same bounded NVS discipline. UI/physical confirmation commits policy changes; Muse may propose or request a named action, cannot grant authority. Default profile Companion on boot; remote physical controls remain disabled until explicit local enablement. No activation action while restoring settings. Rules dispatch asynchronously; ignore rule-generated events for further rules in v2, coalesce repetitive sensor updates and log queue drops without executing stale actions. Provide emergency local disable for rules and remote action policy. Scene execution stops on error with partial results; no physical rollback or automatic retry. Keep physical actions deliberate (a confirmed named IR button action), no shake-triggered appliance activation by default.

| Profile | Active modules / examples |
|---|---|
| Companion | Muse PTT, local pet; optional gesture reactions |
| Home | IR tool, selected saved scenes, explicit remote arm |
| Office | Timer, local timer gestures, optional future paired presentation HID |
| Developer | Read-only health/heap diagnostics, bounded wired bench tests |
| Sleep / Outdoor | Optional presets only; power and motion tests first |

### 7. Existing patch disposition

Do not mechanically apply all v1 patches to newer upstream. Retain stable v1 unchanged; record port decisions and A/B sizes.

| Existing patch | Candidate decision, subject to evidence |
|---|---|
| `sticks3-lazy-ble.patch` | Compare candidate #447 against old patch; retire only if pairing, reconnect, Link, PTT and DMA/contiguous heap are equivalent or acceptable. Otherwise rework minimal lazy-init. |
| `sticks3-noto-tc.patch` | Preserve Traditional Chinese captions; port selectable font with pinned source/license, check actual glyphs, pagination, screen clipping and Flash cost. |
| `sticks3-hedgehog-animation.patch` | Preserve recognizable identity and states; adapt to new upstream avatar lifecycle, not a second competing UI. |
| `sticks3-elevenlabs.patch` | Preserve existing working voice-note reply behavior or explicitly accept alternative. Keep optional, bounded PSRAM buffers, no embedded keys. Do not assume realtime voice admission is fixed. |
| `sticks3-integration-lifecycle.patch` | Re-evaluate against current state machine; keep accurate listening/working/speaking/error transitions, remove only redundant code. |

Upstream #310/404 realtime admission is server-dependent, not G0–G3 a blocker. Do not spoof identity or change server admission. Preserve tested voice-note path. Upstream #575/#686 affect stored node IDs/owner setup; verify migration/re-pair and owner-data behavior on actual hardware with owner consent. Fixed revision may have known open follow-ups: document, don't cherry-pick without approval.

### 8. External IR emitters on the Grove port (task 21)

Requirements 4.9 to 4.13. **Merged via PR #12 (`e308569`, `BetaRail` only):** `4.13(b)` **PASS** (24/24 on `BetaRail-extio4`), `4.13(a)` in progress, `4.13(d)` **`NOT MET`** (owner waiver 2026-12-27; [`ir-ext-tx.md`](../../../docs/v2/ir-ext-tx.md)). Labels: VERIFIED (read in a file or on a vendor page named here), INFERRED, OWNER-REPORTED, UNVERIFIED (not established; a bench step or a document is needed).

**8.1 Why.** The built-in emitter reaches about 5 m and has to be aimed at the appliance (OWNER-REPORTED). Fixed external emitters, one in front of each appliance's IR window, let the StickS3 stay where it is. The first target is two emitters: the TV and the air conditioner.

**8.2 Hardware the owner plans to buy.** Two CIRCUS Pi IR transmitter modules (icshop SKU 368112100007): 3.3 to 5 V supply, a 3 mm LED, 36 degree beam (shop listing, OWNER-REPORTED). From the owner's product photo the board carries a transistor driver Q1 with R1 to R3 and an indicator LED D1, and the silkscreen shows S1 (signal), V and G. The schematic is not available, so the driver's input network, its base or gate resistor and the LED current are UNVERIFIED.

**8.3 Grove pins, wire colors and conflicts.**

| Item | Fact | Source | Label |
|---|---|---|---|
| Connector | HY2.0-4P, listed as PORT.A / PORT.CUSTOM: GND, 5V, G9, G10 | M5Stack StickS3 page, "PinMap" section (https://docs.m5stack.com/en/core/StickS3, read 2026-12-23) | VERIFIED (external web page) |
| Wire colors | Black = GND, Red = 5V, **White = GPIO9 (`G9`), Yellow = GPIO10 (`G10`)** (owner-verified on the Seeed Grove cable used for bench testing, 2026-12-26) | M5Stack StickS3 `PORT.A` pin order (GND, 5V, G9, G10) + owner continuity/visual check on actual Seeed cable | VERIFIED on owner's Seeed cable; colors can vary across cables, so always trace from `PORT.A` pinout and module PCB silkscreen |
| 5V pin is EXT_5V | The Grove 5V pin is the GROVE_5V net, which the boost output feeds through a load switch; the PMIC reads it on an ADC divider. The vendor page says the EXT_5V output supplies Grove, the Hat EXT_5V pin and IR TX/RX | `docs/v2/ir-service.md` section 2.1 (d) and H7 (K150 schematic sheets 1 and 2, VERIFIED); vendor page "EXT_5V_EN" | VERIFIED (schematic and vendor page) |
| Rail capacity | The vendor page gives a Grove load figure of 4.88 V at 0.38 A maximum. The K150 sheet annotates the boost for 0.6 A. The built-in LED peak is about 0.3 A (INFERRED) | Vendor page "Grove Load Capacity"; `docs/v2/ir-service.md` section 2.1 (a) | The built-in LED plus two modules may approach the 0.38 A figure. The module current is UNVERIFIED. This is why 4.13 measures the rail |
| Board use of GPIO9 and GPIO10 | None. `board_m5stack_sticks3.c` defines the LCD on GPIO21, 38-41 and 45, I2C on 47 and 48, I2S on 14-18, keys on 11 and 12, and no other pin; the vendor pin map lists the Hat2 bus on G1-G8, G43, G44 and no G9 or G10; Amusant uses GPIO46 (TX) and GPIO42 (RX) | `.cache/v2/sdk/esp32/components/muse/boards/board_m5stack_sticks3.c`; `esp32/devices/sdkconfig.muse-m5stack-sticks3` (no GPIO9 or GPIO10 entry); vendor PinMap | VERIFIED for the pinned SDK and the vendor pin map. A hardware attachment on the Hat or Grove is not part of this check |
| Strapping | GPIO9 and GPIO10 are not ESP32-S3 strapping pins (those are GPIO0, 3, 45, 46) | ESP32-S3 datasheet knowledge | INFERRED |
| Pin plan and task 17 overlap | With tasks 21 and 23 the Grove port is fully used: GPIO9 is the external emitter output (this section) and GPIO10 is the external receiver input (section 10). Task 17 (out of v2 scope) would also need GPIO9 and GPIO10 for a sensor, so it conflicts and needs a new pin plan if it goes ahead | `tasks.md` tasks 17, 21, 23 | Decision for task 17 |

**8.4 Signal path (two options, option A proposed).** The RMT TX channel is created per send in `port_tx_open` (`components/amusant/amusant_ir_esp.c`, `.gpio_num = AMUSANT_IR_TX_GPIO`, one 48-symbol block, `init_level` 0, `eot_level` 0) and deleted in `port_tx_close`. The carrier (38 kHz, 33% duty) is applied inside the RMT channel, so whatever pad carries the RMT output carries the modulated signal.

ESP-IDF v6.0.3 facts (read in the `components/` directory of the local ESP-IDF v6.0.3 tree, `docs/v2/toolchain.md`):
- `rmt_tx_channel_config_t` has one `gpio_num` and the flags `invert_out`, `with_dma`, `allow_pd`, `init_level`. There is no second-pin or loop-back option (`esp_driver_rmt/include/driver/rmt_tx.h`). `rmt_tx_switch_gpio()` moves the one pin to another GPIO and does not duplicate it.
- The driver routes the pad through the GPIO matrix: `gpio_func_sel(...)` then `esp_rom_gpio_connect_out_signal(gpio, soc_rmt_signals[group].channels[ch].tx_sig, invert, false)` (`esp_driver_rmt/src/rmt_tx.c`). On the ESP32-S3 the TX signal indexes are `RMT_SIG_OUT0_IDX` to `RMT_SIG_OUT3_IDX`, 81 to 84 (`soc/esp32s3/include/soc/gpio_sig_map.h`, `esp_hal_rmt/esp32s3/rmt_periph.c`).
- The channel id is private to the driver (`rmt_private.h`), so the signal index cannot be taken from the handle. The public `gpio_get_io_config(gpio, &cfg)` returns `cfg.sig_out`, the index of the peripheral signal that drives the pad (`esp_driver_gpio/include/driver/gpio.h`, `esp_hal_gpio/include/hal/gpio_types.h`). Amusant already calls `gpio_get_io_config` on the RX pin.
- A GPIO-matrix output signal can drive more than one pad. `esp_rom_gpio_connect_out_signal(gpio, signal_idx, out_inv, oen_inv)` is declared in `esp_rom/include/esp_rom_gpio.h`. I did not find a `gpio_matrix_out` in the v6.0.3 public `driver/gpio.h`. The S3 has 4 TX and 4 RX channel candidates in one group, and TX synchronization is supported (`esp_hal_rmt/esp32s3/include/hal/rmt_ll.h`).

*Option A (proposed): fan out one RMT signal to a second pad.* After `rmt_new_tx_channel` succeeds, read `gpio_get_io_config(AMUSANT_IR_TX_GPIO, &cfg)`, check that `cfg.sig_out` is in 81 to 84, then `gpio_func_sel(EXT, PIN_FUNC_GPIO)` and `esp_rom_gpio_connect_out_signal(EXT, cfg.sig_out, false, false)`. In `port_tx_close`, before `rmt_del_channel`, reconnect the pad to the plain GPIO output signal (`esp_rom_gpio_connect_out_signal(EXT, SIG_GPIO_OUT_IDX, false, false)`, index 256) and `gpio_set_level(EXT, 0)`. Cost: no extra RMT channel, no extra memory, the same encoder and the same transmission, so the pads carry the same internal signal by construction. The remaining skew is the pad and matrix delay, in the order of nanoseconds (INFERRED from the ESP-IDF source read above and the general description of the GPIO matrix in the ESP32-S3 TRM, which was not re-read here; not measured). Trade-off: it relies on the pad still being routed to the RMT signal when read back (it is, right after the driver's own routing) and on a ROM-level call that the RMT driver itself uses. If the read-back is not an RMT TX signal, the send fails closed with an I/O error and nothing is sent (no half send). A later ESP-IDF change in the driver's routing would show up in the host test of the read-back and in the bench check.

*Option B (alternative): a second RMT TX channel driven in sync.* Create a second channel on the Grove pin with its own encoder instance and start both with `rmt_new_sync_manager`. Cost: a second TX channel (the S3 has 4, and the RX learn uses a separate RX channel, so the count is not the limit), a second copy of the long-frame payload and encoder state, double the callbacks, two transmissions that start together but are not bit-locked (their carrier phase and symbol timing are independent, so same-send synchrony is genuinely at risk with B, and the owner has no instrument that measures the skew, section 8.10), and more code to clean up on each error path. It uses only public RMT API. Use it only if option A fails the bench check.

**8.5 Pin safety, power and diagnostics.**
- Order inside one send (as in `amusant_ir.c`): rail claim, then `tx_open` (channel, then the external connect), the transmission, then `tx_close` (external disconnect and low, then channel delete), then rail release. The pad therefore carries the carrier only while the rail is claimed. A pad driven high while the module has no supply could back-feed it through the input protection; the order above prevents that.
- Idle state: after `tx_close` the Grove pin is a GPIO output held low, so the transistor driver is off if the rail stays on after a failed release (the release is retried and the fault latched, ADR-6). With the gate on, the pin is also driven low at boot (decided in section 8.11): a built-in-receiver learn claims EXT_5V without any send (`amusant_ir.c`, learn path, `port_rail_claim`), so the modules can be powered while no send has configured the pin, and a floating transistor input should not be left to pick up noise.
- Wired fault: a cable that shorts S1 to the 5 V pin would put 5 V on a 3.3 V pad. An optional series resistor in the S1 line limits that fault current. The right value depends on the module's input network, which is UNVERIFIED without the schematic. The ESP32-S3 pad drive of two transistor bases in parallel is also UNVERIFIED; measure the pad voltage with both modules connected.
- Power: the modules take V from the Grove 5V pin, so they are powered only while a send holds the rail, with no new rail code. The bench rule in `docs/v2/gate-g1.md` ("nothing on Grove") is relaxed by task 21 for passive load modules only; the board's refusal when the PMIC reports a source on 5VINOUT (`amusant_board_rail_claim`) stays.
- Measurement (sampling during the send, requirement 4.13(d)). The existing `vout5_mv` field is read only around an RX learn (`pmic_snap` in `port_rail_claim`, `port_rx_open`, `port_rx_close`; printed by `put_pmic` in the learn and dump summary). A single read near the end of a send can miss a sag during the transmission, so task 21 adds a sampler. Waiting a fixed 20 ms and then taking the lock cannot guarantee an interval of 20 ms or less, so the acceptance is on measured timestamps and not on the schedule.
  - Timestamps. Each sample records `esp_timer_get_time()` when the read returns. The rail-on time is the existing `s_rail_on_us` (set when the claim succeeds); the rail-off time is taken just before the release call.
  - Reported per send (wired send summary and diagnostic snapshot, never in the Muse reply): `samples` (count), `vout5_min_mv`, `gap_max_us`, and where the largest gap was (`on_first`, `between` or `last_off`). The gaps are: rail-on to the first sample, each pair of consecutive samples, and the last sample to rail-off.
  - Pass. `samples` above 0, `gap_max_us` at most 20000 and `vout5_min_mv` at least 4600. A send with `gap_max_us` over 20000 is a failed measurement: (d) is NOT MET unless the multimeter fallback covers the session. It never passes silently. A failed read or a lock wait that times out adds no sample, so it lengthens a gap and is caught by the same rule.
  - Schedule that can meet the limit. The send task takes the first sample immediately after the claim, slices the TX wait into `rmt_tx_wait_all_done` waits of 10 ms (the period) with one sample after each slice, and takes a last sample after the transmission is done and before the release. Each sample takes the board lock with a timeout of 5 ms, reads the 5VOUT ADC register pair and releases the lock. Expected lock hold: one register-pair read on I2C, a few hundred microseconds up to about 1 ms (INFERRED from the I2C clock and the few bytes on the bus; the timestamps measure it). Expected worst gap: 10 ms slice + up to 5 ms lock wait + about 1 ms read, about 16 ms, under 20 ms. If another holder keeps the board lock for more than 5 ms (for example a PMIC read-modify-write by display or amplifier code; its hold time was not measured, UNVERIFIED), the sample is missed, the gap becomes 25 ms or more and the send fails the measurement. The answer to that is the multimeter fallback or a shorter hold in the other code, not a longer limit.
  - The PMIC's own conversion period for 5VOUT is UNVERIFIED (not read). The gap limit bounds the time between reads. Consecutive samples can be equal if the converter is slower than 10 ms, and the minimum is the minimum of the reads, not a proven minimum of the rail.
  - The repeated-wait pattern (a sliced `rmt_tx_wait_all_done`) is INFERRED from the ESP-IDF RMT API and is checked when the firmware is built, with the existing deadline of 1000 ms for NEC and 1500 ms for a long frame.
- ADR-6 and the waveform. The sample is a read of the 5VOUT ADC register pair, not a read-modify-write, and it takes the board lock like every PMIC access. It must not delay the rail release: the sampler stops before the release and holds the lock only for one read. Whether an I2C read in the send task disturbs the RMT waveform is an assumption (INFERRED, UNVERIFIED): the RMT transmits from the peripheral with its 48-symbol block refilled from an interrupt, and the shortest symbol is 400 us, so a read of a few hundred microseconds in task context should not change it. Requirement 4.13(b) verifies it: the capture is made with the sampler on and compared with the decode of the same frame from a run without it. If the waveform differs, the fallback is the multimeter of 4.13(d).
- Threshold. Minimum `vout5_mv` at least 4.6 V on every send of a session of at least 10 sends that includes at least 3 AC344 long frames, no `reset:brownout` in the reset cause, and on every send a sample count above 0 and a maximum gap of at most 20 ms. Reasoning: the vendor page gives 4.88 V at 0.38 A as the loaded Grove figure; 4.6 V leaves 0.28 V under it for the ADC tolerance (UNVERIFIED) and the 38 kHz burst ripple, while the modules accept 3.3 to 5 V and the built-in receiver 2.5 to 5.5 V (`docs/v2/ir-service.md` 2.1), so a reading under 4.6 V means a load beyond the vendor's loaded point and not a module failing. The real risk is the shared supply: a brownout reset of the whole device, which the reset cause shows. A minimum between 4.5 and 4.6 V is recorded as a FAIL; the owner may lower the limit afterwards with reasoning, as a recorded change, not silently.
- Fallback. If the reads cannot run during a send, the owner measures the Grove red pin against GND with a multimeter in min-hold mode over the session, records the meter model and its min-hold response time (a slow meter is weak evidence and is recorded as such), and the same 4.6 V limit applies. With neither measurement the requirement is NOT MET.

**8.6 Failure modes.**

| Case | Behavior |
|---|---|
| A module is unplugged or fails | No effect on the firmware or its result. `sent` still means the RMT operation succeeded, never that the appliance reacted (4.4). The firmware cannot see the module (no current sense) |
| Read-back of the RMT signal fails | The send fails closed (I/O error), nothing is transmitted, rail and channel are released |
| Rail denied, busy or faulted | Refused as today, before any pin access |
| Cancel, timeout, preemption, task failure after the external connect | `tx_close` disconnects the pad and drives it low, then the rail is released. A failed release keeps the claim and the pin stays low |
| Rail droop with two modules plus the built-in LED | Possible if the combined load nears the vendor 0.38 A figure. Acceptance 4.13(d) samples `vout5_mv` during every send and checks the reset cause. If a brownout occurs, the options are one module or a changed design, not a silent workaround |
| The gate is off | No code for it is linked and GPIO9 is never touched by it (4.9). GPIO10 belongs to the gate of 4.14 and is never touched by this one (section 8.11) |

**8.7 Wiring.** Both modules' S1 go to Grove G9 (fixed, section 8.11), V to Grove 5V, G to GND. No hub is needed: a breadboard row, a WAGO connector or Dupont splitters join the lines. A passive hub (one that only joins the lines) would work. An active hub of the M5Stack PbHUB type, which has a microcontroller that switches channels, cannot carry a 38 kHz RMT output (OWNER research, UNVERIFIED here).

```text
 StickS3 Grove (HY2.0-4P)   Grove-to-Dupont    joined with a breadboard row,       CIRCUS Pi IR modules
 (colors INFERRED, see 8.3) cable + extension  WAGO or Dupont splitters

 Red    5V  (EXT_5V) -------- red ----------+-------------------------+-- V   module A (TV)
                                            '-------------------------+-- V   module B (A/C)
 Black  GND ----------------- black --------+-------------------------+-- G   module A
                                            '-------------------------+-- G   module B
 White  G9   (fixed pin) ----- white  -------+-------------------------+-- S1  module A
                                            '-------------------------+-- S1  module B
 Yellow G10 ----------------- yellow (not part of this wiring: G10 is the external receiver input of task 23, section 10)

 GPIO46 (built-in LED, unchanged) is not on this connector.
 EXT_5V is on only while a send holds the rail. No hub, no external power.
```

**8.8 Rejected for RX: M5Stack Unit IR (U002).** Its receiver, an IRM-3638T, runs from 5 V with a 4.7 kohm pull-up of OUT to 5 V, so the signal line idles at 5 V, above what an ESP32-S3 GPIO tolerates (M5 schematic `ir_sch.JPG` in the `m5-docs` repository; OWNER research, not re-read here). It is also out of stock. Its TX side, an SS8050 driven through 1 kohm with about 23 mA of LED current, would be safe to drive from a GPIO (same source, not re-read). Learning keeps using the built-in receiver (task 20). A 3.3 V-safe external receiver is task 23 (section 10, requirements 4.14 and 4.15); it is not part of task 21's firmware, but task 21's waveform check uses it (section 8.10).

**8.9 Test plan.**
- Host tests, with a fake pin port (counters for connect, disconnect and level): the gate off makes no pin call; every send path (menu preset, NEC record, built-in long frame, authorized Muse `ir.send`) calls connect once after `tx_open` and disconnect once in `tx_close`; failure injected after the connect (channel enable fails, transmit fails, timeout, cancel, preemption) still disconnects and ends low; a denied or busy rail makes no pin call; a read-back that is not an RMT TX signal fails the send with nothing transmitted; the pin is only ever 9 (a fixed constant with a static assertion; there is no Kconfig pin choice) and never 10, 42, 46, 11 or 12; the four gate combinations of section 8.11 each have a host test in which the fake pin port fails on a call to a pin the gate does not own.
- Config-rule test in `tests/v2/test_v2_tooling.py`, in the style of `test_rail_allowed_is_rejected_in_every_variant`: `v2_tools.py check_config` rejects `CONFIG_AMUSANT_IR_EXT_TX=y` in every variant whose overlay does not also turn the rail on, and the gate is on the IR must-stay-off list. The gate is enabled only in `config/sdkconfig.muse-amusant-v2-rail`, so only `BetaRail` carries it (decision of the council round 1, R1-3). No new variant is added, so `AGENTS.md` invariant 4 (only `BetaRail` sets the rail) and invariant 11 (one variant contract) are unchanged. The firmware PR adds the Kconfig entry, the symbol rule and the tests together, as invariant 11 requires. One config-rule test per combination of the two Grove gates is listed in section 8.11.
- Post-build `v2_tools.py report`: the gates-off variants link no external-emitter symbols.
- Host tests of the sampler (fake PMIC port, fake clock, fake second holder of the board lock): every send path takes timestamped samples; the reported `gap_max_us` equals the largest of rail-on to first sample, consecutive samples, and last sample to rail-off; with the 10 ms schedule and a lock wait of up to 5 ms the maximum gap is at most 20 ms; a second holder that keeps the lock for 15 ms makes the maximum gap exceed 20 ms and the send is reported as a failed measurement; the minimum and the count are reported; a failed read or a lock timeout adds no sample (a count of 0 is a failed measurement) and does not change the `sent` result; the sampler is stopped before the rail release; and no sample is taken without a rail claim.
- Hardware (owner-run, 4.13 (a) to (d)): see section 8.10 for the procedure. UNVERIFIED until run, and NOT MET if (b) or (d) cannot run.

**8.10 Waveform check with the external receiver (requirement 4.13(b)).** The owner has no logic analyzer and no oscilloscope (owner constraint, 2026-12-23). The device-side AC344 waveform has never been measured (`docs/v2/ir-tx-presets.md` 10.2, `docs/v2/gate-g1.md` section 6): the host tests check routing, order and cleanup, and compare the generator with a host reference expander, not the RMT output. The external receiver of task 23 is the instrument.
- Method. A wired-only bench step of task 21, an extension of the existing `amusant.ir` bench word (invariant 9: the new argument needs the wired-only check and a `BleAllowListTests` case; no new word is added). It exists only in a build with both gates on (section 8.11). It is one IR transaction in two phases: arm the RX capture on GPIO10 first, then run the normal send of a stored record or preset (rail claim, `tx_open`, transmit, close, release), then print the captured raw timings, the decoded NEC frame or the 43 AC344 bytes, and the comparison against the sent frame. The one-transaction rule stays: the capture is a phase of the send, not a second concurrent transaction. A remote request cannot start it.
- Setup. The receiver module sits 30 cm or more in front of the emitter under test (vendor guidance, section 10.7), aligned. The other emitters are covered with opaque tape: first the built-in LED alone, then each external emitter alone. For each of the three emitters, send the NEC record and the AC344 ON frame, at least three times each, and keep the printed comparison.
- Scope: the envelope of each path, one path per send (R2-1). Each capture leaves one emitter uncovered, so (b) verifies the envelope of that path on its own. It cannot verify that the paths are in step within one send (requirement 4.10): the receiver sees one path per send and the owner has no instrument that resolves a skew of microseconds. Same-send synchrony is therefore recorded as UNVERIFIED (4.13). With option A the pads carry the same internal signal by construction (INFERRED from the ESP-IDF source of section 8.4 and the general description of the GPIO matrix in the ESP32-S3 TRM, not re-read, not measured). With option B synchrony is genuinely at risk. Decision: the per-path envelope is the acceptance scope. Same-send evidence was weighed and not made a criterion, because the one receiver cannot distinguish a good result from a skew of a few microseconds (next bullet).
- Optional supporting capture (not a pass criterion). With the built-in LED covered, aim the one receiver at both external emitters at about equal distance, and capture the NEC frame and the AC344 frame at least three times each with the same comparison. A clean decode indicates that the carriers are not near antiphase: at equal amplitude a skew of half the 26 us carrier period (about 13 us) would cancel most of the 38 kHz component, while a 1 us skew changes the summed amplitude by under 1 % (2 cos(pi x 38 kHz x 1 us) = 1.986, so 0.7 %). It also indicates that the envelopes are not offset by a large part of the receiver's own 100 to 250 us uncertainty. It does not prove microsecond or sub-microsecond synchrony, and a nearer emitter can hide a weaker one, so exact synchrony stays UNVERIFIED whatever this shows. If the combined capture fails to decode while each path decodes alone, record it as a FAIL of the supporting check and move from option B to option A.
- Comparison. As in 4.13(b): NEC address and command equal, AC344 43 bytes equal (LSB first), every mark and space within the larger of 20 % and 150 us of nominal, gap about 100 ms where visible. The 20 % and 150 us values are a starting point: an IR demodulator lengthens or shortens marks by roughly 100 to 250 us (INFERRED from typical 38 kHz receiver datasheets; the IRM-3638N3 datasheet was not read, UNVERIFIED). Set the values in the run record before the run.
- Two sources of error to record. The capture sees the demodulated envelope and not the carrier, so a wrong carrier frequency would show only as a failure to decode, not as a number. The sampler of 8.5 runs during the same send, which is why the run is repeated once with it off.
- Outcome. If the capture cannot run, 4.13 is NOT MET. If it runs and (b) passes for the built-in LED and both external emitters, the observation "A/C waveform NOT MEASURED" is closed for the encoder (carrier excepted), with same-send synchrony of the paths still recorded UNVERIFIED. Open observations of G1 (`docs/v2/gate-g1.md` section 6): brownout UNRESOLVED (task 21 part (d) adds the missing send-time measurement, so it may close or confirm it); A/C waveform NOT MEASURED (tasks 21 and 23 together close it, through (b)).

**8.11 Grove pin ownership and states (requirements 4.9, 4.12 and 4.14).** Each Grove signal pin belongs to exactly one gate, and neither gate touches the other's pin.
- `CONFIG_AMUSANT_IR_EXT_TX` owns GPIO9 only. `CONFIG_AMUSANT_IR_EXT_RX` owns GPIO10 only. Both pins are fixed constants (no Kconfig pin choice, no runtime selection), and a static assertion checks that they differ. The code of a gate has no reference to the other gate's pin. A gate that is off links no code and makes no call for its pin.
- The 8.5 decision on the boot state is made: with the TX gate on, GPIO9 is driven low at boot, and again when a rail claim succeeds for any transaction (a built-in-receiver learn also holds EXT_5V and powers the modules). With the RX gate on, GPIO10 is not touched at boot: it stays at the chip default (an input) until a learn opens the RMT RX channel, and it is never an output.

| TX gate | RX gate | Boot | Send (rail claimed) | Learn with the built-in receiver (rail claimed) | Learn with the external receiver (no rail claim) | Idle and every error path |
|---|---|---|---|---|---|---|
| off | off | G9 untouched, G10 untouched | G9 untouched, G10 untouched | G9 untouched, G10 untouched | not available | G9 untouched, G10 untouched |
| on | off | G9 output-low; G10 untouched | G9 RMT TX (carrier); G10 untouched | G9 output-low; G10 untouched | not available | G9 output-low; G10 untouched |
| off | on | G9 untouched; G10 unconfigured (chip default input) | G9 untouched; G10 unconfigured | G9 untouched; G10 unconfigured | G9 untouched; G10 RMT RX input | G9 untouched; G10 back to an unconfigured input (channel deleted, pin reset), never an output |
| on | on | G9 output-low; G10 unconfigured | G9 RMT TX; G10 unconfigured, except in the send-and-capture bench step of 8.10, where G10 is an RMT RX input armed before the send | G9 output-low; G10 unconfigured | G9 output-low; G10 RMT RX input | G9 output-low; G10 back to an unconfigured input |

Error paths, by gate:
- TX gate on. The connect or the read-back of the RMT signal fails: the send fails closed with an I/O error, nothing is transmitted, G9 stays low. Cancel, timeout, preemption or task failure after the connect: `tx_close` reconnects the pad to the plain GPIO output signal and drives it low, then the rail is released; a release that fails keeps the claim (ADR-6) and G9 stays low. A boot-time failure to configure G9: the gate marks itself failed, logs it, and every send fails closed with an I/O error before any transmission (no half send on the built-in LED alone). A reboot at any point returns the pins to the chip default, and the gate drives G9 low again at boot.
- RX gate on. A failure to open the channel, a cancel, a timeout, noise or a bad frame: the channel is deleted, GPIO10 is reset to an unconfigured input, nothing is saved, and no output direction or output signal is ever set on it (host test).
- Neither gate calls any function on the other gate's pin on any path. In the send-and-capture step, the RX gate's code arms G10 and the TX gate's code sends on G9; each only touches its own pin.

Config-rule tests (`tests/v2/test_v2_tooling.py`, firmware PR, one per combination):
1. TX off, RX off: accepted in every declared variant; the post-build report finds no symbol of either gate.
2. TX on, RX off: `check_config` rejects `CONFIG_AMUSANT_IR_EXT_TX=y` in every variant whose overlay set does not also turn the rail on; accepted only in `BetaRail`; no RX symbol linked.
3. TX off, RX on: `check_config` rejects `CONFIG_AMUSANT_IR_EXT_RX=y` in every variant whose overlay set is not the rail overlay's; accepted only in `BetaRail`; no TX symbol linked, and G9 is never referenced.
4. TX on, RX on: accepted only in `BetaRail`; a host compile with the two pin constants made equal fails the static assertion.
Also: `CONFIG_AMUSANT_IR_LEARN_LONG` (section 11.7) is rejected without `CONFIG_AMUSANT_IR_EXT_RX` or `CONFIG_AMUSANT_IR_STORE`, and outside the rail overlay.
Host pin tests, once per combination, with a fake pin port that records the pin number of every call and fails the test on a call to a pin the gate does not own: the per-phase states of the table above, including every error path listed.

### 9. Device-initiated events to Muse (task 22, investigation, done)

Finding: see [`docs/v2/muse-device-events.md`](../../../docs/v2/muse-device-events.md). Owner decisions recorded 2026-12-23: tasks 8, 11 and 12 are cancelled.

Requirement 12. This is a note, not a design. The current design assumes no device-to-Muse push: "No device-to-Muse event push is assumed: local event engine works offline, on-demand reads are the first integration" (section 5), and requirement 6.6 forbids inventing one. Task 22 checks whether the SDK already has a supported mechanism.

Starting points seen while preparing this note, not findings and not verified beyond what is quoted:
- `protocols/DEVICE.md` lists `events` among the fields of `capabilities.devices[]` in the `device.guide` result, and says that describing them does not read sensors or operate hardware. It does not say, in the text read, who receives such an event or how.
- That `capabilities` object is generated by apps-enabled ESP32 builds (`protocols/DEVICE.md`), and this project's build does not enable apps (`MUSE_WASM_APPS` is off in every variant, `docs/v2/build-baseline.md`). So the field may not be produced at all on this image.
- The BLE path has unsolicited device-to-client messages (for example a speaker volume change reported without being asked, `esp32/AGENTS.md`). That is a client protocol, not a path to the Muse agent.
- `esp32/main/noise_control.cpp` has `noise_ctrl_send_command_result` (an answer to a command Muse sent) and `noise_ctrl_req_open` (a request opened by the device). What the second one reaches is covered in the deliverable, section 2.1.

The deliverable is [`docs/v2/muse-device-events.md`](../../../docs/v2/muse-device-events.md), with the answer, the citations, the confidence and the recommendation for tasks 8, 11 and 12. The answer was "no push" for sensor and motion events, and the owner cancelled 8, 11 and 12 on 2026-12-23 (the document would have named the event, its limits and the policy it needed if the answer had been "yes", requirements 3.4, 6.3).

### 10. External IR receiver on Hat2 3V3 and Grove G10 (task 23)

Requirements 4.14 and 4.15. **Merged via PR #13 (`8eeb495`, `BetaRail` only; task 21 external TX subsequently merged via PR #12 `e308569`).** Core bench PASS on `BetaRail-extio3` (commit `02b387a`, which also includes task 21 TX; no separate RX-only firmware build was run). Remaining NOT RUN items: multimeter readings (steps 1, 2, 13; wired by housing silkscreen, owner-accepted risk), ~10 cm contrast, learn with speaker amp active (`busy`), full 10x replay checklist, and non-rail gate-off check (`docs/v2/ir-ext-rx.md`). Labels as in section 8. "OWNER-REPORTED" covers the product listing and photo the owner supplied. The words "schematic" and "K150 V0.6" below mean the vendor schematic named in `docs/v2/ir-service.md` section 2.1.

**10.1 Why.** The built-in receiver path has a marginal output level (a 10 k / 20 k divider after the receiver, `docs/v2/ir-service.md` 2.1 and 13), so standard NEC learn fails on the tested unit and task 20 recovers codes from pulse intervals over about 8 to 10 presses. An external module with a clean 3.3 V demodulated output should decode standard NEC in one or two presses. It is also the instrument for the waveform check of task 21 (section 8.10), because the owner has no logic analyzer or oscilloscope.

**10.2 Hardware.** One CIRCUS Pi IR receiver module (icshop SKU 368112100006): an IRM-3638N3 receiver (38 kHz), 3.3 to 5 V supply, silkscreen S1, V, G (listing and photo, OWNER-REPORTED). The board also shows R1 to R3, C1, C2 and an indicator LED D1 with R1, values unreadable from the photo. The module schematic and the IRM-3638N3 datasheet were not read for this change: the module's output stage, its pull-up and the LED current are UNVERIFIED.

**10.3 Wiring.**

| Module | Connects to | Why |
|---|---|---|
| V | StickS3 Hat2 pin 13, `3V3_L2` | 3.3 V supply, so S1 never exceeds 3.3 V |
| G | GND (Hat2 pin 1 or the Grove black pin; same ground) | common ground |
| S1 | Grove yellow, G10 (GPIO10) | demodulated output into an RMT RX input (owner-verified Seeed cable; trace by `PORT.A` pinout, not color alone) |

The module's S1 is pulled up to the module's own V (OWNER-REPORTED, INFERRED from the usual module design). With a 3.3 V supply the output never exceeds 3.3 V, so it is safe for an ESP32-S3 GPIO. **Never power the module from the Grove 5 V pin while S1 is on a GPIO**: S1 would idle at 5 V. If it must ever be powered from 5 V, the documented alternative is a Schottky diode in the S1 line with its anode on the GPIO side and its cathode on S1, plus a pull-up from the GPIO to 3.3 V, so that the GPIO sees a low through the diode and is held high by the pull-up while S1 is at 5 V (INFERRED, not planned, bench check first).

Pin map (M5Stack StickS3 page, https://docs.m5stack.com/en/core/StickS3, "PinMap", read 2026-12-23, VERIFIED web page): Hat2-Bus pin numbers with a LEFT and a RIGHT column. Left: 1 GND, 3 EXT_5V, 5 Boot, 7 G1, 9 G8, 11 BAT, 13 3V3_L2, 15 5V_IN. Right: 2 G5, 4 G4, 6 G6, 8 G7, 10 G43, 12 G44, 14 G2, 16 G3. Grove (owner-verified on Seeed cable, 2026-12-26): black GND, red 5V, **white G9, yellow G10** (always trace by `PORT.A` pinout). The neighbours of pin 13 in its column are BAT (pin 11, a battery voltage up to 4.2 V) and 5V_IN (pin 15), so a one-hole slip puts more than 3.3 V on the module and on S1. **Before connecting, measure with a multimeter, with the StickS3 on: 3.3 V between pin 13 and GND.** Record the reading. Connect V and G first, then check that S1 idles at no more than 3.3 V against GND, then connect S1 to G10. The owner confirmed that the 2x8 header is exposed on the top and that the 3V3 hole is marked on the board.

**10.4 Not on this page.** Which physical end of the header is pin 1 is not stated on the page text (UNVERIFIED). Use the silkscreen of the 3V3 hole the owner found and the multimeter check, not the number alone.

**10.5 Schematic findings for `3V3_L2` (K150 V0.6, 2025-11-11).** Source: the PDF at https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/K150_Stick_S3_PRJ_V0.6_20251111_2025_11_17_16_10_24.pdf, linked from the vendor page as "StickS3 Schematics PDF". The fetch tool used for this change cannot read PDFs, so the findings below come from the text that PyMuPDF extracted from that same PDF during the task 7 preparation (`.cache/v2/schem`, git-ignored, `docs/v2/toolchain.md`), read again for this change. Chinese labels are paraphrased. Only text labels were read; no sheet image was inspected, so a net drawn without a label is not seen.

| Question | Finding | Label |
|---|---|---|
| Does `3V3_L2` reach Hat2? | Yes. The Hat2 block carries a note that it includes 5VIN, 5VOUT and 3V3, and the `3V3_L2` net appears on the Hat2 power group and on the 24-pin board-to-board connector | VERIFIED (text labels of the extraction) |
| When is it powered? | The power-network table has switches L0 to L3B. L0 is always on, L1 turns on automatically at power-up, and L2 is switched by the net `3V3_L2_EN` (from the PMIC side). The power-mode table lists L2 as "All ACTIVE". Notes say the PMIC opens the L2 switch on one wake path and closes the L2, L3A and L3B switches on the standby and shipping paths | VERIFIED for the labels. The state after boot with this firmware is INFERRED: it is on while the device runs in the active mode. The M5Stack StopWatch power page says that after M5PM1 power-up L1, L2 and L3A are enabled (another product, https://m5stack.oss-cn-shenzhen.aliyuncs.com/resource/docs/static/pdf/static/en/arduino/stopwatch/m5pm1_m5ioe1.pdf), which agrees but is not a StickS3 source. The pinned SDK's StickS3 board code has no `L2` enable or `3V3_L2` reference (searched, `esp32/` of the pinned checkout, read-only), so the firmware does not change it. Not measured |
| Current limit | The sheet carries annotations "DCDC 600mA" (JW5712) and "LDO 500mA" (CM1801). `3V3_L2` also feeds the L3B LDO and the rest of the 3.3 V system, so the Hat2 pin has no budget of its own in the text | UNVERIFIED for the Hat2 pin. INFERRED: the module's draw (a receiver of a few mA plus the indicator LED, whose current is unknown) is small against a 600 mA converter that the whole device shares |
| Which end of the header is pin 1? | The text extraction has no footprint or pin-1 mark for the Hat2 header | UNVERIFIED |

Consequences. (1) `3V3_L2` is not the EXT_5V rail, so an external-receiver learn needs no EXT_5V claim, no boost and no rail release if the INFERRED "on while active" holds. (2) The module draws current for as long as `3V3_L2` is on, also when no learn runs; the idle increase is NOT RUN and falls under the 10 % review rule of requirement 2.6. The owner can unplug the module when not in use. (3) If `3V3_L2` were off in some state, a learn would see no signal; the first bench step is to measure it with the firmware running.

**10.6 Firmware design notes (spec only).**
- Gate `CONFIG_AMUSANT_IR_EXT_RX`, default n, enabled only in `config/sdkconfig.muse-amusant-v2-rail` (`BetaRail` only, no new variant; invariants 4 and 11 unchanged). The firmware PR adds the Kconfig entry, symbol rule and tests together.
- GPIO10 is an RMT RX input. Input with no pull, or with the internal pull-up if the bench shows the module has no pull-up of its own. Never an output: a host test asserts that no output direction or output signal is ever set on it. This gate owns GPIO10 only and never touches GPIO9 (section 8.11). A build-time assertion makes the two fixed pins, GPIO9 (emitter, task 21) and GPIO10 (receiver), distinct.
- ADR-6. An external-receiver learn takes no EXT_5V claim and does no PMIC read-modify-write for the receiver, so ADR-6 is not involved in the capture itself. It is involved in two places only: the speaker-amplifier exclusion (it clears the amp enable bit in the PMIC under the board lock, `docs/v2/ir-service.md` section 3, ownership map), if it is kept; and a send-and-capture run (section 8.10), whose send half claims the rail as any send does.
- Amplifier. The vendor note "turn the speaker amplifier off while receiving" is written for the built-in receiver, whose input is shared with the board. Whether it applies to a separate module on another pin is UNVERIFIED. The first build keeps the existing exclusion (it is already implemented and learn is a silent local flow). A bench run with the amplifier on may relax it, with evidence.
- Decode. The standard NEC decoder is used on the demodulated active-low signal. With a clean level one or two presses should suffice (target, not shown). The built-in receiver with interval decoding (task 20) stays the fallback and is not removed.
- One IR transaction at a time, the lease and deadline rules, and the local-only learn rules of 4.3 and 4.7 are unchanged. Muse cannot start a learn.

**10.7 User guidance: keep the remote and the receiver at least 30 cm apart.** The vendor page says to align the transmitter and the receiver and to keep them at least 30 cm apart, and that a shorter distance can give abnormal reception (https://docs.m5stack.com/en/core/StickS3, "Infrared Reception Notes", VERIFIED web page). The same applies to the external module (INFERRED: it is the usual saturation effect of a receiver in front of a strong emitter). This is a guidance item for learning with either receiver. The UI prompt of the learn screen should say so after the owner's test (see task 20).

**10.8 Test plan.**
- Host tests, with a fake pin port: the gate off makes no pin call; the external learn makes no rail claim and no EXT_5V lease; GPIO10 is only ever configured as an input; no call from this gate touches GPIO9, with or without the emitter gate; GPIO9 and GPIO10 are distinct; cancel, timeout, noise, a bad frame and a non-NEC signal leave nothing saved and the next learn works; the capture path does not accept a remote request. Config rule in `tests/v2/test_v2_tooling.py` in the style of `test_rail_allowed_is_rejected_in_every_variant`: the gate is rejected in any variant whose overlay does not also enable the rail overlay's IR set.
- Hardware (owner-run): the multimeter steps of 10.3 and the measured `3V3_L2` with the firmware running (recorded); three independent learns of an owner-provided NEC remote, with presses per learn; save, reboot, load; ten replays; cancel; timeout; a non-NEC remote reported as unsupported; a learn at about 10 cm and at 30 cm or more, to test the distance hypothesis (also for the built-in receiver, see task 20); idle current with and without the module if a meter is available.

### 11. Learned long frames stored on the device (task 24)

Requirements 4.16 to 4.19; owner-approved 2026-12-23 (Amendment B). **Merged via PR #15 (`460dd11`, 2026-12-27); implemented and hardware-bench verified on `BetaRail-learnlong1` (`1eeae9b`; [`ir-learn-long.md`](../../../docs/v2/ir-learn-long.md)).** Labels as in section 8.

**11.1 What is approved and what is not.** The owner approves learning A/C-style long frames from the owner's own remote through the external receiver (task 23), storing them on the device, and sending them from the menu or by an authorized Muse `ir.send` of the stored record. The safety rules stay: the capture comes only from the device's own receiver during a local, owner-initiated learn; Muse cannot learn, upload or supply waveforms, bytes or timings; no sweeps; bounded storage per record and in total; Muse send only with the per-record permission, default off. `AGENTS.md` invariant 5 is edited accordingly. Why the external receiver: the built-in receiver cannot hold a full A/C frame, and only bytes 0 to 16 of the owner's remote were ever captured (`docs/v2/ir-tx-presets.md` 10.2).

**11.2 Capture design: decoded bytes or a bounded raw record. Recommendation: decoded bytes for known protocols first; raw later, if ever.**

| | Decoded bytes (recommended first step) | Bounded raw timings (later option, not approved) |
|---|---|---|
| What is stored | protocol id, length, payload bytes (AC344: 43 bytes) | the mark and space durations |
| Size for one AC344 frame | 43 B plus a few bytes of header | about 346 pairs (1 header, 344 bits, 1 stop mark) x 4 B = about 1.4 KB |
| Replay | through the same built-in encoder path as the presets (header, bytes encoder, stop), so the waveform is the protocol's own and not a copy of what the receiver saw | would replay what the receiver saw, errors included |
| Validation | protocol rules: header, bit timings, length, checksum where defined | timing ranges, count and duration only |
| Safety fit | a closed set of protocols; nothing arbitrary can be replayed, which matches invariant 5 | any waveform could be stored and replayed, which widens what invariant 5 was written to prevent |
| Cost | one decoder per protocol; unknown protocols are not learnable | one generic path |

NVS budget (computed; the store is the two-slot `amusant_ir` blob in the 48 KiB `nvs` partition, 1,386 usable entries, 32 B per entry, a commit peaks at twice the image; `docs/v2/ir-store-ui.md` section 2). The built-in image is 596 B. Decoded: at most 4 learned records of at most 64 payload bytes add about 4 x (64 + a header of about 40) = about 0.4 KB to the image, so the image stays under about 1 KB (INFERRED; the layout is decided in the firmware PR and bumps the store schema). Raw: 4 AC344 records are 4 x 1.4 KB = about 5.5 KB, which is 173 entries, about 346 at a commit peak, or about 25 % of the usable entries before the reserve rule, against about 3 % for the decoded form.

**11.3 Validation on capture.** Before anything is kept: protocol carrier 38 kHz (the module demodulates only near 38 kHz, so other carriers are not learnable); marks and spaces within the protocol's plausible ranges; capture window at most 1 s (AC344 is about 540 ms on air with its gap); at most 400 pairs (AC344: 346); the protocol length (43 bytes) and its checksum where it has one; repeat frames and noise rejected as for NEC; a transient RX buffer of about 1.4 KB for the learn only, freed on every path. A capture that fails is shown as such and nothing is saved. The learned bytes are shown only as a protocol and length, never as an address or label that identifies the household.

**11.4 Send path.** A learned record has a new frame variant next to the NEC and the long-reference variants. The send resolves the protocol to the built-in encoder (section 6.3 of `ir-tx-presets.md`) with the stored bytes in place of the built-in payload. Validation happens before any lease or rail claim, as for the references: a protocol that this image cannot encode answers `unsupported`. The device menu and Muse `ir.send` submit the same broker action; the Muse permission bit is per record and defaults to off; the rate limit, leases, rail claim and release (ADR-6) and the external emitters of task 21 are unchanged.

**11.5 Rollback.** Firmware that has this change skips an unknown record kind per record (`ir-tx-presets.md` 6.6). **However, once any write runs under `CONFIG_AMUSANT_IR_LEARN_LONG=y`, the store blob is upgraded from schema 1 (`596 B`, `buf[4] == 1`) to schema 2 (`868 B`, `buf[4] == 2`).** Deleting individual learned long-frame records clears their sidecar slots but keeps the blob at `868 B` and `buf[4] == 2`, so deleting learned records does **not** make the blob readable by schema-1 firmware. On schema-1 firmware (`CONFIG_AMUSANT_IR_LEARN_LONG=n`, including `main`, PR #12, PR #13, and pre-PR #7), `amusant_store.c:read_slot()` passes `sizeof(st->buf) == 596` to `nvs_get_blob()`, so the `868 B` blob fails the oversized check first (`ESP_ERR_NVS_INVALID_LENGTH` → `AMUSANT_INVALID` → `SLOT_INVALID` → **`AMUSANT_STORE_DAMAGED`**) *before* `amusant_store_decode()` ever inspects `buf[4]` (it does **not** report `AMUSANT_STORE_INCOMPATIBLE` / `Store newer`). Under `AMUSANT_STORE_DAMAGED`, a fresh save (`id == 0`) starts afresh (`count = 0`) and **overwrites existing NEC records**. To roll back to any schema-1 firmware, restore the pre-upgrade flash backup (e.g. `pre-learnlong1.bin`) or wipe and re-learn on the older firmware.

**11.6 Test plan.** Host tests: a valid AC344 capture (synthesized from the generator's bytes) decodes to the same 43 bytes; each of too long, too many pairs, wrong carrier protocol, bad timing, bad length and bad checksum is refused and nothing is saved; the per-record and total caps refuse the next save; a learned record is sent through the same path as a built-in frame (fake RMT ops table); `ir.send` of a learned record needs the per-record permission and does nothing when it is off; no Muse command and no BLE word can start a learn or supply bytes (`BleAllowListTests`); an unknown kind is skipped and kept byte for byte; the owner wipe clears learned records. Hardware (owner-run): learn the Hitachi ON and OFF frames from the owner's RF09T1 remote through the external receiver, store them, send them from the menu and from Muse (permission on), the air conditioner actuates, and the learned bytes are checked against the generator bytes by the decision procedure of requirement 4.19 (checks C1 to C5; it alone defines pass and fail, and it needs the learned frames, so it runs after the firmware exists). UNVERIFIED until run.

**11.7 Gate, and the first step of task 24 (go/no-go).**
- Gate `CONFIG_AMUSANT_IR_LEARN_LONG`: default n; `depends on AMUSANT_IR_EXT_RX && AMUSANT_IR_STORE`; enabled only in `config/sdkconfig.muse-amusant-v2-rail`, so `BetaRail` only, with no new variant (`AGENTS.md` invariants 4 and 11 unchanged). It owns no pin: the capture uses GPIO10 under the RX gate. `v2_tools.py check_config` rejects it in a variant whose overlay does not turn it on, and without `AMUSANT_IR_EXT_RX` or `AMUSANT_IR_STORE`. A build with it off links no learned-frame code (`v2_tools.py report`). The firmware PR adds the Kconfig entry, the symbol rule and the tests together (invariant 11).
- First step, before any task 24 firmware (store schema, send path, UI): find out whether the work is worth doing. Capture the owner's own ON and OFF frames through the external receiver (task 23) as a wired bench raw dump on GPIO10 (the mechanism of `docs/v2/ir-raw-dump.md`), decode them offline into 43 bytes, and compare them with the built-in AC344 table (`ir-tx-presets.md` section 2) by the comparison part of the decision procedure of requirement 4.19 (the differences are listed; this comparison feeds the scope decision below and is not the 4.19 acceptance run). This needs a raw dump on GPIO10 with room for at least 346 pairs; whether task 23 provides it is UNVERIFIED. If it does not, the owner decides whether a capture-only slice (no store, no send) is built to get the comparison.
- Scope decision record (go/no-go; owner, in `docs/v2/gate-g1.md` or a successor record): if every learned ON and OFF byte equals the built-in preset bytes, learning adds nothing for those two frames, and task 24 only adds value for other settings (temperatures, modes, fan speeds, swing) that the table lacks. The owner then records GO (build it for those settings) or NO-GO (keep the built-in table; task 24 is recorded as not needed). If the bytes differ, list the differences and record the decision with them. This go/no-go is a scope decision about building task 24. It is separate from the pass/fail of requirement 4.19, which only its procedure decides, after the firmware exists. Until this record exists, no other task 24 work starts.

## Data Models

This section only indexes data models already defined above; the referenced subsections are authoritative.

- **Broker request/reply** — see "### 1. Action broker / policy / leases": enums `action_source_t`, `action_kind_t`, `action_status_t`. Request owns validated typed arguments, monotonic expiry, origin, request ID and session generation. Reply owns typed result; never contains secrets or unverifiable physical state.
- **IR store record** — see "### 2. IR service and bounded store": schema version, stable short ID (not a household identifier), display label (bounded UTF-8, initially <=24 bytes; validate UI truncation), protocol enum, validated NEC address/command representation, local remote-allowed bit (default false), integrity checksum/version.
- **Local rule** — see "### 6. Profiles, rules, scenes (after G2 acceptance)": trigger enum, profile, enabled bit, typed condition, action enum/argument, cooldown, schema version and integrity metadata. Profiles and scenes are defined in the same subsection.
- **Muse command arguments and payloads** — see the command table in "### 5. Official Muse command adapter".

## Resource Budget and Gates

| Resource | Working target | Test / response |
|---|---|---|
| App slot | 3968 KiB; >=512 KiB free (signed binary <=3456 KiB) | `check_sizes` and actual signed bin; if target missed, stop and identify delta; never change partition to pass |
| Feature delta planning | IR 64 KiB, BMI270 96 KiB, UI 96 KiB, resource management 32 KiB (288 KiB total initial planning envelope) | Targets, not measurements. Build feature-off / feature-on same SHA. Record other modules separately; review overage before proceeding. |
| DMA | Preserve exact upstream send reserve (historically 16 KiB); target >=32 KiB stable connected idle | Verify actual check and cap flags; sample minima during operations. Don't admit feature if it starves Link; do not conflate total and largest DMA. |
| Internal heap | Free/largest and low-water marks; no unexplained leaks/reboots | Use `heap_caps_get_free_size`, `heap_caps_get_largest_free_block`, minimum free as applicable; compare same config/phase. |
| PSRAM | Measure free/largest and peak, not just installed 8 MiB | Allocate large non-DMA buffers only with correct caps. Separate actual DMA/ISR restrictions. |
| Link register | <=8192 bytes hard limit, aim <=7168 bytes | Serialize real enabled config; host test and hardware ack. Include guide <=4096 bytes separate. |
| NVS | Bounded records, actual `nvs_get_stats`/entry overhead, protect upstream settings | Validate schema and restore; no flash writes per motion sample. |
| Power | No unused module active; proposed <=10% repeatable idle-current increase | Comparable runs; USB versus battery distinct; report missing meter as NOT RUN. |

For A/B metrics use ESP-IDF size tooling and redacted serial measurements. Sample boot, paired/reconnecting, steady idle (after 60s settling), PTT recording, playback, local tool, remote invocation, exit; run 30 enter/exit cycles and 10 reconnect/PTT cycles where feasible. Record min free/largest separately per capability, not a single total heap. If measurement method perturbs resources (e.g., logging), note it. A no-reset run doesn't prove no leak. Report baseline variance and quantify trend; owner accepts tradeoffs. A compile success is a compile success, not hardware acceptance.

## Correctness Properties

> Property-style host tests/fuzz loops are appropriate for pure validation, storage and state machines; use deterministic seeds, bounded iterations (e.g. 200 cases/property), no special framework if current tests suffice. Tests that need real peripherals are manual/bench and not marked by fakes.

### Property 1: No unauthorized side effects

for any request lacking current valid scope, record approval, valid session or lease, transmission/physical action counter remains unchanged. Validates 3.1, 6.2–6.4, 9.3–9.4, 10.3.
### Property 2: Bounded cleanup

every failure injected at each acquisition point releases only acquired leases exactly once, never restores stale audio/rail state or deletes board-owned bus. Validates 2.4–2.5, 3.2–3.4, 4.5, 5.6.
### Property 3: Record round trip / fail-closed

valid bounded records encode/decode identically; mutated version/checksum/length or full store does not corrupt prior committed records and never transmits invalid data. Validates 4.2–4.4, 9.5, 10.2.
### Property 4: At-most-once within dedup window

duplicate in-flight/completed session request IDs never trigger a second TX; stale generations cannot start queued actions or return result to new session. Validates 3.4, 6.3–6.4.
### Property 5: Local operation independent of cloud

mocked disconnected Muse/Wi-Fi does not affect approved local tool state or timer completion. Validates 5.4, 8.3–8.4, 9.1.
### Property 6: Input and UI ownership

consumed press/release cannot leak into PTT or confirmation; preemption tears down only tool-owned UI; security prompt priority unchanged. Validates 3.3, 5.1–5.3, 5.6.
### Property 7: Finite rule execution
> History: the rule engine (tasks 13, 14) is cancelled, 2026-12-23.

event queue overflow never expands memory; rule-generated events do not recurse, cooldown/disabled profile suppress action, scene stops at first error. Validates 9.1–9.6.
### Property 8: Monotonic timer
> History: the local timer (task 9) is cancelled, 2026-12-23.

time advances with valid monotonic source, pause/resume preserves remaining duration, expiry emitted once, reset does not replay. Validates 8.3–8.4.
### Property 9: Configuration isolation

feature-off builds do not link optional drivers/runtime or advertise disabled operations; registration/guide limits checked. Validates 1.3, 2.7, 3.5, 6.1, 11.4.

## Testing Strategy

| Layer | Required evidence |
|---|---|
| Static | Verify pins, driver licensing, build graph, ownership, exact SDK contracts, no credentials, patch checks |
| Host | Validators, NEC parser/codec with synthetic fixtures, malformed inputs, NVS fake, failure injection, broker dedup, timer/rules, input state |
| Simulator | If applicable layout and UI navigation; clearly distinguish simulation from real 135×240 hardware |
| Local compile | ESP-IDF pinned toolchain, feature-off/on matrix, size/sections and registration serialization, no CI usage |
| Hardware | Owner-approved flash and bench; boot/recovery, real power rail, audio/RX arbitration, NEC replay, IMU calibration, two-button navigation, resource soak, BLE/Wi-Fi/Link, PTT/captions/replies |
| Muse integration | Owner-issued commands through existing paired Muse App; authorization off/on, missing ID, busy/timeout, disconnect; verify real IR behavior separately |
| Independent review | Different model/agent preferred; separate session acceptable, not implementer's self-review; review findings resolved or accepted by owner |

Gate status per acceptance criterion = PASS / FAIL / BLOCKED / NOT RUN. Keep redacted evidence in `docs/v2/` or agreed local evidence directory, never credentials or flash backups. A gate report contains SHA, config hash, toolchain, test commands, measurements with units, outcomes, diff summary, risks, rollback, reviewer identity/session type, and owner decision. Mark Kiro implementation tasks complete only for delivered artifacts; physical validation and review tasks remain unchecked until evidence exists. Do not make the calendar deadline override any gate.

## Scope changes after G1 (owner, 2026-12-23)

Cancelled: tasks 8, 9, 11, 12, 13, 14, 15 and 18 (8, 11 and 12 after task 22). Out of v2 scope (v2 scope frozen; candidates for a future v3): tasks 16, 17 and 19. Reasons are in `requirements.md`, "Owner decisions and release scope". The sections above that describe motion, timer, pet, rules, scenes, profiles and WASM are kept as history. Where this section differs from them, this section wins.

### Muse composes scenes (task 14 cancelled): device guide hint

A scene is a sequence of device actions. Muse already composes one by calling `ir.send` several times, one stored record per call, each with its own authorization, rate limit and result (`docs/v2/ir-muse.md`). The device keeps no scene store, no sequencing and no rule engine. This costs nothing in firmware and keeps every send inside the one-transaction-per-second limit and the per-record permission.

Possible firmware follow-up (not done here; nothing in this change touches `components/amusant/guide/`): one sentence in the IR part of the device guide, for example that Muse may call `ir.send` repeatedly to run a sequence, one record per call, and should wait for each result before the next. The guide has a 4096-byte UTF-8 limit (requirement 6.1), so a follow-up must measure the guide size first.

### BLE HID findings (task 16, out of v2 scope)

Read-only findings from the pinned SDK (`6649734181e019e242607db6569e344e70c6f59a`). Nothing here was run on hardware.

| # | Finding | Source | Label |
|---|---|---|---|
| 1 | `MUSE_GADGET_BLE_HID` is described as HID over GATT (HOGP, service 0x1812) for a board with a touchscreen. It is a one-finger touchscreen, an absolute pointer or a relative pointer, chosen by the client's `hid_map`, on the same BLE connection as the companion app. It needs a bonded, encrypted link, so it turns on NimBLE's security manager with bonding and keeps bonds in NVS | `esp32/components/muse_gadget_ble/Kconfig` (help text of `MUSE_GADGET_BLE_HID`) | VERIFIED (source read) |
| 2 | The report map has a Digitizer collection, Generic Desktop pointer and button collections, and a Consumer Control collection. The Consumer collection holds one 16-bit usage (range 0 to 0x3FF) and upstream drives it only for AC Back (0x224) and AC Home (0x223), from the app's `ui_input` `hid_key` request. The map has no Keyboard usage page (0x07). So there is no keyboard and no media-key feature upstream. The Consumer collection is a possible starting point for media keys, but a new caller of `mg_hid_key` would be firmware beyond upstream and was not tried | `esp32/components/muse_gadget_ble/mg_ui.c` (`mg_hid_report_map`, `mg_hid_key`), `mg_ui.h`, `protocols/UI.md` | VERIFIED (source read). Correction to the first reading "no consumer usage": a Consumer collection exists, but only for AC Back and AC Home |
| 3 | The HID profile sets `CONFIG_BT_NIMBLE_MAX_BONDS=4`, an 8 KB NimBLE host task stack and `CONFIG_BT_NIMBLE_MAX_CCCDS=40`; its comment says a bonded phone keeps about 10 subscriptions. Upstream keeps at most 4 bonds | `esp32/devices/sdkconfig.muse-hid` | VERIFIED (source read) |
| 4 | The StickS3 image defers BLE on a paired device (patch 0007, lazy BLE) because internal and DMA RAM are short. With BLE off at Link-up the `Beta` image showed internal 77K free and a 58K largest block (the owner's rounding: about 75 KB and 58 KB), DMA 69K/58K. The G0 reference with BLE on was internal 36-37K/20K, DMA 28-29K/20K | `patches/v2/0007-amusant-companion-lazy-ble.patch`, `docs/v2/companion-beta.md`, `docs/v2/gate-g1.md` section 4.2 | VERIFIED (log numbers); the gain is attributed to BLE off by inference |
| 5 | A HID peripheral is connected to one host at a time | General BLE behavior, owner research | NOT VERIFIED here |
| 6 | Xbox Series consoles do not accept Bluetooth keyboards, so IR is the better route there | External web source, owner research | NOT VERIFIED on hardware; not read by this change |
| 7 | Whether a Chromecast or Google TV device wakes from a third-party BLE device is not assured; HDMI-CEC wake through the TV is the common path | External web source, owner research | NOT VERIFIED on hardware; not read by this change |

Consequence: a HID mode would compete with the lazy-BLE memory decision (finding 4), could not reuse an upstream keyboard or media feature (finding 2), and would hold the BLE link that the companion app uses (finding 1). The task is out of v2 scope.

## Expansion notes (G4 only)

- BLE HID (out of v2 scope 2026-12-23, a v3 candidate; see "BLE HID findings (task 16)"): candidate upstream offers `CONFIG_MUSE_GADGET_BLE_HID`/`MUSE_HID=1`; verify exact profile, controller support, pairing and coexistence memory; allow only approved presentation/media controls and explicit local mode. Do not implement arbitrary keystroke injection.
- Grove: select one real sensor after owner provides hardware; verify power/pins/address and rail sharing, use upstream environmental sensor command if applicable. No generic blind scanning.
- WASM (CANCELLED 2026-12-23, task 18; history): candidate apps API 1.3 / WAMR 2.4.5 (verify pin); existing `MUSE_WASM_APPS` excludes `HOMEHUB_BLE_COMMANDS` because registration can exceed 8 KB. App budget is dynamically capped at 2 MiB PSRAM, reserves 1 MiB, refuses below its minimum per upstream; docs report fonts/decoders add ~320 KB Flash but total StickS3 incremental size is unknown. Existing 8 MiB table lacks apps/files storage. Test feature-on compilation and temporary benign app (e.g. hello/timer) only if admission and resources permit; no persistent install promise, no repartitioning. Do not disable BLE features silently to fit. If native tools already solve the use case, keep WASM deferred.

## References (verified starting points)

- Kiro Requirements-first Feature Spec: https://kiro.dev/docs/specs/feature-specs/requirements-first/
- Kiro Specs: https://kiro.dev/docs/specs/
- M5Stack StickS3 hardware: https://docs.m5stack.com/en/core/StickS3
- Vendor NEC example: https://docs.m5stack.com/en/arduino/m5sticks3/ir_nec
- Project: https://github.com/smallgun01/Muse-Amusant
- v1 actual integrated build: https://github.com/smallgun01/Muse-Amusant/actions/runs/43618181509/job/132517793115
- Candidate actual StickS3 build: https://github.com/facebookincubator/muse-gadget-sdk/actions/runs/48711134372/job/149734561222
- Pinned upstream: https://github.com/facebookincubator/muse-gadget-sdk/tree/6649734181e019e242607db6569e344e70c6f59a
- Board overlay: https://github.com/facebookincubator/muse-gadget-sdk/blob/66497341/esp32/devices/sdkconfig.muse-m5stack-sticks3
- Partition layout: https://github.com/facebookincubator/muse-gadget-sdk/blob/66497341/esp32/partitions_muse_8mb.csv
- SDK instructions: https://github.com/facebookincubator/muse-gadget-sdk/blob/66497341/esp32/AGENTS.md
- Device description contract: https://github.com/facebookincubator/muse-gadget-sdk/blob/66497341/protocols/DEVICE.md
- BMI270 adapter: https://github.com/facebookincubator/muse-gadget-sdk/blob/66497341/esp32/components/muse/boards/bmi270_device.md
- Native App View: https://github.com/facebookincubator/muse-gadget-sdk/blob/66497341/esp32/components/muse/muse_app_view.h
- WASM constraints: https://github.com/facebookincubator/muse-gadget-sdk/blob/66497341/esp32/components/muse_apps/AGENTS.md
- Upstream historical issues/PRs: #447 (memory), #575/#686 (identity), #661 (agent status), #310 (realtime admission). Re-check exact applicability, not just PR title.
