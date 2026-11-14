# Optional ElevenLabs speech on StickS3

## Status (2026-11-13)

Optional ElevenLabs speech uses standard `eleven_v4` in the merged
StickS3 firmware. The Owner confirmed audible Traditional Chinese and English
replies on the combined device and Speaker Off. Captions are slightly ahead
of speech, an accepted UX observation. The integrated main CI passed
the [integrated firmware workflow](.github/workflows/build-sticks3.yml).

A standalone v4 provider-only probe, HTTP-error fallback and in-flight
cancellation have not all been verified on hardware. Previous Multilingual
v2 results are historical. Speech quality depends on the selected voice
and the Muse STT transcript.

## Configure

The feature is off until configured. Use a private, unrecorded PowerShell
session with StickS3 connected over USB:

```powershell
py scripts/Configure-ElevenLabs.py
```

The helper asks for the serial port and ElevenLabs voice ID, then prompts for
the API key with hidden input. It sends the configuration directly to the
device and shows only whether configuration succeeded. Never put keys in
arguments, source, issues, screenshots, shell history or chat. The serial tool
and device memory remain sensitive. Credentials are volatile RAM only; they
must be entered again after reboot. Send `>tts.clear` in a private serial
session to clear the current setting.

## Mute behavior

On the StickS3 two-button menu, tap the side button to open the menu. Tap the
side button once more to move from Volume to Speaker, then press the large
front button beneath the screen to toggle Speaker. Confirm the menu shows
`Speaker Off`; repeat the same steps to turn it back on.

When Speaker is already Off as a reply reaches the TTS decision point, the
firmware skips the ElevenLabs request and continues with text and captions.
If Speaker is turned off after a request has started, the firmware asks its
local worker to cancel; a request already received by ElevenLabs cannot be
recalled.

## Audio and storage

The code uses the standard Eleven v4 model (`eleven_v4`) through the
existing Create Speech request and asks for 22.05 kHz, 32 kbit/s mono MP3.
Chinese and English speech worked in the accepted device test with the
configured voice; other account/voice combinations may still differ. Pronunciation depends on
both the selected voice and Muse STT's transcript. The firmware buffers the
complete MP3 before playback; it does not use Eleven v4 Turbo's real-time
generation path.

Only complete replies of at most 1023 UTF-8 bytes are sent. The device fetches
the whole MP3 into a 96 KiB PSRAM buffer before playback. The SDK playback
buffer also lives in PSRAM. MP3 audio is never written to flash or NVS; the
reusable playback buffer may retain audio bytes until it is overwritten or the
device reboots. At 32 kbit/s, 96 KiB holds roughly 24 seconds of MP3. Larger
responses, missing configuration, provider errors, timeouts and invalid audio
fall back to text captions. TLS certificate checks are enabled and redirects
are disabled. Each HTTP operation has a 10-second timeout, with a
best-effort 25-second fetch deadline; actual wall-clock duration may exceed it.
Blocking HTTP calls can also delay cancellation or a subsequent TTS request.

## Diagnostics and remaining checks

To check v4 provider access separately, run `py scripts/Check-ElevenLabs.py`
in a private terminal. The script prompts for the voice ID and hidden API key,
sends one fixed synthetic phrase using `eleven_v4`, and prints only an HTTP
status and an allowlisted error category. A successful request may use credits.
It keeps returned audio in memory only and does not save or play it; this check
does not exercise the device decoder or speaker.

After changing firmware or rebooting, re-enter the TTS credentials because
they are held in RAM only. Chinese and English on-device v4 playback has
already passed in the accepted combined firmware. The optional provider-only
probe is useful for troubleshooting access or voice compatibility; it does not
replace device playback checks.

During Wi-Fi loss, pending messages are retained; after connectivity returns,
each press of the A button resends one queued message. Verify the corresponding
reply, caption and audio for each replay. Each replay may trigger a separate
TTS request and use credits. Speaker Off was confirmed to silence output. Independent verification that
it suppresses a provider request, and cancellation of an in-flight request,
remain pending.

Before flashing, verify a full-flash backup and recovery path. Do not erase NVS
or alter pairing when setting up TTS.