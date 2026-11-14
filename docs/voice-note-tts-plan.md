# Voice Note spoken replies: implementation and validation

Status (2026-11-13): The accepted StickS3 integration uses standard
`eleven_v4`. Owner physical tests **PASS** for audible Traditional Chinese
and English replies and Speaker Off. Captions preceded speech slightly; the
Owner accepts the timing for now. Final combined main build:
the [integrated firmware workflow](../.github/workflows/build-sticks3.yml).
A separate v4 synthetic provider probe and some failure scenarios have
not been independently checked. Earlier Multilingual v2 results remain
historical, not evidence of every v4 failure path.

## Direction

The pinned ESP32 Gadget SDK exposes a TTS hook and an MP3 decode and caption
path. This integration uses that path for optional external TTS while
preserving text-only fallback. It does not depend on the developing first-party
voice stream.

## Current behavior

- TTS stays disabled until configured at runtime. The API key and voice ID are
  held in volatile RAM and must be entered again after reboot.
- Only complete replies of at most 1023 UTF-8 bytes are sent to ElevenLabs.
  Replies use HTTPS with certificate checks enabled and redirects disabled.
- Each HTTP operation has a 10-second timeout, with a best-effort 25-second
  fetch deadline; actual wall-clock duration may exceed it because HTTP calls
  can block. A blocking call can also delay cancellation or the next TTS job.
  Failures still fall back to text captions.
- The device fetches the complete MP3 into a bounded 96 KiB PSRAM buffer
  before playback. The SDK decoder uses a separate reusable PSRAM buffer.
  Audio is not written to flash or NVS; decoded bytes may remain in the
  playback buffer until it is overwritten or the device reboots.
- At 32 kbit/s, the 96 KiB fetch limit holds roughly 24 seconds of MP3.
  Larger responses use the text-caption path.
- If the speaker is already off when a completed reply reaches the TTS
  decision point, no ElevenLabs request is started; text and captions continue
  silently. If muted after a request has started, the local worker is asked to
  cancel, but a request already received by the provider cannot be recalled.
- Missing configuration, overlong text, provider failures, timeouts, oversized
  responses and invalid audio fall back to text captions.

The model is `eleven_v4`, the standard Eleven v4 model, sent through the
existing Create Speech request. It supports Mandarin and English among 90+
languages. The selected voice and the transcript from Muse STT both affect
pronunciation; the voice and provider access must be rechecked with this model.
This implementation buffers the complete MP3 before playback and does not use
the separate Eleven v4 Turbo real-time path.

Sending reply text to a third-party provider may incur charges, and retention
depends on the provider account and its settings.

## Validation

- Owner's combined-device test with `eleven_v4`: **PASS** for audible
  Traditional Chinese and English replies. The captions appeared slightly
  earlier than speech; the Owner accepts that timing.
- Speaker Off **PASS** for silent playback; whether a network request was
  suppressed was not separately measured.
- PTT, multiple turns and normal Wi-Fi reconnect: **PASS** on the combined
  firmware. Queued-message replay was not individually tested.
- Pinned SDK patch application, synthetic provider/cancellation checks,
  host regression and the integrated firmware build: **PASS** in CI.
- Earlier v2 provider probe returned HTTP 200 and an older HTTP 400 path
  exercised text fallback. Those are not standalone v4 hardware tests.

## Remaining device checks

- A separate `eleven_v4` provider-only synthetic probe remains optional for
  diagnosing access problems; on-device Chinese/English playback already passed.
- Distinguish Speaker Off output from confirmed **provider-request suppression**
  and from cancelling a request that is already in flight.
- Check text-caption fallback for current v4 provider HTTP errors, timeouts,
  oversized output and invalid MP3 if they arise or a safe synthetic test is
  available. Do not mark these as physically passed.
- Wi-Fi reconnect itself passed. Pending-message replay, one-to-one audio/
  caption alignment and duplicate-request billing remain unverified.
- Captions slightly leading playback is accepted and can be considered a
  later UX improvement, independent of the final firmware integration.
