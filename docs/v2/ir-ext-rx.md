# External IR receiver on Hat2 3V3 and Grove G10 (task 23)
Status: firmware built (`BetaRail`, local image `BetaRail-extrx1`), **bench NOT RUN**: the receiver module has not arrived.
Nothing here is a measured result. Spec: requirements 4.14 and 4.15, `design.md` sections 8.11 and 10, task 23.

## What it is
One 38 kHz receiver module (CIRCUS Pi IR receiver, IRM-3638N3, silkscreen S1, V, G; owner-reported) gives a clean 3.3 V
demodulated signal. The device learns standard NEC from it with the existing decoder, in one or two presses (a target, not
a result). The built-in receiver and the task 20 interval decoder (not on `main`) are not touched.

## The gate
- `CONFIG_AMUSANT_IR_EXT_RX`: default `n`, `depends on AMUSANT_IR_RAIL_ALLOWED`, turned on only in
  `config/sdkconfig.muse-amusant-v2-rail`, so `BetaRail` only. No new variant (`AGENTS.md` invariants 4 and 11 unchanged).
- `scripts/v2/v2_tools.py check-config` rejects it in every other variant (the exact Amusant symbol set of the variant) and
  anywhere without the rail switch. The link report (schema 9) counts `amusant_ir_ext_*` symbols and requires zero when off.
- Off: no code is linked, no string is in the image, and GPIO10 is never touched. The host build of the touched sources is
  byte-identical to `main` with the gate off (`gcc -S`, `-O0/-O1/-O2`, 12 sources).

## Wiring
| Module | Connects to | Why |
|---|---|---|
| V | StickS3 Hat2 pin 13, `3V3_L2` | 3.3 V supply, so S1 never exceeds 3.3 V |
| G | GND (Hat2 pin 1 or the Grove black pin) | common ground |
| S1 | Grove white, G10 (GPIO10) | demodulated output into an RMT RX input |

- **Before connecting**, with the StickS3 on, measure with a multimeter: 3.3 V between pin 13 and GND. Record the reading.
  Pin 13 sits between BAT (pin 11, up to 4.2 V) and 5V_IN (pin 15): a one-hole slip puts more than 3.3 V on the module.
  Which end of the header is pin 1 is not stated on the vendor page (UNVERIFIED): use the silkscreen of the 3V3 hole, not
  the number alone.
- Connect V and G first. Check that S1 idles at no more than 3.3 V against GND. Only then connect S1 to G10.
- **Never power the module from the Grove 5 V pin** while S1 is on a GPIO: S1 would idle at 5 V.
- **Do not use the module's bundled 4-pin to 4-pin cable into Grove.** Its pin order differs from the StickS3 Grove port
  (GND, 5V, G9, G10). Use single jumper wires for V, G and S1. Do not connect anything to G9 (yellow).
- Pin source: M5Stack StickS3 page, "PinMap" (PORT.A: GND, 5V, G9, G10; Hat2 pins). Schematic notes on `3V3_L2`:
  `design.md` section 10.5. Whether `3V3_L2` is on while the firmware runs is INFERRED and is the first bench step.

## Pin ownership (design 8.11)
`AMUSANT_GROVE_G9_GPIO` (9) and `AMUSANT_GROVE_G10_GPIO` (10) are fixed constants in `amusant_grove_pins.h`, with a build-time
assertion that they differ. This gate owns G10 only; its code never names G9. The emitter gate of task 21 is not built yet.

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

| TX gate (G9) | RX gate (G10) | Config rule (`test_the_four_gate_combinations`) | Pin test (`amusant_ir_ext_rx_test.c`) |
|---|---|---|---|
| off | off | accepted in every variant that does not carry the gate; no symbol of either gate linked | G9, G10 untouched in every phase |
| on | off | rejected in every variant until task 21 declares its gate | G9 output-low, RMT TX during a send; G10 untouched |
| off | on | accepted in `BetaRail` only | G9 untouched; G10 as in the table above |
| on | on | rejected in every variant until task 21 declares its gate | G9 as above, G10 as above, no call crosses over |

The emitter gate (task 21) does not exist, so the two combinations with it can only be checked as "rejected" in the config rules,
and the G9 side of the pin tests is a model of the design table (a stand-in owner of G9), not task 21 code.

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
  ends at once with `unsupported`; nothing is stored. Learned long frames are task 24. A longer capture that starts with a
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
@amusant.ir error usage: status|learn|learn ext|cancel|send     (any other argument)
```

## Bench procedure (owner, NOT RUN)
The owner runs every flash command, after a fresh verified backup and with the device-identity record
(`AGENTS.md` invariant 7). The image is `BetaRail-extrx1` (local, git-ignored). Bare StickS3 on USB; nothing on EXT_5V.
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

## Not done here (open items)
- Capture-only raw dump on GPIO10: added on `feat/v2-ir-ext-tx` as `>amusant.ir dump ext <5..60>` (`AMUSANT_IR_EXT_DUMP`, gated on `CONFIG_AMUSANT_IR_RAW_DUMP && CONFIG_AMUSANT_IR_EXT_RX`, `BetaRail` only, wired-only, `AMUSANT_SRC_BENCH` only, no `EXT_5V` claim, keeps speaker-amp exclusion, 512-symbol buffer for AC344's 346 pairs) to unblock the Task 24 go/no-go comparison (`design.md` 11.7). No store, no send.
- The send-and-capture bench step of design 8.10 (G10 armed before a send on G9) is in task 21 (`docs/v2/ir-ext-tx.md`).
- The learn screen of the built-in receiver is unchanged. The 30 cm guidance is on the external learn screen and the bench prompt; adding it to the
  built-in learn screen would change the gate-off image and waits for the task 20 distance test.
- Internal pull-up on G10: not used; decided by step 4 above.
