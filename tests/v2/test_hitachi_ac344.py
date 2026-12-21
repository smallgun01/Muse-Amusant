"""Tests for scripts/v2/ir/hitachi_ac344.py (offline Hitachi AC344 frame generator).
Run: python -m unittest discover -s tests/v2 -p "test_hitachi_ac344.py" -v
"""
from __future__ import annotations
import importlib.util
import random
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("hitachi_ac344", ROOT / "scripts" / "v2" / "ir" / "hitachi_ac344.py")
h = importlib.util.module_from_spec(spec)
spec.loader.exec_module(h)

# Recovered bytes 0..16 from the owner's remote (temp 25 C there; frames use 26 C).
CAPTURE_PREFIX = bytes.fromhex("011000" "40BFFF00CC33926D13EC649B00FF")
TEMP_BYTES = (13, 14)


class Ac344Tests(unittest.TestCase):
    def setUp(self):
        self.on = h.build(True)
        self.off = h.build(False)

    def test_length_and_pair_rule(self):
        for f in (self.on, self.off):
            self.assertEqual(len(f), 43)
            for i in range(3, 43, 2):
                self.assertEqual(f[i] ^ f[i + 1], 0xFF, i)

    def test_pair_rule_random_states(self):
        rnd = random.Random(1)
        for _ in range(50):
            s = bytearray(rnd.randrange(256) for _ in range(43))
            self.assertEqual(len(h.to_bytes(s)), 43)
            f = h.to_bytes(s)
            self.assertTrue(all(f[i] ^ f[i + 1] == 0xFF for i in range(3, 43, 2)))

    def test_prefix_matches_capture_except_temp(self):
        for f in (self.on, self.off):
            for i in range(17):
                if i in TEMP_BYTES:
                    continue
                self.assertEqual(f[i], CAPTURE_PREFIX[i], i)
        self.assertEqual(CAPTURE_PREFIX[13] >> 2, 25)
        self.assertEqual(self.on[13] >> 2, 26)

    def test_on_off_differ_only_in_power_and_inverse(self):
        diff = [i for i in range(43) if self.on[i] != self.off[i]]
        self.assertEqual(diff, [27, 28])
        self.assertTrue(h.get_power(self.on))
        self.assertFalse(h.get_power(self.off))

    def test_fields_decode(self):
        for f in (self.on, self.off):
            self.assertEqual(h.get_temp(f), 26)
            self.assertEqual(h.get_mode(f), h.MODE_COOL)
            self.assertEqual(h.get_fan(f), h.FAN_AUTO)
            self.assertEqual(f[11], h.BTN_POWER)

    def test_timeline_counts_and_totals(self):
        tl = h.timeline(self.on)
        self.assertEqual(len(tl), 1 + 344 + 1)
        self.assertEqual(tl[0], (3300, 1700))
        self.assertEqual(tl[-1], (400, 100000))
        ones = sum(bin(b).count("1") for b in self.on)
        total = 3300 + 1700 + 345 * 400 + ones * 1250 + (344 - ones) * 500 + 100000
        self.assertEqual(sum(m + s for m, s in tl), total)
        self.assertTrue(400000 < total - 100000 < 500000)
        self.assertEqual(len(h.timeline(self.on, repeat=1)), 2 * len(tl))

    def test_bits_lsb_first(self):
        tl = h.timeline(bytes([0x01] + [0] * 42))
        bits = [1 if s == h.ONE_SPACE else 0 for _, s in tl[1:9]]
        self.assertEqual(bits, [1, 0, 0, 0, 0, 0, 0, 0])
        for f in (self.on,):
            tl = h.timeline(f)
            for n, byte in enumerate(f):
                for b in range(8):
                    want = h.ONE_SPACE if (byte >> b) & 1 else h.ZERO_SPACE
                    self.assertEqual(tl[1 + n * 8 + b][1], want)


if __name__ == "__main__":
    unittest.main()
