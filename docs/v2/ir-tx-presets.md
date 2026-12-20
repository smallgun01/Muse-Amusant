# IR transmit presets (BetaRail only)

Evidence labels (VERIFIED, INFERRED, UNRESOLVED, NOT RUN) are used only for hardware and measurement claims. Nothing here is independently reviewed, and no device was touched for this document.

## 1. Purpose

Lets the owner check the infrared transmit path on a bench without a receiver. **IR receive is BLOCKED (hardware)**, so no signal can be learned today. `Tools > IR remote > Add preset` offers a few fixed NEC signals. Picking one and confirming it creates an ordinary store record (`amusant_store_save_labeled`, a save that takes a caller-chosen label) that the owner can then send with Test send, and, if allowed, Muse can send.

## 2. Preset table

The table is compiled in (`components/amusant/amusant_ir_presets.c`, at most 8 entries, 3 today). Nothing is typed or swept, and no raw timing exists.

| Label | Protocol | Address | Command | Source |
| --- | --- | --- | --- | --- |
| IR TEST | NEC standard | 0x0000 | 0x00 | Arbitrary valid frame, only for a flash a phone camera can see. Not from any device. |
| AOC POWER | NEC extended | 0xBD00 | 0x01 | Open IR database irdb, `codes/AOC/TV/0,189.csv`, KEY_POWER (device 0, subdevice 189, so address `(189 << 8) \| 0`). |
| AOC MUTE | NEC extended | 0xBD00 | 0x04 | Same file, KEY_MUTE. That file has no volume keys, so none is offered. |

irdb is distributed under its own terms; only these numbers are used.

## 3. Gates and safety

- `CONFIG_AMUSANT_IR_PRESETS`, default `n`, depends on `AMUSANT_IR_STORE` and `AMUSANT_TOOLS`. Only `config/sdkconfig.muse-amusant-v2-rail` sets it, so only `BetaRail` has it. With it off, `amusant_ir_presets.c` is not in the build and the menu row does not exist (tests check the link rules and the tool-derived symbol set).
- The owner picks a preset, then answers a confirmation (`Add preset  <label>?  (Muse off)`). The record is written by the same store path as a learned signal, with the same commit retry and fault behaviour, and with Muse permission off. A full store goes to the same replace pick as a learned signal.
- Sending is the existing path (lease, rail claim, release). `BetaRail` is the only image whose rail may power the emitter. Bench: bare StickS3 on USB, nothing on Grove or Hat.

## 4. Tests (local, worktree at the commit below)

- Host C: 7 programs PASS (`amusant_presets_test` 5,670 checks, `amusant_tools_test` 204,264, `amusant_ir_test` 93,348, `amusant_diag_test` 59,835, `amusant_store_test` 3,772, `board_rail_test` 108, `amusant_muse_test` 403).
- Python: 198 tests, 11 skipped, OK.
- Secret scan (generic checks, whole tree and each commit) PASS; privacy grep for local paths and handoff markers: 0 hits.

## 5. Build evidence

| Variant | Commit | Result |
| --- | --- | --- |
| BetaRail | 0c35d66 (no tracked changes) | PASS: config and link problems none, `CONFIG_AMUSANT_IR_PRESETS=y`, `CONFIG_AMUSANT_IR_RAIL_ALLOWED=y`, preset object linked, app 3,411,968 B, 636.0 KiB free, SHA-256 `4d97958e328d4f5f4f00e4bec7956529a58cae96f4ba7e1bddcde3621116ebcd` |
| Beta | not built | NOT RUN (absence of preset code is shown by the rules and tests only) |

## 6. Hardware and limits

- Flash, camera check and TV test: NOT RUN. An owner-run session (backup, flash, capture, camera check, restore) is planned and kept outside the repository.
- The AOC codes are candidates taken from a public database. They are not confirmed for any particular TV, including the owner's InFocus.
- IR receive is BLOCKED (hardware). A/C protocols are out of scope.
