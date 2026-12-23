# Audio investigation: no audible Muse reply on the StickS3
> **Historical record** (state when this part of the PR stack was written, 2026-12-15 to 2026-12-19). Statements below that hardware was not run, that transmit or receive was untested, or that a document arrives in a later PR describe that state. Current status: [`gate-g1.md`](gate-g1.md); transmit presets and their hardware results: [`ir-tx-presets.md`](ir-tx-presets.md).
> **Status of this document in the PR stack (plan PR 4 = GitHub #6).** Investigation record (2026-12-16, updated 2026-12-19). Observations are from the owner-run Session A and B logs of the combined tree (kept in the gate record [`gate-g1.md`](gate-g1.md), merged in PR 5); VERIFIED means seen in those logs or in source, OWNER-REPORTED means what the owner said about what was audible. **Conclusion: Muse reply audio is silent pacing by upstream design (VERIFIED by code and logs). The owner reports that the speaker hardware works (OWNER-REPORTED), so the silence is not a hardware fault.** Nothing in this PR changes it: audible replies need the optional ElevenLabs path (0009) and the owner's own key.

Date 2026-12-16. Offline and read-only: pinned SDK `66497341` (`.cache/v2/sdk`, v1 pin in `.cache/v2-audit`), raw logs in
`.cache/v2/evidence/`. No device access. Paths below are relative to `.cache/v2/sdk/esp32/components/muse/` unless noted.
Labels: VERIFIED (code or log line read), INFERRED, UNRESOLVED.

## 1. Answer

The reply "audio" that the firmware logs is **digital silence** generated on the device to pace the captions. The Muse
server sends only text for a gadget reply. Nothing audible is expected unless a TTS provider is configured (the optional
ElevenLabs port, patch 0009) or something else supplies speech. This is upstream design, not a regression of v2.

## 2. Evidence

1. **Server sends text only (VERIFIED).** The reply arrives as `delta.message_start / text_append / message_done` events
   on `/chat/subscribe` (`muse_chat_session.cpp:26-28`). The file header says: "Each finished message is shown at reading
   pace (see start_tts to speak it with a TTS API of your own; Muse doesn't speak gadget replies)" (`:29-30`; same text
   in the v1 pin at line 30). No audio frames, codec or sample rate exist for chat replies. The only PCM is the mic upload
   (24 kHz PCM16) and the reply PCM below.
2. **The device fabricates the reply PCM (VERIFIED).** `start_tts()` (`muse_chat_session.cpp:2612`) with no TTS: sets
   `silent = true`, `pcm_frames = chars * 16000 / TEXT_CHARS_PER_S` (16 chars/s, `:149`, `:2684-2692`). `pace_silently()`
   (`:2737-2767`) pushes a zero-filled `int16_t zeros[256]` into the reply stream buffer. Its own comment (`:2669-2671`):
   "Replies are text, shown at reading pace: silence in place of speech paces the captions and ends the turn."
3. **Log arithmetic matches (VERIFIED).** a-boot: 72 chars / 16 = 4.5 s + hold = 6.50 s ("muse reply: 6.50s of audio",
   `session/a-boot-*.raw.log:305`). b-final: 384 chars (`b-final-*.raw.log:5`) gives 24 s + hold = 26.00 s (`:43`). Each
   reply logs `@tts skipped=not_configured` (a-boot:287) then `showing message ... (N chars)`, which is the silent branch
   (`:2696`). A real TTS branch would log no "showing message" line and `@tts fetch=...` lines instead.
4. **Playback and "speaking" are the same silent stream (VERIFIED).** `muse_voice.c:1217-1237` reads that PCM and calls
   `muse_audio_write()`, then `muse_audio_write_chained()` (`muse_audio.c:671-699`) writes it to the ES8311. The "reply audio
   after X s" and "reply progress ... PCM cursor" lines (`muse_voice.c:1225,1274`) count frames, not sound. The speaking
   face (0011) follows `muse_hatch_turn_audio_active()`, which also holds for paced silence; companion-beta.md already
   notes "speaking for paced silence".
5. **Same on G0 Diag and v1 (VERIFIED).** `serial-diag-pair/b2.lines.txt:464,497,518,537,558` show "showing message" and
   "reply audio after" with no companion patch (pure upstream), 5 voice turns, no `tts` lines (the `@tts` print is
   inside the 0009 hunk). `serial-v1*` have no reply turns, but the v1 pin has the identical code. So v1 was equally
   silent without ElevenLabs, as the owner says.
6. **Realtime voice is not a fix here (VERIFIED/INFERRED).** `CONFIG_MUSE_REALTIME_VOICE` is a separate call path
   (`muse_voice_call.cpp`, own streams and admission, `:1286-1316`). It is on in v1's poc overlay
   (`config/sdkconfig.muse-amusant-poc:4`), off in v2 Beta (`build-amusant-v2/sdkconfig:4386`). It does not change
   the PTT reply path above. Whether it gives audible provider speech on a keyless account: UNRESOLVED (the boot line shows
   `muse no token`; admission upstream #310 is documented as not assumed fixed).

## 3. Hardware path (secondary cause, not excluded)

- VERIFIED config: ES8311 + AW8737 amp, amp enable = M5PM1 GPIO3 via the codec's `pa_pin` (`boards/board_m5stack_sticks3.c:80,84,
  545`), `vol 70` -> `esp_codec_dev_set_out_vol(70)` (`muse_audio.c:125-128`), `audio ready: 16000 Hz, 2 ch, vol 70`
  (`a-boot:203`), speaker on (no "(speaker off)" in `muse_settings:` line, `a-boot:140`). Self-test playback 16162 Hz is
  a clock-rate measure only.
- ADR-6 seam 0002 (`board_m5stack_sticks3.c:154-236`): the amp is only dropped by an IR receive exclusion and restored on exit or
  by the next speaker write. In session B logs `amp_excluded:false, amp_preempts:0` after the voice turns
  (`b-final-after-*.raw.log:3`), and Diag (no seam) was silent too. So 0002 is not the cause (VERIFIED for the logged
  state; E6 on-hardware amp test is still NOT RUN).
- Mute gates in `muse_audio_write_chained` (`muse_audio.c:688`): speaker-off, face-down quiet, mirror. Not set in the logs.
- **Speaker hardware (OWNER-REPORTED, 2026-12-19): the speaker works on the owner's unit.** No captured log proves it (no boot or volume chirp was recorded), so this stays an owner statement, not a measurement. It closes the open hardware question of the first write-up: the silence is explained by the text-only reply design alone.

## 4. Ranked root causes

1. (VERIFIED, ~certain) Text-only replies: paced silence, no TTS configured. Server-side design plus no firmware TTS.
2. (OWNER-REPORTED not a cause) Speaker hardware/amp/volume path: the owner reports the speaker works, so this is no longer an open cause. The chirp check below stays as a way to re-test it.
3. (INFERRED, low) Beta's 0009 ElevenLabs path untested on hardware: provider call is carried from v1, not re-checked.

## 5. Next steps (written 2026-12-16; step (a) is optional now that the owner reports the speaker works)

**(a) Owner check in Session B part 2, no flash, no new tools.**
1. On the device: Menu > Volume, press Select to step the volume. `muse_menu.c:606-608` plays a chirp at each step through
   the same codec and amp (also Settings volume, `muse_settings_ui.c:1882`). Audible chirp = hardware path fine, cause 1 stands.
   No chirp at 70/100 = cause 2 (then check Speaker = On, not face-down). Keep `Capture.ps1` running (listen-only) to log it.
2. Optional wired: send the single byte `m` on the console (`muse_input.c:3217`): plays a built-in MP3 decode self-test
   through the speaker. It writes one byte to the serial port, so it is not capture-only; owner decision.
3. To hear a reply: `>tts.set=KEY,VOICE` over the wired serial (Beta only; RAM, lost on reboot) with the owner's own
   ElevenLabs key. Expect `@tts fetch=...` lines and no `showing message` line.

**(b) Fix.** None needed in firmware for cause 1: the intended speech path (0009) is already in Beta and needs only the key.
Docs: companion-beta.md and this file say that "reply audio played" means paced silence without TTS (the gate record lists the open investigation in [`gate-g1.md`](gate-g1.md) section 6), and
fix the evidence wording in session notes. A firmware change (e.g. a different TTS or free speech source) would be a new
feature: new patch on `start_tts()`, Beta rebuild + owner-run reflash, `tests/v2/test_companion*.py`, `run_host_c_tests.py`,
post-build checks, and a gate re-run. If cause 2 is found: investigate PMIC GPIO3 / ES8311 registers first (read-only
`>amusant.diag`, `status`), a patch only after that.

## 6. Not done

Upstream issues/docs for StickS3 speaker silence: one web search returned nothing relevant, so UNRESOLVED. M5Stack StickS3 audio
docs not consulted. No device access was used.
