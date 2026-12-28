# External IR emitters on Grove G9 (task 21)

Status: **merged via PR #12 (`e308569`)** (`BetaRail`, local images `BetaRail-extio1`–`extio4`). **Bench updated (2026-12-27, `BetaRail-extio4` `5c75db0`):** **`4.13(b)` waveform equivalence is `PASS` (24/24 runs: built-in LED, Emitter A, Emitter B × NEC `ir7` & AC344 `ir5`, 3 sampled + 1 `nosample` each, `fails=0`)**, and R1-1 cold-boot `sendcap ir7` auto-load is verified on hardware. Task 21 stays **NOT CLOSED** pending `4.13(a)` final items (Muse `ir.send` AC344 + per-emitter isolation) and `4.13(d)` multimeter min-hold fallback (owner waiver 2026-12-27 unblocked PR #12 merge only). Spec: requirements 4.9 to 4.13, `design.md` sections 8.4, 8.5, 8.9 to 8.11, task 21.

## What it is
Passive external IR emitter modules (CIRCUS Pi IR transmitter, icshop SKU 368112100007, 3.3–5 V, 3 mm LED, 36° beam; owner-reported) let the StickS3 stay in one place while each emitter sits in front of its appliance's IR window (TV and A/C). Every send (NEC record, built-in preset / long frame, authorized Muse `ir.send`) drives the built-in LED (GPIO46) and Grove white (G9; owner's Seeed cable) from **one** RMT TX transmission via GPIO matrix fan-out (option A).

