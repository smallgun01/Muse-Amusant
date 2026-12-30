"""Unit tests for tests/v2/_ps_runner.py (runs on Windows PS 5.1 and CI pwsh)."""
from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from _ps_runner import WarmPowerShell, _parse_args
from test_session_tools import build_parse_command

PS_EXE = shutil.which("pwsh") or shutil.which("powershell")


class ParseArgsTests(unittest.TestCase):
    def test_switch_named_colon_empty_and_positional(self):
        self.assertEqual(
            _parse_args(["-DryRun", "-OutDir", "C:\\tmp", "-Name:-bad", "-Empty", "", "pos", "-1"]),
            [
                {"kind": "switch", "name": "DryRun"},
                {"kind": "named", "name": "OutDir", "value": "C:\\tmp"},
                {"kind": "named", "name": "Name", "value": "-bad"},
                {"kind": "named", "name": "Empty", "value": ""},
                {"kind": "pos", "value": "pos"},
                {"kind": "pos", "value": "-1"},
            ],
        )


@unittest.skipUnless(PS_EXE, "needs pwsh or Windows PowerShell")
class WarmPowerShellTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls._ps = WarmPowerShell(PS_EXE)

    @classmethod
    def tearDownClass(cls):
        cls._ps.close()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def _script(self, name: str, body: str) -> Path:
        p = Path(self.tmp.name) / name
        p.write_text(body, encoding="utf-8")
        return p

    def test_timeout_kills_hanging_script_and_recovers(self):
        hang = self._script("hang.ps1", "Start-Sleep -Seconds 30\nWrite-Output 'late'\n")
        ok = self._script("ok.ps1", "Write-Output 'recovered'\n")
        with self.assertRaises(subprocess.TimeoutExpired):
            self._ps.run_file(hang, [], timeout=1.0)
        r = self._ps.run_file(ok, [], timeout=10.0)
        self.assertEqual(r.returncode, 0)
        self.assertIn("recovered", r.stdout)

    def test_exit_code_parity_with_minus_file(self):
        native_fail = "cmd /c 'exit 5'" if os.name == "nt" else "sh -c 'exit 5'"
        cases = [
            ("exit0.ps1", "Write-Output 'ok'\nexit 0\n"),
            ("exit7.ps1", "Write-Output 'seven'\nexit 7\n"),
            ("throw.ps1", "throw 'boom'\n"),
            ("nonterm.ps1", "Write-Error 'oops'\nWrite-Output 'after'\n"),
            ("native_noexit.ps1", f"{native_fail}\n"),
            ("native_exit_last.ps1", f"{native_fail}\nexit $LASTEXITCODE\n"),
            ("native_exit0.ps1", f"{native_fail}\nexit 0\n"),
            ("unreached_exit_native_fail.ps1", f"if ($false) {{ exit 7 }}\n{native_fail}\n"),
            ("writehost.ps1", "Write-Host 'hostline'\nWrite-Warning 'warnline'\nWrite-Output 'outline'\n'x' | Out-Host\n"),
        ]
        for fname, body in cases:
            p = self._script(fname, body)
            real = subprocess.run([PS_EXE, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(p)],
                                  capture_output=True, text=True, timeout=30)
            warm = self._ps.run_file(p, [], timeout=30)
            self.assertEqual(warm.returncode, real.returncode, f"{fname}: warm={warm} real={real}")
        wh = self._ps.run_file(Path(self.tmp.name) / "writehost.ps1", [], timeout=30)
        self.assertIn("hostline", wh.stdout)
        self.assertIn("WARNING: warnline", wh.stdout)
        self.assertIn("outline", wh.stdout)
        self.assertIn("x", wh.stdout)
        wt = self._script("warn_throw.ps1", "Write-Warning 'before_throw'\nWrite-Host 'host_before'\nthrow 'boom'\n")
        wt_r = self._ps.run_file(wt, [], timeout=30)
        self.assertNotEqual(wt_r.returncode, 0)
        self.assertIn("WARNING: before_throw", wt_r.stdout)
        self.assertIn("host_before", wt_r.stdout)
        self.assertIn("boom", wt_r.stderr)

    def test_process_env_and_cwd_do_not_leak_across_runspaces(self):
        os.environ["AMUSANT_RUNNER_CASE"] = "abc"
        self.addCleanup(os.environ.pop, "AMUSANT_RUNNER_CASE", None)
        ps = WarmPowerShell(PS_EXE)
        self.addCleanup(ps.close)
        mut = self._script(
            "mut.ps1",
            "$env:AMUSANT_RUNNER_LEAK = 'yes'\n"
            "$env:AMUSANT_RUNNER_CASE = 'ABC'\n"
            "[System.IO.Directory]::SetCurrentDirectory([System.IO.Path]::GetTempPath())\n"
            "Write-Output $env:AMUSANT_RUNNER_LEAK\n"
            "Write-Output $env:AMUSANT_RUNNER_CASE\n",
        )
        chk = self._script(
            "chk.ps1",
            "Write-Output ('LEAK=' + [string]$env:AMUSANT_RUNNER_LEAK)\n"
            "Write-Output ('CASE=' + [string]$env:AMUSANT_RUNNER_CASE)\n"
            "Write-Output ('CWD=' + [System.IO.Directory]::GetCurrentDirectory())\n",
        )
        before = ps.run_file(chk, [], timeout=30)
        m = ps.run_file(mut, [], timeout=30)
        after = ps.run_file(chk, [], timeout=30)
        self.assertIn("yes", m.stdout)
        self.assertIn("ABC", m.stdout)
        self.assertIn("LEAK=\n", after.stdout)
        self.assertIn("CASE=abc\n", after.stdout)
        self.assertEqual(after.stdout, before.stdout)

    def test_batch_parse_command_fails_on_syntax_error(self):
        bad = self._script("bad.ps1", "function Broken {\n  if ($true { 'unclosed'\n")
        cmd = build_parse_command([bad])
        r = subprocess.run([PS_EXE, "-NoProfile", "-Command", cmd], capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertTrue(r.stdout.strip(), "expected parse error message")


if __name__ == "__main__":
    unittest.main()
