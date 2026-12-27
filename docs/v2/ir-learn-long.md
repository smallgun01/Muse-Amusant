# Learned long IR frames on the device (task 24)

Status: **DONE — implemented and formally hardware-bench verified on `BetaRail-learnlong1` (commit `1eeae9b`, 2026-12-27).** Real A/C actuation (Menu ON, Muse `ir.send` OFF ×2, 25°C pre-test) is **OWNER-REPORTED PASS**. Cold-boot NVS persistence, schema 1→2 upgrade (`records: 5 -> 9`, `unusable: 0`), and slot reclamation (`ir8..ir11` deleted → `ir12..ir15` saved, `gen:29`) are **VERIFIED**. Formal `requirements.md` 4.19 (26°C): **C1 PASS**, **C2 PASS** *(owner-approved 2026-12-27 narrow clock-field exception for RF09T1 minute-of-day bytes `(39, 40)` and `(41, 42)`)*, **C3 PASS**, **C4 PASS (`diffs=[]` on all 4 frames)**, **C5 recorded**. Spec: requirements 4.16 to 4.19, `design.md` section 11, task 24.

## Architecture & gate
- **Gate:** `CONFIG_AMUSANT_IR_LEARN_LONG` (default `n`, `depends on AMUSANT_IR_EXT_RX && AMUSANT_IR_STORE`), enabled only in `config/sdkconfig.muse-amusant-v2-rail` (`BetaRail` only; no new variant, `AGENTS.md` invariants 4 and 11 unchanged). Owns no GPIO pin (captures on G10 under `CONFIG_AMUSANT_IR_EXT_RX`).
- **Decoder & validator** ([`amusant_ir_learn_long.h`](../../components/amusant/include/amusant_ir_learn_long.h), [`amusant_ir_learn_long.c`](../../components/amusant/amusant_ir_learn_long.c)): pure C, zero ESP-IDF deps, zero dynamic allocation, zero GPIO refs. Prefix `amusant_learnlong_` keeps the link report **schema 12** bucket `amusant_ir_learn_long` disjoint from `amusant_ir_` and `amusant_long_`.
  - Enforces requirement 4.16 bounds: 38 kHz carrier only, `<= 400` pairs, `<= 1 s` duration, non-overlapping mark/space timing windows covering both nominal TX (`3300/1700, 400, 500/1250, 400`) and verified RF09T1 RX (`3458-3460/1642-1648, 459-512, 383-474/1165-1236, 487`), fixed header `01 10 00`, and bitwise complement pairs `(3,4)..(41,42)`.
- **Store schema 1→2** ([`amusant_store.h`](../../components/amusant/include/amusant_store.h), [`amusant_store.c`](../../components/amusant/amusant_store.c)):
  - Backwards-compatible load of **schema 1** (`596 B`, preserves existing `ir1..ir7` records seamlessly).
  - Writes **schema 2** (`868 B` = `596 B` + `4 × 68 B` sidecar slots `[proto:1, len:1, rsv:2, bytes:64]`, single CRC-32 A/B atomic blob).
  - Enforces max **4** learned long records, max **64** payload bytes each, local confirmed UI write only, default `remote_allowed = false`, slot reclamation on delete/replace, unknown record `kind` skipped per record and preserved byte-for-byte, and atomic owner wipe via existing `"a"`/`"b"` erase.
