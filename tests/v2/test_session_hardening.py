"""Council round 1 hardening of the session toolkit (scripts/v2/session).

Everything here runs without PowerShell and without a device, so it also runs on CI (ubuntu):
credential redaction forms, capture tag / out-dir checks, the wrapper-vs-capture.py evidence folder, and
text checks of the .ps1 files. The behavioural -DryRun tests of the scripts are in test_session_tools.py
(they need Windows PowerShell).

Fixtures: keywords and values are built at runtime (kw, synthetic_value) so that no default secret-scanner
rule (keyword + '=' or ':' + high-entropy value) matches this file.
"""
import contextlib
import importlib.util
import io
import os
import re
import sys
import tempfile
import unittest
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SESSION = ROOT / "scripts" / "v2" / "session"
DOCS = ROOT / "docs" / "v2"


def load(name):
    spec = importlib.util.spec_from_file_location(name, SESSION / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


cap = load("capture")
summ = load("summarize")


def kw(*parts):
    """Join parts at runtime (see the module docstring)."""
    return "".join(parts)


def synthetic_value(n=4):
    """A 23-character mixed-case value built at runtime; no 28-character or hex run, so only the
    credential rules (not the generic long-blob rules) can remove it."""
    return "Qx7" + "Lm2Np" * n


class RedactionCredentials(unittest.TestCase):
    """R1-2: credential values are removed in header, key=value and JSON forms."""

    KEYS = [kw("tok", "en"), kw("access", "_tok", "en"), kw("refresh", "_tok", "en"), kw("pass", "word"),
            kw("pass", "wd"), kw("sec", "ret"), kw("api", "_key"), kw("k", "ey"), kw("device", "_tok", "en"),
            kw("x-api", "-key"), kw("client", "_sec", "ret"), kw("ps", "k")]

    def _assert_redacted(self, text, value):
        out = summ.redact(text)
        self.assertNotIn(value, out, text)
        self.assertIn("<redacted>", out, text)

    def test_key_value_and_json_forms(self):
        v = synthetic_value()
        for key in self.KEYS:
            for form in ("{k}={v}", "{k}: {v}", "{k} = {v}", '"{k}":"{v}"', '"{k}": "{v}"', "'{k}': '{v}'",
                         '{k}="{v}"', "GET /x?{k}={v}&a=1", '{{"a":1,"{k}":"{v}","b":2}}'):
                self._assert_redacted(form.format(k=key, v=v), v)

    def test_authorization_bearer_and_basic(self):
        v = synthetic_value()
        for form in ("Authorization: Bearer {v}", "authorization=Bearer {v}", "Authorization: Basic {v}",
                     '"Authorization":"Bearer {v}"', '"Authorization": "Basic {v}"', "Proxy-Authorization: Bearer {v}",
                     "sent header Bearer {v} ok", "hdr Basic {v}", "Authorization: {v}"):
            self._assert_redacted(form.format(v=v), v)

    def test_text_after_the_credential_is_kept(self):
        v = synthetic_value()
        out = summ.redact(f"POST /v1 Authorization: Bearer {v}, content-type: json")
        self.assertNotIn(v, out)
        self.assertIn("content-type", out)

    def test_ordinary_text_is_kept(self):
        for line in ("Basic settings saved", "max_" + kw("tok", "ens") + ": 100", "keyboard=us", "monkey: 3",
                     "I (12) muse: PTT down (waking)"):
            self.assertEqual(summ.redact(line), line)

    def test_redaction_is_idempotent(self):
        once = summ.redact(f'{kw("tok", "en")}="{synthetic_value()}" Authorization: Bearer {synthetic_value()}')
        self.assertEqual(summ.redact(once), once)


class CaptureNameChecks(unittest.TestCase):
    """R1-1: the capture tag and out-dir cannot leave the verified directory."""

    def test_good_tags(self):
        for tag in ("beta-boot", "a", "A1._-b", "x" * 64):
            self.assertEqual(cap.validate_tag(tag), tag)

    def test_bad_tags_are_rejected(self):
        for tag in ("../../x", "..\\x", "a/b", "a\\b", "C:x", "C:\\x", "-x", "--tag", "x..y", "..", ".", "a b", "x.",
                    "", "x" * 65, "a\nb", "\u00e9", "a:b", "x\x00y"):
            with self.assertRaises(ValueError, msg=repr(tag)):
                cap.validate_tag(tag)

    def test_log_path_stays_inside_out_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = cap.log_path(Path(tmp), "ok-tag", datetime(2026, 1, 2, 3, 4, 5))
            self.assertEqual(p.parent, Path(tmp).resolve())
            self.assertEqual(p.name, "ok-tag-20260102-030405.raw.log")
            with self.assertRaises(ValueError):
                cap.log_path(Path(tmp), "../escape", datetime(2026, 1, 2, 3, 4, 5))

    def test_out_dir_inside_repo_must_be_under_cache(self):
        with tempfile.TemporaryDirectory() as root, tempfile.TemporaryDirectory() as outside:
            r = Path(root)
            (r / ".cache" / "x").mkdir(parents=True)
            (r / "docs").mkdir()
            self.assertEqual(cap.check_out_dir(r / ".cache" / "x", r), (r / ".cache" / "x").resolve())
            self.assertEqual(cap.check_out_dir(Path(outside), r), Path(outside).resolve())
            for bad in (r, r / "docs", r / ".cache" / ".." / "docs", r / "new"):
                with self.assertRaises(ValueError, msg=str(bad)):
                    cap.check_out_dir(bad, r)

    def test_main_refuses_before_touching_the_port_or_disk(self):
        with tempfile.TemporaryDirectory() as tmp:
            for argv in (["--tag", "../../x", "--out-dir", tmp], ["--tag=-x", "--out-dir", tmp],
                         ["--tag", "ok", "--out-dir", str(DOCS)]):
                err = io.StringIO()
                with contextlib.redirect_stderr(err):
                    self.assertEqual(cap.main(argv + ["--duration", "1"]), 2, argv)
                self.assertIn("refused", err.getvalue())
            self.assertEqual(os.listdir(tmp), [])
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            cap.main(["--port", "COM5 --evil"])


class WrapperResolvesSameEvidenceDir(unittest.TestCase):
    """R1-3: Capture.ps1 and capture.py use one repo root and one evidence folder."""

    def setUp(self):
        self.ps = (SESSION / "Capture.ps1").read_text(encoding="utf-8")

    def test_wrapper_repo_root_equals_capture_py_root(self):
        m = re.search(r"^\$repo\s*=\s*((?:Split-Path -Parent \()*Split-Path -Parent \$here\)*)\s*$", self.ps, re.M)
        self.assertIsNotNone(m, "Capture.ps1 must compute $repo from $here with nested Split-Path -Parent")
        steps = m.group(1).count("Split-Path -Parent")
        p = SESSION
        for _ in range(steps):
            p = p.parent
        self.assertEqual(steps, 3)
        self.assertEqual(p, ROOT)
        self.assertEqual(cap.REPO_ROOT, ROOT)

    def test_wrapper_evidence_dir_equals_capture_py_default(self):
        parts = re.findall(r"'([^']+)'", re.search(r"^\$evDir\s*=.*$", self.ps, re.M).group(0))
        self.assertEqual(Path(*parts), cap.EVIDENCE_REL)
        self.assertEqual(cap.default_out_dir(), ROOT / ".cache" / "v2" / "evidence" / "session")

    def test_wrapper_passes_the_dir_and_warns_when_no_log_is_found(self):
        self.assertIn("'--out-dir', $evDir", self.ps)
        self.assertIn("Get-ChildItem -LiteralPath $evDir", self.ps)
        self.assertIn("WARNING: no raw log", self.ps)
        self.assertNotRegex(self.ps, r"(?:Split-Path -Parent \(){3}Split-Path -Parent \$here\)\)\)\)")  # the old 4-step walk


def code_lines(text):
    """PowerShell source without the <# #> help block and without # comments."""
    text = re.sub(r"<#.*?#>", "", text, flags=re.S)
    return [re.sub(r"(?<!['\"\w])#.*$", "", line) for line in text.splitlines()]


class PowerShellStaticChecks(unittest.TestCase):
    """Text checks of the .ps1 files. They need no PowerShell, so they also run on CI (ubuntu)."""

    ALLOW_RE = "^[A-Za-z0-9][A-Za-z0-9._-]{0,63}\\z"

    def read(self, name):
        return (SESSION / name).read_text(encoding="utf-8")

    def test_name_allowlist_and_containment(self):
        for name in ("Backup-Flash.ps1", "Capture.ps1"):
            t = self.read(name)
            self.assertIn(self.ALLOW_RE, t, name)
            self.assertIn("-cmatch", t, name)
            self.assertIn("Contains('..')", t, name)
            self.assertIn("is not allowed", t, name)
        b = self.read("Backup-Flash.ps1")
        self.assertIn("function Test-Inside", b)
        self.assertIn("GetFullPath", b)
        self.assertIn("escapes $outFull", b)
        self.assertLess(b.index("Test-SafeName $Name"), b.index("New-Item -ItemType Directory"))
        f = self.read("Flash-Image.ps1")
        self.assertIn("function Test-Inside", f)
        self.assertIn("outside .cache", f)
        self.assertIn("resolves outside the build directory", f)
        self.assertLess(f.index("outside .cache"), f.index("New-Item -ItemType Directory"))

    def test_flash_image_mandatory_parameters(self):
        t = self.read("Flash-Image.ps1")
        for p in ("BuildDir", "ExpectedAppSha256", "ExpectedBootloaderSha256", "ExpectedPartitionTableSha256",
                  "ExpectedOtadataSha256", "Backup"):
            self.assertIn(f"[Parameter(Mandatory = $true)][string]${p}", t, p)

    def test_flash_image_gates(self):
        t = self.read("Flash-Image.ps1")
        self.assertIn("-cne 'FLASH'", t)  # case-sensitive confirmation
        self.assertIn("Read-Host 'Type FLASH to continue'", t)
        self.assertIn("$age -gt $MaxBackupAgeMinutes", t)  # backup age
        self.assertIn("-ne 8388608", t)  # backup size
        for opt in ("'--after', 'no-reset'", "'--after', 'watchdog-reset'", "'--before', 'default-reset'",
                    "'--before', 'no-reset'"):
            self.assertIn(opt, t)
        self.assertNotIn("erase", "\n".join(code_lines(t)).lower())

    def test_flash_image_offsets_are_the_four_allowed_ones_and_no_nvs(self):
        t = self.read("Flash-Image.ps1")
        allowed = {"0x0", "0x10000", "0x1d000", "0x20000", "0x3e0000", "0x1000", "0x2000"}
        used = {m.lower() for line in code_lines(t) for m in re.findall(r"\b0x[0-9A-Fa-f]+\b", line)}
        self.assertEqual(used - allowed, set())
        for nvs in ("0x9000", "0x11000", "0xd000", "0x1f000"):
            self.assertNotIn(nvs, used)
        self.assertIn("-ne 4", t)  # exactly four files

    def test_flash_image_passes_esptool_arguments_as_arrays_from_validated_values(self):
        t = self.read("Flash-Image.ps1")
        self.assertIn("& esptool @argv", t)
        for bad in ("Invoke-Expression", "iex ", "Start-Process"):
            self.assertNotIn(bad, t)
        self.assertRegex(t, r"\$writeArgs = \$common \+ @\(")
        for needle in ("flash_mode", "flash_freq", "flash_size", "^COM[0-9]{1,3}\\z"):
            self.assertIn(needle, t)
        self.assertIn("repeated", t)  # a repeated key in flash_files
        self.assertIn("more than once", t)  # one offset spelled twice

    def test_flash_image_sidecar_fails_closed(self):
        t = self.read("Flash-Image.ps1")
        self.assertIn("-cnotmatch '^[0-9a-f]{64}\\z'", t)
        self.assertIn("exactly one sha256= line", t)
        self.assertLess(t.index("exactly one sha256= line"), t.index("Get-FileHash -Algorithm SHA256 -LiteralPath $Backup"))

    def test_backup_flash_only_reads_the_device(self):
        t = "\n".join(code_lines(self.read("Backup-Flash.ps1")))
        self.assertIn("'read-flash'", t)
        for bad in ("write-flash", "erase", "verify-flash"):
            self.assertNotIn(bad, t)

    def test_scripts_are_ascii(self):
        for name in ("Backup-Flash.ps1", "Capture.ps1", "Flash-Image.ps1"):
            self.read(name).encode("ascii")

    def test_help_cross_references_exist(self):
        """Every 'docs/v2/<file>.md section N' named in a script must exist."""
        for name in ("Backup-Flash.ps1", "Capture.ps1", "Flash-Image.ps1"):
            t = self.read(name)
            for m in re.finditer(r"docs/v2/([a-z0-9-]+\.md)(?: sections? ([0-9][0-9.]*)(?: and ([0-9][0-9.]*))?)?", t):
                doc = DOCS / m.group(1)
                self.assertTrue(doc.exists(), f"{name}: {m.group(1)}")
                text = doc.read_text(encoding="utf-8")
                for sec in filter(None, m.groups()[1:]):
                    sec = sec.rstrip(".")
                    self.assertRegex(text, rf"(?m)^#{{2,4}} {re.escape(sec)}[ .]", f"{name}: {m.group(1)} has no section {sec}")


if __name__ == "__main__":
    unittest.main()
