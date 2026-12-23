# Jellii Unleashed (Amusant v2): G1 task 4 build and size report (IR off / IR on)
> **Historical record** (state when this part of the PR stack was written, 2026-12-15 to 2026-12-19). Statements below that hardware was not run, that transmit or receive was untested, or that a document arrives in a later PR describe that state. Current status: [`gate-g1.md`](gate-g1.md); transmit presets and their hardware results: [`ir-tx-presets.md`](ir-tx-presets.md).
> **Status of this document in the PR stack (plan PR 2 = GitHub #3).** The build numbers below come from builds of the combined development tree, taken before the tree was split into stacked PRs (image SHA-256 values are in section 2). Builds of this PR's own tree (variants `Diag` and `IrOn`) are recorded in section 9 (VERIFIED, local, no device). Nothing here was measured on a device: the runtime items in sections 6 and 8 are NOT RUN, and IR receive is BLOCKED (hardware), see `ir-service.md` section 13.

Task 4 of `.kiro/specs/jellii-unleashed/tasks.md`. Recorded 2026-12-15
(workstation clock, +08:00). Author: Kiro implementation session; **not an
independent review**. Design: [`ir-service.md`](ir-service.md).

Labels and statuses as in [`build-baseline.md`](build-baseline.md). Scope
kept: no device access (no serial port, esptool or flash), nothing pushed,
no CI, no git config change, no `.gitattributes`, v1 files unchanged.

## 1. Builds

Command, per variant, in a fresh `powershell.exe -NoProfile` (helper
`.cache/v2/tmp/run-g1-builds.ps1`, git-ignored):

```powershell
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
. C:\esp\v6.0.3\esp-idf\export.ps1
.\scripts\v2\Build-AmusantV2.ps1 -Variant IrOn    # then -Variant Diag
```

| Item | Diag (IR off), rebuilt | IrOn (IR on) |
|---|---|---|
| Overlays | `config/sdkconfig.muse-amusant-v2`, `-v2-diag` | plus `config/sdkconfig.muse-amusant-v2-ir` |
| Amusant symbols on | `AMUSANT`, `AMUSANT_DIAG` | plus `AMUSANT_IR`, `AMUSANT_IR_BENCH`; `AMUSANT_IR_RAIL_ALLOWED` **off** |
| RMT IRAM options | ESP-IDF defaults (unused: no RMT code linked) | `RMT_ENCODER_FUNC_IN_IRAM`, `RMT_TX/RX_ISR_HANDLER_IN_IRAM` off |
| SDK tree guard (before and after preparation) | PASS: HEAD + 3 seam patches, nothing else | PASS: same |
| Seam patches applied | 0001, 0002, 0003 (applied-prefix 3 of 3) | same |
| `dependencies.lock` | unchanged (LF SHA-256 `88b8e37b...747655`) | unchanged |
| `check-config` | PASS | PASS |
| `report` (schema 3: signature sector, WAMR/HID, Amusant, IR-service, RMT symbols, console words) | PASS | PASS |
| Compiler warnings | 169, all upstream (same count as G0); 0 in `components/amusant/`, `board_m5stack_sticks3.c`, `muse_audio.c`, `muse_glue.c` | 169, same; 0 in those files |
| Build time (script clock) | 1,248 s (ccache) | 22,217 s wall clock (started 18:12:57, finished 00:24:18). Earlier cold builds took 1,749-2,705 s; the workstation was probably suspended or throttled in between, so this is not a compile-time figure |
| Result | PASS | PASS |

The fingerprint wipe ran for both (new inputs). FeatureOff and Upstream were
not rebuilt in this task (NOT RUN); see section 4 for why IR off is still
covered.

## 2. Image and slot (VERIFIED, `.cache/v2/evidence/<variant>/summary.json`)

| Item | G0 Diag (close-out, reference) | Diag, IR off (task 4) | IrOn |
|---|---:|---:|---:|
| Signed `muse-gadget.bin` | 2,297,856 B (`0x231000`) | 2,297,856 B | 2,297,856 B |
| Unsigned image | 2,293,760 B | 2,293,760 B | 2,293,760 B |
| `ota_0` slot | 4,063,232 B | 4,063,232 B | 4,063,232 B |
| Free in slot (signed) | 1,765,376 B = 1,724.0 KiB (43.4%) | same | same |
| >= 512 KiB free target | PASS | PASS | PASS |
| `idf.py size` total image size | 2,260,529 B | 2,260,657 B | 2,293,117 B |
| Flash code / flash data | 1,649,212 / 479,724 | 1,649,324 / 479,740 | 1,675,084 / 486,268 |
| DIRAM used (static, of 341,760) | 174,349 B | 174,349 B | 174,969 B |
| External RAM (static) | 30,172 B | 30,172 B | 30,172 B |
| Symbols: `amusant_*` / IR service / `rmt_*` / WAMR / HID | 5 / - / - / 0 / 0 | 5 / 0 / 0 / 0 / 0 | 42 / 37 / 48 / 0 / 0 |
| `amusant.diag` / `amusant.ir` string in image | yes / - | yes / no | yes / yes |
| `muse-gadget.bin` SHA-256 | `0e003e94...a87c61` | `fd56c2e0b02f7cb3fca01fdd825a5edd6e9a4683caf7de19fb58a0c4ff831ba5` | `f2e1a4d48be4c18e468638bfd5717b80a6800b53d297d36c746f6a55a5f6a0d6` |
| `sdkconfig` SHA-256 (normalized) | `0ff536b5...5eab514` | `ca4d127399d75394f7c665f53283e2d9f42524236df24b57a088b4bff3f02846` | `0b11a0196eb72c4e8ee528b780105e6cf58b39bbf34a974dac7cae4b7a00b281` |

The normalized `sdkconfig` of Diag changed only because the new `AMUSANT_IR*`
symbols now appear as "not set"; no enabled option differs (the generated
`sdkconfig.h`, which lists enabled options, is what ccache hit on).

**Signed size did not move** because the image is padded to a 64 KiB
boundary before the signature sector (unsigned 2,293,760 B = 35 x 64 KiB).
The IrOn image's total size (2,293,117 B) leaves about 0.6 KiB before that
boundary, so the next feature will most likely add one 64 KiB step (signed
2,363,392 B, still 1,659 KiB free). Use "Total image size" for small deltas.

## 3. Cost of IR (Diag -> IrOn, same SHA, same toolchain)

| Measure | Delta |
|---|---:|
| Total image size | **+32,460 B** (planning envelope for IR: 64 KiB) |
| Flash code | +25,760 B |
| Flash data | +6,528 B |
| DIRAM (static internal RAM, DMA-capable) | **+620 B** |
| External RAM (static) | 0 |
| Signed binary | 0 (padding; see above) |

Per component (`v2_tools.py compare`, `size-components --format json2`):

| Component | Total | DIRAM | Flash code | Flash data | Note |
|---|---:|---:|---:|---:|---|
| `libesp_driver_rmt.a` | +15,264 | +89 | +14,424 | +751 | RMT TX/RX driver and copy encoder, now in flash (IRAM options off) |
| `libamusant.a` | +8,201 | +340 | +7,846 | +168 | codec, leases, service, broker, ESP binding, bench word (DIRAM: `.bss` of the binding: 3 static mutexes, RMT state) |
| `libesp_stdio.a` | +5,400 | 0 | 0 | +5,400 | attribution INFERRED: merged read-only string sections (log and printf format strings of the RMT driver and the bench word) are attributed to this library by the size tool; G0 saw +448 B here for the diag word |
| `libesp_driver_dma.a` | +2,017 | +57 | +1,869 | +91 | GDMA support code pulled in by the RMT driver although channels use no DMA |
| `libmuse.a` | +1,399 | +100 | +1,295 | +4 | seam 0002: PMIC lock, rail claim, amp arbiter, speaker hook (DIRAM: the static mutex and seam state) |
| `libesp_hal_rmt.a` | +562 | 0 | +494 | +68 | RMT HAL |
| others | within +-84 | | | | layout noise (`libphy.a` +84, `liblvgl__lvgl.a` -52, ...) |

Against the design's planning envelope (IR 64 KiB, resource management
32 KiB): IR plus broker and leases used about 32 KiB of image in total.

