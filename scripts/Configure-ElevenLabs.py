"""Set ElevenLabs credentials in StickS3 RAM through a private serial terminal."""

import getpass
import re
import sys
import time

import serial


def main():
    if not sys.stdin.isatty() or not sys.stdout.isatty():
        raise SystemExit("Run interactively in a private terminal; do not record it.")

    port = input("Serial port: ").strip()
    if not re.fullmatch(r"COM[1-9][0-9]*", port, re.IGNORECASE):
        raise SystemExit("Invalid serial port.")

    voice = input("ElevenLabs voice ID: ").strip()
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,64}", voice):
        raise SystemExit("Invalid voice ID.")

    key = getpass.getpass("ElevenLabs API key (hidden): ")
    if not re.fullmatch(r"[!-+\--~]{1,160}", key):
        raise SystemExit("Invalid key: expected printable ASCII without commas.")

    command = bytearray((">tts.set=" + key + "," + voice + "\n").encode("ascii"))
    del key
    connection = serial.Serial(port=None, baudrate=115200, timeout=0.2, write_timeout=2)
    connection.port = port
    connection.dtr = False
    connection.rts = False
    try:
        connection.open()
        connection.reset_input_buffer()
        connection.write(command)
        connection.flush()
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            line = connection.readline()
            if line.startswith(b"@tts "):
                if line.strip() == b"@tts configured":
                    print("TTS configured in device RAM until reboot.")
                    return
                raise SystemExit("Device rejected the configuration.")
        raise SystemExit("No response; check firmware and serial port.")
    finally:
        command[:] = b"\0" * len(command)
        connection.close()


if __name__ == "__main__":
    main()

