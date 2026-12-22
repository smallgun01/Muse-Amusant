"""Tests for scripts/v2/ir/hitachi_ac344.py (offline Hitachi AC344 frame generator).
Run: python -m unittest discover -s tests/v2 -p "test_hitachi_ac344.py" -v
"""
from __future__ import annotations
import importlib.util
import random
import re
import shutil
import subprocess
import tempfile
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


LONG_C = ROOT / "components" / "amusant" / "amusant_ir_long.c"
INCLUDE = ROOT / "components" / "amusant" / "include"
def c_array(text: str, name: str) -> bytes:
    m = re.search(r"static const uint8_t " + name + r"\[43\] = \{(.*?)\};", text, flags=re.S)
    assert m, name
    return bytes(int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{2})", m.group(1)))
class FirmwareTableTests(unittest.TestCase):
    """The firmware's built-in HITACHI_AC344 frames (components/amusant/amusant_ir_long.c) are regenerated here with the
    generator and compared byte for byte, timing for timing, so the C table and the tool cannot drift."""
    def setUp(self):
        self.text = LONG_C.read_text(encoding="utf-8")
    def test_c_payloads_equal_generator_output(self):
        self.assertEqual(c_array(self.text, "k_ac344_on"), h.build(True))
        self.assertEqual(c_array(self.text, "k_ac344_off"), h.build(False))
        self.assertIn("scripts/v2/ir/hitachi_ac344.py", self.text)   # the comment names the generator
    def test_c_protocol_constants_equal_generator(self):
        m = re.search(r"\{AMUSANT_LONG_PROTO_HITACHI_AC344, (\d+), (\d+), (\d+), (\d+), (\d+), (\d+), (\d+)u, (\d+)u, (\d+), (\d+)\}",
                      self.text)
        self.assertIsNotNone(m)
        got = tuple(int(v) for v in m.groups())
        self.assertEqual(got, (h.HDR_MARK, h.HDR_SPACE, h.BIT_MARK, h.ZERO_SPACE, h.ONE_SPACE, h.BIT_MARK, h.GAP,
                               h.CARRIER_HZ, h.DUTY_PCT, h.STATE_LEN))
    def test_c_encoder_timeline_equals_generator(self):
        """Compiles the firmware table with the host compiler and compares the encoder's word sequence, folded into
        (mark, space) pairs, with h.timeline(): 346 pairs per frame, exact."""
        cc = shutil.which("gcc") or shutil.which("cc") or shutil.which("clang")
        if not cc:
            self.skipTest("NOT RUN: needs a host C compiler on PATH")
        prog = r"""
#include <stdio.h>
#include "amusant_ir_long.h"
int main(void) {
    for (size_t k = 0; k < amusant_long_count(); k++) {
        uint32_t w[400];
        size_t n = amusant_long_expand(amusant_long_at(k), w, 400);
        printf("F%u", (unsigned)amusant_long_at(k)->id);
        for (size_t i = 0; i < n; i++) printf(" %lx", (unsigned long)w[i]);
        printf("\n");
    }
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "dump.c"
            src.write_text(prog, encoding="utf-8")
            exe = Path(tmp) / "dump.exe"
            r = subprocess.run([cc, "-std=c11", "-O1", "-Wall", "-Werror", f"-I{INCLUDE}", str(src), str(LONG_C),
                                str(ROOT / "components" / "amusant" / "amusant_nec.c"), "-o", str(exe)],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split("\n")
        frames = {1: h.build(True), 2: h.build(False)}
        seen = 0
        for line in filter(None, out):
            head, *words = line.split()
            pairs: list[list[int]] = []
            for w in (int(x, 16) for x in words):
                d0, l0, d1, l1 = w & 0x7FFF, (w >> 15) & 1, (w >> 16) & 0x7FFF, w >> 31
                self.assertEqual(l1, 0)
                if l0:
                    pairs.append([d0, d1])
                else:
                    pairs[-1][1] += d0 + d1   # idle continuation of the gap
            self.assertEqual([tuple(p) for p in pairs], h.timeline(frames[int(head[1:])]))
            self.assertEqual(len(pairs), 346)
            seen += 1
        self.assertEqual(seen, 2)
if __name__ == "__main__":
    unittest.main()
