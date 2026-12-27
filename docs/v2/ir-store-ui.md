# Jellii Unleashed (Amusant v2): IR signal store and Tools UI (task 5)
> **Historical record** (state when this part of the PR stack was written, 2026-12-15 to 2026-12-19). Statements below that hardware was not run, that transmit or receive was untested, or that a document arrives in a later PR describe that state. Current status: [`gate-g1.md`](gate-g1.md); transmit presets and their hardware results: [`ir-tx-presets.md`](ir-tx-presets.md).
> **Status of this document in the PR stack (plan PR 3 = GitHub #5).** Design and host-test evidence for task 5. Nothing in this document was measured on a device. On hardware, only the empty-store paths were seen (Tools opened, learn timeout and cancel, 20 cycles, store `ready` with 0 records; `gate-g1.md` section 4.5, PR 5, owner-run on a combined-tree `BetaRail` image). A first real learned signal could not be stored because **IR receive is BLOCKED (hardware)** (`ir-service.md` section 13). Save, reboot persistence and the owner-wipe seam on a device are NOT RUN. Independent builds of this PR's own tree (`IrTools`, `IrMuse`; full builds VERIFIED at `5a9bf7e` only, NOT RUN at the current head) are recorded in `ir-muse.md` section 9 (restacked on `main` after PR 2 merged). Numbers elsewhere in this document are from the combined development tree and are historical.

> **Post-Task-24 update (schema 2, `CONFIG_AMUSANT_IR_LEARN_LONG`):** the `596 B` / `schema 1` figures below describe builds **without** `CONFIG_AMUSANT_IR_LEARN_LONG` (still unchanged for `Diag`/`IrMuse`/`Beta` etc.). On `BetaRail` (`CONFIG_AMUSANT_IR_LEARN_LONG=y`, [`ir-learn-long.md`](ir-learn-long.md)), the store **loads** both schema 1 (`596 B`, preserving existing records) and schema 2 (`868 B`), and **writes** schema 2 (`596 B` + `4 × 68 B` long-frame sidecar slots inside the same CRC-32 A/B blob; `<= 4` learned long frames, `<= 64 B` payload each). NVS entries per image rise from `<= 22` to `<= 31` (`3 + ceil(868/32)`), ~63 entries footprint (4.5% of 1,386) and ~94 peak during a commit (6.8%), still under the same reserve rule. **Rollback warning:** deleting individual learned long records does **not** shrink the blob or downgrade `buf[4]` back from `2` to `1`. On schema-1 firmware (`CONFIG_AMUSANT_IR_LEARN_LONG=n`, including `main`, PR #12, PR #13, and pre-PR #7), `amusant_store.c:read_slot()` passes `sizeof(st->buf) == 596` to `nvs_get_blob()`, so the `868 B` blob hits `ESP_ERR_NVS_INVALID_LENGTH` → `AMUSANT_INVALID` → `SLOT_INVALID` → **`AMUSANT_STORE_DAMAGED`** *before* `amusant_store_decode()` reads `buf[4]` (not `INCOMPATIBLE` / `Store newer`); a fresh save (`id == 0`) then overwrites existing NEC records. Restore the pre-upgrade flash backup (or wipe and re-learn) when rolling back to any schema-1 firmware.

Task 5 of `.kiro/specs/jellii-unleashed/tasks.md` (requirements 1.3, 2.4,
3.1-3.3, 4.1-4.5, 4.7, 5.1-5.6, 10.1-10.3), lean policy. Offline code only:
no firmware build, no device access. Code: `components/amusant/amusant_store*.c`,
`amusant_tools*.c`, seams `patches/v2/0004`, `0005`. IR service: [`ir-service.md`](ir-service.md).

## 1. Storage format

| Item | Value |
|---|---|
| Where | NVS namespace `amusant_ir` in the existing `nvs` partition; no new partition or filesystem |
| Keys | `a`, `b`: two copies of one store image; `w`: owner-wipe tombstone |
| Image | 596 B, little-endian: header 16 B (magic `AIR1`, schema 1, record size 36, capacity 16, count, generation, next ID), 16 records x 36 B, CRC-32 |
| Record | ID (u16), flags (bit 0: Muse allowed, default 0), protocol (NEC), address, command, variant, label (<= 24 B UTF-8, default `IR <n>`), 4 reserved bytes |
| IDs | `ir<N>`, N = 1..65534, never reused before an owner wipe; an overwrite keeps the ID and clears the Muse permission |
| Commit | Write the slot that does not hold the current image with generation + 1, read it back byte for byte, then switch the RAM copy. The other slot stays valid, so any interruption leaves the old or the new image |
| Load | Both slots validated (CRC, schema, packing, label UTF-8, unique IDs, id < next ID); the valid one with the higher generation wins. A record whose kind byte or frame this firmware does not know (an unknown variant, an unknown long-frame protocol) does not damage the slot: only that record is hidden and counted (`unusable` on the bench status line), the others stay usable, and a rewrite keeps it byte for byte (`ir-tx-presets.md` section 6.6; firmware before PR 7 marks such a slot damaged instead). None valid: `damaged` (nothing usable; a new save starts afresh). A newer schema: `incompatible` (never read or overwritten). Unreadable: `io_failed` (refused, retried; nothing erased) |
| Writes | Only `local_ui` with `confirmed = true`; anything else `denied` before any NVS call. Full (16): `resource_low` |
| Reads by the broker | RAM copy only: `local_ui` any record; `muse` only records with the permission on (task 6 adds the global opt-in); bench and rules `denied` |

## 2. NVS budget (from the partition table and ESP-IDF v6.0.3 docs, not the device)

| Quantity | Value | Label |
|---|---|---|
| Partition | `nvs`, 0x11000, 0xC000 = 48 KiB = 12 pages of 4,096 B | VERIFIED (`partitions_muse_8mb.csv`) |
| Entries | 126 x 32 B per page, 1,512 in total; NVS keeps one page free for compaction, so at most 1,386 hold data | VERIFIED (entry size, 126 per page: `nvs_flash.rst`); one free page INFERRED |
| One image | 19 data entries + 1-2 chunk headers + 1 blob index = at most 22 entries | computed (`amusant_store_nvs_entries`) |
| Store footprint | at most 2 x 22 + 1 namespace = 45 entries (3.2 % of 1,386); + 1 tombstone during a wipe | computed |
| Peak during a commit | + 22 (NVS writes the new blob before dropping the old one): 67 entries (4.8 %) | computed |
| Reserve rule | A write runs only if, after it, max(126 entries, half of what was available) stays available (`nvs_get_stats` `available_entries` at write time) | implemented, host-tested |
| Upstream's current use | not read: owner data was not decoded from backups or the device | NOT RUN |

RAM (host x86-64 `sizeof`; the 32-bit target is not larger): store state with
its scratch buffers 2,992 B and Tools page 1,336 B, each one PSRAM allocation
on first use. Store task: 4,096 B internal stack, only while a job runs.
Static `.bss`, flash size and DIRAM deltas: NOT RUN (task 6 builds).

## 3. Owner-data wipe seam (seam 0005)

`owner_data.c` `forget()` (unpair, reset, a new owner's setup) calls
`amusant_owner_forget()` before upstream's NVS sweep. It closes the store at
once (every list, resolve, save and job refused until the restart), writes the
tombstone, erases both slots, reads them back, then drops the tombstone. If a
slot stays, `forget()` returns false (fail closed, as for any upstream entry
that would not erase), the store stays `failed_closed`, and the tombstone makes
every later boot finish the wipe before any access. Upstream's sweep erases the
namespace too (it is on no keep list; static test). Host tests: success,
erase failure, tombstone write failure, lock timeout, reboot recovery.

## 4. UI (seam 0004)

`MUSE_APP_VIEW` was evaluated and not used: it is a hidden symbol selected only
by `MUSE_WASM_APPS` (`components/muse_apps/Kconfig`), and turning it on adds the
unrelated "Run apps"/"Apps" menu rows and the apps setting (`muse_menu.c`,
`muse_settings.c`). Instead one **Tools** row (after Wi-Fi, outside the
Left/Right setting rows) opens a menu page drawn with the menu's own title,
page and hint labels: no new LVGL object, no WAMR. `v2_tools.py` fails any v2
build with `MUSE_APP_VIEW=y`.

```text
Tools: IR remote | Exit
IR remote: Learn new | IR 1 .. IR 16 (" M" = Muse allowed) | Back
Learn: "n s left", Cancel (either button) -> Preview | result
Preview (NEC variant, 16-bit tag): Save (or Replace... when full) | Test send | Discard
Record: Send | Muse: allow/stop -> Yes/No | Delete -> Yes/No | Back
Yes/No pages focus No first; Back = No. Results: Sent + "Not checked", Saved as IR n, errors
```

Down (side) moves, Select (front) acts; one-choice pages take either button;
keys are ignored while a send or save runs. Lines <= 13 characters, <= 10
lines, title <= 14 (host-tested bounds for the 135 x 240 menu page; not seen
on the device). Input routing is upstream's: `muse_input.c` gives the pairing
prompt the confirming press before the menu, and the talk key is push-to-talk
only while the menu is closed (static tests on the pinned source). Closing the
menu (Exit, 30 s idle, screen off, call, video) cancels a learn; the idle close
waits while an operation runs; late results are dropped by request ID. All
work is local; nothing calls the network.

## 5. Gates and checks

`CONFIG_AMUSANT_IR_STORE` (depends on `AMUSANT_IR`) and `CONFIG_AMUSANT_TOOLS`
(depends on the store), both default n. Variant `IrTools` = IrOn + both
(`config/sdkconfig.muse-amusant-v2-tools`). Post-build checks: store/owner and
Tools symbols only in IrTools and required there; IR rail and IRAM RMT still
refused. No new console word: `>amusant.ir status` gains one store counter line.

## 6. Tests and checks run (2026-12-14)

| Check | Result |
|---|---|
| `tests/v2/amusant_store_test.c` (codec property, corrupt and newer slots, full, overwrite, policy, budget, 400-case interrupted-commit property, wipe and failed wipe) | 3,769 checks PASS |
| `tests/v2/amusant_tools_test.c` (routing, confirmations, replace when full, cancel, stale and late replies, watchdog, preemption, disabled, store states, owner wipe while open, 60 x 400-step random property) | 203,558 checks PASS |
| Existing C tests (diag, IR) | PASS |
| Python (`test_v2_tooling.py`, `test_scan_secrets.py`) | 98 tests, PASS (IrTools build evidence skipped: NOT RUN) |
| `scripts/v2/compile_check.py` (target GCC, Diag build flags, all new sources and both seam files, features on and off) | PASS, compile only |
| `Build-AmusantV2.ps1 -Variant IrTools -PrepareOnly` | PASS: 0004, 0005 apply after 0001-0003; tree guard PASS |

## 7. Open items

1. Task 6: first IrTools build (flash/DIRAM deltas, `.bss`, link checks now enforced).
2. Task 6: the store loads when Tools opens; Muse `ir.list`/`ir.send` must queue a load job first (resolve answers `unavailable` until then).
3. Hardware (G1, task 7): layout on the real screen, store-task stack high-water mark, NVS commit time; interrupted writes only with owner consent.
4. Tools strings are English only (G2 captions); diag snapshot flags do not list store/tools yet (line worst case 440/448 B).
