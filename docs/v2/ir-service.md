# Jellii Unleashed (Amusant v2): IR service, broker and board leases (task 4)
> **Historical record** (state when this part of the PR stack was written, 2026-12-15 to 2026-12-19). Statements below that hardware was not run, that transmit or receive was untested, or that a document arrives in a later PR describe that state. Current status: [`gate-g1.md`](gate-g1.md); transmit presets and their hardware results: [`ir-tx-presets.md`](ir-tx-presets.md).
> **Status of this document in the PR stack (plan PR 2 = GitHub #3).** Written during task 4 and extended on 2026-12-17 (section 13) on the combined development tree. VERIFIED means read in a cited source, run as a host test or measured in a build. The hardware observations in section 13 were made with the owner running a StickS3 on images built from the combined tree (`BetaRail-rx1` to `BetaRail-rx3` and the isolation probe `IrRxProbe`), not on an image built from this PR's tree; the exact source commit of those builds is not recorded in the evidence. **IR receive is BLOCKED (hardware):** the isolation probe in section 13 ("Round 3 results and isolation probe verdict") reads the receiver line in the undefined band without any Amusant firmware, so no NEC frame was ever decoded from a real remote; the full session table is `gate-g1.md` section 4.6 ([`gate-g1.md`](gate-g1.md), merged in PR 5). IR transmit was never exercised on hardware. Images named `BetaRail*` belong to PR 4: this PR has no variant that allows the rail, and `IrOn` refuses every learn and send before touching hardware. Independent builds of this PR's own tree, variants `Diag` and `IrOn`, are VERIFIED (local, no device; built at branch tree `013d513`, and the firmware sources are identical at the current head): see `build-g1-ir.md` section 9.

> **Round 1 review fixes (R1-1, R1-2, R1-3) and earlier images.** The council found three defects in this PR's first head: a failed EXT_5V release dropped the claim (R1-1), a failed lease release was lost (R1-2), and the record resolver table needed a documented, tested pairing rule (R1-3). They are fixed in this PR (section 7.2). The same defects exist in images built from the combined tree before the split, including `BetaRail-rx3`, the image currently on the owner's device. They were **not observed in any hardware session** (`rail_fault` stayed false in every `>amusant.ir status` reading, section 13), but no image built from the combined tree is a build of the fixed code: **any future image must be built from the fixed code** (this PR stack, or `feat/jellii-unleashed` once it has the same fixes).

Task 4 of `.kiro/specs/jellii-unleashed/tasks.md` (requirements 2.3-2.5,
3.1-3.5, 4.1, 4.2, 4.4, 4.5, 4.7, 10.3). Written 2026-12-14 on the local
branch `feat/jellii-unleashed`. Author: Kiro implementation session; **not an
independent review**.

Scope, per the owner decision in [`gate-g0.md`](gate-g0.md) section 12.3
(decision 7): **G1 offline code only.** No device was opened, flashed or
probed in this task; no PMIC register was written, the 5 V rail was never on,
nothing was transmitted. Everything below about hardware comes from source
code and documents, labelled:

- **VERIFIED**: read in a cited source (file:line or URL) in this session.
- **INFERRED**: follows from verified facts or third-party sources, not
  checked against the vendor schematic or hardware.
- **UNRESOLVED**: needs the K150 schematic or a bench test.

Build and size results are in [`build-g1-ir.md`](build-g1-ir.md).

## 1. What was built

| Piece | Files | Runs on |
|---|---|---|
| Shared status codes | `components/amusant/include/amusant_types.h` | host + device |
| NEC codec | `amusant_nec.c`, `include/amusant_nec.h` | host + device |
| Lease manager | `amusant_lease.c`, `include/amusant_lease.h` | host + device |
| IR service state machine | `amusant_ir.c`, `include/amusant_ir.h` | host + device |
| Action broker | `amusant_broker.c`, `include/amusant_broker.h` | host + device |
| ESP binding (RMT, board seam, worker task) | `amusant_ir_esp.c`, `include/amusant_ir_esp.h` | device |
| Wired bench word `>amusant.ir` | `amusant_ir_console.c`, `include/amusant_ir_bench.h` | device |
| Board seam API | `include/amusant_board.h` (declared), implemented in the board file by seam 0002 | device |
| Seam 0002: PMIC lock, rail/amp seam, speaker hook | `patches/v2/0002-amusant-board-pmic-lock-ir-seam.patch` | device |
| Seam 0003: bench console hook | `patches/v2/0003-amusant-ir-bench-console-seam.patch` | device |
| Feature gates | `components/amusant/Kconfig`: `AMUSANT_IR`, `AMUSANT_IR_RAIL_ALLOWED`, `AMUSANT_IR_BENCH` (all default `n`) | build |
| IrOn build variant | `config/sdkconfig.muse-amusant-v2-ir`, `config/v2/sources.json` | build |
| Diagnostic snapshot | `flags` gains `ir`; `leases` reports the held set | device |
| Host tests | `tests/v2/amusant_ir_test.c`; additions in `tests/v2/test_v2_tooling.py` | host |

The pure-C pieces (codec, leases, service, broker) have no ESP-IDF
dependency; their only contact with hardware is the port struct
`amusant_ir_port_t`, which the ESP binding implements and host tests fake.

## 2. Hardware facts

| # | Fact | Label | Source |
|---|---|---|---|
| H1 | IR TX is GPIO46, IR RX is GPIO42 | VERIFIED (doc) | M5Stack StickS3 pin map and IR example, <https://docs.m5stack.com/en/core/StickS3>, <https://docs.m5stack.com/en/arduino/m5sticks3/ir_nec> |
| H2 | Upstream board code uses neither GPIO42 nor GPIO46 | VERIFIED | `board_m5stack_sticks3.c` at `66497341`: pins 11, 12, 14-18, 21, 38-41, 45, 47, 48 only (lines 52-69) |
| H3 | No RMT code exists in the pinned SDK; `esp_driver_rmt` is already in the build, 0 `rmt_*` symbols linked | VERIFIED | `git grep` in the audit ([`foundation-audit.md`](foundation-audit.md) section 7); `project_description.json` `build_components`; `xtensa-esp32s3-elf-nm` on the Diag ELF: 0 |
| H4 | ESP32-S3 RMT: 48 symbols per channel block, RX ping-pong, DMA optional | VERIFIED | ESP-IDF v6.0.3 `components/soc/esp32s3/include/soc/soc_caps.h:249-253` |
| H5 | RX receiver output is active low during a mark; TX marks are level 1 with a 38 kHz, 33% carrier, `invert_out = false` | VERIFIED (doc) | Vendor IR example code and its capture dump (level0 negative = low during marks) |
| H6 | IR receive must use RMT (not GPIO) and needs the speaker amplifier off; keep at least 30 cm between transmitter and receiver | VERIFIED (doc) | StickS3 page, "Infrared Reception Notes" |
| H7 | **EXT_5V output feeds Grove, the Hat EXT_5V pin and IR TX/RX** | VERIFIED (doc) | StickS3 page, "EXT_5V_EN": M5Unified enables it by default and it supplies IR TX/RX. Resolves the "does IR need EXT_5V" half of risk R6 |
| H8 | While EXT_5V is an output, power may come only from USB or Hat 5VIN; feeding 5 V into Grove or Hat EXT_5V risks a short | VERIFIED (doc) | StickS3 page, "EXT_5V_EN Input Power Supply Notice" |
| H9 | EXT_5V is PMIC register 0x06 bit 3; upstream switches it off at boot | VERIFIED | `board_m5stack_sticks3.c:72-73, 180` |
| H10 | Register 0x06 also holds charge enable (bit 0), the 3.3 V DCDC enable (bit 1), LDO (bit 2) and the LED (bit 4) | INFERRED (third-party) | M5Unified `M5PM1_Class.inl:45-49` at `5b20bf98` (fetched read-only into the git-ignored `.cache/v2-audit/m5unified/`); nanoFramework M5PM1 binding docs. Upstream uses bits 3 and 4 only |
| H11 | PWR_SRC register 0x04 bit 1 reports a source on 5VINOUT, valid only while the boost is off | INFERRED (third-party) | M5Unified `M5PM1_Class.hpp:93-94` ("5VINOUT valid (0 while the 5V boost is enabled)"). Used as a fail-closed topology check, not as proof of safety |
| H12 | Speaker amp enable is PMIC GPIO3 (register 0x11 bit 3), switched by the ES8311 driver through `pmic_gpio_set()` | VERIFIED | `board_m5stack_sticks3.c:76, 80, 134`; `es8311.c:445-458` |
| H13 | **The amp is on whenever the codecs are open, i.e. all the time the device is awake**, and off only while resting on battery or at power-off | VERIFIED | `es8311.c:653-676` (enable switches the PA on); `muse_audio.c:209, 299` (speaker opened at init); `muse_audio.c:342` and `muse_voice.c:1351` (closed only at rest); `board_m5stack_sticks3.c:394` (power-off) |
| H14 | Every speaker sample goes through `muse_audio_write_chained()` (`muse_audio_write()` calls it); only `muse_audio_selftest()` and `muse_audio_loopback_test()` write the codec directly | VERIFIED | `muse_audio.c:460, 537, 637-668` |
| H15 | The audio pipeline writes the speaker only while a sound plays (no idle silence stream) | INFERRED | No periodic writer found in `muse_audio.c`/`muse_voice.c`; I2S `auto_clear` fills underruns (`board_m5stack_sticks3.c` `audio_init`). Bench check needed (entry criterion E6) |
| H16 | Upstream PMIC read-modify-write is unlocked and called from the codec path and `power_off()` (`read_power()` only reads; review N4) | VERIFIED | `board_m5stack_sticks3.c:111-117, 134-138, 364, 394` (risk R5) |
| H17 | GPIO46 is an ESP32-S3 strapping pin | VERIFIED (doc) | ESP-IDF v6.0.3 `docs/en/api-reference/peripherals/gpio/esp32s3.inc:235-238, 252` |
| H18 | GPIO46 strap: the net only drives the IR TX MOSFET gate through 22 ohm, with a 10 kohm pull-down to ground on the gate; nothing pulls it high | VERIFIED (schematic, section 2.1); strap semantics INFERRED (ESP32-S3 datasheet knowledge) | K150 schematic sheet 4. Resolved: the circuit holds GPIO46 low at reset, the same level as the chip's own weak pull-down, so it does not fight the strap |
| H19 | RMT TX holds the idle level from `init_level` (0) while enabled; deleting the channel disables the output and revokes the pin | VERIFIED | ESP-IDF v6.0.3 `esp_driver_rmt/src/rmt_tx.c:216-217, 332` |
| H20 | IR LED drive polarity: active high (N-MOSFET low-side switch), idle low = LED off | VERIFIED (schematic, section 2.1) | K150 schematic sheet 4; agrees with the vendor example (H5) |
| H21 | IR receiver is supplied from the EXT_5V rail; its output reaches GPIO42 through a 10 kohm / 20 kohm divider (about 2/3 of the receiver level) | VERIFIED (schematic) for the circuit; the idle level at GPIO42 (about 1.6 to 3.3 V) is INFERRED and UNRESOLVED until a bench learn | Section 2.1 |
| H22 | Receiver power-up time after EXT_5V switches on | UNRESOLVED | rx3: 500 ms RX settle with captures discarded (`AMUSANT_IR_RX_SETTLE_MS`), 50 ms before TX (`AMUSANT_IR_TX_SETTLE_MS`), both in the IR binding; the board claim no longer waits. GPIO42 and 5VOUT are sampled during the settle (section 13, round 3) |

### 2.1 K150 schematic and PMIC read (task 7, preparation phase, 2026-12-15)

Read-only, from the vendor files linked on the StickS3 docs page
(<https://docs.m5stack.com/en/core/StickS3>); nothing was run on the device. Sources:
the K150 schematic V0.6 of 2025-11-11 (4 sheets, <https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/K150_Stick_S3_PRJ_V0.6_20251111_2025_11_17_16_10_24.pdf>),
the M5PM1 datasheet (<https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_EN.pdf>)
and the Vishay VSOP383.. datasheet (<https://prod-parts-data.s3.amazonaws.com/VSOP38338/datasheet/1_VSOP38338-Vishay-datasheet-12562405.pdf>).
Content is paraphrased. The IR parts sit on the "BTB small board" sheet (sheet 4), which reaches the main board
through the board-to-board connector.

| Q | Finding | Label |
|---|---|---|
| (a) TX driver | IR LED IR928-6C/F1: anode on the daughter board's 5V_VBUS, cathode through R2 (10 ohm) to the drain of an N-MOSFET (Q1); source on ground; gate = GPIO46 through R3 (22 ohm), R1 (10 kohm) from gate to ground. Active high: GPIO46 high = LED on, low or high-Z = off | VERIFIED (schematic sheet 4) |
| (a) TX supply | The daughter board's 5V_VBUS is the main board's GROVE_5V net (the EXT_5V output): sheet 1 "Power Network" draws IR_TX and IR_RX on GROVE_5V, and the board connector lists GROVE_5V where the daughter board lists 5V_VBUS. The 3V3 rail does not feed the LED | VERIFIED (sheet 1 power tree); pin-for-pin match of the two net names INFERRED |
| (a) TX current | With a 10 ohm series resistor and a typical IR forward drop near 1.3 V the peak LED current during a mark is on the order of 0.3 A from the 5 V rail (33% carrier, so about 0.1 A average while sending). The forward drop and the MOSFET are not specified on the sheet; the SY7088 boost is annotated for 0.6 A | INFERRED (estimate); drop and MOSFET UNRESOLVED |
| (b) RX supply | Vishay VSOP38338 (38 kHz), VS pin on 5V_VBUS; datasheet range 2.5 to 5.5 V. Unpowered (rail off) the receiver output is 0 V and GPIO42 is pulled low | VERIFIED (schematic, datasheet) |
| (b) RX output | Active low, internal pull-up about 33 kohm (datasheet table lists it as a typical value), no-load high about VS minus 0.25 V. On the board the output goes through R6 10 kohm to GPIO42 with R5 20 kohm to ground, a 2/3 divider that keeps 5 V logic below 3.3 V. Idle level at GPIO42 is about 3.2 V if the output is driven hard, about 1.6 V if the internal pull-up is the only source against the 30 kohm load. The second case is below the ESP32-S3 input-high threshold. The vendor example receives IR on this board, so INFERRED to work, but the margin is the first thing to check if a learn sees nothing | datasheet VERIFIED; idle level INFERRED / UNRESOLVED (bench) |
| (c) GPIO46 strap | See H18. On the main sheet GPIO46 goes straight to the board connector; the only external load is the gate network above (10 kohm to ground). Boot with GPIO46 low is the default; the firmware does not drive GPIO46 before the first RMT TX channel is created (H19, idle level 0). **Safe as an IR TX output.** Caveat: do not hold GPIO46 high during a reset (no code path does) | VERIFIED circuit; INFERRED strap semantics |
| (d) EXT_5V topology | PMIC pin BOOST5V_EN drives EXT_5V_EN, which enables the SY7088 boost (EN has a 100 kohm pull-down, so the rail is off by default) and the load switch (AW35122/TPS22916 class part, sheet 2) between the boost output and GROVE_5V. GROVE_5V feeds: the Grove connector (pin 2), the IR LED and receiver (via the board connector), and an ADC divider (two 10 kohm) read by the PMIC (EXT_5V_ADC). The Hat2 bus has a separate HAT2_5VIN input path with its own switch/diode, not tied to this boost by the sheet. Whether the Hat's EXT_5V pin is GROVE_5V is stated by the vendor page (H7) and not separately traced | VERIFIED (sheets 1, 2) for Grove, IR, ADC; Hat pin INFERRED from the vendor page |
| (e) PMIC 0x06 | M5PM1 datasheet PWR_CFG (0x06), power-on default 0x17: bit 4 LED enable (1 = LED_EN output high), bit 3 5VIN/OUT (1 = 5 V boost output enabled, 0 = boost disabled so external power may be connected), bit 2 3.3 V LDO enable, bit 1 3.3 V DC/DC enable, bit 0 charge enable. This matches H9/H10. The datasheet says the 5VOUT voltage must be checked before enabling the boost, and that the chip's HOLD_CFG bit 6 can keep the 5V output after power-off | VERIFIED (datasheet) |
| (e) PWR_SRC 0x04 | Bit 2 battery valid, bit 1 5VINOUT valid, bit 0 5VIN valid. Bit 1 is determined from the voltage on the 5VOUT ADC pin and is 0 while the boost is enabled. The wake threshold for 5VINOUT insertion is about 2.4 V. With the rail off and nothing on Grove, bit 1 should read 0 | VERIFIED (datasheet); the value on this device is E5, NOT RUN |

Consequences for the design: nothing in the code needs to change. The rail check in `amusant_board_rail_claim()`
(refuse when PWR_SRC shows 5VINOUT, boost off first) is the right guard because an external 5 V on Grove or the
Hat would meet the boost output through the load switch (H8). The ~0.3 A peak in a mark is within the Grove rating
(1 A, UNSOURCED: no document is cited for it; review N4) and the boost annotation (0.6 A); the 1 transmission per second limit and 432 ms maximum frame keep the average low.
Entry criterion E1 is RESOLVED by this read; the open items it leaves are the RX idle level at GPIO42 and the IR LED
forward drop, both settled only by the bench.

## 3. Ownership map

| Resource | Owner | Who may change it | How |
|---|---|---|---|
| I2C0 bus (`s_i2c`), PMIC device handle | Board (`board_m5stack_sticks3.c`) | Board only | Unchanged; never re-created or deleted |
| PMIC read-modify-write (all registers) | Board | Board only | **ADR-6 lock**: with `CONFIG_AMUSANT_IR`, `pmic_update()` takes a board-owned static mutex (500 ms wait, then `ESP_ERR_TIMEOUT`); the upstream body becomes `pmic_update_raw()` through a gated macro, so no upstream line changes |
| EXT_5V boost (0x06 bit 3) | Board, reference-counted | Board, on `amusant_board_rail_claim/release()` | First claim: refuse if the boost is already on (another owner) or PWR_SRC shows 5VINOUT (external 5 V); set the bit, read it back; the IR binding then waits for its load outside the lock (rx3: 500 ms RX, 50 ms TX). Last release switches it off and drops the claim only after that succeeded. A failed switch-off (I2C error) or PMIC lock timeout **keeps the claim**, latches `rail_fault` (no further claims until reboot) and is retried (7.2) |
| Speaker amp (0x11 bit 3) | Codec (desired state) + board (arbiter) | Codec via `pmic_gpio_set()`; Amusant only via `amusant_board_amp_exclusion_begin/end()` | Exclusion refused while the speaker was written in the last 1.5 s. While excluded, the pin is held low; a codec "on" request or any speaker write ends the exclusion at once and bumps the epoch (audio wins). End restores the codec's current desired state, not a snapshot |
| RMT TX channel (GPIO46), copy encoder, TX symbol buffer (188 B, internal) | IR service (ESP binding) | `port_tx_open/close` | Created per send, deleted on every path |
| RMT RX channel (GPIO42), RX symbol buffer (256 B, internal) | IR service | `port_rx_open/close` | Created per learn, deleted on every path |
| Lease accounting (`IR_RX`, `IR_TX`, `RAIL_5V`, `AUDIO_EXCL`, `MOTION`, `UI_TOOL` bits) | Lease manager | `amusant_lease_try/release` | All-or-nothing reservation under a short lock; never held across I2C or RMT |
| Broker queue (8), IR service, leases | Broker | `amusant_ir_esp_submit/cancel` | One PSRAM allocation on first use (host x86-64 `sizeof`: broker 688 B, IR 176 B, leases 40 B; the 32-bit target has 4-byte pointers, so it is not larger; target size not measured) |
| Worker task `amusant_ir` | ESP binding | Started by the first submit | Stack and TCB in PSRAM (4,096 B); exits after 2 s idle (`vTaskDeleteWithCaps`) |

Lock order: worker lock -> broker lock -> lease lock. The board's PMIC lock
is taken only inside board functions and never while an Amusant lock is held
across it (the service calls the board after releasing the lease lock).

Why the PMIC lock is gated on `CONFIG_AMUSANT_IR`: with IR off no new code
path writes register 0x06 or 0x11, so feature-off builds stay byte-for-byte
the upstream board code (requirement 1.3). Owner decision 7 requires the
lock before any **new** write path; the IR seam is the only one.

## 4. State machine

```text
            learn_begin(timeout 1..10 s)                     send(frame, repeats<=3)
OFF ──────────────────────────────► ACQUIRING ◄──────────────────────────────── OFF
                                     │   (gates: enabled, rail allowed, state OFF, leases)
          learn: amp exclusion ──► rail claim ──► RX open ──► RX arm
          send:  rail claim ──► TX open
                                     │ any failure ──────────────────────► CLEANUP
                 learn ▼                                   send ▼
                  RX_LEARN ── capture ──► decode               TX_SEND ── tx_send (1 s timeout)
                   │  ▲          │ not NEC / repeat-only         │ SENT | TIMEOUT | IO_ERROR
                   │  └─ re-arm ◄┘ (<= 16 captures)              ▼
                   │ valid NEC frame ─────────────► CLEANUP ◄────┘
                   │ cancel / preempted (audio) / deadline / driver error ─► CLEANUP
                                     CLEANUP: RX close, TX close, rail release,
                                     amp exclusion end, leases release (each once,
                                     only if acquired) ──► OFF
```

- Learn is nonblocking: `amusant_ir_learn_poll()` returns `pending` until a
  terminal result. The worker polls every 20 ms; the RMT RX done interrupt
  only stores the symbol count and a flag.
- Send is synchronous on the worker with a finite timeout (1 s; a frame plus
  three repeats is 432 ms on air).
- Only `AMUSANT_SENT` says the driver finished. No status, reply field or
  log line claims appliance state (`appliance_state_known` is always false).
- A learned frame is returned to the caller for a local preview; nothing is
  persisted here (the store is task 5).

## 5. NEC parameters

### 5.1 Accepted frames

| Item | Value |
|---|---|
| Protocol | NEC only: leader 9,000 us mark + 4,500 us space, 32 bits LSB first (560 us mark, 560 us or 1,690 us space), stop mark |
| Variants | Standard (address byte + its inverse; address <= 0xFF) and extended (16-bit address whose high byte is not the inverse of the low byte); recorded per frame |
| Command check | Command byte must be followed by its inverse; otherwise `bad_check` (not NEC) |
| Repeat code | 9,000 us + 2,250 us + stop mark: recognized and **never learned** (`repeat_only`) |
| Capture length | Exactly 34 mark/space pairs (frame) or 2 (repeat); anything else `bad_length` |
| Decode windows (us) | leader mark 6,500-11,500; leader space 3,300-5,700; repeat space 1,650-2,900; bit mark 300-900; zero space 300-900; one space 1,200-2,200 (non-overlapping; widened 2026-12-17 so every interval may be 25 % off, section 13) |
| Polarity | Captured words must be mark at the receiver's mark level (StickS3: low), then space; anything else `bad_level` |

### 5.2 Bounds

| Bound | Value | Where |
|---|---|---|
| RX buffer | 64 symbols (256 B); longer bursts are truncated by the driver and rejected by length | `AMUSANT_IR_RX_MAX_WORDS` |
| RX glitch filter / idle end | 1,000 ns / 20 ms (RX block: 128 symbols) | `amusant_ir_esp.c` |
| Rejected captures per learn | 16, then `invalid` | `AMUSANT_IR_LEARN_MAX_CAPTURES` |
| Learn timeout | 1-10 s (10 s target, requirement 4.1) | `AMUSANT_IR_LEARN_TIMEOUT_*` |
| Repeats per send | 0-3 | `AMUSANT_NEC_MAX_REPEATS` |
| TX words | 34 + 3 x repeats <= 43 (limit 47) | `AMUSANT_IR_TX_MAX_WORDS` |
| Send rate | 1 transmission per second (broker) | `AMUSANT_IR_MIN_INTERVAL_MS` |
| Broker queue | 8 requests; request window <= 60 s | `AMUSANT_BROKER_QUEUE_CAP` |

### 5.3 TX layout

The transmission keeps the 108 ms NEC period between frame and repeat starts.
Spaces longer than 32,767 us (the RMT 15-bit limit) continue in idle words
with both halves non-zero, so only the final word ends the transmission. The
whole transmission fits one 48-symbol RMT block, so no refill interrupt runs
mid-frame; this is why the IrOn overlay keeps the RMT ISR and encoder code
in flash (`CONFIG_RMT_*_IN_IRAM=n`): it saves internal RAM (DIRAM, which is
also the DMA-capable heap) with no timing need for IRAM placement. The RX end
interrupt only copies one capture; a flash write that delays it can corrupt
a capture, which the decoder then rejects. If bench timing shows problems,
the fallback is the ESP-IDF default (IRAM placement) at a measured RAM cost.

No address sweep exists: a frame comes only from a successful decode or from
a validated record resolved by ID. Raw pulse trains are never accepted from
any caller.

## 6. Broker, policy and leases

Admission order (design section 1), each step before any hardware access:

1. Request shape: callback present, known action and source.
2. Feature: IR compiled and enabled, else `unsupported`.
3. Schema and size: learn timeout 1-10 s; record ID 1-24 chars of
   `[A-Za-z0-9._-]`, NUL-terminated; repeats <= 3.
4. Source policy: learn only from `local_ui` or `bench`; send from
   `local_ui`, `bench`, or `muse` only with the remote opt-in (off; task 6)
   and the current session generation; `local_rule` denied (G3).
5. Deadline: not expired, window <= 60 s.
6. Queue: bounded (8), request ID not already queued or active.
7. On the worker: expired -> `timeout`; Muse request from an older session
   generation -> `denied` (never executed); send rate 1/s -> `busy`; record
   resolve (`not_found`, `denied`, damaged -> `invalid`).
8. IR service gates: rail allowed (`CONFIG_AMUSANT_IR_RAIL_ALLOWED`, default
   off -> `denied`), state `off`, leases.
9. Acquire, execute, release; exactly one reply.

`amusant_broker_submit()` returns `pending` (exactly one reply follows) or an
immediate rejection (no reply). Cancel marks a queued request (reply
`cancelled` when it reaches the front) or cancels the running learn.

## 7. Failure and cleanup matrix

| Failure point | Learn result | Send result | Released | Physical effect |
|---|---|---|---|---|
| Feature off / rail not allowed / bad args | `unsupported` / `denied` / `invalid` | same | nothing acquired | none (host-tested: 0 port calls) |
| Lease busy or lease lock timeout | `busy` | `busy` | nothing acquired | none (0 port calls) |
| Speaker active (amp exclusion refused) | `busy` | n/a | leases | none; rail never claimed |
| Rail claim: external 5 V on 5VINOUT | `denied` | `denied` | amp, leases | none |
| Rail claim: boost already on, fault latched | `unavailable` | `unavailable` | amp, leases | none |
| Rail claim: I2C error, read-back mismatch | `io_error` | `io_error` | board tries to switch the boost off; fault latched if that fails | rail possibly on briefly |
| PMIC lock timeout | `busy` | `busy` | amp, leases | none |
| RX/TX open: no memory / no free channel / driver error | `resource_low` / `busy` / `io_error` | same | partial open undone inside the port, then rail, amp, leases | rail was on |
| RX arm error | `io_error` | n/a | RX, rail, amp, leases | rail was on |
| Rejected capture (repeat-only, noise, other protocol) | re-arm; after 16: `invalid` | n/a | all at the end | none |
| Deadline | `timeout` | n/a | all | none |
| Cancel | `cancelled` | n/a (send is not cancellable once started) | all | none |
| Audio preempts (speaker write or codec reopen) | `preempted` | n/a | all; amp already restored by the board | none |
| TX driver error / timeout after start | n/a | `io_error` / `timeout` (never retried) | TX, rail, leases | part of a frame may have been on air |
| Amp restore fails at exclusion end | (after the result) | n/a | exclusion stays marked; next speaker write restores the amp | speaker silent until the next sound starts |
| Rail release fails (I2C error, PMIC lock timeout) | (after the result) | same | RX, TX, amp done; **claim kept**, rail bit and the `RAIL_5V` lease stay pending; fault latched | rail may stay on; every later claim refused; retried (7.2) |
| Lease release fails (lease lock timeout) | (after the result) | same | the physical side is done; the lease bits stay marked as ours and pending | none; next learn/send is `busy` until the retry succeeds (7.2) |

Host tests inject a failure at every acquisition point (amp exclusion, rail,
RX open, RX arm, TX open, TX send) with five error codes each and assert that
the error is returned, only acquired resources are released, each exactly
once, and that the TX counter stays 0 unless the transmission had started.

### 7.2 Release failures are retried, never forgotten (round 1: R1-1, R1-2, R1-3)
`cleanup()` clears a `HAVE_*` bit only after that release succeeded. The two releases that can fail:
- **EXT_5V rail (R1-1).** `amusant_board_rail_release()` drops the last claim only after the boost is confirmed off. On an I2C error or a PMIC lock timeout it keeps the claim, latches `rail_fault` and returns the error; the IR service keeps `HAVE_RAIL` and the `RAIL_5V` lease. Host test `board_rail_test.c` runs the real seam code against a fake PMIC: failed release, claim kept (`rail_claims` 1, bit 3 on), fault latched, new claim refused, retry succeeds (claim 0, bit 3 off, exactly one switch-off), a further release is `invalid_state` with no write.
- **Leases (R1-2).** The lease release result decides the clearing: bits the manager did not release stay in `lease_mask`. Host tests inject a lock timeout on the release: the lease stays marked (no loss), the service is `busy` (never permanently), the next release succeeds, nothing is released twice (`test_lease_release_lock_failure_recovers`).
- **Retry path.** The state is `off` with `amusant_ir_release_pending()` true. The next learn or send retries first (`admit`) and answers `busy` until it succeeded; the broker also retries while idle, at most 5 times, 500 ms apart, then leaves it to the next request (`test_broker_release_retry_and_locked_active_clear`). The IR state is touched by the worker only, so no other task retries.
- **Record resolvers (R1-3).** The table (`amusant_records.c`, host-tested) is written under its lock as one (function, context) pair and read as a copy of the whole table under the same lock; resolvers run from the copy with the lock released. A lookup therefore never pairs one registration's function with another's context, and a resolver may register another resolver. The concurrency intent is in `amusant_records.h`. The first head already copied the table under the spinlock; the fix moves it to host-testable code, documents it and tests it (`test_record_table_pairs_function_and_context`).
- **Active slot.** `broker_step` clears the finished learn's active slot only under the broker lock; if the lock cannot be taken the result is kept and the clear retried at the next step (no unlocked write racing `cancel`).
- Not covered by a host test: the real I2C driver, the FreeRTOS locks, the worker task. Hardware: NOT RUN.

### 7.1 Power-off, reset, panic and brown-out while the rail is on (G1 review S6, S7)

The rail is PMIC bit 3 (EXT_5V). The PMIC is a separate chip, so what the ESP does to itself does not by
itself change that bit. Reading of the code (pinned `board_m5stack_sticks3.c`, patched); none of this is
measured on hardware (NOT RUN):

| Event while a learn or send holds the rail (at most 10 s learn, 432 ms send) | Rail | IR LED | Cleared by |
|---|---|---|---|
| Normal end, cancel, timeout, preemption | released at claim count 0, before the amp and leases | off | `cleanup()` |
| ESP software reset, watchdog or panic (`PANIC_PRINT_REBOOT`, delay 0: it reboots, it does not halt) | stays on until boot | off after reset: the RMT channel is gone and GPIO46 resets to input, the 10 kohm gate pull-down keeps the transistor off | board `init()` writes bit 3 off right after the PMIC lock exists (patched `init()`), about the boot time later |
| Brown-out | brown-out reset is enabled; same as a reset | off | same |
| `power_off()` (menu, double press, low battery) | **not released by the seam**: the pinned function clears only the amp and LCD bits, then deep-sleeps. The bit can stay set through deep sleep, or the PMIC may cut its own outputs (HOLD_CFG bit 6 can keep the 5 V output after power-off, H-row above; UNRESOLVED) | off (no RMT activity, gate pull-down) | next boot `init()`, or the PMIC |
| USB unplugged | the PMIC keeps the bit; with battery only the device keeps running | unchanged | n/a |

Decision: the seam is not changed in this phase (it would change both images and needs a rebuild and a new
hardware-free review). A **bench rule** applies instead (also in [`gate-g1.md`](gate-g1.md) section 2): no
power-off, nap or menu exit while a learn or send is running, and `rail_claims=0` and `rail_fault=false` in
`>amusant.ir status` before the USB cable is unplugged. With the rule kept, the IR LED is off in every case above
and only the boost converter's idle output (no load) can remain on. Tracked as review item S6 ([`gate-g1.md`](gate-g1.md) sections 2 and 6, [`gate-g1-review.md`](gate-g1-review.md)).

## 8. Bench word (developer profile, wired only)

`CONFIG_AMUSANT_IR_BENCH` adds `>amusant.ir status|learn|cancel|send` on the
wired console. It uses the positive wired check of `amusant.diag` (calling
task `muse_serial` and not a Nordic UART line); `BleAllowListTests` checks
that neither the word nor any full bench line matches a BLE allow-list entry
(review condition 4). Output lines carry fixed names, integers and a 16-bit
FNV-1a tag of a learned frame, never the address, command or timings. A
learned frame stays in RAM for the boot (`send` uses it); nothing is saved.
Learn and send still pass every service gate, so on the default IrOn image
(rail not allowed) both answer `denied` without touching hardware. Not run on
the device in this task.

## 9. RAM and power risks before physical tests

Reference (owner decision 1): Link-up stable idle DMA free 29,523 B, Link
reserve 16 KiB total free DMA + 2 KiB largest block. On the ESP32-S3 most
internal RAM is DMA-capable, so every internal byte below counts against it.

| Item | Internal RAM | When | Note |
|---|---:|---|---|
| Static `.bss`/`.data` added by IR (board seam state, 4 mutex buffers, RMT state pointers, driver statics) | **+620 B DIRAM** in total (`libamusant.a` +340, `libmuse.a` +100, `libesp_driver_rmt.a` +89, `libesp_driver_dma.a` +57; [`build-g1-ir.md`](build-g1-ir.md) section 3) | always, with IR compiled | VERIFIED (build) |
| RMT driver code in IRAM | 0 by design (`*_IN_IRAM=n`); included in the +620 B above | | VERIFIED (build) |
| PSRAM state (broker, IR, leases) | 0 internal | after first use, kept | PSRAM, one allocation |
| Worker stack + TCB | 0 internal (PSRAM) | during work + 2 s | `vTaskDeleteWithCaps(NULL)` creates a short-lived internal-stack helper task to free it (ESP-IDF `idf_additions.c`) |
| RX buffer 256 B + TX buffer 188 B | internal | during one learn/send | freed at cleanup |
| RMT channel objects, encoder, group, interrupt | internal (default caps; small objects stay internal with `SPIRAM_MALLOC_ALWAYSINTERNAL=1024`) | during one learn/send | size **NOT RUN** (runtime) |
| DMA channels | none (`with_dma = false`) | | |

Runtime DMA free/largest/minimum deltas during a learn or send: **NOT RUN**
(hardware). Expected transient internal use is under about 2 KiB (INFERRED
from the sizes above plus typical RMT driver objects); it must be measured
with `>amusant.diag` before, during and after (entry criterion E7).

Power: the EXT_5V boost runs only during a learn (at most 10 s) or a send
(about 0.1-0.5 s plus the 50 ms settle). Boost quiescent current, IR LED
current and receiver current are **UNRESOLVED** (no meter; requirement 2.6
NOT RUN). The worker exits when idle; nothing samples in the background.
Light sleep during a learn: the worker's 20 ms polling keeps the CPU waking
for at most 10 s; RMT behaviour across light sleep (`allow_pd = 0` keeps the
power domain) is NOT RUN.

## 10. G1 hardware entry criteria (before any flash with IR on)

These are inputs to the G1 pre-flash review (task 7); none is met by this
task.

| # | Criterion | Status |
|---|---|---|
| E1 | K150 schematic read for the IR TX driver (polarity, LED supply from EXT_5V), the IR receiver supply and its output level on GPIO42, and GPIO46's strap circuit | **RESOLVED 2026-12-15** (section 2.1): TX active high from GROVE_5V, 10 kohm gate pull-down keeps GPIO46 low (safe), receiver on GROVE_5V with a 2/3 divider to GPIO42. Residual, bench only: GPIO42 idle level, IR LED current |
| E2 | EXT_5V topology confirmed for the bench: bare StickS3, nothing on Grove or the Hat bus, USB as the only external power | Documented requirement (H7, H8); owner confirmation pending |
| E3 | Owner approval to build an image with `CONFIG_AMUSANT_IR_RAIL_ALLOWED=y`, and a separate approval for the flash | Pending |
| E4 | ADR-6 PMIC lock landed before any write path to 0x06 | **Done in code** (seam 0002, gated with the only new writer); not run on hardware |
| E5 | PWR_SRC 5VINOUT bit behaviour confirmed on the device with the boost off (read-only `status`) | Datasheet meaning VERIFIED (section 2.1); value on the device NOT RUN |
| E6 | Amp exclusion on hardware: amp off during RX, audio ends it, codec state restored; speaker idle writes absent (H15) | NOT RUN |
| E7 | `>amusant.diag` DMA free/largest/min before, during and after learn and send, against 29,523 B; reserve kept | NOT RUN |
| E8 | Fresh double-read flash backup and the restore procedure ([`gate-g0.md`](gate-g0.md) section 12.2 item 10) | Pending |
| E9 | Owner-provided NEC remote and a way to observe replays (requirement 4.6) | Pending |

## 11. Not done in this task

| Item | Where it belongs | Note |
|---|---|---|
| Persistent store, record IDs, owner wipe | Task 5 | The broker resolves IDs through `amusant_record_port_t`; the bench resolves only its RAM frame |
| Native Tools/IR UI | Task 5 | Will call `amusant_ir_esp_submit()` |
| Completed-request deduplication cache (32 entries, 60 s) and the Muse opt-in/allow-list | Task 6 | In-flight duplicate IDs are already refused; completed ones are not remembered |
| `ir.list` / `ir.send` Link commands | Task 6 | No Link or registration change here (`link.register` unchanged, still 2,821 B measured in G0) |
| Any hardware run: learn, send, rail, amp, DMA, power, light sleep | Task 7 (owner approval) | Entry criteria above |
| Build-entry negative runs on a scratch clone (review issue 7) | Open | The new `applied-prefix` logic is unit-tested on a scratch repository (`test_applied_prefix_of_stacked_patches`); a PowerShell-level `-PrepareOnly` negative run is still NOT RUN |
| NVS writes from the worker | Task 5 risk | The worker stack is in PSRAM; ESP-IDF flash operations need an internal stack, so task 5 must write NVS from a suitable task |

## 12. Requirement traceability (this task)

| Req | What this task provides | Status |
|---|---|---|
| 2.3 | No change to the Link reserve or registration; IR adds no DMA buffers; static RAM delta measured; runtime delta NOT RUN | static PASS / runtime NOT RUN |
| 2.4 | Stable errors and release on every failed lease, allocation or admission; no retry loop | host-tested |
| 2.5 | Transient channels, buffers, rail, amp and worker released on exit, cancel, timeout, preemption | host-tested; 30-cycle soak NOT RUN |
| 3.1 | One typed broker and one IR service for every source | implemented |
| 3.2 | Board-owned bus and PMIC; Amusant never writes PMIC registers; ADR-6 lock | implemented (static tests) |
| 3.3 | Audio wins over IR receive (refusal while playing, preemption) | host-tested with fakes; hardware NOT RUN |
| 3.4 | Copied requests, bounded queue, deadlines, stale-session drop, one terminal reply | host-tested (property) |
| 3.5 | IR off: nothing compiled or linked (checked after every build); disabled -> `unsupported` | build check + host test |
| 4.1 | Bounded RMT learn with amp off, preview frame, cancel, 10 s target | implemented; hardware NOT RUN |
| 4.2 | Unsupported/noisy/oversized/cancelled/timed-out captures refused, state restored | host-tested |
| 4.4 | Send only a validated frame; `sent` only after RMT completion; never appliance state | host-tested |
| 4.5 | RMT and EXT_5V claims released when idle; amp off during RX; topology check against backfeed | implemented; hardware NOT RUN |
| 4.7 | No sweeps, no raw pulse input, bounded repeats, no remote learn/delete | implemented and tested |
| 10.3 | Malformed input, low memory and conflicts fail safely | host-tested |

## 13. IR RX debug (2026-12-17)

Symptom (BetaRail, owner, every remote at home incl. an AOC TV remote): counters after all attempts `learn_failed` 36,
`rejected_captures` 10, `learn_ok` 0, `rail_claims` 0, `rail_fault` false; "no signal" on most attempts. Note:
`learn_failed` also counts timeouts and cancels (21 of the 36 were counted before any remote was tried), so only the 10
rejected captures say something about what the RMT saw. Offline review, no device access.

| # | Finding | Label |
|---|---|---|
| R1 | Polarity is consistent end to end. The vendor capture shows marks at level 0 (dump prints them negative), spaces at level 1, last symbol `{mark, 0}`. Firmware: RX channel has `invert_in` unset, policy `rx_mark_level = false`, `amusant_ir_rx_to_pulses` wants level 0 for marks. The host fixtures are the vendor dump words (marks level 0), so they do not share a wrong assumption. A line that idles low gives marks at level 1 and is reported `bad_level` | VERIFIED (vendor example, `rmt_rx.c`, tests) |
| R2 | Timing config is sound: 1 MHz, glitch filter 1 us (vendor 1 us), idle 20 ms (as the vendor example; longest NEC level is 9 ms), RX block of 128 symbols (3 blocks on the S3, so a 34-symbol NEC frame needs no ping-pong; TX keeps a 48-symbol block), user buffer 64 symbols (vendor 64 or 256), NEC frame is 34 symbols. The driver writes the trailing symbol with `duration1 = 0` (vendor dump `567, 0`), handled. A capture split by the idle threshold or longer than 64 symbols is `bad_length` | VERIFIED (code and driver source) |
| R3 | Decode windows were tighter than real remotes allow: leader mark +-22 %, leader space +-20 %. Widened (above); a +-25 % random jitter test (400 frames, both end-marker levels) was added | VERIFIED (host test); effect on the owner's remotes UNKNOWN |
| R4 | Re-arm after a rejected capture happens within one 20 ms worker poll after the 20 ms idle end, so a frame that starts inside that gap is cut and rejected as `bad_length` or `bad_leader`, and the next captures are the remote's repeat frames (`repeat_only`) | INFERRED (code reading) |
| R5 | The vendor example calls `M5.Speaker.end()` "to avoid IR RX interference"; the firmware only drops the amp enable (PMIC GPIO3) and leaves the I2S/codec clocks running | VERIFIED (both sources); interference on this unit INFERRED |
| R6 | GPIO42 idle level: 5 V receiver with a 33 kohm internal pull-up into 10k/20k gives about 1.6 V, near the ESP32-S3 input threshold (H21). If the line idles at the threshold, noise and the 50 ms rail settle (H22) produce spurious captures (`bad_length`, `bad_leader`, `bad_level`) and real frames can be missed | INFERRED, UNRESOLVED until the next capture |
| R7 | Wi-Fi/Link retries every 3 to 5 s (HTTP 502 loop) and the SY7088 boost share the 5 V rail with the receiver; supply noise is a known cause of false receiver pulses | INFERRED |
| R8 | A remote that is not NEC (RC5, RC6, Sony, others) is rejected by design (`bad_leader`/`bad_length`). Raw acceptance stays an owner decision | VERIFIED (design) |
| R9 | TX side, for B6: marks are level 1 with a 38 kHz carrier at 33 % duty, `invert_out` false, idle level 0 (LED off), mark/space words as in the vendor TX example; the TX buffer holds 47 words (frame plus 3 repeats). No mismatch found | VERIFIED (vendor example, code) |

No clear firmware bug was found, so the only behaviour change is the wider windows (R3). Added instead, wired console
only (`CONFIG_AMUSANT_IR_BENCH`, same wired-only gate, nothing in BLE, Link or Muse; off-builds link none of it):

- `@amusant.ir.rx n=<symbols> first=[l0:d0,l1:d1,...] reason=<name> pin_open=<0|1>` for every rejected capture: raw RMT
  levels and microsecond durations of at most 12 symbols, never a decoded address or command. A 34-symbol NEC frame
  does contain its first 11 address bits in the spaces, so keep these logs private like the other raw logs.
- `@amusant.ir.rx summary status=<s> rejects=<n> reasons=[name:count,...] pin_open=<0|1> pin_close=<0|1>` at the end of
  each bench learn. `pin_open`/`pin_close` are GPIO42 read after the receiver settled and just before closing (1 = idle high).
- `>amusant.ir status` gains `"last_reject":"<name>"` (`ok` = none yet).
- Port hook `amusant_ir_port_t.rx_diag` (NULL in every host test and without the bench gate); `esp_driver_gpio` added to the component requirements for `gpio_get_level`.

How to read the next capture: no `.rx` line and `pin_open=1`: the receiver sees nothing (distance, rail or non-38 kHz
remote); `pin_open=0`: the line idles low, a threshold or supply problem (R6); many 1 to 3 symbol `bad_length` lines with
tiny durations: noise (R7, R5); `n=34` with `bad_*` and long/short durations: the timing window or a different protocol;
a first symbol with level 1: polarity; `n=2 repeat_only` only: the first frame was missed (R4); `n` of 20 to 60 with
changing spaces and a leader unlike 9 ms + 4.5 ms: another protocol.

### IR RX fix rx2 (2026-12-17)
New evidence, from web research and the owner's rx1 run (paraphrased):
1. BruceDevices/firmware issue [#2730](https://github.com/BruceDevices/firmware/issues/2730): on the same M5StickS3 (IR RX on
   GPIO42), releases 1.14 and 1.15 receive a household NEC remote and 1.16.1 never does. The only receive-relevant change
   between those tags is the RX pin mode, from `INPUT_PULLUP` to `INPUT` (pull-up removed); the suggested fix is to restore
   the pull-up. The same issue warns that a USB or charging connection can leave the EXT_5V rail off, which alone looks like
   "no receive".
2. m5stack/M5Unit-INFRARED [release 0.3.0](https://github.com/m5stack/M5Unit-INFRARED/releases) added an `rx_pull` option
   to `UnitIR` and enables the pull-up for the StickS3 built-in IR in `addBuiltinIrRx()`.
3. Our rx1 run (thin-membrane fan remote, 30/10/5 cm and touching): 3 learns, `learn_failed` +3, `rejected_captures` 0 (nothing
   reached the decoder), no `@amusant.ir.rx` line and no summary line seen. The earlier BetaRail run had 10 captures, all
   rejected as non-NEC, which fits a marginal input level producing garbage edges.

Root cause hypothesis (INFERRED, pending hardware): with no pull-up, the 10 k / 20 k divider (2.1) leaves GPIO42 idle at a
level near the input threshold (R6), so the receiver's pulses are marginal or lost. The vendor stack and both references above
enable the internal pull-up; our RMT RX setup did not (the IDF v6.0.3 `rmt_rx_channel_config_t` has no pull option and the
driver only does `gpio_func_sel`, `gpio_input_enable` and signal routing, so the pad kept the reset default, no pull). The GPIO42
idle-level item in R6 is therefore explained as INFERRED (a floating or marginal idle); only the next capture can confirm it.
The EXT_5V point is covered by the new summary (`ext5v_open`, `pwr_src_pre`).

What changed:
- `amusant_ir_esp.c` `port_rx_open()`: after `rmt_new_rx_channel()` succeeds (the driver has just configured the pad) the code
  reads the pad's current pull state and calls `gpio_set_pull_mode(AMUSANT_IR_RX_GPIO, GPIO_PULLUP_ONLY)`, before
  `rmt_enable()`. Only GPIO42 is touched; GPIO46 (TX, strapping pin with an external pull-down) never gets a pull call.
- `port_rx_close()` (runs on every path, including a failed open) deletes the channel and then restores the pull state found at
  open (floating in practice), so nothing stays pulled while IR is off. All of it lives in the IR-gated file: off-builds link nothing.
- The bench summary is one bounded wired line at the end of every learn (success, timeout, cancel, failure). The rx1 code path
  was already unconditional in `on_reply`, so the missing line in rx1 is not explained by the code and stays an open question
  (filtered log, or a learn still pending). The state is reset per learn (`bench_reset()` at the first port call), so a line never
  repeats an earlier learn. Format:
  `@amusant.ir.rx summary status=<s> captures=<n> rejects=<n> reasons=[...] pin_open=<0|1> pin_close=<0|1> toggles=<n> rmt_syms=<n>
  pull_up=<0|1> ext5v_open=<0|1|-1> ext5v_close=<0|1|-1> cfg06_open=<dec> cfg06_close=<dec> pwr_src_pre=<dec> pwr_src_open=<dec>`.
  `toggles` counts GPIO42 level changes seen by the worker's 20 ms polls (coarse activity); `rmt_syms` counts RMT symbols
  delivered; `-1` means not read. `pwr_src_pre` is PWR_SRC (0x04) read before the boost is switched on (bit 1 = a source on
  5VINOUT, i.e. USB/VBUS or external 5 V; the only reading that is meaningful, as the board seam notes); `pwr_src_open` is the
  same register with the boost on, for comparison. `ext5v_*` is PWR_CFG (0x06) bit 3 read back during the learn.
- Seam 0002 gained `amusant_board_pmic_peek()`: two reads (0x06, 0x04) under the ADR-6 board lock, no write; declared in
  `amusant_board.h` and called only under `CONFIG_AMUSANT_IR_BENCH`. The patch hash in `sources.json` was updated.
- No decoded value is printed. Static tests (`IrRxPullUpAndSummaryTests`) cover the pull-up (RX pin only, after channel creation,
  restored in close), the summary fields and bound, and the read-only locked PMIC peek.

Reading the next capture: `pull_up=1`, `pin_open=1` and `toggles` or `rmt_syms` above 0 when the remote is pressed means the fix
worked. `ext5v_open=0` means the rail is not on (a false "no receive"); `pwr_src_pre` bit 1 set means a source on 5VINOUT (the claim is
then refused and the learn fails before RX opens). Still nothing with `ext5v_open=1`: try battery only, then the Speaker.end() item.

Follow-up, not implemented (C): the vendor example calls `M5.Speaker.end()` before RX; we only drop the amp enable (PMIC GPIO3) and
leave I2S/codec clocks running (R5). Stopping the codec is not a one-liner within the existing seams (it needs the audio owner's
cooperation), so it stays a follow-up if the pull-up alone does not fix receive.

### IR RX round 3 (rx3, 2026-12-17)

**Evidence.** rx2 log `b2-rx2-20261217-101036.raw.log` (private, not in the repo): 48 `@amusant.ir.rx` lines, every one with
`pin_open=0` (GPIO42 low 50 ms after the rail came on, pull-up applied). Most captures are a single symbol `0:300..1176` (bad_length);
a few have 40 to 64 symbols that start at level 1 and contain level-1 segments of about 10 ms between short noise (bad_level). The screen
said "not NEC" 3 of 3 times. On battery the learn ended "not NEC" right after it started, without any key press. No summary line.

**Sources read (read-only, paraphrased; commit pins for line numbers).** M5Unified `fb20bf98cf73416bf15e004cd4b2237972900f7d`
(<https://github.com/m5stack/M5Unified>), M5Unit-INFRARED `2be8177e4d95301148210d7ec8a9c607db6ce2df`
(<https://github.com/m5stack/M5Unit-INFRARED>), Bruce firmware `2b6ba4d490bfcf94ce2574c6154537dbd5838c3d`
(<https://github.com/BruceDevices/firmware>, issue [#2730](https://github.com/BruceDevices/firmware/issues/2730)), the M5Stack StickS3
IR example (<https://docs.m5stack.com/en/arduino/m5sticks3/ir_nec>), and the pinned Muse SDK board file
(`.cache/v2/sdk/esp32/components/muse/boards/board_m5stack_sticks3.c`, `init()`). Content was rephrased for compliance with licensing restrictions.

| Item | M5Stack example + M5Unified `begin()` / `Speaker.end()` | M5Unit-INFRARED `addBuiltinIrRx()` | Bruce (StickS3) | Ours rx2 | Ours rx3 |
|---|---|---|---|---|---|
| EXT_5V enable | `_begin()` calls `Power.setExtOutput(cfg.output_power)` (`src/M5Unified.inl` L1795); `output_power` defaults to true (`src/M5Unified.hpp` L141). For StickS3 that is `M5pm1.setExtOutput()` (`src/utility/Power_Class.inl` L1789), a read-modify-write of PWR_CFG 0x06 bit 3, BOOST_EN (`src/utility/power/M5PM1_Class.inl` L97-101). No other register is written for the external output | `M5.Power.setExtOutput(true)` (`src/wiring/m5_unit_unified_infrared_wiring.hpp` L161), the same bit | `M5.Power.setExtOutput(true)` when the IR menu opens (`src/core/menu_items/IRMenu.cpp` L15); boot switches it off (`boards/m5stack-sticks3/interface.cpp` L64) | RMW of 0x06 bit 3 under the ADR-6 lock, after the boost-off and 5VINOUT checks, with read-back | unchanged: the bit and the RMW are the same as M5Unified's |
| EXT_5V disable | `setExtOutput(false)` clears bit 3 | not shown | restores the previous state when the menu closes (IRMenu.cpp L33); `isCharging()` switches the rail off while charging and on otherwise (interface.cpp L139-148) | last release clears bit 3; a failed clear latches `rail_fault` | unchanged |
| Other PMIC writes at boot | `M5PM1_Class::begin()`: I2C_CFG 0x09 = 0 (idle sleep off) and WDT_CNT 0x0A = 0 (M5PM1_Class.inl L89-90). StickS3 board init: PM1 GPIO3 (amp) set to GPIO function in 0x16 bits 7:6, output, push-pull, low (M5Unified.inl L2003-2006). `Power_Class::begin()`: PM1 GPIO0 (charge status) to GPIO input. None is on the EXT_5V or IR path | none | through `M5.begin()` | upstream Muse `init()`: 0x13 bits 2-3 push-pull, 0x10 bits 2-3 output, amp off, LCD/audio power on, 0x06 bit 3 off, 0x06 bit 4 (LED) off; it never writes 0x09, 0x0A or 0x16 | no new write; 0x09, 0x10, 0x11, 0x13, 0x16 are read back |
| Load switch / extra enable | none in software: one PMIC pin drives the boost and the load switch (section 2.1 d) | none | none | none | none |
| Settle after rail on | the rail is on from `M5.begin()`; display and serial setup run before RX starts; no explicit delay | rail on in the wiring helper before `begin()`; no explicit delay | rail on at menu entry; the user then picks IR Read (seconds later) | 50 ms inside the board claim | 500 ms in the IR binding, RMT already listening, every capture discarded and counted, then the channel is stopped and re-armed |
| GPIO42 pull | none | `RxPull::Up` for the StickS3 built-in receiver (wiring L163; `src/unit/unit_IR.hpp` L113 says receivers without an external pull-up need it) | 1.14/1.15 `INPUT_PULLUP`; current `INPUT` (`src/modules/ir/ir_read.cpp` L92), the regression in #2730 | pull-up after `rmt_new_rx_channel()` | same; the pad config is read back after the channel setup (`pad_rx`) |
| Speaker/codec | `Speaker.end()` calls the enable callback with false (`src/utility/Speaker_Class.inl` L1198); on StickS3 that clears PM1 0x11 bit 3, the amp (M5Unified.inl L693), and the speaker task ends | `M5.Speaker.end()` (wiring L160) | speaker off: after 100 ms an ES8311 write and amp off (interface.cpp L164) | amp exclusion clears 0x11 bit 3; I2S TX/RX clocks keep running because the mic stays open | unchanged (see F6) |
| RMT / receiver | 1 MHz, `mem_block_symbols` 128, `signal_range_min_ns` 1000, `signal_range_max_ns` 20,000,000, buffer 64 (NEC example) or 256 (dump example), no invert | legacy RMT driver, 2 blocks on the S3 (`src/unit/unit_IR.cpp` L121), idle 20,000 us (`unit_IR.hpp` L98), filter 200 ticks (L101), levels inverted in software (L109) | IRremoteESP8266 GPIO-interrupt receiver (`ir_read.cpp` L80), not RMT | 1 MHz, 48 symbols, 1000 ns, 12 ms, buffer 64 (historical: the value before the rx2 fix, section 13) | 1 MHz, 128 symbols, 1000 ns, 20 ms, buffer 64 (as the example) |

| # | Finding | Label |
|---|---|---|
| F1 | Our EXT_5V enable and disable already match M5Unified's StickS3 sequence: one RMW of PWR_CFG bit 3. M5Unified writes nothing else for the external output, so there was no register to add | VERIFIED (sources above) |
| F2 | Every reference gives the receiver far more time between rail-on and the first capture than our 50 ms | VERIFIED (sources); the effect on this unit INFERRED |
| F3 | `pin_open=0` with the pull-up on has two possible readings. Receiver unpowered: the pad sits near 0.4 V (internal pull-up of about 45 kohm, a typical datasheet value not re-cited here, against 10 k parallel 20 k to 0 V), always read as 0. Receiver powered and idle: about 2.0 V with the pull-up (1.6 V without, section 2.1), which is below VIH min (0.75 x VDD = 2.48 V) and above VIL max (0.25 x VDD = 0.83 V), so the input is undefined and noise-sensitive. rx2 cannot tell them apart; rx3 can (5VOUT ADC and the pin timeline) | INFERRED |
| F4 | **Why the summary never printed:** `print_rx_summary()` was called only from the bench word's reply callback (`amusant_ir_console.c` `on_reply`). The owner learns from the Tools menu, whose requests carry the Tools binding's callback (`amusant_tools.c` `start_learn()`: `req.done = t->port.ir_done`), so no menu learn ever reached it. The `.rx` reject lines did print because they are a port hook of the IR service. The reject counts were also reset only by the bench word, so they would have accumulated across menu learns | VERIFIED (code) |
| F5 | The #2730 note that USB or charging can leave EXT_5V off matches Bruce's own `isCharging()` policy, which turns the rail off while charging. Whether the PM1 itself drops the boost with USB present is not shown by any source | Bruce policy VERIFIED; PM1 behaviour UNRESOLVED (rx3 reads `ext5v_*` and `vout5_mv`) |
| F6 | On StickS3, `Speaker.end()` clears the same amp bit as our exclusion; the extra difference is that its I2S output stops. Our mic keeps I2S clocked. Not implemented: the only codec close in the SDK is `muse_audio_power()`, owned by `muse_voice.c` `set_resting()` (`s_resting`, `s_want_open`). Calling it from IR would desync the voice task: it would not reopen the codecs after IR, or the IR end would reopen them while voice wants them resting on battery. A safe pause needs a new hold in `muse_audio.c` (`ensure_open()` and `open_locked()` honouring an IR hold), i.e. a new seam patch | VERIFIED (code); interference UNRESOLVED |
| F7 | M5Unified disables the PM1's I2C idle sleep at begin (0x09 = 0); upstream Muse does not. Any effect on the boost is unknown | UNRESOLVED (rx3 reads 0x09) |
| F8 | The battery run's instant "not NEC" (16 rejected captures within a second or two) fits noise right after rail-on. rx3 discards and counts everything in the first 500 ms | INFERRED |
| F9 | RMT config now matches the example (128 symbols, 1000 ns, 20 ms). A 34-symbol frame now fits the channel memory without ping-pong; little effect on 1-symbol bad_length captures expected | VERIFIED (code); impact INFERRED low |

Root-cause ranking (INFERRED, to be settled by the rx3 capture): (1) GPIO42 not at a valid high when RX starts, either because the
receiver is not yet or not at all powered (F2, F5), or because its idle level sits in the undefined input band (F3); (2) rail start-up
noise in the first tens of milliseconds (F8, the battery case); (3) I2S clock coupling into a marginal line (F6); (4) the RMT config
differences (F9).

What changed (rx3):
- Summary (F4): new optional port hook `amusant_ir_port_t.rx_summary`, called by the IR service exactly once per learn that passed the
  no-hardware gates, from any source, after cleanup (`learn_end()` and the new `learn_fail()` for a failed start), with the frame zeroed.
  The ESP binding wires it to `amusant_ir_bench_rx_summary()` under `CONFIG_AMUSANT_IR_BENCH` only; the bench reply no longer prints
  it; the reject counts are reset after each summary.
- Settle (F2, F8): the board claim no longer sleeps. `port_rx_open()` creates the channel, applies the pull-up, enables it, then
  `rx_settle()` keeps the channel receiving until 500 ms after the rail came on, discards every capture (counted), stops the channel
  with `rmt_disable()` (which also ends a pending receive) and enables it again, so the service's first `rx_arm` starts clean.
  `port_tx_open()` waits until 50 ms after rail-on (the former board settle). The rail is still released on every path (`cleanup()`).
- RMT RX config as the example (F9): 128 symbols, 1000 ns, 20 ms. TX unchanged (48 symbols).
- Diagnostics, wired bench only, one bounded line (1024 B, PSRAM buffer, one write), no decoded value:
  `@amusant.ir.rx summary status=<s> captures=<n> rejects=<n> reasons=[...] pin_pre=<l> pin_ms=[1:l,10:l,50:l,100:l,200:l,500:l]
  pin_open=<l> pin_close=<l> toggles=<n> rmt_syms=<n> settle_ms=<n> settle_discards=<n> settle_syms=<n> settle_edges=<n> pull_up=<0|1>
  pad_pre=[pu:,pd:,ie:,fun:] pad_rx=[pu:,pd:,ie:,fun:] ext5v_open=<b> ext5v_close=<b> cfg06_open=<dec> cfg06_close=<dec> pwr_src_pre=<dec>
  pwr_src_open=<dec> pmic_pre=[src:,cfg:,i2c:,mode:,out:,drv:,func0:,vin_mv:,vout5_mv:] pmic_open=[...] pmic_close=[...]`.
  `pin_pre` is GPIO42 before the claim (input enabled first if it was off; no pull, no output); `pin_ms` are samples at those times
  after rail-on, taken during the settle; `pad_pre`/`pad_rx` are `gpio_get_io_config()` before the channel and after pull-up and
  `rmt_enable()`; `settle_*` are the discarded captures, their symbols and level edges (the noise baseline when no key is pressed);
  `pmic_*` are raw M5PM1 registers 0x04, 0x06, 0x09, 0x10, 0x11, 0x13, 0x16 and the VIN (0x24) and 5VOUT (0x26) ADCs in mV, read
  before the claim, after the settle and before close; -1 = not read.
- Seam 0002: `amusant_board_pmic_peek()` replaced by `amusant_board_pmic_snapshot()`: read-only, under the ADR-6 lock, stops at the first
  failed read; the claim lost its `vTaskDelay`. No new PMIC write. `sources.json` hash updated.
- Fixed a latent gate bug: the pull-up state in `amusant_ir_esp.c` was declared inside the bench block although the pull-up is not a
  bench feature (every IR build so far had the bench on).
- Tests: host C `test_summary_once_per_learn_from_the_ui` (real Tools UI, broker and IR service, fake port: frame, timeout with
  rejects, cancel from the screen, failed start, a send with no summary, a bench learn; one summary each, after release, no frame).
  Static `IrRxPullUpAndSummaryTests`: summary hook, bound and fields; read-only locked snapshot; no new rail write and the claim
  only in the IR binding; settle discard and re-arm order; RMT values.

Reading the rx3 capture: `pmic_open` `vout5_mv` near 5000 with `ext5v_open=1` means the rail is up; a low `vout5_mv` with the bit set means
the boost is commanded but the rail is not there (then the battery-only run decides between USB and hardware). `pin_ms` going from 0 to 1
shows when the receiver output reaches a valid high; all 0 with the rail up means the idle level is in the undefined band (a hardware
margin; the next step is an owner decision, not firmware). `pad_rx=[pu:1,...]` proves the pull-up. In the no-key learn,
`settle_discards`/`settle_edges` and `rejects` are the noise baseline; a high baseline with the rail up points to F6 (I2S) next.
### IR RX isolation probe (2026-12-17)

**Purpose.** rx3 still saw only 1-symbol captures (one 0.1 to 1 ms low pulse, then idle) while a fan remote's LED visibly flashed. The probe
separates three causes: interference from our running firmware (I2S/codec, Wi-Fi, Amusant code), a marginal GPIO42 input level, and
hardware or remote. It is a throwaway bench app in `tools/v2/ir-rx-probe/`, not Amusant v2 and not part of any variant.

**What it runs.** Only: I2C master on the M5PM1 as the Muse board code (port 0, SDA 47, SCL 48, 100 kHz, address 0x6E, glitch filter 7);
one read-modify-write of PM1 0x06 bit 3 (EXT_5V), with the board's guard (not written if PWR_SRC 0x04 bit 1 shows a source on 5VINOUT, or if
the bit is already set); RMT RX on GPIO42 as the M5Stack StickS3 example (1 MHz, 128 symbols, 1000 ns to 20 ms, buffer 256 symbols, no
invert, re-armed from a task right after each capture is copied); a GPIO edge ISR counter on GPIO42. Nothing else: no I2S, codec,
display, Wi-Fi, BLE, NVS or audio task. GPIO46 is never touched. The amp enable (PM1 GPIO3, 0x11 bit 3) is only ever cleared (the PM1 keeps
registers across ESP resets, so a previous image may have left it on); the probe prints it and does not set it. The probe has the same
partition table (byte-identical, SHA-256 `67b8fece...`), otadata and flash settings as the v2 images; it is unsigned with rollback and secure
boot off, so the bootloader runs it. It never opens NVS; pairing is untouched.

**Passes.** 20 s each, forever: PASS A = no pull (as the official example), PASS B = internal pull-up on GPIO42. Output lines (all start `IRP`):
- `IRP pm1 boot|after-1s|end-A|end-B ...` raw PM1 registers (`src04`, `cfg06`, `i2c09`, `dir10`, `out11`, `od13`, `func16`) and mV (`vbat`, `vin`, `vout5`).
  `cfg06` bit 3 set and `vout5_mv` near 5000 mean the rail is up.
- `IRP gpio42 level after 1 s settle=<l>` and `IRP pad ...` (pull-up, pull-down, input enable, level) at boot and per pass.
- `IRP pass=<A|B> n=<symbols> [l0:d0,l1:d1,...]` one line per capture, first 40 symbols, durations in microseconds; `IRP NEC addr=... cmd=...` when the
  official example's decoder accepts it.
- `IRP idle pass=<X> gpio=<l> edges_last_s=<n> captures=<total>` once per second: the edge count is the noise baseline.

**Reading the result (INFERRED rules).** Many edges per second with nothing pressed in both passes: noisy line (hardware or the receiver), not our
firmware. Clean idle but a full 34-symbol NEC frame on press (leader near 9000/4500 us): the receive path works without our firmware, so the cause
is in the Amusant/Muse runtime (I2S, codec, Wi-Fi) and the next step is F6. A pass that decodes while the other does not points at the pad pull
(marginal level, F3). Still 1-symbol captures in both passes with a quiet idle: hardware or remote; try a second remote and the camera test.
Logs hold decoded values: they stay in `.cache/v2/evidence/session/` (git-ignored); never commit them.
Build: `tools/v2/ir-rx-probe/` (`idf.py`, build dir `.cache/v2/ir-rx-probe-build`), image `.cache/v2/images/IrRxProbe/`. The probe sources and the
owner procedure (hashes, addendum 3 of the old runbook) are not in this repository (private bench notes); [`gate-g1.md`](gate-g1.md) section 4.6 keeps the results.

### Round 3 results and isolation probe verdict (2026-12-17)

**Evidence** (private logs, not in the repo; full table in [`gate-g1.md`](gate-g1.md) section 4.6). rx3: the per-learn summary now prints once per learn
(VERIFIED). After the 500 ms settle GPIO42 reads high (`pin_ms` 500:1 in 11 of 11 learns), the pad pull-up is on, PM1 0x06 = 15 and 5VOUT is
5114-5130 mV at close (VERIFIED). Normal room: 6 of 6 learns hit the 16-reject cap with short captures (`n` 1-7). Lights off: 63 captures, all `n`=1
(one low of 63-396 us, then idle), no leader, no multi-symbol frame (VERIFIED). Probe `tools/v2/ir-rx-probe` (commit `9fe8c0b`, no Wi-Fi, BLE,
audio, I2S, display or NVS; amp bit 0x11 bit 3 = 0; 5VOUT 5138-5208 mV): PASS A (no pull, official example config) reads GPIO42 = 0, 0 edges and
0 captures in all 60 lines while the owner pressed the remote about every 2 s; PASS B (pull-up) idles high with 0 edges/s, then 84-108 edges/s and
1,606 captures (max `n` 4, lows mostly 2.4-4.3 ms) with the remote, and no NEC decode (VERIFIED; presses OWNER-REPORTED).

**Verdict (INFERRED from schematic values and datasheet typicals).** F3 is settled in favour of the marginal level. Through the 10 k / 20 k divider the
receiver output idles at about 1.7 V without pull (below VIH of about 2.48 V, reads 0) and about 2.0 V with the internal pull-up (marginal high that
does not recover fast enough after a mark, so marks merge into 2-4 ms lows). F6 and F8 (I2S, start-up noise) are ruled out as the cause: the probe
has no I2S or Wi-Fi and gives the same result, and the line is quiet without a remote. The ranking above is closed: cause (1), idle level in the
undefined band. Unit-to-unit variance is INFERRED (Bruce firmware issue #2730 mentions an "IR Receiver hardware inconsistency" on the StickS3).

**Consequence.** Firmware cannot fix it (fixed pull-up strength, GPIO42 not an ADC here, no adjustable hysteresis). IR RECEIVE is BLOCKED (hardware) for
this release. The earlier "not NEC" judgements are INVALID. Possible remedies, not done: an external pull-up of about 4.7 k to 3.3 V on GPIO42
(hardware modification, not recommended), or an external receiver (M5Stack Unit IR, U002, on Grove; overlaps task 17). The TX path is untested on
hardware (a send needs a stored frame). Next: curated TX presets, pending owner data and a spec and design change (gate-g1.md section 4.6).