## 4. IR off links no IR code (requirement 1.3, 3.5)

| Check | Result | Evidence |
|---|---|---|
| No IR service, board seam or broker symbols | PASS | Diag `symbol_counts.amusant_ir` = 0 (the `amusant_ir` pattern in `v2_tools.py` `SYMBOL_PATTERNS`: `amusant_` followed by `ir_`, `nec_`, `lease_`, `broker_`, `board_` or `record_`) |
| No RMT driver symbols | PASS | Diag `symbol_counts.rmt` = 0 (`^rmt_`); 48 in IrOn |
| No bench word | PASS | `amusant.ir` absent from the Diag image |
| Board and audio seams compile to nothing | PASS | `libmuse.a` 262,483 B and `libmain.a` identical to the G0 Diag build; DIRAM identical (174,349 B) |
| Build fails if any of this changes | yes | `v2_tools.py link_problems` (report schema 3), tests `test_ir_link_rules`, `test_ir_off_schema3_evidence_links_no_ir_code` |
| FeatureOff | NOT RUN (not rebuilt) | INFERRED unchanged: every added C line in the three seams is under `#if CONFIG_AMUSANT_*` (`test_added_c_lines_are_gated`), the CMake seams only add the header-only component (`test_cmake_seams_only_add_the_component`), and the Diag result above shows the gated board/audio code compiling to identical libraries |

