# External IR receiver on Hat2 3V3 and Grove G10 (task 23)
Status: firmware built (`BetaRail`). **Task 23 merged in PR #13 (`8eeb495`).** **Core bench verified (2026-12-26, `BetaRail-extio3`):** idle 10 s, 1-press NEC learn at 30 / 50 / 100 cm, cancel, and AC344 long-frame rejection/dump **PASS**; **Task 24 go/no-go verdict: GO (owner, 2026-12-26)**. Multimeter readings (steps 1, 2, 13; wired by StickS3 silkscreen, owner-accepted risk) and remaining checklist items (10 cm, amp-busy, full 10x replay, non-rail gate-off) remain **NOT RUN**. Task 21 external emitters (`CONFIG_AMUSANT_IR_EXT_TX`) and `sendcap` are merged in PR #12 (`e308569`, [`ir-ext-tx.md`](ir-ext-tx.md)). Task 24 learned long frames (`CONFIG_AMUSANT_IR_LEARN_LONG`) are merged in PR #15 (`460dd11`, [`ir-learn-long.md`](ir-learn-long.md)). Spec: requirements 4.14 and 4.15, `design.md` sections 8.11 and 10, task 23.

## What it is
One 38 kHz receiver module (CIRCUS Pi IR receiver, IRM-3638N3, silkscreen S1, V, G; owner-reported) gives a clean 3.3 V
demodulated signal. The device learns standard NEC from it with the existing decoder, in one or two presses (a target, not
a result). The built-in receiver and the task 20 interval decoder (not on `main`) are not touched.

## The gate
- `CONFIG_AMUSANT_IR_EXT_RX`: default `n`, `depends on AMUSANT_IR_RAIL_ALLOWED`, turned on only in
  `config/sdkconfig.muse-amusant-v2-rail`, so `BetaRail` only. No new variant (`AGENTS.md` invariants 4 and 11 unchanged).
