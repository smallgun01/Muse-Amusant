"""Tests for scripts/v2/scan_secrets.py (stdlib unittest).

Run: python -m unittest discover -s tests/v2 -p "test_*.py" -v

Sample values are assembled at run time so this file itself stays clean
under the scan; none is a real identifier.
"""

from __future__ import annotations

import importlib.util
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("scan_secrets", ROOT / "scripts" / "v2" / "scan_secrets.py")
ss = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ss)

SEP = ":"
MAC = SEP.join(["3c", "71", "bf", "0a", "1b", "2c"])
IP_PRIVATE = ".".join(["192", "168", "7", "23"])
IP_DOC = ".".join(["192", "0", "2", "10"])
UUID = "-".join(["6f1c2a3b", "4d5e", "4f60", "8a7b", "9c0d1e2f3a4b"])
HEX40 = "a1b2c3d4e5" * 4
TOKEN = "Zq3" + "xR8pL2mN" * 5
PREFIX_TOKEN = "mgst" + "_" + "Ab12Cd34Ef56Gh78"


def checks(text: str, path: str = "docs/x.md", private=()) -> list[str]:
    return [c for _, _, c in ss.scan_text(path, text, [p.lower() for p in private])]


class DetectorTests(unittest.TestCase):
    def test_mac(self):
        self.assertEqual(checks(f"peer {MAC} seen"), ["MAC address"])
        self.assertEqual(checks(f"peer {MAC.upper().replace(':', '-')}"), ["MAC address"])
        self.assertEqual(checks("zero " + SEP.join(["00"] * 6)), [])
        self.assertEqual(checks("fmt %02x:%02x:%02x"), [])

    def test_ipv4(self):
        self.assertEqual(checks(f"host {IP_PRIVATE}"), ["IPv4 address"])
        self.assertEqual(checks(f"example {IP_DOC} and 127.0.0.1"), [])
        self.assertEqual(checks("version 1.2.3 or 999.1.1.1"), [])

    def test_uuid_and_meta_exemption(self):
        self.assertEqual(checks(f"id {UUID}"), ["UUID"])
        self.assertEqual(checks(f'"executionId": "{UUID}"', ".kiro/specs/jellii-unleashed/tasks.meta.json"), [])
        self.assertEqual(checks("nil " + "-".join(["0" * 8, "0" * 4, "0" * 4, "0" * 4, "0" * 12])), [])

    def test_hex_only_on_secret_lines(self):
        self.assertEqual(checks(f'"sha256_lf": "{HEX40 * 2}"'), [])  # a public hash
        self.assertEqual(checks(f"token = {HEX40}"), ["long hex value given to a secret-named key"])
        self.assertEqual(checks(f'"api_key": "{HEX40}"'), ["long hex value given to a secret-named key"])
        self.assertEqual(checks(f"pin `{HEX40}` and check SDK token handling"), [])  # a commit ID near the word

    def test_token_like_and_prefixes(self):
        self.assertIn("token-like base64 string", checks(f"key: {TOKEN}"))
        self.assertIn("known token prefix", checks(f"use {PREFIX_TOKEN}"))
        self.assertEqual(checks("CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL_SOMETHING_LONGER=1024"), [])
        self.assertEqual(checks("see esp32/components/muse/boards/board_m5stack_sticks3.c here"), [])
        self.assertEqual(checks("file " + "_".join(["sticks3", "g0", "diag", "paired", "20261214"]) + "-0117_8MB.bin"), [])

    def test_sprite_patch_exemption_is_narrow(self):
        """Only the base64 check, only for the hedgehog sprite patch (task 10)."""
        sprite = "patches/v2/0010-amusant-companion-hedgehog.patch"
        self.assertEqual(checks(f'+ "{TOKEN}"', path=sprite), [])
        self.assertEqual(checks(f'+ "{TOKEN}"', path="patches/v2/0009-amusant-companion-elevenlabs.patch"), ["token-like base64 string"])
        self.assertEqual(checks(f"+ peer {MAC}", path=sprite), ["MAC address"])
        self.assertEqual(checks(f"+ {PREFIX_TOKEN}", path=sprite), ["known token prefix"])
        self.assertEqual(checks("+ " + "-".join(["x", "deadbeefcafe"]), path=sprite, private=["deadbeefcafe"]), ["private identifier #1"])

    def test_assignments(self):
        self.assertEqual(checks("ssid = " + "Home" + "Net42"), ["ssid assignment"])
        self.assertEqual(checks('password: "' + "hunter" + '2x"'), ["password assignment"])
        for ok in ('password = "<from-provisioning>"', "ssid: ${WIFI_SSID}", 'psk = ""', "password=xxxx",
                   "password = os.environ['X']", "ssid: redacted"):
            self.assertEqual(checks(ok), [], ok)

    def test_private_values_never_printed(self):
        secret = "Jel" + "lyfishUnit7"
        found = ss.scan_text("docs/y.md", f"name {secret.lower()} here", [secret.lower()])
        self.assertEqual(found, [("docs/y.md", 1, "private identifier #1")])
        self.assertNotIn(secret.lower(), repr(found))

    def test_allow_marker(self):
        self.assertEqual(checks(f"host {IP_PRIVATE}  <!-- scan-secrets: allow (upstream doc example) -->"), [])

    def test_placeholder_is_not_a_loophole(self):
        self.assertEqual(checks("password = " + "test" + "123"), ["password assignment"])
        self.assertEqual(checks("password = " + "dummy" + "value9"), ["password assignment"])
        self.assertEqual(checks("password = test"), [])

    def test_pem_header_and_ipv6(self):
        self.assertEqual(checks("-----BEGIN " + "RSA PRIVATE KEY-----"), ["PEM private key header"])
        self.assertEqual(checks("-----BEGIN " + "PRIVATE KEY-----"), ["PEM private key header"])
        self.assertEqual(checks("-----BEGIN " + "CERTIFICATE-----"), [])
        self.assertEqual(checks("peer " + ":".join(["fd12", "3456", "789a", "1", "0", "0", "0", "7"])), ["IPv6 address"])
        self.assertEqual(checks("peer " + ":".join(["2a02", "1234"]) + "::" + "5"), ["IPv6 address"])
        self.assertEqual(checks("doc 2001:db8::1 loopback ::1 any ::"), [])
        self.assertEqual(checks("std::string and ns::name and 12:30:45"), [])

    def test_allow_requires_a_reason(self):
        mark = "scan-secrets" + ": allow"
        self.assertEqual(checks(f"host {IP_PRIVATE}  # {mark}"), ["allow marker without a reason"])
        self.assertEqual(checks(f"host {IP_PRIVATE}  <!-- {mark} -->"), ["allow marker without a reason"])
        self.assertEqual(checks(f"host {IP_PRIVATE}  # {mark} upstream example"), [])
        self.assertEqual(ss.list_allows([("a.md", f"x # {mark} why not\ny # {mark}\n".encode())]),
                         [("a.md", 1, "why not"), ("a.md", 2, "(NO REASON)")])

    def test_skipped_files_are_listed(self):
        skipped = []
        ss.scan([("a.bin", b"\0\1"), ("big.txt", b"x" * (ss.MAX_BYTES + 1)), ("ok.txt", b"hi")], [], skipped)
        self.assertEqual(skipped, ["a.bin", "big.txt"])

    def test_load_private_list(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "list.txt"
            p.write_text("# comment\n\nabc\nLongValue1\n", encoding="utf-8")
            self.assertEqual(ss.load_private(p), ["longvalue1"])  # shorter than 4 ignored
            self.assertEqual(ss.load_private(Path(tmp) / "missing.txt"), [])

    def test_binary_skipped(self):
        findings, scanned = ss.scan([("a.bin", b"\0\1" + MAC.encode()), ("b.txt", MAC.encode())], [])
        self.assertEqual((scanned, [c for _, _, c in findings]), (1, ["MAC address"]))


@unittest.skipUnless(shutil.which("git"), "git not on PATH")
class StagedModeTests(unittest.TestCase):
    def test_staged_content_is_scanned(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            run = lambda *a: subprocess.run(["git", "-C", str(repo), *a], capture_output=True, check=True)
            run("init", "-q")
            (repo / "clean.md").write_text("nothing here\n", encoding="utf-8")
            (repo / "leak.md").write_text(f"addr {MAC}\n", encoding="utf-8")
            run("add", "clean.md", "leak.md")
            old = ss.ROOT
            ss.ROOT = repo
            try:
                findings, scanned = ss.scan(ss.staged_files(), [])
            finally:
                ss.ROOT = old
            self.assertEqual(scanned, 2)
            self.assertEqual([(p, c) for p, _, c in findings], [("leak.md", "MAC address")])


class PrivateListRequiredTests(unittest.TestCase):
    """R1-1: a missing private list must never produce a green result."""

    def run_main(self, *argv):
        import contextlib
        import io
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = ss.main(list(argv))
        return code, out.getvalue(), err.getvalue()

    def test_missing_list_fails_for_every_mode(self):
        with tempfile.TemporaryDirectory() as tmp:
            missing = str(Path(tmp) / "none.txt")
            clean = Path(tmp) / "c.md"
            clean.write_text("nothing\n", encoding="utf-8")
            for argv in (["--all"], ["--rev", "HEAD"], [str(clean)], []):
                code, out, err = self.run_main(*argv, "--private", missing)
                self.assertEqual(code, 2, argv)
                self.assertNotIn("PASS", out + err)
                self.assertIn("private identifier list not found", err)

    def test_generic_only_is_explicit(self):
        with tempfile.TemporaryDirectory() as tmp:
            missing = str(Path(tmp) / "none.txt")
            clean, dirty = Path(tmp) / "c.md", Path(tmp) / "d.md"
            clean.write_text("nothing\n", encoding="utf-8")
            dirty.write_text(f"addr {MAC}\n", encoding="utf-8")
            code, out, _ = self.run_main("--generic-only", "--private", missing, str(clean))
            self.assertEqual(code, 0)
            self.assertIn("PASS (generic only; private list NOT RUN)", out)
            code, out, _ = self.run_main("--generic-only", str(dirty))
            self.assertEqual(code, 1)
            self.assertNotIn("PASS", out)

    def test_empty_list_fails_like_a_missing_one(self):
        with tempfile.TemporaryDirectory() as tmp:
            lst, clean = Path(tmp) / "l.txt", Path(tmp) / "c.md"
            clean.write_text("nothing\n", encoding="utf-8")
            for body in ("", "\n\n", "# only a comment\n\n   \nabc\n"):
                lst.write_text(body, encoding="utf-8")
                code, out, err = self.run_main("--private", str(lst), str(clean))
                self.assertEqual(code, 2, repr(body))
                self.assertNotIn("PASS", out + err)
                self.assertIn("no usable values", err)
            code, out, _ = self.run_main("--generic-only", "--private", str(lst), str(clean))
            self.assertEqual(code, 0)
            self.assertIn("generic only", out)

    def test_present_list_is_used_and_values_are_not_printed(self):
        with tempfile.TemporaryDirectory() as tmp:
            lst, f = Path(tmp) / "l.txt", Path(tmp) / "f.md"
            lst.write_text("SomeLongValue\n", encoding="utf-8")
            f.write_text("has somelongvalue inside\n", encoding="utf-8")
            code, out, _ = self.run_main("--private", str(lst), str(f))
            self.assertEqual(code, 1)
            self.assertIn("private identifier #1", out)
            self.assertNotIn("somelongvalue", out.lower())


class RepositoryIsCleanTests(unittest.TestCase):
    def test_this_test_file_and_the_script_pass(self):
        files = [(f"tests/v2/{Path(__file__).name}", Path(__file__).read_bytes()),
                 ("scripts/v2/scan_secrets.py", (ROOT / "scripts" / "v2" / "scan_secrets.py").read_bytes())]
        findings, _ = ss.scan(files, [])
        self.assertEqual(findings, [])


if __name__ == "__main__":
    unittest.main()