## 5. Registration and guide (requirement 2.7)

No seam touches `main/noise_control.cpp` (`build_register_json()`,
`device.health`, `device.guide`) or `main/app.c` (`on_ws_command()`);
`FeatureOffSeamTests.test_registration_and_command_code_untouched` checks all
three patches. No Link command was added. The registration is therefore
unchanged by static reasoning: **2,821 B** as measured on the device in G0
([`serial-baseline-diag.md`](serial-baseline-diag.md) section 11.5); not
re-measured (no device access). Guide unchanged (2,380 B source).

## 6. RAM: static and the runtime plan

Reference: Link-up stable idle DMA free 29,523 B (owner decision 1); Link
reserve 16 KiB total free DMA + 2 KiB largest block.

| Item | Value | Status |
|---|---|---|
| Static internal RAM (DIRAM) added by IR | +620 B: lowers free internal and DMA-capable heap by about that much from boot | VERIFIED (build) |
| Expected idle DMA free with IR compiled, before first use | about 29,523 - 620 = 28,900 B, 12.5 KB above the 16 KiB Link reserve (the 2 KiB largest-block floor is a separate check) | INFERRED; runtime **NOT RUN** |
| PSRAM after first use | one state allocation (under 1 KiB) + worker stack 4,096 B and TCB while working | design; NOT RUN |
| Transient internal RAM during a learn/send | RX buffer 256 B or TX buffer 188 B + RMT channel/encoder/interrupt objects (driver-internal size not measured) + the short-lived helper task that `vTaskDeleteWithCaps(NULL)` creates | NOT RUN |
| DMA channels | none (`with_dma = false`) | design |
| DMA free / largest / minimum deltas during IR | **NOT RUN** (hardware); method: `>amusant.diag` before, during (`>amusant.ir learn`), after, 30 cycles | entry criterion E7 |

## 7. Tests run for this report

