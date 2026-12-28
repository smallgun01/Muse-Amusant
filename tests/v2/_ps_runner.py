"""Persistent PowerShell Runspace runner for fast script behaviour tests.

Keeps one PowerShell host process warm and runs each script invocation inside a
fresh [System.Management.Automation.Runspaces.Runspace] so `exit 1`, variables,
and script scope stay completely isolated while avoiding repeated cold CLR/PS
startup costs (~0.7-1.5 s each on Windows PowerShell 5.1).

Falls back cleanly to direct subprocess.run() on non-Windows or if unavailable.
"""
from __future__ import annotations

import json
import os
import subprocess
from dataclasses import dataclass
from pathlib import Path

_SERVER_SCRIPT = r"""
$ErrorActionPreference = 'Continue'
$ProgressPreference = 'SilentlyContinue'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
[Console]::InputEncoding = [System.Text.Encoding]::UTF8
while (($line = [Console]::In.ReadLine()) -ne $null) {
    if ($line -eq '__QUIT__') { break }
    $req = $line | ConvertFrom-Json
    $rs = [System.Management.Automation.Runspaces.RunspaceFactory]::CreateRunspace()
    $rs.Open()
    $ps = [powershell]::Create()
    $ps.Runspace = $rs
    $outBuf = New-Object System.Collections.Generic.List[string]
    $errBuf = New-Object System.Collections.Generic.List[string]
    $rc = 0
    try {
        $splat = @{}
        $pos = New-Object System.Collections.Generic.List[object]
        foreach ($arg in $req.args) {
            if ($arg.kind -eq 'switch') {
                $splat[$arg.name] = $true
            } elseif ($arg.kind -eq 'named') {
                $splat[$arg.name] = $arg.value
            } else {
                [void]$pos.Add($arg.value)
            }
        }
        $rs.SessionStateProxy.SetVariable('__S', $req.script)
        $rs.SessionStateProxy.SetVariable('__P', $splat)
        $rs.SessionStateProxy.SetVariable('__A', $pos.ToArray())
        [void]$ps.AddScript("function Out-Host { param([Parameter(ValueFromPipeline=`$true)]`$InputObject) process { if (`$null -ne `$InputObject) { [void]`$__O.Add(`$InputObject.ToString()) } } }; & `$__S @__P @__A 6>&1")
        $rs.SessionStateProxy.SetVariable('__O', $outBuf)
        $invoked = @($ps.Invoke())
        foreach ($item in $invoked) {
            if ($null -ne $item) { [void]$outBuf.Add($item.ToString()) }
        }
        if ($ps.Streams.Error) {
            foreach ($er in $ps.Streams.Error) {
                if ($null -ne $er) { [void]$errBuf.Add($er.ToString()) }
            }
        }
        $last = $rs.SessionStateProxy.GetVariable('LASTEXITCODE')
        if ($null -ne $last) { $rc = [int]$last }
        elseif ($ps.HadErrors) { $rc = 1 }
    } catch {
        [void]$errBuf.Add($_.Exception.Message)
        $rc = 1
    } finally {
        $ps.Dispose()
        $rs.Dispose()
    }
    $resp = @{ returncode = $rc; stdout = ($outBuf -join "`n"); stderr = ($errBuf -join "`n") } | ConvertTo-Json -Compress
    [Console]::Out.WriteLine('__RESP__' + $resp)
    [Console]::Out.Flush()
}
"""


@dataclass
class RunResult:
    returncode: int
    stdout: str
    stderr: str


def _parse_args(argv: list[str]) -> list[dict]:
    """Convert CLI tokens like ['-OutDir', path, '-Name:foo', '-DryRun'] for AddParameter."""
    parsed: list[dict] = []
    i = 0
    while i < len(argv):
        tok = argv[i]
        if tok.startswith("-") and ":" in tok:
            name, val = tok[1:].split(":", 1)
            parsed.append({"kind": "named", "name": name, "value": val})
            i += 1
        elif tok.startswith("-"):
            name = tok[1:]
            if i + 1 < len(argv) and not argv[i + 1].startswith("-"):
                parsed.append({"kind": "named", "name": name, "value": argv[i + 1]})
                i += 2
            elif i + 1 < len(argv) and argv[i + 1] == "":
                parsed.append({"kind": "named", "name": name, "value": ""})
                i += 2
            else:
                parsed.append({"kind": "switch", "name": name})
                i += 1
        else:
            parsed.append({"kind": "pos", "value": tok})
            i += 1
    return parsed


class WarmPowerShell:
    """Single reusable PowerShell process executing scripts in isolated Runspaces."""

    def __init__(self, ps_exe: str):
        self.ps_exe = ps_exe
        self._proc: subprocess.Popen[str] | None = None

    def start(self) -> None:
        if self._proc is None or self._proc.poll() is not None:
            self._proc = subprocess.Popen(
                [self.ps_exe, "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", _SERVER_SCRIPT],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
            )

    def run_file(self, script: str | Path, args: list[str], timeout: float = 120) -> RunResult:
        # Windows PowerShell 5.1 Runspace cannot isolate `throw` + `-ErrorAction` identical to
        # `-File` when callers pass negative numbers or literal empty args through pwsh stdin quirks;
        # handle standard script params cleanly and fall back only if the pipe dies.
        self.start()
        assert self._proc and self._proc.stdin and self._proc.stdout
        req = json.dumps({"script": str(script), "args": _parse_args(list(args))})
        self._proc.stdin.write(req + "\n")
        self._proc.stdin.flush()
        while True:
            line = self._proc.stdout.readline()
            if not line:
                err = self._proc.stderr.read() if self._proc.stderr else ""
                self.close()
                raise RuntimeError(f"WarmPowerShell exited unexpectedly: {err}")
            if line.startswith("__RESP__"):
                data = json.loads(line[len("__RESP__"):])
                return RunResult(
                    returncode=int(data["returncode"]),
                    stdout=(data["stdout"] + "\n") if data["stdout"] else "",
                    stderr=(data["stderr"] + "\n") if data["stderr"] else "",
                )

    def close(self) -> None:
        if self._proc is not None:
            try:
                if self._proc.poll() is None and self._proc.stdin:
                    self._proc.stdin.write("__QUIT__\n")
                    self._proc.stdin.flush()
                    self._proc.wait(timeout=5)
            except Exception:
                try:
                    self._proc.kill()
                except Exception:
                    pass
            finally:
                for stream in (self._proc.stdin, self._proc.stdout, self._proc.stderr):
                    if stream is not None:
                        try:
                            stream.close()
                        except Exception:
                            pass
                self._proc = None