## The gate
- `CONFIG_AMUSANT_IR_EXT_TX`: default `n`, `depends on AMUSANT_IR_RAIL_ALLOWED`, enabled only in `config/sdkconfig.muse-amusant-v2-rail`, so `BetaRail` only. No new variant (`AGENTS.md` invariants 4 and 11 unchanged).
- **Pairing contract:** Kconfig and CMake allow `EXT_TX` and `EXT_RX` to compile independently (with `AMUSANT_IR_SENDCAP` enabled only when both are on). In the declared build variants, `BetaRail` enables **both** `EXT_TX` and `EXT_RX` together (alongside `RAW_DUMP` for `AMUSANT_IR_EXT_DUMP`); all other variants keep both off (`scripts/v2/v2_tools.py check-config` and `ExtTxGateTests`).
- Link report (schema 11 at PR #12; now **schema 12** after PR #15 `460dd11`) tracks **five** non-overlapping buckets: `amusant_ir_ext_rx` (`amusant_ir_(ext_rx_|ext_learn_|esp_ext_)`), `amusant_ir_ext_dump` (`amusant_ir_ext_dump_`, `RAW_DUMP && EXT_RX`), `amusant_ir_ext_tx` (`amusant_(ir_ext_tx_|tx_sampler_|tx_report_|tx_gap_|ir_esp_tx_|ir_bench_tx_|board_vout5_)`, `EXT_TX`), `amusant_ir_sendcap` (`amusant_(sendcap_|ir_sendcap)`, `EXT_TX && EXT_RX`), and `amusant_ir_learn_long` (`amusant_learnlong_`, `LEARN_LONG`). Each must be non-zero when its gate(s) are on and zero when off.
- Off: no code is linked, no `sendcap` string is in the image, and GPIO9 is never touched.

## Wiring
| StickS3 Grove (HY2.0-4P) | Wire color (owner-verified on Seeed cable) | Connects to |
|---|---|---|
| 5V (`EXT_5V`) | Red | `V` on each emitter module |
| GND | Black | `G` on each emitter module |
| G9 (GPIO9, fixed) | White | `S1` on each emitter module (yellow on CIRCUS Pi emitter cable; cross-connect via Dupont leads) |
| G10 (GPIO10, fixed) | Yellow | **Not connected to emitters** (insulate). Reserved for external receiver (task 23, `docs/v2/ir-ext-rx.md`) |

*(Note: wire colors can vary across cables; always trace from the StickS3 `PORT.A` pinout and the module PCB silkscreen rather than color alone.)*

- Check Grove cable continuity before applying power.
- Do not power external emitters from another supply; `EXT_5V` powers them only while a send (or built-in-receiver learn) holds the rail claim (ADR-6).
- An active Grove hub (e.g., PbHUB) cannot carry a 38 kHz RMT signal; use passive wiring (breadboard/WAGO/passive hub/Dupont splitters).

## Pin ownership and states (design 8.11)
`AMUSANT_GROVE_G9_GPIO` (9) and `AMUSANT_GROVE_G10_GPIO` (10) are fixed constants in `amusant_grove_pins.h`, checked distinct by `_Static_assert`. This gate owns **G9 only**, output only, and never names G10.

| TX gate (G9) | RX gate (G10) | Boot | Send (rail claimed) | Built-in learn (rail claimed) | External learn (no rail) | Idle / error paths |
|---|---|---|---|---|---|---|
| off | off | G9 untouched, G10 untouched | G9 untouched, G10 untouched | G9 untouched, G10 untouched | N/A | G9 untouched, G10 untouched |
| on | off | G9 output-low, G10 untouched | G9 RMT TX, G10 untouched | G9 output-low, G10 untouched | N/A | G9 output-low, G10 untouched |
| off | on | G9 untouched, G10 unconfigured | G9 untouched, G10 unconfigured | G9 untouched, G10 unconfigured | G9 untouched, G10 RMT RX input | G9 untouched, G10 unconfigured |
| on | on | G9 output-low, G10 unconfigured | G9 RMT TX, G10 unconfigured (except `sendcap`: G10 armed before send) | G9 output-low, G10 unconfigured | G9 output-low, G10 RMT RX input | G9 output-low, G10 unconfigured |

- **Boot (`ESP_SYSTEM_INIT_FN`, `SECONDARY`, `BIT(0)`, 300):** G9 driven output-low (latch low, `SIG_GPIO_OUT_IDX`, then `GPIO_MODE_OUTPUT` with pulls off). A boot failure marks the gate failed and does not abort boot; every subsequent send fails closed (`io_error`) before transmitting.
- **Claim:** G9 driven output-low again whenever `EXT_5V` claim succeeds (including built-in learn, which powers the modules).
- **TX open (option A):** after `rmt_new_tx_channel` on GPIO46, reads back `cfg.sig_out` via `gpio_get_io_config(46, &cfg)`. Must be in `81..84` (`RMT_SIG_OUT0_IDX..RMT_SIG_OUT3_IDX`); otherwise fails closed before transmitting. Then calls `esp_rom_gpio_connect_out_signal(9, sig, false, false)`.
- **TX close / error / cancel / timeout / preemption:** disconnects G9 back to `SIG_GPIO_OUT_IDX` and drives it output-low **before** disabling/deleting the RMT channel and releasing the rail. A failed rail release keeps the claim (ADR-6) with G9 low.

## Send-time `vout5_mv` sampler (requirement 4.13(d))
- Reads PMIC register pair `0x26` (`5VOUT`, read-only, under the board lock, lock wait ≤5 ms via `amusant_board_vout5_sample`).
- Runs from immediately after `EXT_5V` claim succeeds, during settle and TX wait (10 ms slices), and stops **just before** `amusant_board_rail_release()`.
- Reports one bounded wired-only line after every measured send (from any source; never in Muse replies or BLE/Link):
  `@amusant.ir.tx sample samples=<N> vout5_min_mv=<M> first=<F> max=<X> last=<L> gap_max_us=<G> where=<on_first|between|last_off> failed_reads=<F> result=PASS|FAIL:<reasons>`
- `first`, `max`, and `last` are diagnostic-only (do not change the pass rule) to distinguish a stale pre-boost ADC read at rail-on from an actual mid-send droop.
- Pass rule: `samples > 0`, `gap_max_us <= 20000` (20 ms, covering rail-on→first, consecutive samples, last→rail-off), and `vout5_min_mv >= 4600` (4.6 V). A gap >20 ms or a count of 0 is a **failed measurement**, never a silent pass.

## Send-and-capture bench command (requirement 4.13(b))
Compiled only when both `CONFIG_AMUSANT_IR_EXT_TX` and `CONFIG_AMUSANT_IR_EXT_RX` are on (`BetaRail`). Wired console only, `AMUSANT_SRC_BENCH` only (no menu, no Muse, no rules):

```text
>amusant.ir sendcap <id> [nosample]
```

- `<id>` is a stored record (`ir<N>`) or `bench`. Optional `nosample` turns off the `vout5` sampler for that transaction only (so the run can check whether I2C reads disturb the captured envelope).
- One IR transaction in two phases: arm external RX on G10 first (400-symbol buffer, `AUDIO_EXCL` kept, no rail for RX), run normal send (rail claim, dual output on GPIO46 + G9, TX close, rail release), then wait up to 300 ms for capture completion and compare:
  - NEC: decoded address and command equal; prints 16-bit tags only (never address/command).
  - AC344: all 43 bytes equal, LSB first.
  - Timings: every mark and space within `max(20%, 150 us)` of nominal (NEC 9000/4500, 560, 560/1690; AC344 3300/1700, 400, 500/1250).
- Prints `PASS` or `FAIL` with the first mismatch (`no_capture`, `bad_level`, `length`, `decode`, `address`, `command`, `byte`, `timing`, `unsupported`) and the first 8 raw pairs.

## Bench procedure for requirement 4.13 (owner; updated after `BetaRail-extio4`)
Record each part (a)–(d) as `PASS`, `FAIL`, `NOT RUN`, or `NOT MET` in `docs/v2/gate-g1.md` or its successor. All four must pass to close task 21. Owner runs flash commands after a fresh verified backup (`AGENTS.md` invariant 7). Latest bench image: **`BetaRail-extio4`** (`5c75db0`).

1. **4.13(a) Actuation:** Cover the built-in LED. With each external emitter alone fixed in front of its appliance (StickS3 not aimed at it), actuate the TV (NEC) and A/C (AC344) from both the device menu and an authorized Muse `ir.send`.
2. **4.13(b) Waveform equivalence:** Place the external receiver (task 23) ≥30 cm in front of one uncovered emitter at a time (built-in LED, emitter A, emitter B; others covered). Run `>amusant.ir sendcap <id>` at least 3 times each for NEC and AC344. Repeat once with `nosample`. Record all verdicts and timing ranges. (Carrier frequency/duty and same-send synchrony across paths remain **UNVERIFIED**.)
3. **4.13(c) Missing (b):** If (b) cannot run, record requirement 4.13 as **NOT MET** (do not pass on (a) and (d) alone).
4. **4.13(d) Rail load:** Run ≥10 sends including ≥3 AC344 long frames from menu and Muse. Verify every `@amusant.ir.tx sample` line has `samples > 0`, `gap_max_us <= 20000`, `vout5_min_mv >= 4600`, and no `reset:brownout` in `>amusant.diag`. Record module count and measured drop/current. Fallback if sampling cannot run: multimeter min-hold on Grove 5 V pin against GND (record meter model and response time; same 4.6 V limit).

## Bench results (2026-12-26, `BetaRail-extio2` / `BetaRail-extio3`)
Raw logs are git-ignored under `.cache/v2/evidence/session/`; only redacted metrics appear below (no UUIDs, no remote address/command hex, no network or device identifiers).

- **Boot check (`extio2-status-20261226-154300.raw.log`, `BetaRail-extio2`):** `t=56s`, `reset:"poweron"`, `app.len=3411968`, `wifi=up ws=up raw=up ble=off`, `rail_allowed:true`, `rail_claims:0`, `rail_fault:false`, `@amusant.ir.tx last samples=none`.
- **1-emitter test (`exttx-1mod-20261226-161034.raw.log`, `BetaRail-extio2`):** passive 6-port Grove hub + Dupont cross-wiring (`G9` white → `S1` yellow). Owner-reported TV toggled at ~5–6 m (built-in LED ~2.5 m). 11 measured sends (2 long `samples=51`, 9 short `samples=12–13`), all `failed_reads=0`, `gap_max_us=12,026–12,332 us`, `vout5_min_mv=910–918` (`FAIL:vmin`), continuous `ws=up`, no brownout/reset (`t=1707s`→`1797s`).
- **2-emitter attempt (`exttx-2mod-20261226-191227.raw.log`):** 1 line (`### closed`, 32 B) because USB slipped while moving the laptop; excluded (no serial data).
- **2-emitter test (`extio3-2mod-20261226-192539.raw.log`, `BetaRail-extio3`, commit `02b387a`, `muse-gadget.bin` SHA-256 `8e8f797feaad3f13ae8423d6b11e23cfc5fb27795dce7aa47c36cb9a1c71d3b9`):** two emitters attached simultaneously (one aimed at TV, one at A/C). Continuous `ws=up`, `ble=off`, `int=75K/58K min=68K`, no brownout/reset (`t=117s`→`302s`), all `failed_reads=0`, all `result=FAIL:vmin`:

| # | Time (s) | Source / target | Owner result | `samples` | `first` | `max` | `last` | `vmin` | `gap_max_us` |
|---:|---:|---|---|---:|---:|---:|---:|---:|---:|
| 1 | `17.498` | Menu TV (NEC) | Missed (aim) | 12 | 940 | 940 | 940 | 940 | 12,173 |
| 2 | `25.519` | Menu TV (NEC) | ON OK | 12 | 940 | 940 | 940 | 940 | 12,119 |
| 3 | `40.569` | Menu TV (NEC) | OFF OK | 12 | 908 | 908 | 904 | 904 | 12,162 |
| 4 | `58.089` | Menu A/C (AC344) | ON OK | 51 | 932 | 932 | 930 | 930 | 12,183 |
| 5 | `70.293` | Menu A/C (AC344) | OFF OK | 51 | 934 | 934 | 932 | 932 | 12,165 |
| 6 | `165.047` | Muse `ir.send` TV (NEC) | ON OK | 12 | 916 | 916 | 916 | 916 | 14,311 |
| 7 | `178.667` | Muse `ir.send` TV (NEC) | OFF OK | 12 | 946 | **5102** | **5102** | 946 | 12,581 |

**Key observation (narrowed, R1-6):** on send #7 (12 samples, ~130 ms), `vout5_mv` jumped from pre-boost `946 mV` to **`5102 mV`** and stayed at `5102 mV` through `last`. On sends #1–#6 (including 516 ms AC344 frames), register `0x26` stayed at ~904–940 mV. This is **consistent with** PMIC register `0x26` updating slower than a 130–520 ms IR send (only 1 of 7 sends caught a post-boost value); however, **it does not exclude a transient mid-send droop** on sends #1–#6 or between ADC conversions. Requirement `4.13(d)` therefore stays **NOT MET** until verified by multimeter min-hold (or an independent fast measurement).

**`sendcap` bench results (2026-12-26, `BetaRail-extio3`, External Emitter A ≥ 30 cm):**
- `sendcap-ir7-20261226-201159.raw.log`: `sendcap ir7` returned `not_found` because the store was still `unloaded` on cold boot (`register_resolver()` in `amusant_store_esp.c` runs lazily on the first store job; `s_records` itself is an additive 3-slot table and `amusant_store_resolve` already permits `AMUSANT_SRC_BENCH` under `#if AMUSANT_IR_SENDCAP`). Fixed in `submit_sendcap` to trigger an async `AMUSANT_STORE_JOB_LOAD` when `ss.state == AMUSANT_STORE_UNLOADED`.
- `sendcap-bench-20261226-201352.raw.log` (NEC RAM frame `tag=867f`, external emitter A aimed at external receiver ≥ 30 cm, no raw address/command logged):

| Run | Command | Verdict | Details (`tol = max(20%, 150 us)`) |
|---:|---|---|---|
| 1 | `sendcap bench` | `FAIL` (`length`) | `got 2 pairs` (`9133:2167,644:0` — repeat code from preceding `learn ext` press) |
| 2 | `sendcap bench` | **`PASS`** | `34/34`, `tag_sent=867f tag_cap=867f`, `hdr=9054/4444`, `mark=[584..656]`, `zero=[476..524]`, `one=[1624..1653]`, `worst=+96us@30`, `fails=0` |
| 3 | `sendcap bench` | **`PASS`** | `34/34`, `tag_sent=867f tag_cap=867f`, `hdr=9054/4444`, `mark=[584..656]`, `zero=[474..524]`, `one=[1625..1653]`, `worst=+96us@30`, `fails=0` |
| 4 | `sendcap bench nosample` | **`PASS`** | `34/34`, `tag_sent=867f tag_cap=867f`, `hdr=9069/4429`, `mark=[532..657]`, `zero=[474..598]`, `one=[1606..1653]`, `worst=+97us@1`, `fails=0`, `sampling=off result=NOT MEASURED` |

The `nosample` control matches the sampled runs (`worst=+97 us` vs `+96 us`), confirming the I2C `vout5` sampler does not distort the captured NEC envelope.

**Full `4.13(b)` matrix on `BetaRail-extio4` (2026-12-27, commit `5c75db0`, `muse-gadget.bin` SHA-256 `224328a3675ff7f5ff27b80c80b53f31710f2582da79bb8d3a2ea85af033cf13`, `report_schema: 11`):**
- Cold-boot R1-1 verified (`extio4-sendcap-emitterA-20261227-020001.raw.log`): first `>amusant.ir sendcap ir7` answered `pending (loading store; retry)` and loaded NVS asynchronously; all subsequent `sendcap ir7` and `sendcap ir5` calls resolved stored records directly.
- Probe run (`ir1` NEC `tag=4d6d` 34/34 `worst=+70 us`, `ir4` NEC `tag=867f` 34/34 `worst=+75 us`, `ir5` AC344 346/346 `worst=+100 us`, `ir6` AC344 346/346 `worst=+100 us`, all `PASS`, `fails=0`).
- **6-cell matrix — 24/24 `PASS`, `fails=0`, `tol = max(20%, 150 us)`** (3 sampled + 1 `nosample` per cell, ≥30 cm, other emitters covered):

| Emitter | Protocol / ID | Log | Sampled (3×) `hdr` / `worst` | `nosample` `hdr` / `worst` | `vout5` `max` seen (sampled) |
|---|---|---|---|---|---|
| Built-in LED | NEC `ir7` (34/34, `tag=867f`) | `extio4-sendcap-builtin-nec-20261227-020216.raw.log` | `9030..9071/4431..4445`, `+76..+94 us` | `9096/4403`, `-97 us` | `926–928 mV` (no refresh) |
| Emitter A | NEC `ir7` (34/34, `tag=867f`) | `extio4-sendcap-emitterA-20261227-020001.raw.log` | `9053..9055/4444..4446`, `-79..+101 us` | `9054/4442`, `+78 us` | `958–962 mV` (no refresh) |
| Emitter B | NEC `ir7` (34/34, `tag=867f`) | `extio4-sendcap-emitterB-both-20261227-020738.raw.log` | `9004..9075/4425..4494`, `-58..+96 us` | `9032/4468`, `+74 us` | `934–936 mV` (no refresh) |
| Built-in LED | AC344 `ir5` (346/346) | `extio4-sendcap-builtin-ac344-20261227-021144.raw.log` | `3346..3372/1654..1680`, `-105..+99 us` | `3344/1679`, `-106 us` | `972, 996, 5122 mV` |
| Emitter A | AC344 `ir5` (346/346) | `extio4-sendcap-emitterA-ac344-20261227-021110.raw.log` | `3319..3371/1652..1706`, `-77..+99 us` | `3297/1704`, `-101 us` | `942, 992, 5152 mV` |
| Emitter B | AC344 `ir5` (346/346) | `extio4-sendcap-emitterB-ac344-20261227-021028.raw.log` | `3312..3341/1685..1712`, `-79..+74 us` | `3315/1712`, `+71 us` | `5118, 5142, 5112 mV` |

All 6 `nosample` controls match the sampled runs closely, confirming the I2C `vout5` sampler does not distort NEC or AC344 envelopes. This also closes the "A/C waveform NOT MEASURED" note from `docs/v2/gate-g1.md` section 6 for the encoder envelope (carrier frequency/duty and same-send synchrony remain **UNVERIFIED**).

**Requirement 4.13 status (2026-12-27):**
- **4.13(a) Actuation:** **IN PROGRESS** — Menu TV/A/C and Muse `ir.send` TV succeeded with 2 emitters attached; still open: Muse `ir.send` for AC344 and per-emitter isolation check.
- **4.13(b) Waveform equivalence:** **`PASS`** — 24/24 runs across built-in LED, Emitter A, and Emitter B for both NEC (`ir7`, 34/34) and AC344 (`ir5`, 346/346, all 43 bytes equal), including `nosample` controls (`fails=0`, `worst` within `-106..+101 us` vs `tol=max(20%, 150 us)`).
- **4.13(c) Missing (b):** N/A — `(b)` ran and passed.
- **4.13(d) Rail load:** **NOT MET** (owner waiver **2026-12-27** for PR #12 merge; remains tracked as a follow-up multimeter min-hold check to close Task 21) — across all runs (incl. 5 of 9 AC344 `extio4` sends catching `5112–5152 mV` and zero brownout/reset, `failed_reads=0`, `gap_max_us <= 14,311 us`), PMIC `0x26` updates too slowly to rule out transient mid-send droop on non-refreshing sends or between conversions; multimeter min-hold fallback still pending.

**Note:** `rmt_tx_wait_all_done(588): flush timeout` log lines during sends are expected cosmetic output from the 10 ms `wait_slice` polling loop.

## Open items (NOT RUN / OPEN)
- Per-emitter isolation check + Muse `ir.send` AC344 actuation (finish 4.13(a)).
- Rail-load verification (`4.13(d)`) — PMIC `5VOUT` ADC too slow to verify ≥4.6 V across every send; multimeter min-hold fallback needed to close (including 3-emitter test if desired).
- Same-send synchrony between GPIO46 and G9 is **UNVERIFIED** (single demodulating receiver sees one path per send).
- Carrier frequency, duty cycle, and module LED current are unmeasured.