- **Shared TX path:** `amusant_long_tx_run_bytes()` extracted in [`amusant_ir_long.c`](../../components/amusant/amusant_ir_long.c) so built-in presets and learned long frames use the exact same composite RMT encoder, leases, rate limit, `EXT_5V` rail rules (ADR-6), and G9 external emitters. Missing slot or `repeats != 0` refuses before any lease or rail claim.
- **UI & privacy:** `AMUSANT_TOOLS_PREVIEW` shows only `AC344 learned` and `43 bytes` (no address, tag, or hex). Muse `ir.list` exposes no payload bytes.
- **Wired-only readback:** `>amusant.ir long <id>` (`amusant_ir_console.c`, behind `amusant_diag_wired_source()`, cold-boot auto-load guard; absent from Muse and BLE allow-lists).
- **Rollback (corrected per schema 2 code):** once any write runs under `CONFIG_AMUSANT_IR_LEARN_LONG=y`, the NVS blob is upgraded from schema 1 (`596 B`, `buf[4] == 1`) to schema 2 (`868 B`, `buf[4] == 2`). Deleting individual learned long records clears their sidecar slots **but does not downgrade `buf[4]` back to `1`**. Schema-1 firmware with `buf[4] > AMUSANT_STORE_SCHEMA` checks (`main`, PR #12, PR #13) marks it `AMUSANT_STORE_INCOMPATIBLE` (`Store newer`) and refuses read and overwrite; older firmware that judges it `DAMAGED` will overwrite existing NEC records on a fresh save. Roll back by **restoring the pre-upgrade flash backup** (e.g. `pre-learnlong1.bin`) or wiping and re-learning on the older firmware (`docs/v2/ir-store-ui.md` top note).

## Build evidence (`BetaRail-learnlong1`, commit `1eeae9b`)
- ESP-IDF v6.0.3, `report_schema: 12`, `config_problems: []`, `signature_problems: []`, `link_problems: []`, `dependencies.lock` unchanged (`88b8e37b...`).
- `app_bytes`: `3,411,968` (slot `4,063,232`, **`651,264 B` / `636.0 KiB` / `16.0%` free**, meets 512 KiB target).
- Key symbols: `amusant=166`, `amusant_ir=76`, `amusant_store=22`, `amusant_tools=15`, `amusant_presets=8`, `amusant_ir_dump=4`, `amusant_ir_ext_rx=5`, `amusant_ir_ext_dump=1`, `amusant_ir_ext_tx=18`, `amusant_ir_sendcap=7`, **`amusant_ir_learn_long=3`**, `amusant_muse=20`, `wamr=0`, `hid=0`.
- SHA-256:
  - `muse-gadget.bin`: `5a655ee92b46f200aaf2f4485a9f43f487e4c3cee675087023d6f1afc5d01198`
  - `bootloader/bootloader.bin`: `e6c9e1b57b09796d5eee65a11936086d70a9fe139714333f63dca8f5fd8ad986`
  - `partition_table/partition-table.bin`: `67b8fece16bf24b7ce2acacbfeeb6fbbfb643437f039931c0a153dbc155340b2`
  - `ota_data_initial.bin`: `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f`

## Offline test verification
- **Host C (GCC 16.2.0 `-std=c11 -Wall -Wextra -Werror -Wformat=2`):** **15/15 test programs PASS** — incl. `amusant_ir_learn_long_test` (54 checks), `amusant_store_learn_long_test` (45 checks), `amusant_ir_ext_rx_test` (379 checks), `amusant_store_test` (3,795 checks), `amusant_tools_test` (204,368 checks).
- **Python:** `LearnLongGateTests` **6/6 OK**, `test_companion` **21/21 OK (skipped=1)**, `BleAllowListTests` / `ExtRxGateTests` / `ExtTxGateTests` PASS.

## Hardware bench results (2026-12-27, `BetaRail-learnlong1`)
Raw logs remain git-ignored under `.cache/v2/evidence/session/`.

1. **Boot & schema 1 compatibility (`t24-status-20261227-140521.raw.log`):** `reset:"poweron"`, `link:"connected"`, `store:"ready", records:5, unusable:0, gen:15, slot_invalid:0`, `dma free=69K / largest=59K`, `int min=69K`. Owner visually confirmed all 5 existing records intact.
2. **4× AC344 external learns (`t24-learn2-20261227-141126.raw.log`):** remote ≥ 30 cm from `IRM-3638N3` on `3V3_L2` + G10 (earlier `t24-learn-20261227-140809.raw.log` had unpowered receiver `g10_open=0 toggles=0`, immediately fixed by restoring power):
   - `14:11:34` (`ir8`, ON), `14:11:44` (`ir9`, OFF), `14:12:43` (`ir10`, ON, **+69 s**), `14:12:52` (`ir11`, OFF): all 4 **`status=ok`**, `rmt_syms=346`, `g10_open=1 g10_close=1`, **`rail_held=0 rail_fault=0`**, continuous `ws=up`, `int=76K/58K min=67K`.
3. **Cold-boot persistence & auto-load (`t24-readback-20261227-141539.raw.log`):** started `store:"unloaded"`, first `>amusant.ir long ir8` returned `pending (loading store; retry)`, subsequent readbacks returned all 4 records (`ir8..ir11`), `ir12..ir16` returned `not_found`, `store:"ready", records:9, unusable:0, gen:19, slot_invalid:0`.
4. **Actuation (25°C pre-test, `t24-learn2-20261227-142818.raw.log`):** 1 Menu `Send` (ON, `14:28:54`, `samples=52`, `vout5 max=5124 mV`) + `Muse IR access ON` (`14:29:24`) + 2 Muse `ir.send` (OFF, `14:29:52`, `samples=51`, `vout5 max=5126 mV`; `14:30:49`, `samples=52`). All `failed_reads=0`, `gap_max_us=12,205–14,141 us`, zero reset/brownout. **Owner confirmed A/C actuated on all 3 sends (3/3 PASS).**
5. **Formal 26°C acceptance & slot reclamation (`t24-26c-learn-20261227-163655.raw.log`, `t24-26c-20261227-163933.raw.log`):** deleted `ir8..ir11` via Menu (reclaiming all 4 long slots), switched remote to **cool / 26°C / auto fan / default swing**, learned `ir12` ON (`16:37:01`), `ir13` OFF (`16:37:10`), `ir14` ON (`16:38:21`, **+80 s**), `ir15` OFF (`16:38:30`) — all 4 `status=ok`, `rmt_syms=346`, `g10_open=1 g10_close=1`, `rail_held=0 rail_fault=0`. Cold-reboot readback (`store:"unloaded"` → auto-load) returned exact `ir12..ir15`, `ir16..ir17` `not_found`, `store:"ready", records:9, unusable:0, gen:29, slot_invalid:0`.

### Formal `requirements.md` 4.19 C1–C5 verification (26°C, `ir12..ir15`) — **PASS**
| Check | Result | Detail |
|---|---|---|
| C1 (integrity) | **PASS** | All 4 frames length 43; every inverse pair `(3,4)..(41,42)` satisfies `a ^ b == 0xFF` (`bad_pairs=[]`) |
| C2 (stability, +80 s) | **PASS** *(amended)* | Only bytes `(41, 42)` changed (`0F/F0` → `10/EF`, +1/min live clock); all other 41 bytes identical. Owner approved narrow clock-field exception (2026-12-27) in `requirements.md` 4.19 |
| C3 (ON vs OFF) | **PASS** | Both pairs differ **only** at `(27, 28)` (`F1/0E` vs `E1/1E`); clock bytes match within each ON/OFF pair |
| C4 (reference match, 26°C) | **PASS** | **`diffs=[]`** on all 4 frames (`L_on`, `L_off`, `L_on2`, `L_off2`) against `hitachi_ac344.build(True/False)` |
| C5 (unobserved range) | Recorded | `(39, 40) = 04/FB` (ref `00/FF`); `(41, 42) = 0F/F0` (`ir12`/`ir13`) and `10/EF` (`ir14`/`ir15`) (ref `00/FF`; governed by C1/C2/C3 clock rule) |

*(Earlier 25°C pre-test `ir8..ir11`: C1 PASS, C2 PASS `7D/82`→`7E/81` [+69 s], C3 PASS, 25°C `(13,14)=64/9B` vs 26°C ref `68/97` with all other must-match bytes equal; owner-confirmed 3/3 A/C actuation.)*

### RF09T1 live minute-of-day clock evidence
Comparing the 2026-12-26 dumps (`docs/v2/ir-ext-rx.md`) with the 2026-12-27 learned frames shows bytes `(39, 41)` encode big-endian `minutes_since_midnight` (with bitwise complements in `(40, 42)`), running consistently **+42 min** ahead of the PC clock across an ~18 h span:

| Capture (PC clock) | Bytes `(39, 41)` | Minutes | Remote clock | Delta vs PC |
|---|---|---|---|---|
| `2026-12-26 20:02` (dump ON) | `04 DC` | `1244` | `20:44` | **+42 min** |
| `2026-12-26 20:03` (dump OFF) | `04 DD` | `1245` | `20:45` | **+42 min** |
| `2026-12-27 14:11` (`ir8`/`ir9`) | `03 7D` | `893` | `14:53` | **+42 min** |
| `2026-12-27 14:12` (`ir10`/`ir11`) | `03 7E` | `894` | `14:54` | **+42 min** |
| `2026-12-27 16:37` (`ir12`/`ir13`, 26°C) | `04 0F` | `1039` | `17:19` | **+42 min** |
| `2026-12-27 16:38` (`ir14`/`ir15`, 26°C) | `04 10` | `1040` | `17:20` | **+42 min** |

## Minor / residual notes
- **Cosmetic log line:** during a valid AC344 learn, `amusant_ir_learn_poll` emits one `@amusant.ir.rx n=346 ... reason=bad_length` line from the preceding NEC length check before routing into `amusant_learnlong_decode()`. Harmless; left unchanged here so `BetaRail-learnlong1` matches the exact tested commit `1eeae9b`.
- **Optional follow-up:** re-learn one 26°C pair if an exact 26°C C4 match is desired.
- `4.13(d)` rail-load multimeter min-hold check remains tracked under Task 21 (`docs/v2/ir-ext-tx.md`).