| Test | Command | Result |
|---|---|---|
| Host C tests (diag formatter, NEC codec, leases, IR service, broker) | `$env:PATH = "C:\tools\winlibs-mingw64\mingw64\bin;" + $env:PATH; python tests/v2/run_host_c_tests.py` | PASS: gcc 16.2.0, `-std=c11 -Wall -Wextra -Werror -Wformat=2 -O1`; `amusant_diag_test` 10 functions, 59,835 checks, 0 failures (worst-case snapshot 440 B of 448, asserted exactly); `amusant_ir_test` 18 functions, 90,013 checks, 0 failures (this row is the earlier local run on `e9271ab`, the same tree as `c913362`; it said 16 functions, a miscount: `main()` called 18) |
| Host C tests after round 1 (R1-1..R1-3 tests) | same command | PASS, local run on the round 1 head: gcc 16.2.0, same flags; `amusant_diag_test` 10 functions; `amusant_ir_test` 22 functions (the 18 above plus release-retry, lease-lock recovery, broker retry/active clear, record table), 93,264 checks, 0 failures; `board_rail_test` 4 functions, 108 checks, 0 failures (new; the real seam 0002 claim/release code against a fake PMIC) |
| Python tooling, seam, board-seam, BLE allow-list and build-evidence tests | `python -m unittest discover -s tests/v2 -p "test_*.py" -v` | PASS: 65 tests, 2 skipped (Upstream and FeatureOff signature CRC/digest: evidence predates report schema 2, not rebuilt) |
| Firmware builds | section 1 | PASS (Diag, IrOn) |

What `amusant_ir_test` covers (all with fakes of the ports only; the code
under test is the real code):

- NEC codec: the public vendor capture (decodes to standard 0xE8/0x3D);
  300 seeded random frames round-trip through encode, receiver jitter inside
  the windows, and decode; 300 seeded TX layouts (<= 47 words, no premature
  end marker, exact 108 ms period, decodable); malformed cases (repeat-only,
  every wrong length 1-64, leader, bit, stop, between-window spaces, command
  check, invalid frames, polarity, trailing symbols, overlong captures);
  2,000 seeded noise and near-NEC inputs never decode to a non-canonical
  frame.
- Leases: all-or-nothing, IR RX/TX exclusion, owner checks, unknown bits,
  lock timeout fails closed.
- IR service: happy learn (acquisition order amp -> rail -> RX open -> arm,
  repeat-only skipped), timeout across the 32-bit clock wrap, cancel,
  preemption by audio, bounded rejected captures, driver error; failure
  injection at all six acquisition points with five error codes each; zero
  port calls when disabled, rail not allowed, invalid arguments or lease
  lock timeout; contention (learn active, lease held elsewhere, audio busy).
- Broker: every admission rule; queue cap; in-flight duplicate IDs; rate
  limit; record not found / not approved / damaged; stale session; expiry
  behind a running learn; cancel queued and running; 200 seeded random
  interleavings of submits, steps, cancels, clock jumps, session changes and
  injected faults: exactly one reply per accepted request, none for rejected
  ones, queue <= 8, TX never more often than once per second, everything
  released at the end.

## 8. Open items

- Runtime RAM, power and every hardware behaviour: NOT RUN (entry criteria
  E1-E9 in [`ir-service.md`](ir-service.md) section 10).
- FeatureOff and Upstream not rebuilt with report schema 3 (NOT RUN; static
  reasoning in section 4).
- Optional size work if flash gets tight later: none needed now (1,724 KiB
  free).

## 9. Independent PR 2 build (branch tree), 2026-12-19
Builds of the PR 2 branch itself (head `013d513`, on top of pushed `80e93c1`; the two commits after
`80e93c1` change only `docs/v2/ir-service.md` and `scripts/v2/Invoke-AmusantBuildAwake.ps1`, so
the firmware sources are those of `80e93c1`). Clean environment: a separate git worktree with its
own empty `.cache/v2`, SDK fetched and pinned there (tree guard PASS: HEAD + 3 seam patches,
nothing else), ccache on. No device access, nothing flashed. Author: Kiro session, **not an
independent human review**; the commands below reproduce it.

```powershell
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
. C:\esp\v6.0.3\esp-idf\export.ps1
.\scripts\v2\Invoke-AmusantBuildAwake.ps1 -Variant Diag     # wraps Build-AmusantV2.ps1; log in .cache/v2/evidence/
.\scripts\v2\Invoke-AmusantBuildAwake.ps1 -Variant IrOn
```

