# Noto Sans CJK TC build and acceptance checklist

The opt-in StickS3 build uses Noto Sans CJK TC Regular at 16 px and 2 bpp.
The generated LVGL font contains 13,061 Big5-mapped Han glyphs and 360
supported punctuation, fullwidth and Bopomofo glyphs. Kana, Hangul, CJK
extensions and other unsupported code points use LVGL's visible placeholder.
The standard build keeps the existing Unifont fallback.

The subset is reproducible from the pinned upstream font revision and SHA-256
in `licenses/NotoSansCJKtc-OFL.txt`, using `fonttools==4.59.2` and
`lv_font_conv@1.5.3`. The original OTF and generated C file stay in the local
ignored build cache; CI downloads and verifies the OTF before conversion.
The Noto CJK font is distributed under SIL Open Font License 1.1. See the
included notice for its complete terms and copyright attribution.

## Offline build and evidence

Run both variants from an ESP-IDF v6.0.3 PowerShell:

```powershell
.\scripts\Build-StickS3.ps1 -CjkFont Unifont
.\scripts\Build-StickS3.ps1 -CjkFont NotoTc
```

The script reports linked application bytes, `ota_0` headroom, and writable
allocated ELF bytes (`.data`, `.bss`, and other writable allocated sections).
Those ELF sections are static memory evidence; they do not measure runtime
heap or PSRAM use. The build and tests do not flash or provision hardware.

## Host-test boundary

The host regression checks LVGL glyph lookup and the Muse caption pager. It
stubs `muse_state_page` to 16 columns and 2 lines and calls
`muse_chat_set_caption_px(64, ...)`. It does not render the LVGL screen or
validate the StickS3 panel's actual line breaks and clipping. StickS3's 135 × 240 compact layout uses a one-line CJK caption band when the
avatar is visible, and full-screen text during Thinking/Speaking replies.
Owner acceptance on 2026-11-13 passed Traditional Chinese, punctuation,
wrapping and automatic pagination on the combined firmware. Unsupported-glyph
placeholder rendering was not separately confirmed on hardware.

## Checklist for future firmware updates

The combined firmware was flashed and physically accepted by the Owner on
2026-11-13. This checklist applies to future manual updates; it does not
authorize an additional flash or imply full-flash rollback was tested.

1. Confirm the board and exact partition table match the build manifest.
2. Confirm two complete flash backups have matching SHA-256 values and that
   the flash security state permits a verified restore.
3. Confirm the device can enter its documented download mode and retain a
   tested restore command and backup path before writing anything.
4. For an approved update, write only the application image to the verified
   application slot and offset. Read back that exact range and compare its
   SHA-256. Preserve NVS, OTA data, bootloader and partition table; this
   document does not choose a slot or offset for a device.
5. Verify boot, Muse Link reconnect, and a Voice Note reply.
6. On the actual 135×240 screen, inspect `繁體中文，字幕正常。龘` for glyph shape
   and punctuation. Then test a longer Traditional Chinese + ASCII reply that
   exceeds one caption line. Verify pagination/ellipsis behavior across page
   transitions and confirm there is no unexpected clipping. Check an
   out-of-subset sample such as `あ` and `한` renders the documented placeholder.
7. If boot, Link, Voice Note, or text layout fails, stop and report the result.
   Do not retry or restore until the recovery plan is reviewed and explicitly
   approved; do not improvise offsets or continue testing.

Example recovery command shape, only after a verified device-specific restore
plan is approved (never run as part of the build):

```powershell
py -m esptool --port "<SERIAL_PORT>" write-flash 0x0 "<verified-full-flash.bin>"
```

The command follows the [ESP32-S3 esptool `write-flash` syntax](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/esptool/basic-commands.html).

This restore shape is valid only when the dump is a complete, directly
restorable image for that flash and its security state. Encrypted or protected
flash may require the device's documented recovery method instead. The project build workflow never writes firmware or provisions a device;
Owner-run physical acceptance of the combined firmware occurred separately.

