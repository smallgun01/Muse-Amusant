# Muse-Amusant

**English** | [繁體中文](README.zh-TW.md)

An experimental **M5Stack StickS3 (ESP32-S3)** firmware PoC based on the
[official Muse Gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk).
It evaluates a task-oriented, half-duplex voice interface to Muse Agent,
with a targeted BLE memory-pressure fix, Traditional Chinese captions,
optional speech and a custom animated hedgehog.


> **v2 (experimental; frozen v2 scope complete).** A separate, opt-in line of work, "Jellii Unleashed" (Amusant v2), lives under `components/amusant/`, `patches/v2/`, `scripts/v2/` and `docs/v2/`. It does not change the v1 build described below. Every v2 feature is off by default. See the [v2 section](#v2-jellii-unleashed-experimental), [`docs/v2/`](docs/v2/) and [`AGENTS.md`](AGENTS.md).

## Scope

- **Hardware:** StickS3, 8 MB flash / 8 MB PSRAM, 135 × 240 LCD.
- **UI:** upstream Muse/LVGL interface; StickS3 uses an original animated
  64 × 64 hedgehog avatar. Other boards keep their upstream renderer.
- **Voice notes:** hold the front button to send audio to Muse Agent; replies appear as text and can optionally be spoken through ElevenLabs TTS.
- **Realtime voice:** optional experimental voice-call mode; currently blocked
  by an HTTP 404 response from `POST /voice/realtime`.
- **Provisioning:** pair and configure Wi-Fi through the Muse Android app.
- **Safety:** firmware flashing is manual. Installing this image replaces the
  device's current firmware; take and verify a full-flash backup first.
- **Out of scope for baseline:** a bundled relay, database, or separate service.

Upstream SDK pinned to
[`55cbf482`](https://github.com/facebookincubator/muse-gadget-sdk/commit/55cbf4822976592002ee05579fca5eb1f79c676b)
(2026-11-10).

## What Muse-Amusant adds to the official SDK

**This is not an unmodified SDK copy.** Muse-Amusant checks out the official
[Muse Gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk) at a
pinned revision and applies five reviewable, StickS3-focused patches. Pairing,
Muse Agent communication and the underlying Voice Note/PTT protocol remain
upstream; the changes below address problems found while using that SDK on
real hardware.

### 1. Internal RAM and Muse Link reliability

The original paired StickS3 could establish Wi-Fi/TLS/WebSocket connections,
but lacked sufficient contiguous internal RAM and DMA headroom to complete
Muse Link registration. We changed the **NimBLE initialization lifecycle**:
already-paired StickS3 devices defer BLE startup until needed, while
first-time provisioning remains available. The patch also handles bond
clearing when BLE has not started.

| Owner's single-device diagnostic | Before | After |
| --- | ---: | ---: |
| Largest contiguous free internal RAM block | ~7 KiB | **~38 KiB** |
| Total free DMA-capable memory | ~12 KiB | **~47 KiB** |

Muse Link and Chinese/English PTT Voice Notes then passed. This is a
**targeted memory-pressure workaround**, not a modification of ESP-IDF's
heap allocator or a universal fragmentation fix.

### 2. Readable Traditional Chinese captions

The upstream GNU Unifont fallback could display Chinese but produced
less desirable small-screen glyphs. We added an **optional Noto Sans CJK TC**
font at 16 px / 2 bpp: 13,061 Big5-mapped Han glyphs plus 360 punctuation,
fullwidth and Bopomofo glyphs. Pinned generation tools create the LVGL font
reproducibly; unsupported characters show placeholders, and the original
Unifont option remains selectable.

Traditional Chinese, mixed English and caption pagination were verified
on the actual **135 × 240 StickS3 LCD**. Noto-derived font licensing remains
under the SIL Open Font License 1.1.

### 3. Spoken Muse Agent replies

The official Voice Note reply path can pace text using **silence** rather
than synthesized audio. Our optional **ElevenLabs `eleven_v4`** integration
uses the SDK's existing MP3 decoder, PCM speaker and caption path, with a
bounded 96 KiB PSRAM download buffer and text-only fallback. Credentials
are configured at runtime and are not bundled into the firmware image.

Traditional Chinese and English audio passed device testing, with captions
slightly ahead of speech. This **does not fix or bypass** the upstream
native `/voice/realtime` HTTP 404; Muse Voice Note + optional spoken reply
and native realtime calls are distinct features.

### 4. Original animated hedgehog and state handling

We added an original 64×64 **hedgehog avatar** to the StickS3 renderer:
Idle blink, Happy, Listening, distinct Thinking/Working, Speaking, Error
and Off states. The Speaking pose is tied to decoded audible audio instead
of silently paced caption time, and error feedback is briefly retained
without blocking the next input.

Idle/Happy/Listening passed direct device observation. Muse's existing
**full-screen caption-first layout intentionally takes priority** while
thinking or speaking, so other poses are not always visible during replies;
they are not reported as direct visual test passes.

### 5. Reviewable integration, tests and recovery boundaries

| Source change | Purpose |
| --- | --- |
| [`sticks3-lazy-ble.patch`](patches/sticks3-lazy-ble.patch) | Paired-device BLE memory-pressure fix and bond handling |
| [`sticks3-noto-tc.patch`](patches/sticks3-noto-tc.patch) | Traditional Chinese font selection and LVGL fallback |
| [`sticks3-elevenlabs.patch`](patches/sticks3-elevenlabs.patch) | Optional external TTS and text/audio fallback |
| [`sticks3-hedgehog-animation.patch`](patches/sticks3-hedgehog-animation.patch) | StickS3-only custom avatar |
| [`sticks3-integration-lifecycle.patch`](patches/sticks3-integration-lifecycle.patch) | Speaking/audio and error-state timing |

The repository also provides pinned ESP-IDF CI builds, source/host regression
tests, token-free build artifacts and a read-only double-backup helper.
A passing build or two matching full-flash backup hashes **does not prove
full-flash restoration**, which remains untested on hardware.

**Scope:** This is an independent adaptation, not an official Muse SDK
release. It does not modify Muse's STT model or include Gemini Live,
a relay or a replacement Agent backend.

For the implementation rationale, affected SDK files, testing boundaries
and attribution, see [Detailed upstream differences](docs/upstream-differences.md).

## Validation (2026-11-13; combined firmware on StickS3)

| Check | Status | Notes |
| --- | --- | --- |
| Boot, pairing and Muse Link | **PASS** | Device boot, Android pairing, Wi-Fi and Agent communication |
| Voice Note / PTT | **PASS** | Chinese/English exchanges and multiple conversational turns |
| Wi-Fi reconnect | **PASS** | Normal PTT resumed; queued-message replay not separately tested |
| Lazy-BLE memory workaround | **PASS** | Original link-memory regression did not recur in accepted device checks |
| Noto Sans CJK TC | **PASS** | Traditional Chinese, English, punctuation, long-reply wrapping and pagination on the 135 × 240 LCD |
| ElevenLabs `eleven_v4` | **PASS with observation** | Chinese/English audible; captions slightly ahead of speech; Speaker Off worked |
| Hedgehog avatar | **PARTIAL PASS / accepted** | Idle, Happy and Listening observed; text-first UI obscures other poses during full-screen replies; Error deferred |
| Native realtime voice | **BLOCKED** | Last observed HTTP 404 from `POST /voice/realtime`; see [upstream #310](https://github.com/facebookincubator/muse-gadget-sdk/issues/310) |
| Flash backup / restore | **BACKUP VERIFIED; RESTORE NOT RUN** | Two matching full-flash backups retained privately; no physical restore test |

The accepted firmware uses **Voice Note → Muse Agent → text and optional ElevenLabs speech**,
not the first-party realtime voice endpoint. The reason for the native 404
remains unconfirmed. Provider HTTP-error fallback, in-flight mute, queued-message
replay and some avatar states remain unverified on hardware; they are not
reported as physical PASS.

Integrated source and device paths passed the accepted firmware validation.
A new public repository must obtain its own independently verified CI results.

## Build without a local ESP-IDF installation

The [GitHub Actions firmware workflow](.github/workflows/build-sticks3.yml)
uses pinned Muse Gadget SDK `55cbf482` and ESP-IDF v6.0.3.
On current `main` it builds the **combined StickS3 firmware** with
Noto TC, ElevenLabs and the hedgehog avatar. The font-comparison workflow remains a separate source-triggered check;
the obsolete standalone ElevenLabs firmware build has been retired.

The hedgehog supports Idle/Happy, Listening, Thinking/Working, Speaking, Error
and Off poses. **Muse's native full-screen text layout takes priority over
avatar visibility during replies.** This Owner-accepted choice preserves
room for Noto TC captions and automatic pagination.

The firmware artifact contains the application image, matching bootloader
and partition images, and the `flasher_args.json` offset map.
**Do not blindly flash the entire artifact or its `flash_args`:** confirm
the device's partition table, active OTA slot and backup first; use only
the images and offsets authorized for that specific device.

CI does not flash hardware, provision credentials or replace physical
acceptance tests.

## Optional local build (Windows PowerShell)

Requirements: Git, Python and ESP-IDF **v6.0.3** enabled in PowerShell.
For the Noto TC variant also install Node.js/npm; the builder installs
pinned `fonttools==4.59.2` and `lv_font_conv@1.5.3` in an ignored cache.
This is an ESP-IDF project, **not PlatformIO**. See the
[official Windows setup](https://docs.espressif.com/projects/esp-idf/en/v6.0.3/esp32s3/get-started/windows-setup.html).

```powershell
git clone https://github.com/smallgun01/Muse-Amusant.git
cd Muse-Amusant
idf.py --version
.\scripts\Build-StickS3.ps1 -CjkFont NotoTc
```

The command above selects the **physically accepted Noto TC variant**.
Unifont is still the script's default; select it explicitly if needed:

```powershell
.\scripts\Build-StickS3.ps1 -CjkFont Unifont
```

The builder uses the pinned SDK and applies the reviewed lazy-BLE, Noto TC,
ElevenLabs, hedgehog and playback/error-lifecycle patches in that order.
Only one caption font is selected for each build. Noto TC uses a pinned
16 px / 2 bpp Full Big5 subset (13,061 Han glyphs and 360 auxiliary
glyphs); unsupported characters use LVGL placeholders. See the
[font evaluation](docs/issue-9-noto-tc.md).

The script stops after building; it does not flash or provision the device.
Expected local output directories:

- Unifont: `.cache/issue9-phase2-sdk/esp32/build-muse-amusant-unifont/`
- Noto TC: `.cache/issue9-phase2-sdk/esp32/build-muse-amusant-noto-tc/`

The builder reports application size, OTA slot headroom and static writable
ELF sections; it does **not** measure runtime heap/PSRAM peaks.
The Windows builder was syntax-checked but **not** run end-to-end in a local
ESP-IDF environment during final acceptance. Equivalent combined CI
builds passed on Linux.

Configuration includes `config/sdkconfig.muse-amusant-poc` plus the
selected font overlay. This PoC enables experimental native realtime
voice, disables automatic OTA and enables CJK; the first-party realtime
endpoint returned 404 in the last observed trial.

**Optional TTS requires runtime configuration after each device reboot.**
Run `py scripts/Configure-ElevenLabs.py` in a private interactive terminal,
then follow [ElevenLabs setup](elevenlabs-setup.md). Keep the API key out
of arguments, logs, repository files and screenshots.

## Token handling and pairing

After flashing, provision a **valid Gadget SDK token** locally using the
official serial console:

```text
>sdk_token=<YOUR_SDK_TOKEN>
```

The official firmware stores it in NVS and restarts. Use the Muse Android
app in Developer Mode to pair and configure Wi-Fi. Review the pinned SDK's
serial-command documentation before applying changes.

Do **not** commit SDK tokens, Wi-Fi credentials, PSKs, device IDs, serial
logs containing identifiers, or full-flash images. Avoid copying token or
device-specific values into issues and pull requests.

## Full-flash backup and rollback gate

With Python and esptool available, connect the StickS3 over USB. Replace the
serial-port placeholder with the detected port before running the command:

```powershell
py -m pip install esptool
.\scripts\Backup-Current-Flash.ps1 -Port "<SERIAL_PORT>"
```

The read-only script checks flash ID and security status, takes **two full
8 MB backups**, and verifies that both SHA-256 hashes match. Output goes to
ignored `backups/`. These images can contain credentials and must remain
local and private.

**Before writing firmware:**

1. Verify two matching 8,388,608-byte backups and retain the hash.
2. Review Secure Boot / flash encryption / readout status; an encrypted dump
   alone is not proof of successful recovery.
3. Confirm the exact whole-flash restore procedure, connection and recovery
   path for the device.
4. Confirm the new build targets StickS3 with the correct flash size,
   bootloader, partition table and offsets.
5. Do not enable irreversible eFuse settings, Secure Boot or flash
   encryption for this reversible experiment.

No auto-flash script is provided. A verified app-only update can preserve NVS,
but returning to the original app image alone would not undo NVS changes made
by newer firmware. Flash only after the recovery gate; full-flash restore has
**not** been physically tested.

## Device behavior

| Input / workflow | Observed status |
| --- | --- |
| Hold front button (PTT) | **PASS**; Voice Note sent to Muse Agent; text displayed |
| Optional ElevenLabs spoken reply | **PASS** with runtime credentials; Chinese/English audible; captions slightly ahead |
| Speaker Off | **PASS** for silent output; request suppression and in-flight cancellation not individually instrumented |
| Short-tap for native realtime voice | **BLOCKED**, last observed `/voice/realtime` HTTP 404 |
| Idle / Happy / Listening hedgehog | **PASS** |
| Thinking / Working / Speaking / Error visuals | **NOT DIRECTLY VERIFIED / DEFERRED** under the accepted text-first UX |
| Automatic page advance and reply review | **OBSERVED** automatic pagination; manual review/retrieval behavior not yet investigated |
| Task continuity and completion | **NOT FULLY VALIDATED** |
| Restore prior full firmware | **NOT RUN**; private full-flash backups retained |

## v2: Jellii Unleashed (experimental)

**What it is.** An opt-in port of the [Muse Gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk) to the StickS3 that adds native tools (IR transmit, a Tools menu, authorized Muse `ir.list` / `ir.send`) next to the v1 companion features (hedgehog, Traditional Chinese captions, optional spoken replies). It is a separate build line: `scripts\v2\`, `patches\v2\`, `components\amusant\`, `config\v2\`, `tests\v2\` and `docs\v2\`. It pins its own SDK commit in [`config/v2/sources.json`](config/v2/sources.json). v1 files and the v1 build are unchanged.

**Variants.** `config/v2/sources.json` is the only place that lists them. Every feature gate (`CONFIG_AMUSANT_*`) is off by default, and an image with a gate off links none of that feature's code.

| Variant | What it adds | Gate |
| --- | --- | --- |
| `Diag` | The wired-console diagnostic snapshot | `CONFIG_AMUSANT_DIAG` |
| `Beta` | Diag plus IR service, learned-signal store, Tools menu, Muse `ir.list` / `ir.send` and the five ported v1 companion patches. The EXT_5V rail is not allowed, so every learn or send is refused before any hardware access | `CONFIG_AMUSANT_IR*`, `CONFIG_AMUSANT_TOOLS`, `CONFIG_AMUSANT_COMPANION_*` |
| `BetaRail` | Beta plus the EXT_5V rail switch, built-in transmit presets, raw IR dump, external Grove IR RX (G10) / TX (G9), `sendcap` (derived when `EXT_TX && EXT_RX`), and learned long frames (store schema 2) | `CONFIG_AMUSANT_IR_RAIL_ALLOWED`, `CONFIG_AMUSANT_IR_PRESETS`, `CONFIG_AMUSANT_IR_RAW_DUMP`, `CONFIG_AMUSANT_IR_EXT_RX`, `CONFIG_AMUSANT_IR_EXT_TX`, `CONFIG_AMUSANT_IR_LEARN_LONG` |

The other variants (`Upstream`, `FeatureOff`, `IrOn`, `IrTools`, `IrMuse`) are build stages that document each step. Muse remote access to IR is off at every boot and needs a local opt-in plus a per-record permission.

**What works (G1, hardware).** Details and labels are in [`docs/v2/gate-g1.md`](docs/v2/gate-g1.md).

- **IR transmit presets: PASS** (image `BetaRail-tx2`). Built-in presets sent from the device menu actuated a TV (NEC) and an air conditioner (Hitachi AC344 long frame). The air-conditioner waveform was not measured at G1 (device-side encoder envelope later closed by task 21 `4.13(b)`, PR #12 `e308569`).
- **Muse send: PASS** (image `BetaRail-tx2`). Three authorized Muse `ir.send` calls actuated the target. A send reports that a signal was sent, never the appliance state.
- **Companion parity:** PASS in the owner's session on the `Beta` image (display OWNER-REPORTED, PTT path VERIFIED in logs), with partial and not-run items listed in the gate record.

**Test image and evidence grade for the two PASS lines above.** The transmit presets and the Muse send were tested on image `BetaRail-tx2` (commit `7238894`). The grade is two-part: the appliance reaction is OWNER-REPORTED (the owner watched the TV and the air conditioner) and the log counters are VERIFIED (`sent` 10 to 17, `send_failed` 0, EXT_5V rail released, no reset). The label definitions are in [`docs/v2/gate-g1.md`](docs/v2/gate-g1.md) section 0. The merged head of PR #7, `BetaRail-tx3` (commit `279d264`), has offline verification only (host tests and build); there is no hardware run of it. Details: [`docs/v2/ir-tx-presets.md`](docs/v2/ir-tx-presets.md) section 10 and [`docs/v2/gate-g1.md`](docs/v2/gate-g1.md).
- **IR receive and learn (G1 built-in RX): DEGRADED, superseded on `BetaRail`.** On the tested unit the built-in receiver path delivers only short end-of-mark pulses, so standard NEC learn on the built-in receiver fails (interval-decode fallback, task 20, remains pending on a separate branch). Daily NEC and A/C AC344 learning now run through the **external Grove IR receiver** (tasks 23 and 24, merged in PR #13 and PR #15 below).
- **v2 goal (owner, 2026-12-23): Muse's home-appliance IR bridge.** The StickS3 stays in one place and lets Muse control the owner's appliances over IR. The local UI is the setup, consent and fallback console. The v2 scope is frozen here; later ideas go into a v3.
- **Cancelled (owner, 2026-12-23):** the BMI270 motion service and its Muse commands and gate (tasks 8, 11 and 12; the task 22 investigation found no supported device-to-Muse event path in the pinned SDK (`6649734`) and the v2 configuration (the Muse server side is UNVERIFIED), [`docs/v2/muse-device-events.md`](docs/v2/muse-device-events.md)), Motion Lab and timer (task 9), profiles and rules (task 13), scenes (task 14), gate G3 (task 15) and the temporary WASM app (task 18).
- **OUT OF v2 SCOPE (owner, confirmed 2026-12-23; v2 scope frozen; candidate for v3):** BLE HID (task 16), a Grove sensor (task 17) and gate G4 (task 19). The owner confirmed this on 2026-12-23.

**Status after PR #12, #13, #14 and #15 (2026-12-27; frozen v2 scope complete).**
- **External IR receiver (task 23, PR #13 `8eeb495`, [`docs/v2/ir-ext-rx.md`](docs/v2/ir-ext-rx.md)):** core bench **PASS** (1-press NEC learn at 30 / 50 / 100 cm, cancel, idle 10 s, AC344 dump). Multimeter voltage/current readings and optional checklist items remain **NOT RUN**.
- **External IR emitters (task 21, PR #12 `e308569`, [`docs/v2/ir-ext-tx.md`](docs/v2/ir-ext-tx.md)):** `4.13(b)` waveform equivalence **PASS** (24/24 on `BetaRail-extio4`); `4.13(a)` actuation follow-ups and `4.13(d)` multimeter min-hold (merged with owner waiver 2026-12-27) remain tracked.
- **Learned A/C long frames (task 24, PR #15 `460dd11`, [`docs/v2/ir-learn-long.md`](docs/v2/ir-learn-long.md)):** **DONE** — store schema 1→2 (`868 B`), formal 26°C `requirements.md` 4.19 **C1–C4 PASS** (`diffs=[]` on all 4 frames; owner-approved RF09T1 live clock exception for `(39,40)/(41,42)`), C5 recorded, cold-boot NVS readback and slot reclamation verified, Menu `ir12` ON + Muse `ir.send` `ir13` OFF real A/C actuation **PASS** (2/2, plus earlier 25°C pre-test 3/3). **Rollback note:** deleting learned records does not shrink the schema-2 blob or downgrade `buf[4]`; restore a pre-upgrade flash backup (or wipe and re-learn) when rolling back to schema-1 firmware.
- **Task 20 (built-in RX interval decoding):** superseded for daily use by the external receiver (task 23), still pending on a separate branch as fallback. Task 22 (device-initiated events) is done; tasks 8, 9, 11-15 and 18 are cancelled and 16, 17 and 19 are out of v2 scope. See [`.kiro/specs/jellii-unleashed/tasks.md`](.kiro/specs/jellii-unleashed/tasks.md).
**Safety rules** (the full list is in [`AGENTS.md`](AGENTS.md)).

- The EXT_5V rail is off by default, released on every path, and allowed only in `BetaRail` (ADR-6: PMIC read-modify-write under the board lock).
- Every feature gate defaults off. v1 behavior is unchanged.
- IR accepts no raw timings or bytes from a remote party and never sweeps addresses. Besides NEC and built-in fixed long frames, long frames learned on the device from the owner's own remote through the device's own receiver may be stored and sent (owner-approved 2026-12-23, task 24; merged in PR #15 `460dd11`), from the device menu or an authorized Muse `ir.send` of a stored record. Nothing remote-supplied is ever replayed.
- Flashing, erasing and partition changes need the owner's explicit approval of that operation, after a fresh verified backup. The build scripts never flash.
- No secrets, Wi-Fi names, device identifiers or serial logs in the repository. A secret scan runs before each commit.

**Build** (ESP-IDF v6.0.3, see [`docs/v2/toolchain.md`](docs/v2/toolchain.md); the build does not flash):

```powershell
.\scripts\v2\Invoke-AmusantBuildAwake.ps1 -Variant BetaRail
```

The Traditional Chinese font for `Beta` and `BetaRail` is generated by `scripts\v2\Prepare-NotoTcFont.ps1`, which installs pinned tools into the ignored cache and needs the owner's approval before each run. Tests: `python -m unittest discover -s tests/v2 -p "test_*.py"`.

**Session toolkit** (`scripts\v2\session\`, owner-run, see [`docs/v2/session-toolkit.md`](docs/v2/session-toolkit.md)): `Backup-Flash.ps1 -OutDir <BACKUP_DIR>` (two reads of the whole flash, hash compared), `Flash-Image.ps1` (only the four named images, pinned hashes, typed `FLASH`), `Capture.ps1 -Tag <name>` (listen-only serial capture) and `summarize.py` (redacted summary). Restore: [`docs/v2/restore-test.md`](docs/v2/restore-test.md). Backups hold credentials; keep `<BACKUP_DIR>` outside the repository.

**Docs** (all under [`docs/v2/`](docs/v2/)):

| Topic | Document |
| --- | --- |
| G1 record and verdict | [`gate-g1.md`](docs/v2/gate-g1.md), [`gate-g1-review.md`](docs/v2/gate-g1-review.md) |
| IR service, leases, receive limit | [`ir-service.md`](docs/v2/ir-service.md) |
| Store and Tools menu | [`ir-store-ui.md`](docs/v2/ir-store-ui.md) |
| Muse `ir.list` / `ir.send` | [`ir-muse.md`](docs/v2/ir-muse.md) |
| Transmit presets and long frames | [`ir-tx-presets.md`](docs/v2/ir-tx-presets.md) |
| External IR receiver (task 23) | [`ir-ext-rx.md`](docs/v2/ir-ext-rx.md) |
| External IR emitters (task 21) | [`ir-ext-tx.md`](docs/v2/ir-ext-tx.md) |
| Learned long IR frames (task 24) | [`ir-learn-long.md`](docs/v2/ir-learn-long.md) |
| Device-to-Muse events investigation (task 22) | [`muse-device-events.md`](docs/v2/muse-device-events.md) |
| Raw dump (wired console) | [`ir-raw-dump.md`](docs/v2/ir-raw-dump.md) |
| Companion patches port | [`companion-beta.md`](docs/v2/companion-beta.md) |
| Build, pins, toolchain | [`build-baseline.md`](docs/v2/build-baseline.md), [`build-g1-ir.md`](docs/v2/build-g1-ir.md), [`toolchain.md`](docs/v2/toolchain.md) |
| Session tools and restore | [`session-toolkit.md`](docs/v2/session-toolkit.md), [`restore-test.md`](docs/v2/restore-test.md) |
| G0 foundation (historical) | [`foundation-audit.md`](docs/v2/foundation-audit.md), [`gate-g0.md`](docs/v2/gate-g0.md) |
| Spec | [`.kiro/specs/jellii-unleashed/`](.kiro/specs/jellii-unleashed/) |

## References

- [Official StickS3 board and flash notes](https://github.com/facebookincubator/muse-gadget-sdk/blob/main/esp32/devices/README.md)
- [Official ESP32 SDK README](https://github.com/facebookincubator/muse-gadget-sdk/blob/main/esp32/README.md)
- [Native voice configuration](https://github.com/facebookincubator/muse-gadget-sdk/blob/main/esp32/components/muse/Kconfig)
- [Official SDK patch details](docs/upstream-differences.md)
- [Third-party provenance and attributions](NOTICE)
- [Project license (Apache-2.0)](LICENSE)

**PoC status (2026-11-13):** Noto TC captions, optional ElevenLabs spoken
replies and the original hedgehog are integrated. The combined firmware
passed the Owner's core physical acceptance. Native realtime voice remains **BLOCKED**;
full-flash rollback has not been physically validated.