| Item | Diag (IR off) | IrOn (IR on) | Label |
|---|---|---|---|
| Build git SHA (`build-info.txt` `repo_head`, tracked changes none) | `013d513` | `013d513` | VERIFIED |
| CMake configure / build | PASS (`Configuring done`, 2,369 build steps, no CMake error) | PASS (`Configuring done`, 2,376 steps, no CMake error) | VERIFIED |
| `report check` | PASS | PASS | VERIFIED |
| `config_problems` | `[]` | `[]` | VERIFIED |
| `link_problems` / `signature_problems` | `[]` / `[]` | `[]` / `[]` | VERIFIED |
| `bin_contains_amusant_ir_word` | false | **true** | VERIFIED |
| `CONFIG_AMUSANT_IR_RAIL_ALLOWED` (build `sdkconfig`) | absent | `# ... is not set` (summary: `n`; not `y`) | VERIFIED |
| `CONFIG_AMUSANT_IR` / `_BENCH` | `n` / absent | `y` / `y` | VERIFIED |
| Symbol counts (amusant / amusant_ir / rmt) | 5 / 0 / 0 | 51 / 44 / 48 | VERIFIED |
| Register-then-link order | RMT driver not linked | `amusant_ir_esp.c.obj` and RMT driver symbols in the link map; no missing-target error in the configure log | VERIFIED (IrOn map); Diag by `rmt` count 0 |
| Signed app size | 2,297,856 B | 2,363,392 B | VERIFIED |
| Slot headroom (slot 4,063,232 B; target >= 512 KiB) | 1,724 KiB (43.4 %) | 1,660 KiB (41.8 %) | VERIFIED |
| Signature block (CRC, digest, 4 KiB aligned) | ok | ok | VERIFIED |
| App SHA-256 | `0f8ae8eb366da68b60cec63f02f43e2b1eb019886a3b996ab5e2f7922aed1643` | `81b4178ba216af4b618eafc8c16fd3171b51105f4879f7c6d0348c456e3ce4dc` | VERIFIED |
| `dependencies.lock` LF SHA-256 | `88b8e37b...747655` (unchanged) | same | VERIFIED |
| Compiler warnings in `components/amusant/`, seam files | 0 | 0 | VERIFIED |
| ESP-IDF | v6.0.3, commit `76f5dedd9950a3012fee8fb7d5586df21fc67802` | same | VERIFIED |
| Toolchain | `xtensa-esp-elf-gcc` esp-15.2.0_20251204 (15.2.0), Python 3.13.15, ccache 4.12.1 | same | VERIFIED |
| Build time | 4,010 s (cold: first configure of the fresh cache) | 2,097 s | VERIFIED |

The Diag image differs from the section 2 numbers (combined tree, earlier SHA); section 2 stays as
a historical record of that tree. FeatureOff and Upstream were not rebuilt (NOT RUN).

Tests on the same tree and cache (stage-matched):

| Test | Command | Result |
|---|---|---|
| Python suite | `python -m unittest discover -s tests/v2 -p "test_*.py" -v` | PASS: 125 tests, 4 skipped (FeatureOff and Upstream evidence NOT RUN); `test_cache_is_in_a_clean_variant_state` passes |
| Host C tests | `powershell -NoProfile`, then `$env:PATH = "C:\tools\winlibs-mingw64\mingw64\bin;" + $env:PATH; python tests/v2/run_host_c_tests.py` | PASS: gcc 16.2.0; `amusant_diag_test` 10 functions, 59,835 checks; `amusant_ir_test` 22 functions, 93,264 checks; `board_rail_test` 4 functions, 108 checks; 0 failures |
| Compile check | `python scripts/v2/compile_check.py` | PASS (compiled only; not linked, sized or run) |

NOT RUN after this section: every device behaviour (RAM at runtime, IR receive, power), FeatureOff
and Upstream builds, builds on a second machine.
