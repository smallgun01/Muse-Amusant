"""Gate-session toolkit (scripts/v2/session): capture helpers, summarizer, redaction, PowerShell parse."""
import importlib.util
import shutil
import subprocess
import sys
import unittest
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SESSION = ROOT / "scripts" / "v2" / "session"


def load(name):
    spec = importlib.util.spec_from_file_location(name, SESSION / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


cap = load("capture")
summ = load("summarize")


class CaptureHelpers(unittest.TestCase):
    def test_only_read_only_words_may_be_sent(self):
        for ok in (">amusant.diag", ">amusant.ir status", ">amusant.ir cancel"):
            self.assertTrue(cap.is_allowed_send(ok))
        for bad in (">amusant.ir learn", ">amusant.ir send", ">tts.set=K,V", ">amusant.diag x", "reboot", ""):
            self.assertFalse(cap.is_allowed_send(bad), bad)

    def test_send_words_are_split_when_powershell_file_joins_them(self):
        self.assertEqual(cap.split_send_words([">amusant.ir status,>amusant.diag"]),
                         [">amusant.ir status", ">amusant.diag"])
        self.assertEqual(cap.split_send_words([">amusant.diag;>amusant.ir cancel", ">amusant.ir status"]),
                         [">amusant.diag", ">amusant.ir cancel", ">amusant.ir status"])
        self.assertEqual(cap.split_send_words(None), [])
        # a learn word hidden in a list is still refused word by word
        self.assertFalse(all(cap.is_allowed_send(w) for w in cap.split_send_words([">amusant.diag,>amusant.ir learn"])))

    def test_line_splitter_handles_crlf_and_partial_tails(self):
        s = cap.LineSplitter()
        self.assertEqual(s.feed(b"abc\r\ndef"), ["abc"])
        self.assertEqual(s.feed(b"gh\nij"), ["defgh"])
        self.assertEqual(s.flush(), ["ij"])

    def test_format_line_has_elapsed_and_clock(self):
        self.assertEqual(cap.format_line(1.5, datetime(2026, 1, 2, 3, 4, 5), "x"), "[    1.500 03:04:05] x")


class Redaction(unittest.TestCase):
    def test_identifiers_are_removed(self):
        cases = [
            ("bssid = 00:11:22:33:44:55", "00:11:22"),  # scan-secrets: allow (synthetic)
            ("sta ip: 10.20.30.40, mask", "10.20.30.40"),  # scan-secrets: allow (synthetic)
            ("found provisioned creds in NVS, reconnecting (first: My Home Net)", "My Home"),
            ("joining saved network My Home Net", "My Home"),
            ("connected with My Home Net, aid = 4", "My Home"),
            ("tok" + "en=abcDEF123456 next", "abcDEF123456"),  # built at runtime so secret scanners do not match the synthetic value
            ("id 123e4567-e89b-12d3-a456-426614174000", "123e4567"),  # scan-secrets: allow (synthetic)
            ("name homelink-1a2b3c4d5e6f", "1a2b3c4d"),
            ("blob AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "AAAAAAAAAAAAAAAAAAAA"),
        ]
        for text, secret in cases:
            self.assertNotIn(secret, summ.redact(text), text)

    def test_ordinary_log_tags_survive(self):
        line = "I (1327) muse_audio: audio ready: 16000 Hz, 2 ch, vol 70"
        self.assertEqual(summ.redact(line), line)


class Summary(unittest.TestCase):
    LOG = [
        "[    0.009 01:19:40] ### opened COM5 (dtr=False rts=False, listen-only)",
        "[    0.218 01:19:40] I (1347) muse: ready: free heap 32915 internal, 4937112 psram",
        "[    0.300 01:19:40] I (1526) link.wifi: using cached BSSID 00:11:22:33:44:55 ch10 (rssi -28)",  # scan-secrets: allow (synthetic)
        "[    2.100 01:19:42] I (2797) link.heartbeat: hb t=2s setup=done wifi=up ws=down raw=down ble=off "
        "int=34K/24K min=32K dma=27K/24K psram=4715K tun rx+0/0B tx+0/0B drop+0",
        "[    7.100 01:19:47] I (7797) link.heartbeat: hb t=7s setup=done wifi=up ws=up raw=up ble=off "
        "int=36K/20K min=28K dma=28K/20K psram=3813K tun rx+0/0B tx+0/0B drop+0",
        "[    3.080 01:19:43] I (4252) link.noise_ctrl: sent link.register (2821 bytes)",
        "[    3.282 01:19:43] I (4454) link.noise_ctrl: link.register acked; tunnel may open",
        "[   11.708 00:49:39] I (7536627) muse_input: PTT down (waking)",
        '[   90.290] @amusant.diag {"v":1,"t_ms":90139,"link":"off","flags":["diag"],"leases":[],"int":{"free":40031,"largest":23552,"min":1}}',
        "[   91.000] @amusant.ir learn ok tag=ab12 variant=nec rejected=0 (RAM only; not saved)",
        "[   92.000] E (9000) boom: failed",
    ]

    def test_summary_extracts_key_lines_and_redacts(self):
        out = summ.summarize(self.LOG)
        self.assertIn("heartbeats: 2", out)
        self.assertIn("dma free min 27K", out)
        self.assertIn("link.register sizes: 2821", out)
        self.assertIn("-- ptt: 1", out)
        self.assertIn("-- ir: 1", out)
        self.assertIn("-- error: 1", out)
        self.assertIn('"int":{"free":40031', out)
        self.assertNotIn("00:11:22", out)

    def test_empty_log(self):
        self.assertIn("heartbeats: none", summ.summarize([]))


@unittest.skipUnless(shutil.which("powershell"), "needs Windows PowerShell")
class PowerShellScripts(unittest.TestCase):
    def test_scripts_parse(self):
        for name in ("Backup-Flash.ps1", "Flash-Image.ps1", "Capture.ps1"):
            cmd = ("$e=$null;[void][System.Management.Automation.Language.Parser]::ParseFile("
                   f"'{SESSION / name}',[ref]$null,[ref]$e);if($e){{$e|%{{$_.Message}};exit 1}}")
            r = subprocess.run(["powershell", "-NoProfile", "-Command", cmd], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, name + r.stdout)

    def test_flash_image_never_names_nvs_and_requires_hashes(self):
        text = (SESSION / "Flash-Image.ps1").read_text(encoding="utf-8")
        for needle in ("ExpectedAppSha256", "MaxBackupAgeMinutes", "Type FLASH", "never NVS", "--after', 'watchdog-reset"):
            self.assertIn(needle, text)
        self.assertNotIn("erase-flash", text)
        self.assertNotIn("--erase-all", text)
        for needle in ("ExpectedBootloaderSha256", "ExpectedPartitionTableSha256", "ExpectedOtadataSha256", "0x3E0000"):
            self.assertIn(needle, text)

    def _flash(self, tmp, sizes, hash_override=None):
        """Run Flash-Image.ps1 -DryRun on a synthetic build dir; checks fail before any tool or port is used."""
        import hashlib, json, os
        names = {"0x0": "bl.bin", "0x10000": "pt.bin", "0x1d000": "od.bin", "0x20000": "app.bin"}
        for off, n in names.items():
            Path(tmp, n).write_bytes(bytes([1]) * sizes[off])
        Path(tmp, "flasher_args.json").write_text(json.dumps({
            "flash_settings": {"flash_mode": "dio", "flash_freq": "80m", "flash_size": "keep"},
            "flash_files": names}), encoding="utf-8")
        h = {o: hashlib.sha256(Path(tmp, n).read_bytes()).hexdigest() for o, n in names.items()}
        h.update(hash_override or {})
        cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(SESSION / "Flash-Image.ps1"),
               "-BuildDir", tmp, "-ExpectedAppSha256", h["0x20000"], "-ExpectedBootloaderSha256", h["0x0"],
               "-ExpectedPartitionTableSha256", h["0x10000"], "-ExpectedOtadataSha256", h["0x1d000"],
               "-Backup", os.path.join(tmp, "none.bin"), "-LogDir", tmp, "-DryRun"]
        return subprocess.run(cmd, capture_output=True, text=True)

    OK_SIZES = {"0x0": 22752, "0x10000": 3072, "0x1d000": 8192, "0x20000": 4096}

    def test_flash_image_refuses_oversized_and_wrong_hash_files(self):
        import tempfile
        cases = [
            ("bootloader", dict(self.OK_SIZES, **{"0x0": 0x10001}), None, "bootloader file is"),
            ("partition", dict(self.OK_SIZES, **{"0x10000": 0x1001}), None, "partition-table file is"),
            ("otadata", dict(self.OK_SIZES, **{"0x1d000": 0x2001}), None, "otadata file is"),
            ("bl hash", self.OK_SIZES, {"0x0": "0" * 64}, "bootloader SHA-256"),
            ("pt hash", self.OK_SIZES, {"0x10000": "0" * 64}, "partition-table SHA-256"),
            ("od hash", self.OK_SIZES, {"0x1d000": "0" * 64}, "otadata SHA-256"),
        ]
        for label, sizes, override, msg in cases:
            with tempfile.TemporaryDirectory() as tmp:
                r = self._flash(tmp, sizes, override)
                self.assertEqual(r.returncode, 1, label + r.stdout + r.stderr)
                self.assertIn(msg, r.stdout, label)

    def test_flash_image_good_files_pass_size_and_hash_checks(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            r = self._flash(tmp, self.OK_SIZES)
            self.assertIn("PASS: file sizes within caps", r.stdout)
            self.assertIn("PASS: bootloader, partition table and otadata SHA-256", r.stdout)
            self.assertIn("backup not found", r.stdout)  # stops at the (absent) backup, before any tool


if __name__ == "__main__":
    unittest.main()
