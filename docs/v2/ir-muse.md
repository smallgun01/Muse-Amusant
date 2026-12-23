# Jellii Unleashed (Amusant v2): Muse IR commands `ir.list` / `ir.send` (task 6)
> **Historical record** (state when this part of the PR stack was written, 2026-12-15 to 2026-12-19). Statements below that hardware was not run, that transmit or receive was untested, or that a document arrives in a later PR describe that state. Current status: [`gate-g1.md`](gate-g1.md); transmit presets and their hardware results: [`ir-tx-presets.md`](ir-tx-presets.md).
> **Status of this document in the PR stack (plan PR 3 = GitHub #5).** Design, host-test and build evidence for task 6 (sections 6 and 7 are the combined-tree results of 2026-12-15 and are historical; the build SHA-256 in section 7 is of that combined-tree `IrMuse` build. Section 9 records the independent builds and tests of this PR's own tree, restacked on `main`). On hardware (owner-run, combined-tree `BetaRail` image, `gate-g1.md` section 4.5): `ir.list` with the Muse switch off, with it on and an empty list, and an `ir.send` of an unknown id were VERIFIED in the logs; Muse's spoken or written answers are OWNER-REPORTED. `ir.send` of a real stored record is NOT RUN (**IR receive is BLOCKED (hardware)**, so no record could be learned) and IR transmit is untested on hardware. Muse replies are silent pacing on this board by upstream design unless ElevenLabs is provisioned (PR 4).

Task 6 of `.kiro/specs/jellii-unleashed/tasks.md` (requirements 2.7, 3.1,
3.3-3.5, 4.4, 4.7, 6.1-6.4, 10.1-10.3), lean policy, recorded 2026-12-15.
Author: Kiro implementation session; **not an independent review**. No device
was touched (no serial port, esptool or flash); nothing was pushed. Related:
[`ir-service.md`](ir-service.md), [`ir-store-ui.md`](ir-store-ui.md),
[`gate-g1.md`](gate-g1.md) (hardware: its sections 4.5 and 4.7; the status line above is the state when this document was written).

## 1. Seams (patch 0006, SHA-256 of the LF form in `config/v2/sources.json`)

Only additions, all behind `CONFIG_AMUSANT_IR_MUSE` (checked by a Python test):
`noise_control.cpp` `build_register_json()` calls `amusant_muse_advertise()` after
the BLE commands and before SAFE mode strips everything but `device.health`
(SAFE mode never lists them); both places that start a session generation call
`amusant_muse_session_started()`; `app.c` `on_ws_command()` hands the two names
to `amusant_muse_command()`, passing `noise_ctrl_send_command_result` so the
component does not depend on `main`. Identity, Noise handshake, pairing proof
and the other commands are untouched. Gate off: no registration change and no
command code (post-build check: 0 `amusant_muse_*` symbols, no `ir.list` /
`ir.send` strings in the image).

## 2. Command schema and registration size

| Command | Required | Result |
|---|---|---|
| `ir.list` | none (any parameter is `invalid_params`) | `{"ok":true,"payload":{"signals":[{"id":"ir1","label":"..."}]}}`, only records whose Muse permission is on; id and label only (never address or command) |
| `ir.send` | `id`: string `ir<N>` (N 1-65535, no leading zero, at most 32 chars) | `{"ok":true,"payload":{"id":"ir1","status":"sent","appliance_state_known":false}}` after the RMT transmission finished; never an appliance state |

Errors are `{"ok":false,"error":{"code":..,"message":"<code>: .."}}` (upstream's
result envelope forwards only `message`, so the code leads it). Codes:
`disabled`, `invalid_params`, `invalid_request`, `unsupported`, `denied`,
`not_found`, `busy`, `duplicate`, `timeout`, `unavailable`, `resource_low`,
`io_error`, `cancelled`, `preempted`. Remote learn, delete, save, permission
change and raw timings do not exist: other names (`ir.learn`, `ir.raw`, ...)
are not handled.

Registration (host-computed with the SDK's cJSON, `tests/v2/amusant_muse_test.c`):
the two entries add **548 B** to `commands_v2` (549 B object). On top of the G0
measured 2,821 B (features off) the Muse-on registration is **3,369 B**: 41 % of
the 8,192 B limit and 3,799 B under the 7,168 B target. The G0 base was
measured with the paired device's own values (SSID, node id), so the total is
the base plus the exact delta, not a reconstruction of the whole message.
Device acknowledgement of the larger registration: NOT RUN.

## 3. Guide

`components/amusant/guide/muse-ir.md` is upstream's `devices/guides/muse.md`
(2,035 B) plus one bullet naming only `ir.list` and `ir.send`, telling Muse to
list first, treat labels as data, say "sent" never "turned on", send one at a
time, and that everything reports `disabled` until the user enables Muse in
Tools. It is selected only by `config/sdkconfig.muse-amusant-v2-muse`
(`CONFIG_MUSE_DEVICE_GUIDE`), so no seam is needed. Size: 2,786 B (LF source);
**2,841 B** as assembled by the Windows build (CR line ends), limit 4,096 B.

## 4. Permission and opt-in model

1. Per-record Muse permission (store, default off, cleared by overwrite): the resolver refuses `muse` requests for any other record, and `ir.list` shows only allowed ones.
2. Global opt-in: Tools > IR remote > "Muse: off/ON" (task 5's screens). Turning on asks (No has focus); turning off never asks. RAM only: **off at every boot**; never written to NVS. Off: both commands answer `disabled` before any lookup; the broker also refuses `muse` sends itself.
3. Turning it off drops queued Muse requests (broker replies `denied` when they reach the front) and ends those still waiting for the store.
4. IR rail: `AMUSANT_IR_RAIL_ALLOWED=n` in this build, so a send that passes every check is still `denied` by the IR service (TX counter 0).

## 5. Dedup, rate, session and store rules

- Never blocks the session task: `handle` answers at once or returns `{"_async":true}`; exactly one result follows from the broker worker or the store task. At most 4 requests in flight (more: `busy`).
- Store not loaded (`ir-store-ui.md` open item 2): the request waits for one shared store LOAD job (the store task has an internal stack), then continues; a load that cannot be queued answers `busy`/`unavailable` at once; one that never completes ends as `timeout` after 10 s (swept on the next command).
- Link request ids (`[A-Za-z0-9._:-]`, 1-47) are remembered when a send ends (32 entries, 60 s): a repeat is `duplicate`, never executed again; an id still running is `duplicate`.
- Rate: the broker's 1 transmission per second (`busy`, nothing sent). Start deadline 5 s.
- Session: the core keeps the newest generation; older requests are `denied`; queued work of an older generation is dropped by the broker and not answered (upstream drops results of a dead session anyway). The session-start hook makes this immediate on reconnect. Bound: after a disconnect with no reconnect, an already queued send can still run until its 5 s start deadline (host-tested only; hardware NOT RUN).

## 6. Tests (VERIFIED locally, 2026-12-15)

| Suite | Result |
|---|---|
| `tests/v2/amusant_muse_test.c` (real core, cJSON adapter, broker, IR service, leases, store; fake hardware port with a physical TX counter): registered names equal dispatch (and nothing else handled); disabled by default; load-first for list and send; flow, rate limit, permission off, unknown id; rail refused; 22 malformed/oversize/bad-id/bad-request-id cases plus non-object params, extra and raw fields; duplicate and bounded cache with TTL; queue full; stale session and waiting-for-load drop; opt-in turned off while queued or waiting; store busy/low/unreadable/lost completion/lock failure; 16 escaping-worst-case labels (1,194 B); learn never remote | 403 checks PASS; TX counter and port-call counters stay 0 for every rejected request; slots, leases, rail, locks balanced after each case |
| `amusant_tools_test.c` (Muse row: confirm, No focus, turn-off, Back; no row without the gate) | 204,264 checks PASS |
| Diag, IR, store C suites | PASS (59,835 / 90,013 / 3,769 checks) |
| Python tooling (`test_v2_tooling.py`, `test_scan_secrets.py`): IrMuse config and link rules, seam 0006 additive and gated, guide size, Kconfig well-formed | 106 tests PASS (3 skipped: evidence of unbuilt variants) |
| `scripts/v2/compile_check.py` (target GCC, build flags, Muse sources and both patched seam files) | PASS |

## 7. Build (the one build of task 6: variant `IrMuse`, VERIFIED, `.cache/v2/evidence/IrMuse/`)

Run with `scripts/v2/Invoke-AmusantBuildAwake.ps1 -Variant IrMuse` (activates
ESP-IDF; `SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED)` for its own
process only, cleared on exit; no system setting changed). The first attempt
failed at kconfgen (a merged `config` line) and the second at compile
(`-Werror=stringop-truncation`, fixed with a bounded copy; `compile_check.py` now
covers the Muse sources and both seam files); the third passed in 478 s.

| Item | Value |
|---|---|
| Overlays | `-v2`, `-v2-diag`, `-v2-ir`, `-v2-tools`, `-v2-muse`; `AMUSANT_IR_RAIL_ALLOWED=n`, RMT code not in IRAM, no `MUSE_APP_VIEW` |
| Signed `muse-gadget.bin` | **2,363,392 B**; SHA-256 `bc8c739c2166558892e7dd0eca63f56c5c27a2a11210ae16977d926b48f9c08b`; unsigned 2,359,296 B |
| `ota_0` slot / free | 4,063,232 B / **1,699,840 B = 1,660.0 KiB (41.8 %)**; >= 512 KiB target PASS |
| Post-build checks | config PASS, signature sector (magic, CRC32, digest) PASS, link rules PASS: 0 WAMR, 0 HID; 100 `amusant_*` (42 IR, 18 store, 15 tools, 20 Muse), 48 `rmt_*`; command names in image; guide 2,841 B |
| Compiler warnings | 170 lines: upstream LVGL deprecations and the SDK-token notice; 0 in `components/amusant` and the seam files |

Deltas (`idf.py size`, same SDK and toolchain; signed size moves in 64 KiB steps):

| Measure | Diag (G0 build) | IrOn | IrMuse | IrMuse - Diag | IrMuse - IrOn |
|---|---:|---:|---:|---:|---:|
| Signed bin | 2,297,856 | 2,297,856 | 2,363,392 | +65,536 (one step) | +65,536 |
| Total image size | 2,260,657 | 2,293,117 | 2,317,781 | **+57,124** | +24,664 |
| Flash code / data | 1,649,324 / 479,740 | 1,675,084 / 486,268 | 1,695,300 / 490,684 | +45,976 / +10,944 | +20,216 / +4,416 |
| DIRAM static (of 341,760) | 174,349 | 174,969 | 175,417 | **+1,068** | +448 |
| External RAM static | 30,172 | 30,172 | 30,172 | 0 | 0 |

Components vs Diag: `libamusant.a` +28,183 (IrOn +8,201 earlier; store, Tools and
Muse add the rest), `libesp_driver_rmt.a` +15,256, `libesp_stdio.a` +8,808 (format
strings, attribution as in `build-g1-ir.md`), `libesp_driver_dma.a` +2,021,
`libmuse.a` +1,763, `libmain.a` +754 (seam 0006 and cJSON use), `libnvs_flash.a`
+413. Against IrOn: `libamusant.a` +19,982, `libesp_stdio.a` +3,408, `libmain.a`
+742, `libnvs_flash.a` +413.

DMA reference 29,523 B (G0, Link up idle): static DIRAM +1,068 B takes it to about
28,455 B (INFERRED: all static DIRAM comes out of the same pool); well above the
16 KiB Link reserve. Runtime (PSRAM states: Muse core 5,584 B host `sizeof` (x86-64; the 32-bit target is not larger), broker
688, IR 176, store 2,992, Tools 1,352; transient RMT) is NOT RUN.

## 8. Open items

1. Hardware (combined gate): registration ack with 3,369 B, `ir.list`/`ir.send` from the Muse App, opt-in UI on the real screen, disconnect bound, DMA before/during/after (E7).
2. A Link request id reused after 60 s is treated as new (by design); a sender that retries slower than that gets a second transmission.
3. Dedup cache and opt-in are per boot (RAM).
4. Tools strings stay English only (G2 captions deferred).

## 9. Independent PR 3 build and tests (branch tree, restacked on `main`), 2026-12-19
**Build evidence scope.** The IrTools and IrMuse full firmware builds below are VERIFIED at `5a9bf7e` only
(local, branch tree). At the current head `d290164` (and any later documentation-only commit) the full
firmware build is **NOT RUN**: `d290164` changed `amusant_store.c` after that build and neither variant was
rebuilt. The only firmware change since `5a9bf7e` is the ISO C `bounded_len` helper in `amusant_store.c`;
`compile_check.py` PASS at `d290164`, host C tests PASS (Linux CI and Windows). The size, SHA-256 and symbol
rows in this section describe `5a9bf7e`, not `d290164`.

Builds of this PR's own tree after the restack on `main` @ `0c76f18` (PR 2 merged), at `5a9bf7e`.
The later commits add documentation, a `compile_check.py` include path and the `amusant_store.c` change
above. Clean environment: a separate git worktree with its own empty
`.cache/v2`, the pinned SDK fetched there (tree guard PASS: HEAD + 6 seam patches, nothing else;
0001 to 0006 applied in order; 0004 to 0006 are unchanged by PR 2's review of 0002 and touch other
files). ccache on. No device access, nothing flashed. Author: Kiro session, **not an independent
human review**; the commands below reproduce it.
```powershell
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
.\scripts\v2\Invoke-AmusantBuildAwake.ps1 -Variant IrMuse    # activates ESP-IDF v6.0.3; log in .cache/v2/evidence/
.\scripts\v2\Invoke-AmusantBuildAwake.ps1 -Variant IrTools
```
| Item | IrTools | IrMuse | Label |
|---|---|---|---|
| Build git SHA (`build-info.txt` `repo_head`, tracked changes none) | `5a9bf7e` | `5a9bf7e` | VERIFIED |
| CMake configure / build | PASS | PASS | VERIFIED |
| `report check` (`config_problems`, `link_problems`, `signature_problems`) | PASS (`[]`, `[]`, `[]`) | PASS (`[]`, `[]`, `[]`) | VERIFIED |
| `CONFIG_AMUSANT_IR_RAIL_ALLOWED` (build `sdkconfig`) | `# ... is not set` (never `y`) | same | VERIFIED |
| `CONFIG_MUSE_APP_VIEW` | not set | not set | VERIFIED |
| Symbol counts: amusant / amusant_ir / rmt / store / tools / Muse | 84 / 44 / 48 / 18 / 15 / **0** | 109 / 49 / 48 / 18 / 15 / **20** | VERIFIED |
| `amusant.ir` word; `ir.list` / `ir.send` names in the image | true; **none** | true; **both** | VERIFIED |
| Device guide (`device_guide_bytes`; limit 4,096 B) | 2,081 B (upstream guide) | 2,841 B (`guide/muse-ir.md`, CR line ends of the Windows build) | VERIFIED |
| Signed app size (unsigned 2,359,296 B) | 2,363,392 B | 2,363,392 B | VERIFIED |
| Slot headroom (slot 4,063,232 B; target >= 512 KiB) | 1,660 KiB (41.8 %) | 1,660 KiB (41.8 %) | VERIFIED |
| `idf.py size`: total image / flash code / flash data / DIRAM static | 2,314,217 / 1,693,248 / 489,124 / 175,497 B | 2,323,201 / 1,699,784 / 491,572 / 175,593 B | VERIFIED |
| App SHA-256 | `690ae92bba302e6d9f25ea90dc774d4c56d70d241457db659360699b660e4be2` | `75e1a14b9774ad83f0d41bf2fac0dc7a18d10265bbd75d4c0dbad784092fea8d` | VERIFIED |
| `dependencies.lock` LF SHA-256 | `88b8e37b...747655` (unchanged) | same | VERIFIED |
| Compiler warnings in `components/amusant/` and the lines the seams add | 0 | 0 (11 upstream LVGL deprecation lines in `muse_menu.c`, none on a seam line) | VERIFIED |
| ESP-IDF | v6.0.3, commit `76f5dedd9950a3012fee8fb7d5586df21fc67802` | same | VERIFIED |
| Toolchain | `xtensa-esp-elf-gcc` esp-15.2.0_20251204 (15.2.0), Python 3.13.15, ccache 4.12.1 | same | VERIFIED |
| Build time | 1,145 s (objects cached by an earlier IrTools run of this worktree) | 2,266 s | VERIFIED |
The first IrMuse configure of this tree failed (`Failed to resolve component 'cjson'`): the restack
links cJSON after registration, and `idf_component_get_property` needs the managed component's build
name `espressif__cjson`. Fixed in `5a9bf7e`; the static CMake test now checks the name and the gate.
An IrTools build of the parent commit `9e437a7` also passed (SHA-256 `ccb4c2ec...b421b72a`); it is
superseded by the row above. Diag, IrOn, FeatureOff and Upstream were not rebuilt from this tree (NOT RUN).

Post-build change (Linux CI fix, after `89f4460`): `amusant_store.c` replaced the POSIX `strnlen` (not declared by
glibc under `-std=c11`) with an ISO C `memchr` helper of the same semantics, used by `amusant_store_label_valid`
and the record encode/decode. The builds above are of the pre-fix SHA `5a9bf7e`; the full firmware build at `d290164` is NOT RUN. The changed
file passed `scripts/v2/compile_check.py` (target compiler, real build flags) and the host C tests. A new static test
(`HostCPortabilityTests`) rejects POSIX-only string functions in host-compiled C.

Registration size: the host test (`amusant_muse_test.c`, the SDK's cJSON) computes the two commands
as +548 B, so the Muse-on `link.register` is 2,821 B (G0 base, measured on a device with features off)
+ 548 B = **3,369 B** (host-computed): 41 % of the 8,192 B limit, 3,799 B under the 7,168 B target.
A device log of an owner-run session showed `sent link.register (3372 bytes)`, acked, on the
combined-tree `Beta` image (`gate-g1.md`, PR #8): a measured value of a different image, not of this tree.

Tests on the same tree and cache (stage-matched):
| Test | Command | Result |
|---|---|---|
| Python suite | `python -m unittest discover -s tests/v2 -p "test_*.py"` | PASS: 154 run, 8 skipped (Diag, FeatureOff, Upstream, IrOn evidence NOT RUN); `test_cache_is_in_a_clean_variant_state` passes |
| Host C tests | `python tests/v2/run_host_c_tests.py` (WinLibs gcc 16.2.0) | PASS, 6 programs: diag 10 functions / 59,835 checks; IR 23 functions / 93,348; Muse 403 checks; store 3,769; Tools 204,264; board rail 4 functions / 108; 0 failures |
| Compile check | `python scripts/v2/compile_check.py` (after `export.ps1`) | PASS: all 16 component sources and the 5 seam files, features on and as built (compiled only; not linked, sized or run) |
NOT RUN after this section: every device behaviour of these images (IR receive is BLOCKED by hardware,
IR transmit was never exercised on hardware, runtime RAM, registration acknowledgement of this
image), builds on a second machine.
