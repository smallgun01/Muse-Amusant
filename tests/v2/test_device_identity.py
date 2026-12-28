"""Tests for scripts/v2/restore/device_identity.py and the identity gate of Restore-Image.ps1 (R1-2).

Run: python -m unittest discover -s tests/v2 -p "test_*.py" -v

Host only: no device, no esptool. The esptool texts below are synthetic and assembled at run time,
so this file holds no MAC address and stays clean under scripts/v2/scan_secrets.py.
"""
from __future__ import annotations

import contextlib
import importlib.util
import io
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from _ps_runner import WarmPowerShell

ROOT = Path(__file__).resolve().parents[2]
RESTORE = ROOT / "scripts" / "v2" / "restore"
spec = importlib.util.spec_from_file_location("device_identity", RESTORE / "device_identity.py")
di = importlib.util.module_from_spec(spec)
spec.loader.exec_module(di)

MAC_A = ":".join(["02", "11", "22", "33", "44", "55"])
MAC_B = ":".join(["02", "11", "22", "33", "44", "66"])
CHIP = "ESP32-S3 (QFN56) (revision v0.2)"
CHIP_OTHER = "ESP32-S3 (QFN56) (revision v0.1)"
SHA = "ab" * 32


def mac_text(mac=MAC_A, chip=CHIP) -> str:
    return (f"esptool v5.7.0\nConnected to ESP32-S3 on PORT:\n{'Chip type:':<20}{chip}\n"
            f"{'Features:':<20}Wi-Fi, BT 5 (LE)\n{'MAC:':<20}{mac}\nStaying in the bootloader.\n")


def flash_text(manuf="20", device="4017", size="8MB", chip=CHIP) -> str:
    return (f"esptool v5.7.0\n{'Chip type:':<20}{chip}\n{'MAC:':<20}{MAC_A}\n"
            f"Manufacturer: {manuf}\nDevice: {device}\nDetected flash size: {size}\nStaying in the bootloader.\n")


def actual(**kw) -> dict:
    return di.parse_esptool_output(mac_text(kw.get("mac", MAC_A), kw.get("chip", CHIP)),
                                   flash_text(kw.get("manuf", "20"), kw.get("device", "4017"),
                                              kw.get("size", "8MB"), kw.get("chip", CHIP)))


class ParseAndCompareTests(unittest.TestCase):
    def test_parse_reads_every_field(self):
        self.assertEqual(actual(), {"mac": MAC_A, "chip": CHIP, "flash_manufacturer": "20",
                                    "flash_device": "4017", "flash_size": "8MB"})

    def test_parse_ignores_ansi_and_case(self):
        text = "\x1b[1m" + mac_text(MAC_A.upper()) + "\x1b[0m"
        self.assertEqual(di.parse_esptool_output(text, flash_text())["mac"], MAC_A)

    def test_identical_identity_passes(self):
        self.assertEqual(di.compare(di.make_record(actual()), actual()), [])

    def test_each_field_difference_is_reported_by_name_only(self):
        rec = di.make_record(actual())
        for kw, field in ((dict(mac=MAC_B), "mac"), (dict(chip=CHIP_OTHER), "chip"), (dict(manuf="ef"), "flash_manufacturer"),
                          (dict(device="4018"), "flash_device"), (dict(size="16MB"), "flash_size")):
            problems = di.compare(rec, actual(**kw))
            self.assertEqual(problems, [f"{field}: differs"], kw)
            for value in (MAC_A, MAC_B, CHIP, CHIP_OTHER):
                self.assertNotIn(value, " ".join(problems))

    def test_unreadable_device_output_fails_closed(self):
        rec = di.make_record(actual())
        self.assertTrue(di.compare(rec, di.parse_esptool_output("", "")))
        self.assertEqual(di.compare(rec, di.parse_esptool_output(mac_text(), "no flash info")),
                         ["flash_manufacturer: not read from the device", "flash_device: not read from the device",
                          "flash_size: not read from the device"])  # the chip type still comes from the read-mac text

    def test_chip_lines_that_disagree_drop_the_chip_field(self):
        got = di.parse_esptool_output(mac_text(chip=CHIP), flash_text(chip=CHIP_OTHER))
        self.assertNotIn("chip", got)

    def test_record_validation(self):
        good = di.make_record(actual(), SHA)
        self.assertEqual(di.record_problems(good), [])
        self.assertTrue(di.record_problems({}))
        self.assertTrue(di.record_problems(dict(good, schema=2)))
        self.assertTrue(di.record_problems(dict(good, mac="")))
        self.assertTrue(di.record_problems(dict(good, image_sha256="xyz")))
        self.assertTrue(di.record_problems([]))


class CommandLineTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.mac_file = self.dir / "mac.txt"
        self.flash_file = self.dir / "flash.txt"
        self.record = self.dir / "device-identity.json"

    def tearDown(self):
        self.tmp.cleanup()

    def put(self, mac=mac_text(), flash=flash_text()):
        self.mac_file.write_text(mac, encoding="utf-8")
        self.flash_file.write_text(flash, encoding="utf-8")

    def run_main(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = di.main([str(a) for a in argv])
        return code, out.getvalue(), err.getvalue()

    def write_record(self, *extra):
        self.put()
        return self.run_main("write", "--out", self.record, "--read-mac-output", self.mac_file,
                             "--flash-id-output", self.flash_file, *extra)

    def test_write_then_check_roundtrip_prints_no_values(self):
        code, out, err = self.write_record("--image-sha256", SHA)
        self.assertEqual(code, 0, err)
        saved = json.loads(self.record.read_text(encoding="utf-8"))
        self.assertEqual((saved["mac"], saved["image_sha256"]), (MAC_A, SHA))
        code, out, err = self.run_main("check", "--record", self.record, "--read-mac-output", self.mac_file,
                                       "--flash-id-output", self.flash_file, "--expect-sha256", SHA)
        self.assertEqual(code, 0, err)
        self.assertIn("PASS", out)
        for value in (MAC_A, CHIP, "4017"):
            self.assertNotIn(value, out + err)

    def test_check_refuses_another_device(self):
        self.write_record()
        self.put(mac=mac_text(MAC_B))
        code, out, err = self.run_main("check", "--record", self.record, "--read-mac-output", self.mac_file,
                                       "--flash-id-output", self.flash_file)
        self.assertEqual(code, 1)
        self.assertIn("mac: MISMATCH", out)
        self.assertIn("refusing to write", out)
        for value in (MAC_A, MAC_B):
            self.assertNotIn(value, out + err)

    def test_check_refuses_a_backup_hash_that_differs_from_the_record(self):
        self.write_record("--image-sha256", SHA)
        code, out, err = self.run_main("check", "--record", self.record, "--read-mac-output", self.mac_file,
                                       "--flash-id-output", self.flash_file, "--expect-sha256", "cd" * 32)
        self.assertEqual(code, 1)
        self.assertIn("image_sha256", err)

    def test_missing_or_broken_record_refuses(self):
        self.put()
        for rec in (self.dir / "none.json",):
            code, _, err = self.run_main("check", "--record", rec, "--read-mac-output", self.mac_file,
                                         "--flash-id-output", self.flash_file)
            self.assertEqual(code, 1)
            self.assertIn("unreadable", err)
        self.record.write_text("{not json", encoding="utf-8")
        self.assertEqual(self.run_main("validate", "--record", self.record)[0], 1)
        self.record.write_text(json.dumps({"schema": 1}), encoding="utf-8")
        self.assertEqual(self.run_main("validate", "--record", self.record)[0], 1)

    def test_validate_names_the_fields_it_would_compare(self):
        self.write_record()
        code, out, _ = self.run_main("validate", "--record", self.record)
        self.assertEqual(code, 0)
        for field in di.COMPARED:
            self.assertIn(field, out)
        self.assertNotIn(MAC_A, out)

    def test_write_refuses_inside_the_repository_and_without_force(self):
        self.put()
        inside = ROOT / ".cache" / "v2" / "identity-test-never-written.json"
        code, _, err = self.run_main("write", "--out", inside, "--read-mac-output", self.mac_file,
                                     "--flash-id-output", self.flash_file)
        self.assertEqual(code, 1)
        self.assertIn("inside the repository", err)
        self.assertFalse(inside.exists())
        self.assertEqual(self.write_record()[0], 0)
        code, _, err = self.write_record()
        self.assertEqual(code, 1)
        self.assertIn("--force", err)
        self.assertEqual(self.write_record("--force")[0], 0)

    def test_write_refuses_incomplete_device_output(self):
        self.put(flash="nothing useful")
        code, _, err = self.run_main("write", "--out", self.record, "--read-mac-output", self.mac_file,
                                     "--flash-id-output", self.flash_file)
        self.assertEqual(code, 1)
        self.assertFalse(self.record.exists())


@unittest.skipUnless(sys.platform == "win32" and shutil.which("powershell"), "Windows PowerShell 5.1 only (NOT RUN elsewhere)")
class RestoreImageGateTests(unittest.TestCase):
    """Restore-Image.ps1 stops on the identity record before it reads the image, looks for esptool or touches a port."""

    @classmethod
    def setUpClass(cls):
        cls._ps = WarmPowerShell("powershell")
        cls._ps.start()

    @classmethod
    def tearDownClass(cls):
        cls._ps.close()

    def run_restore(self, *extra):
        with tempfile.TemporaryDirectory() as logs:
            return self._ps.run_file(
                RESTORE / "Restore-Image.ps1",
                ["-Image", "missing.bin", "-ExpectedSha256", SHA, "-LogDir", logs, *extra],
            )

    def test_missing_record_refuses_even_with_yes(self):
        with tempfile.TemporaryDirectory() as tmp:
            rec = str(Path(tmp) / "none.json")
            for flags in ([], ["-Yes"], ["-DryRun"], ["-Yes", "-DryRun"]):
                r = self.run_restore("-IdentityFile", rec, *flags)
                self.assertEqual(r.returncode, 1, flags)
                self.assertTrue("identity record not found" in r.stdout, flags)
                self.assertFalse("RESULT: PASS" in r.stdout, flags)

    def test_identity_file_is_a_required_parameter(self):
        r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-NonInteractive", "-File",
                            str(RESTORE / "Restore-Image.ps1"), "-Image", "x.bin", "-ExpectedSha256", SHA, "-Yes"],
                           capture_output=True, text=True, timeout=120)
        self.assertNotEqual(r.returncode, 0)

    def test_record_inside_the_repository_is_refused(self):
        rec = ROOT / "docs" / "v2" / "toolchain.md"   # any existing file inside the repository
        r = self.run_restore("-IdentityFile", str(rec), "-Yes")
        self.assertEqual(r.returncode, 1)
        self.assertTrue("inside the repository" in r.stdout)

    def test_invalid_record_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad = Path(tmp) / "device-identity.json"
            bad.write_text(json.dumps({"schema": 1}), encoding="utf-8")
            r = self.run_restore("-IdentityFile", str(bad), "-Yes")
            self.assertEqual(r.returncode, 1)
            self.assertTrue("identity record is not valid" in r.stdout)

    def test_script_text_has_no_skip_path(self):
        text = (RESTORE / "Restore-Image.ps1").read_text(encoding="utf-8")
        gate = text[text.index("# 3b."):text.index("# 4. Confirmation")]
        self.assertFalse("$Yes" in gate)
        self.assertTrue(text.index("# 3b.") < text.index("# 4. Confirmation") < text.index("Run-Esptool $writeArgs"))
        self.assertTrue("read-mac" in text and "flash-id" in text)


if __name__ == "__main__":
    unittest.main()