- `scripts/v2/v2_tools.py check-config` rejects it in every other variant (the exact Amusant symbol set of the variant) and
  anywhere without the rail switch. The link report (schema 11 at PR #12/#13; now **schema 12** after PR #15 `460dd11`) tracks **five** non-overlapping buckets:
  `amusant_ir_ext_rx` (`amusant_ir_(ext_rx_|ext_learn_|esp_ext_)`), `amusant_ir_ext_dump` (`amusant_ir_ext_dump_`,
  `RAW_DUMP && EXT_RX`), `amusant_ir_ext_tx` (`amusant_(ir_ext_tx_|tx_sampler_|tx_report_|tx_gap_|ir_esp_tx_|ir_bench_tx_|board_vout5_)`,
  `EXT_TX`), `amusant_ir_sendcap` (`amusant_(sendcap_|ir_sendcap)`, `EXT_TX && EXT_RX`), and
  `amusant_ir_learn_long` (`amusant_learnlong_`, `LEARN_LONG`). Each must be non-zero when
  its gate(s) are on and zero when off.
- Off: behavior and symbol parity — zero `amusant_ir_ext_rx` and zero `amusant_ir_ext_dump` symbols linked, no `learn ext` or `dump ext` command strings/handling compiled in (guarded with `#if`), original built-in console format strings preserved, and GPIO10 untouched (`ExtRxGateTests.test_off_build_links_no_external_receiver_code` and `link_problems`).

## Wiring
| Module | Connects to | Why |
|---|---|---|
| V | StickS3 Hat2 pin 13, `3V3_L2` | 3.3 V supply, so S1 never exceeds 3.3 V |
| G | GND (Hat2 pin 1 or the Grove black pin) | common ground |
| S1 | Grove yellow, G10 (GPIO10) | demodulated output into an RMT RX input (owner-verified Seeed cable; trace by `PORT.A` pinout, not color alone) |

- **Before connecting**, with the StickS3 on, measure with a multimeter: 3.3 V between pin 13 and GND. Record the reading.
  Pin 13 sits between BAT (pin 11, up to 4.2 V) and 5V_IN (pin 15): a one-hole slip puts more than 3.3 V on the module.
  Which end of the header is pin 1 is not stated on the vendor page (UNVERIFIED): use the silkscreen of the 3V3 hole, not
  the number alone.
- Connect V and G first. Check that S1 idles at no more than 3.3 V against GND. Only then connect S1 to G10.
- **Never power the module from the Grove 5 V pin** while S1 is on a GPIO: S1 would idle at 5 V.
- **Do not use the module's bundled 4-pin to 4-pin cable into Grove.** Its pin order differs from the StickS3 Grove port
  (GND, 5V, G9, G10). Use single jumper wires for V, G and S1. Do not connect anything to G9 (**white** on owner's Seeed cable; always trace by `PORT.A` pinout and module PCB silkscreen).
- Pin source: M5Stack StickS3 page, "PinMap" (PORT.A: GND, 5V, G9, G10; Hat2 pins). Schematic notes on `3V3_L2`:
  `design.md` section 10.5. Whether `3V3_L2` is on while the firmware runs is INFERRED and is the first bench step.

## Pin ownership (design 8.11)
`AMUSANT_GROVE_G9_GPIO` (9) and `AMUSANT_GROVE_G10_GPIO` (10) are fixed constants in `amusant_grove_pins.h`, with a build-time
assertion that they differ. This gate owns G10 only; its code never names G9. Task 21 (`CONFIG_AMUSANT_IR_EXT_TX`) owns G9 only ([`ir-ext-tx.md`](ir-ext-tx.md)).

| Phase | G10 with the gate on | G10 with the gate off |
|---|---|---|
| Boot | not touched (chip default) | not touched |
| Send (rail claimed) | not touched | not touched |
| Learn with the built-in receiver (rail claimed) | not touched | not touched |
| Learn with the external receiver (no rail) | RMT RX input | not available |
| Success, timeout, cancel, preempt, error | back to an unconfigured pad | not touched |

- G10 is never an output. The pin layer (`amusant_ir_ext_rx.c`) reaches the pin only through three calls: open the RMT receive
  channel, delete it, release the pad. None sets a direction, a level or an output signal. The host test records every
  call with its pin number and fails on any other pin.
- Opening (IDF v6.0.3 `rmt_new_rx_channel`): GPIO function, input enable, input signal routed to the RMT channel. It changes
  no pull. **No internal pull is applied.** The module's S1 has its own pull-up to its 3.3 V supply (owner-reported,
  INFERRED from the usual design); a second pull-up in parallel adds nothing and could mask a module without one.
  If the bench shows S1 does not idle high on its own (`g10_open=0`), the documented answer is to try the internal pull-up
  in a follow-up, with that evidence.
- Releasing: `rmt_disable`, `rmt_del_channel` (routes the signal back to constant zero, leaves the pad's input enabled), then
  `gpio_reset_pin` (GPIO function, input and output disabled; v6.0.3 also switches the pull-up **on** for an output-capable
  pad, "not floating"), then `gpio_pullup_dis`. Result: GPIO function, input and output disabled, **no pull**. That is the
  electrical state of an unused pad, and the design calls it an "unconfigured input". Every exit path goes through the one
  `rx_close` of the IR service.

| TX gate (G9) | RX gate (G10) | Config rule (`check_config` / `ExtRxGateTests` / `ExtTxGateTests`) | Pin test |
|---|---|---|---|
| off | off | accepted in every non-rail variant; no symbol of either gate linked | G9, G10 untouched in every phase |
| on | off | Kconfig/CMake allow independent build; rejected by `check_config` for all declared variants (no declared variant enables TX without RX) | G9 output-low, RMT TX during a send; G10 untouched |
| off | on | Kconfig/CMake allow independent build (as merged in PR #13); rejected by `check_config` since PR #12 (`e308569`) because `BetaRail` now declares both TX and RX on | G9 untouched; G10 as in the table above |
| on | on | **accepted in `BetaRail` only** (both gates enabled together, `sendcap` active) | G9 as above, G10 as above, no call crosses over |

Kconfig and CMake allow `EXT_TX` and `EXT_RX` independently (with `AMUSANT_IR_SENDCAP` gated on both). In the declared build variants (since PR #12, `e308569`), `BetaRail` enables both together (enforced by `check_config` against `config/sdkconfig.muse-amusant-v2-rail`), while all other variants keep both off.

## Power, leases and the amplifier
- The module is fed from `3V3_L2`, not EXT_5V. An external learn makes **no rail claim and no rail release**, takes no
  RAIL_5V lease (leases: IR_RX and AUDIO_EXCL only) and does no PMIC read-modify-write for the receiver. ADR-6 is involved
  only through the speaker-amplifier exclusion.
- The amplifier exclusion is **kept** (requirement 4.15: it stays until a bench run shows it is not needed). A learn is refused
  `busy` while audio plays, and ends `preempted` if audio takes the amplifier.
- The module draws current whenever `3V3_L2` is on, also with no learn. Unplug it when not in use. The idle increase is NOT RUN
  (requirement 2.6 review rule).

## Capture and decode
- RMT RX on GPIO10: 1 MHz resolution (1 us), 128-symbol hardware block, 64-symbol buffer, glitch filter 1 us (the hardware
  cannot go above about 3.1 us), end of capture after 20 ms idle. These are the built-in receiver's NEC settings, valid for a
  clean IRM-3638 output (marks 560 us and 9 ms, longest level 9 ms). The receiver is active low, as for the built-in one.
- The standard NEC decoder, the same rejects and reasons (`repeat_only`, `bad_length`, `bad_leader`, `bad_bit`, `bad_stop`,
  `bad_check`, `bad_level`), the same 16-capture bound and the same save path as the built-in learn.
- A capture of more than 34 pairs whose first mark is 2 ms or longer is a **long frame** (an A/C-style state frame). The learn
  ends at once with `unsupported`; nothing is stored. Learned long frames are task 24 (merged in PR #15 `460dd11`, [`ir-learn-long.md`](ir-learn-long.md)). A longer capture that starts with a
  shorter mark is an ordinary reject and the learn keeps listening.
- Muse, rules and every remote party cannot start it: the broker admits the action only for the local UI and the wired bench.

## How to learn
Keep the remote **at least 30 cm** from the receiver and aimed at it (vendor guidance, `design.md` 10.7): a shorter distance
can give abnormal reception. Press one key once.

- **Menu**: Tools, IR remote, **Learn (ext)** (the row exists only in an image with the gate on). The screen says
  "Aim remote at ext receiver, 30 cm or more away. 1 key." with the seconds left and Cancel. The preview, Test send and Save are the
  ones of "Learn new". Results: Learned, No signal (timeout), Not NEC, Long frame (Not supported), Cancelled, Audio busy.
- **Wired bench** (the same wired-only check as every `>amusant.ir` argument; not on BLE, Link or Muse):
  `>amusant.ir learn ext` starts it, `>amusant.ir cancel` ends it. It prints a 16-bit tag, never the code, and keeps the
  frame in RAM for this boot (`>amusant.ir send` replays it). Needs the rail switch (the gate depends on it) but claims no rail.

## Log lines
One bounded summary per learn, from the service, after everything was released. It names the source:
```
@amusant.ir learn ext pending (remote 30 cm or more from the receiver, press once; >amusant.ir cancel)
@amusant.ir.rx summary source=ext status=ok captures=1 rejects=0 reasons=[] g10_open=1 g10_close=1 toggles=<n> rmt_syms=34 rail_held=0 rail_fault=0
@amusant.ir learn ok tag=<4 hex> variant=standard rejected=0 source=ext (RAM only; not saved)
```
A learn with the built-in receiver now prints `source=builtin` in its summary; the rest of that line is unchanged.
`g10_open` and `g10_close` are the GPIO10 level right after the channel was armed and just before it was closed (1 = S1 idles
high). `toggles` counts level changes seen by the 20 ms poll, a coarse activity count. `rail_held` is the number of EXT_5V claims the
board still holds after the learn (0 expected); an external learn makes none. Other endings:
```
@amusant.ir learn timeout rejected=0 last=ok source=ext          (10 s, no press; summary status=timeout)
@amusant.ir learn unsupported rejected=1 last=bad_length source=ext   (a long frame)
@amusant.ir learn invalid rejected=16 last=<reason> source=ext   (sixteen rejected captures)
@amusant.ir cancel ok  then  @amusant.ir learn cancelled rejected=0 last=ok source=ext
@amusant.ir error usage: status|learn|learn ext|cancel|send|dump <5..60>|dump ext <5..60>     (any other argument)
```

## Bench procedure (owner; core steps run on `BetaRail-extio3`, remaining steps NOT RUN)
The owner runs every flash command, after a fresh verified backup and with the device-identity record
(`AGENTS.md` invariant 7). Historical first RX build: `BetaRail-extrx1` (local, git-ignored); bench runs on `BetaRail-extio3`. Bare StickS3 on USB; nothing on EXT_5V.
1. **Before power-up of the module.** Multimeter, StickS3 on: 3.3 V between Hat2 pin 13 and GND. Record the reading and the
   header end you used as pin 1. Connect V and G, then check that S1 idles at no more than 3.3 V, then connect S1 to G10.
2. **`3V3_L2` with the firmware running** (settles design 10.5). With the BetaRail image booted, measure pin 13 against GND again.
   Record it. If it is 0 V in some state, a learn will see no signal: stop and report.
3. `>amusant.ir status` answers with state `off` and `rail_claims` 0.
4. **Idle level.** `>amusant.ir learn ext`, press nothing for 10 s. Expect `g10_open=1 g10_close=1` and `status=timeout`. If
   `g10_open=0`, S1 does not idle high on its own: stop and report (internal pull-up follow-up).
5. **Learn.** `>amusant.ir learn ext`, press one key of an owner NEC remote 30 cm or more away. Expect the three lines above with
   `status=ok`. Repeat three times, independently, and record the number of presses each needed (target one or two, not a result).
6. **Replay.** `>amusant.ir send` ten times; the appliance reaction is the owner's observation (the device reports only that it sent).
7. **Menu.** Tools, IR remote, Learn (ext), learn, Save, reboot, load, Send ten times.
8. **Cancel** during a learn (`>amusant.ir cancel` and the menu's Cancel): expect `cancelled`, then a new learn works.
9. **Non-NEC.** A long-frame remote: expect `unsupported`; a short non-NEC remote: expect rejects and `invalid` or `timeout`.
10. **Distance.** One learn at about 10 cm and one at 30 cm or more; record the result of each.
11. **Amplifier.** One learn with the amplifier on (audio playing): record it (expected: refused `busy`; the exclusion may be relaxed
    only with evidence).
12. **Gate off elsewhere.** Beta and the other images have no `learn ext` (`error usage` without it) and no `Learn (ext)` row.
13. Idle current with and without the module, if a meter is available.

Record each step as PASS, FAIL, NOT RUN or NOT MET in `docs/v2/gate-g1.md` or its successor. The feature stays NOT RUN until then.

## Bench results (2026-12-26, `BetaRail-extio3`)
**Image attribution:** all hardware runs below were collected on **`BetaRail-extio3`** (built from PR #12 history commit `02b387a`, `muse-gadget.bin` SHA-256 `8e8f797feaad3f13ae8423d6b11e23cfc5fb27795dce7aa47c36cb9a1c71d3b9`), which includes `CONFIG_AMUSANT_IR_EXT_TX` (task 21) in addition to `EXT_RX` + `dump ext`. The standalone RX-only split in PR #13 (`b1072f3`, merged as `8eeb495`) had offline host/Python verification only (no separate RX-only firmware build was run). Task 21 (`BetaRail-extio4`, `5c75db0`) was subsequently merged in PR #12 (`e308569`).

Raw logs are git-ignored under `.cache/v2/evidence/session/`; only redacted metrics appear below (no remote address/command hex, no network or device identifiers). The owner connected `V` directly to Hat2 `3V3` by housing silkscreen **without a multimeter voltage reading** (steps 1, 2, 13 remain **NOT RUN**; owner-accepted risk).

| Log | Test | Distance | Result | Key summary fields |
|---|---|---|---|---|
| `extrx-idle-20261226-194353.raw.log` | Idle (invalid) | — | Excluded | 1 line (USB disconnected) |
| `extrx-idle-20261226-194504.raw.log` | Idle 10 s | — | **PASS** | `status=timeout captures=0 rejects=0 g10_open=1 g10_close=1 toggles=0 rmt_syms=0 rail_held=0 rail_fault=0` (`ws=up` 2/2) |
| `extrx-learn1-20261226-194735.raw.log` | TV (NEC), 1 press | >=30 cm | **PASS** | `status=ok captures=1 rejects=0 g10_open=1 g10_close=1 toggles=2 rmt_syms=34 rail_held=0 rail_fault=0` (owner saved) |
| `extrx-learn2-20261226-195517.raw.log` #1 | TV (NEC), 1 press | 30 cm | **PASS** | `status=ok captures=1 rejects=0 g10_open=1 g10_close=1 toggles=2 rmt_syms=34 rail_held=0 rail_fault=0` |
| `extrx-learn2-20261226-195517.raw.log` #2 | TV (NEC), 1 press | 50 cm | **PASS** | `status=ok captures=1 rejects=0 g10_open=1 g10_close=1 toggles=4 rmt_syms=34 rail_held=0 rail_fault=0` |
| `extrx-learn2-20261226-195517.raw.log` #3 | Menu Cancel | — | **PASS** | `status=cancelled captures=0 rejects=0 g10_open=1 g10_close=1 toggles=0 rmt_syms=0 rail_held=0 rail_fault=0` |
| `extrx-learn2-20261226-195517.raw.log` #4 | A/C (AC344) | 30 cm | **PASS** | `status=unsupported captures=2 rejects=1 reasons=[bad_length:1] g10_open=1 g10_close=1 toggles=8 rmt_syms=64 rail_held=0` (`hdr=3460/1643 us`) |
| `extrx-learn2-20261226-195517.raw.log` #5 | A/C (AC344) | 50 cm | **PASS** | `status=unsupported captures=2 rejects=1 reasons=[bad_length:1] g10_open=1 g10_close=1 toggles=10 rmt_syms=64 rail_held=0` (`hdr=3454/1648 us`) |
| `extrx-learn2-20261226-195517.raw.log` #6 | TV (NEC), 1 press | 100 cm | **PASS** | `status=ok captures=1 rejects=0 g10_open=1 g10_close=1 toggles=2 rmt_syms=34 rail_held=0 rail_fault=0` |

**Verified observations:** `3V3_L2` is powered during firmware execution and `IRM-3638N3` `S1` idles high cleanly with zero background toggles (`g10_open=1 g10_close=1`, `toggles=0`). External RX learned NEC in **1 press** at 30 cm, 50 cm, and 100 cm without touching `EXT_5V` (`rail_held=0`).

**Remaining NOT RUN items (task 23):** steps 1, 2, 13 (multimeter voltage / current), full 10x replay checklist, step 10 (~10 cm contrast), step 11 (learn while speaker amp is active, expected `busy`), step 12 (non-rail images reject `learn ext`).

## Task 24 go/no-go capture record (2026-12-26)
- **Owner verdict: GO (2026-12-26)** — external `IRM-3638N3` on `3V3_L2` + G10 with `>amusant.ir dump ext 10` (`AMUSANT_IR_EXT_DUMP`, included in this PR; tested on `BetaRail-extio3`).
- Remote set to **cool / 25°C / auto fan / default swing** (owner confirmed 25°C; built-in reference uses 26°C).
- `ac-dump-on-20261226-200246.raw.log`: `n=346`, `captures=1`, `dropped=0`; leader `3460/1642 us`, mark `459–510 us`, zero `405–474 us`, one `1166–1236 us`, stop `487 us`.
- `ac-dump-off-20261226-200315.raw.log`: `n=346`, `captures=1`, `dropped=0`; leader `3458/1644 us`, mark `481–512 us`, zero `383–452 us`, one `1165–1227 us`, stop `487 us`.
- Offline LSB-first 43-byte decode vs built-in `k_ac344_on` / `k_ac344_off` (`amusant_ir_long.c`): **37/43 bytes equal** for both ON and OFF. All differing pairs are valid bitwise complements (`a ^ b == 0xFF`):
  - `(13, 14)`: `64/9B` (25°C) vs `68/97` (26°C in built-in table).
  - `(39, 40)`: `04/FB` vs `00/FF` (RF09T1-specific extra pair).
  - `(41, 42)`: ON `DC/23`, OFF `DD/22` vs `00/FF` (RF09T1-specific extra pair, differs by 1 between ON and OFF).
  - Power pair `(27, 28)` matches exactly: ON `F1/0E`, OFF `E1/1E`. Bytes `0..1`, `11=0x13` (POWER), `25=0x53` (COOL+AUTO), `35=0x03` (SWING_H), `37=0x00` all match.
- Task 24 was subsequently implemented, formally hardware-bench verified, and merged in PR #15 (`460dd11`, [`ir-learn-long.md`](ir-learn-long.md)).

## Not done here (open items)
- The send-and-capture bench step of design 8.10 (G10 armed before a send on G9) is implemented in task 21 ([`ir-ext-tx.md`](ir-ext-tx.md), merged in PR #12 `e308569`).
- The learn screen of the built-in receiver is unchanged.
- Internal pull-up on G10: not used; idle test (`g10_open=1 g10_close=1`) confirmed `S1` idles high on its own.
