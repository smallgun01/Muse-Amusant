"""Display only sanitized ElevenLabs TTS status events from the device serial port."""

import re
import sys

import serial


SAFE_EVENT = re.compile(
    r"^@tts (?:"
    r"skipped=(?:speaker_off|reply_incomplete|not_configured|start_failed)"
    r"|fetch=(?:ok|buffer_limit|invalid_buffer|provider_or_audio_error|network_or_timeout|cancelled) http=\d{1,3} bytes=\d+"
    r"|playback=(?:invalid_mp3|decode_ok)"
    r")$"
)


def main():
    if not sys.stdin.isatty() or not sys.stdout.isatty():
        raise SystemExit("Run interactively in a private terminal.")

    port = input("Serial port: ").strip()
    if not re.fullmatch(r"COM[1-9][0-9]*", port, re.IGNORECASE):
        raise SystemExit("Invalid serial port.")

    connection = serial.Serial(port=None, baudrate=115200, timeout=0.5)
    connection.port = port
    connection.dtr = False
    connection.rts = False
    try:
        connection.open()
        connection.reset_input_buffer()
        print("Showing sanitized TTS status only. Press Ctrl+C to stop.")
        while True:
            line = connection.readline().decode("ascii", errors="ignore").strip()
            if SAFE_EVENT.fullmatch(line):
                print(line)
    except KeyboardInterrupt:
        pass
    except serial.SerialException:
        raise SystemExit("Could not open serial port. Close other serial tools and retry.")
    finally:
        if connection.is_open:
            connection.close()


if __name__ == "__main__":
    main()
