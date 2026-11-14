# Differences from the official Muse Gadget SDK

Muse-Amusant is an **independent StickS3 adaptation** of the
[official Muse Gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk).
It is neither an upstream release nor a fork carrying a full copy of the
upstream source tree. The build checks out the pinned upstream revision
`55cbf4822976592002ee05579fca5eb1f79c676b` and applies explicit patches
for an ESP32-S3 device. This document describes **what was changed and why**;
see the root README for hardware acceptance and remaining limitations.

## 1. StickS3 internal-RAM pressure and BLE lifecycle

**Patch:** `patches/sticks3-lazy-ble.patch`

The initial paired StickS3 could complete Wi-Fi/TLS/WebSocket setup yet fail
to complete Muse Link/voice registration. Startup left too little contiguous
internal RAM for an 8 KiB `muse_vm` task stack, while DMA-capable memory was
below a 16 KiB reservation threshold. The pinned SDK had eagerly initialized
NimBLE even when the device was already paired and did not need to advertise.

The patch **defers eager BLE startup only on already-paired StickS3**.
Unpaired first-time provisioning remains available; the device can still
enable the BLE companion later. It also handles removal of persisted NimBLE
bond records while the BLE stack is stopped and adds diagnostics for failed
internal task-stack allocation. The task stack is not moved to PSRAM.

On the device used for validation, the **largest free internal block** rose
from about **7 KiB to 38 KiB**, and **total free DMA-capable memory** rose
from about **12 KiB to 47 KiB**. Muse Link registration and PTT Voice Note
exchange then succeeded. These are observed results for a specific firmware
and device, not a general heap-defragmentation fix or guaranteed memory
increase on every ESP32-S3.

## 2. Traditional Chinese captions

**Patch:** `patches/sticks3-noto-tc.patch`

The baseline upstream CJK fallback (GNU Unifont) rendered Traditional Chinese
but its small-screen appearance was not preferred. This adaptation adds an
**opt-in Noto Sans CJK TC Regular** 16 px, 2 bpp font with the full Big5-mapped
13,061 Han characters plus 360 supported punctuation, fullwidth and Bopomofo
glyphs. Unsupported codepoints show a visible LVGL placeholder. This is not
a universal Unicode font and does not cover all CJK extensions, kana or
Hangul.

The subset and LVGL font source are generated reproducibly using pinned
font files/tools; the upstream font file and generated C source are not
committed. The original Unifont option stays available. The Noto build
was accepted on the real 135 × 240 StickS3 panel for readable Traditional
Chinese, English, punctuation and caption pagination.

Font licensing is independent of the project license: the Noto-derived font
remains under **SIL Open Font License 1.1**; see
`licenses/NotoSansCJKtc-OFL.txt`.

## 3. Optional spoken Voice Note replies

**Patch:** `patches/sticks3-elevenlabs.patch`

The pinned upstream Voice Note reply path can pace text with silence even
without synthesized audio. Muse-Amusant integrates **ElevenLabs `eleven_v4`**
TTS into the existing reply/MP3/PCM path, rather than adding a replacement
Agent or a dedicated speech relay.

The integration is optional. The user configures the voice ID and API key
at runtime; credentials are held in volatile memory instead of being
committed to source or embedded in the firmware image. The fetch uses
certificate validation, bounded buffers and a text-caption fallback path
for missing configuration or provider/audio failures. Provider text
transmission can incur costs and has privacy implications.

Owner tests confirmed **audible Traditional Chinese and English** playback
and Speaker Off. Captions lead speech slightly. A current-model HTTP error,
mid-flight mute cancellation, and queued-message replay were not each
validated end-to-end on the device.

## 4. Original StickS3 hedgehog avatar

**Patch:** `patches/sticks3-hedgehog-animation.patch`

Adds custom original pixel-art sprites and a StickS3-only renderer path
while keeping the official Muse interaction state and display pipeline.
The avatar includes idle blink, post-interaction Happy, Listening,
ordinary Thinking, distinct Working, Speaking and Error expressions, with
an Off state. Other SDK boards keep the existing renderer.

The underlying Muse small-screen UI **deliberately gives full-screen
reply text priority over the avatar** while thinking/speaking. This
behavior was retained for readability and to avoid excessive caption
pagination. Idle/Happy/Listening were observed on hardware. Hidden
Thinking/Working/Speaking frames and Error should not be presented as
direct physical-visual test passes.

The artwork implementation is reviewed as part of the public source
provenance check; do not assume other upstream artwork is relicensed.

## 5. Audio and error-state lifecycle

**Patch:** `patches/sticks3-integration-lifecycle.patch`

For StickS3, the Speaking pose is tied to **decoded audible speech**
instead of silently paced caption frames; it follows the speaker setting
and actual playback position. The patch also briefly preserves the error
pose before the UI returns to idle while allowing new user input.
Focused host tests cover decoded versus silent reply ranges and error
state timing. Full hardware validation of all expressions and simulated
error pathways remains outstanding.

## 6. Integration, reproduction and rollback boundaries

The checked-in source is **a small patch set plus scripts and tests**:
- `scripts/Build-StickS3.ps1` selects Unifont or Noto TC explicitly and
  applies the reviewed SDK patches to a pinned checkout.
- `.github/workflows/build-sticks3.yml` performs a token-free combined
  StickS3 build with host regressions and an ESP-IDF v6.0.3 container.
- Additional focused tests cover Noto caption layout, ElevenLabs
  integration, avatar state selection and BLE lifecycle contracts.
- `scripts/Backup-Current-Flash.ps1` supports read-only double
  backup and SHA-256 matching before a manual firmware update.

A clean build or matching backup hashes do **not** imply a proven full
flash restore. The accepted combined build supports Muse Voice Note/PTT
and optional reply speech, but does **not** resolve the upstream native
`/voice/realtime` server HTTP 404 or independently improve Muse's
speech-to-text model.

## Attribution and scope

The official Muse Gadget SDK is maintained by its upstream authors
and is distributed under **Apache-2.0**. Third-party components and
font-derived assets retain their own copyright/license requirements.
Project-authored adaptations, scripts, tests, documentation and original
artwork are published under Apache-2.0 (see [LICENSE](../LICENSE) and
[NOTICE](../NOTICE)); the SDK and Noto-derived font retain their respective
upstream copyright notices and independent licenses.

This integration is independent and is **not affiliated with or
endorsed by the SDK maintainers**.
