"""Offline Hitachi AC344 (43-byte / 344-bit) frame generator. Pure Python, no dependencies.

Layout facts and constants come from the public IRremoteESP8266 sources (LGPL-2.1), used as a
reference only; no code is copied:
  src/ir_Hitachi.h   union Hitachi424Protocol (field positions), button/mode/fan/temp constants,
                     kHitachiAcFreq
  src/ir_Hitachi.cpp IRHitachiAc424::stateReset / setTemp / setMode / setFan / setPower /
                     setButton / setInvertedStates, IRHitachiAc344::stateReset / setSwingV / setSwingH,
                     IRsend::sendHitachiAc344 -> IRsend::sendHitachiAC (header/bit timings,
                     LSB-first for 43-byte frames, 38 kHz, 50 % duty, kHitachiAcMinGap)
  src/IRsend.h       kDefaultMessageGap (= 100000 us), used as kHitachiAcMinGap

Frame layout (byte index):
  11 button   13 bits 2..7 temp (deg C)   25 low nibble mode, high nibble fan
  27 bit 4 power   35 bits 0..2 swing-H   37 bit 5 swing-V
  Bytes 3..42 are stored as (value, ~value) pairs: (3,4) (5,6) ... (41,42).
"""
from __future__ import annotations

STATE_LEN = 43
CARRIER_HZ = 38000
DUTY_PCT = 50

# Timings in microseconds (ir_Hitachi.cpp: kHitachiAcHdrMark/Space, BitMark, One/ZeroSpace, MinGap).
HDR_MARK = 3300
HDR_SPACE = 1700
BIT_MARK = 400
ONE_SPACE = 1250
ZERO_SPACE = 500
GAP = 100000  # kHitachiAcMinGap = kDefaultMessageGap. No leader mark/space for AC344 (AC424 only).

# Buttons (byte 11), modes / fan (byte 25 nibbles).
BTN_POWER = 0x13
MODE_FAN, MODE_COOL, MODE_DRY, MODE_HEAT = 1, 3, 5, 6
FAN_AUTO = 5
TEMP_MIN, TEMP_MAX = 16, 32
SWING_H_MIDDLE = 3

PAIR_FIRST = 3


def default_state() -> bytearray:
    """Library reset state (IRHitachiAc344::stateReset), 43 bytes, pairs not yet applied."""
    s = bytearray(STATE_LEN)
    s[0] = 0x01
    s[1] = 0x10
    s[3] = 0x40
    s[5] = 0xFF
    s[7] = 0xCC
    s[27] = 0xE1
    s[33] = 0x80
    s[35] = 0x03
    # bytes 37, 39 are 0x00 for AC344 (0x01 / 0x88 only for AC424)
    set_temp(s, 23)
    set_power(s, True)
    set_mode(s, MODE_COOL)
    set_fan(s, FAN_AUTO)
    return s


def set_power(s: bytearray, on: bool) -> None:
    """Power flag is byte 27 bit 4; setPower also sets the button to POWER."""
    s[27] = (s[27] & ~0x10 & 0xFF) | (0x10 if on else 0)
    set_button(s, BTN_POWER)


def set_mode(s: bytearray, mode: int) -> None:
    s[25] = (s[25] & 0xF0) | (mode & 0x0F)
    set_button(s, BTN_POWER)


def set_temp(s: bytearray, celsius: int) -> None:
    """Temp occupies byte 13 bits 2..7."""
    t = max(TEMP_MIN, min(TEMP_MAX, celsius))
    s[13] = (s[13] & 0x03) | (t << 2)


def set_fan(s: bytearray, fan: int) -> None:
    """Fan is the high nibble of byte 25; setFan also writes byte 9 = 0x92 and byte 29 = 0
    for speeds other than min (0x98) and max (0xA9 / 0x30)."""
    s[25] = (s[25] & 0x0F) | ((fan & 0x0F) << 4)
    s[9] = 0x92
    s[29] = 0x00
    if fan == 1:
        s[9] = 0x98
    if fan == 6:
        s[9] = 0xA9
        s[29] = 0x30


def set_button(s: bytearray, button: int) -> None:
    s[11] = button & 0xFF


def apply_inverted_pairs(s: bytearray) -> None:
    """Bytes (3,4), (5,6) ... (41,42): second of each pair is the bitwise inverse of the first
    (IRHitachiAc424::setInvertedStates / invertBytePairs from offset 3)."""
    for i in range(PAIR_FIRST, STATE_LEN - 1, 2):
        s[i + 1] = (~s[i]) & 0xFF


def to_bytes(s: bytearray) -> bytes:
    t = bytearray(s)
    apply_inverted_pairs(t)
    return bytes(t[:STATE_LEN])


def get_temp(frame: bytes) -> int:
    return frame[13] >> 2


def get_mode(frame: bytes) -> int:
    return frame[25] & 0x0F


def get_fan(frame: bytes) -> int:
    return frame[25] >> 4


def get_power(frame: bytes) -> bool:
    return bool(frame[27] & 0x10)


def timeline(frame: bytes, repeat: int = 0) -> list[tuple[int, int]]:
    """(mark_us, space_us) pairs: header, 344 LSB-first bits, stop mark + gap; repeated
    (1 + repeat) times, each with its own header (sendGeneric behaviour)."""
    out: list[tuple[int, int]] = []
    for _ in range(1 + repeat):
        out.append((HDR_MARK, HDR_SPACE))
        for byte in frame:
            for bit in range(8):  # LSB first
                out.append((BIT_MARK, ONE_SPACE if (byte >> bit) & 1 else ZERO_SPACE))
        out.append((BIT_MARK, GAP))
    return out


def build(power: bool, temp: int = 26, mode: int = MODE_COOL, fan: int = FAN_AUTO,
          prefix_override: dict[int, int] | None = None) -> bytes:
    """Frame for the owner's request; button is POWER. Overrides are applied before the pair rule."""
    s = default_state()
    set_mode(s, mode)
    set_temp(s, temp)
    set_fan(s, fan)
    set_power(s, power)
    set_button(s, BTN_POWER)
    for k, v in (prefix_override or {}).items():
        s[k] = v
    return to_bytes(s)


if __name__ == "__main__":
    for name, p in (("ON", True), ("OFF", False)):
        print(name, build(p).hex(" "))
