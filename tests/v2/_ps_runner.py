"""Persistent PowerShell Runspace runner for fast script behaviour tests.

Keeps one PowerShell host process warm per test class and runs each script
invocation inside a fresh isolated [System.Management.Automation.Runspaces.Runspace].

Isolation guarantees:
- Script scope, variables, functions, and current working directory are
  isolated per Runspace.
- Process-scope environment variables are snapshotted before each invocation
  and restored in ``finally`` with case-sensitive comparison (``-cne``; added
  keys removed, changed/deleted keys restored).
- Filesystem changes and static .NET state inside the host process are NOT
  isolated across calls.

Exit-code parity with ``powershell -File``:
- Uses a minimal ``PSHost`` subclass (``AmusantCapHost``) so explicit ``exit N``
  statements fire ``SetShouldExit(N)`` while non-zero native commands that fall
  off the end of the script leave ``ExitCode`` unset and return ``0``.
- ``$PSScriptRoot`` and ``$MyInvocation.MyCommand.Path`` AST references are
  bound to the real script path via exact AST offsets (comments and single-
  quoted strings untouched), keeping ``param(...)`` splatting intact.

Every call enforces ``timeout`` via a queue-based reader with continuous
background draining of both ``stdout`` and ``stderr`` (preventing pipe
deadlocks). On timeout the host process is killed, pipes are closed,
``subprocess.TimeoutExpired`` is raised, and the next call starts a fresh host.
"""
from __future__ import annotations

import json
import queue
import subprocess
import threading
import time
from dataclasses import dataclass
from pathlib import Path

_SERVER_SCRIPT = r"""
$ErrorActionPreference = 'Continue'
$ProgressPreference = 'SilentlyContinue'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
[Console]::InputEncoding = [System.Text.Encoding]::UTF8

Add-Type -TypeDefinition '
using System;
using System.Globalization;
using System.Management.Automation.Host;
public class AmusantCapHost : PSHost {
    public int? ExitCode = null;
    private Guid _id = Guid.NewGuid();
    public override CultureInfo CurrentCulture { get { return CultureInfo.CurrentCulture; } }
    public override CultureInfo CurrentUICulture { get { return CultureInfo.CurrentUICulture; } }
    public override Guid InstanceId { get { return _id; } }
    public override string Name { get { return "AmusantCapHost"; } }
    public override PSHostUserInterface UI { get { return null; } }
    public override Version Version { get { return new Version(1, 0); } }
    public override void EnterNestedPrompt() {}
    public override void ExitNestedPrompt() {}
    public override void NotifyBeginApplication() {}
    public override void NotifyEndApplication() {}
    public override void SetShouldExit(int exitCode) { ExitCode = exitCode; }
}
'

function Convert-ScriptForHost([string]$path) {
    $tokens = $null; $errs = $null
    $ast = [System.Management.Automation.Language.Parser]::ParseFile($path, [ref]$tokens, [ref]$errs)
    $text = $ast.Extent.Text
    $edits = New-Object System.Collections.Generic.List[object]
    # Replace $MyInvocation.MyCommand.Path (MemberExpressionAst) before bare $PSScriptRoot.
    $invNodes = $ast.FindAll({
        param($n)
        ($n -is [System.Management.Automation.Language.MemberExpressionAst]) -and
        ($n.Extent.Text -eq '$MyInvocation.MyCommand.Path')
    }, $true)
    foreach ($n in $invNodes) {
        [void]$edits.Add(@{ Start = $n.Extent.StartOffset; End = $n.Extent.EndOffset; Repl = '$__AMUSANT_SCRIPT_PATH' })
    }
    $rootNodes = $ast.FindAll({
        param($n)
        ($n -is [System.Management.Automation.Language.VariableExpressionAst]) -and
        ($n.VariablePath.UserPath -eq 'PSScriptRoot')
    }, $true)
    foreach ($n in $rootNodes) {
        [void]$edits.Add(@{ Start = $n.Extent.StartOffset; End = $n.Extent.EndOffset; Repl = '$__AMUSANT_SCRIPT_DIR' })
    }
    $sorted = $edits | Sort-Object -Property { $_.Start } -Descending
    $lastStart = [int]::MaxValue
    foreach ($e in $sorted) {
        if ($e.End -le $lastStart) {
            $text = $text.Substring(0, $e.Start) + $e.Repl + $text.Substring($e.End)
            $lastStart = $e.Start
        }
    }
    return $text
}

while (($line = [Console]::In.ReadLine()) -ne $null) {
    if ($line -eq '__QUIT__') { break }
    $req = $line | ConvertFrom-Json
    # Snapshot process environment (Runspaces share the host process env block).
    $savedEnv = @{}
    foreach ($entry in [System.Environment]::GetEnvironmentVariables('Process').GetEnumerator()) {
        $savedEnv[[string]$entry.Key] = [string]$entry.Value
    }
    $savedCwd = [System.IO.Directory]::GetCurrentDirectory()
    $capHost = New-Object AmusantCapHost
    $rs = [System.Management.Automation.Runspaces.RunspaceFactory]::CreateRunspace($capHost)
    $rs.Open()
    $ps = [powershell]::Create()
    $ps.Runspace = $rs
    $outBuf = New-Object System.Collections.Generic.List[string]
    $errBuf = New-Object System.Collections.Generic.List[string]
    $rc = 0
    try {
        $scriptPath = [System.IO.Path]::GetFullPath($req.script)
        $scriptDir = [System.IO.Path]::GetDirectoryName($scriptPath)
        $scriptText = Convert-ScriptForHost $scriptPath
        $rs.SessionStateProxy.SetVariable('__AMUSANT_SCRIPT_PATH', $scriptPath)
        $rs.SessionStateProxy.SetVariable('__AMUSANT_SCRIPT_DIR', $scriptDir)
        $rs.SessionStateProxy.SetVariable('__O', $outBuf)
        $rs.SessionStateProxy.SetVariable('LASTEXITCODE', $null)
        # Capture Out-Host (e.g. Tee-Object | Out-Host) in this Runspace without changing scripts.
        # Add it as a separate pre-command so the script's own param(...) stays at top level.
        [void]$ps.AddScript('function global:Out-Host { param([Parameter(ValueFromPipeline=$true)]$InputObject) process { if ($null -ne $InputObject) { [void]$__O.Add($InputObject.ToString()) } } }')
        [void]$ps.Invoke()
        $ps.Commands.Clear()
        $ps.Streams.ClearStreams()

        [void]$ps.AddScript($scriptText)
        foreach ($arg in $req.args) {
            if ($arg.kind -eq 'switch') {
                [void]$ps.AddParameter($arg.name)
            } elseif ($arg.kind -eq 'named') {
                [void]$ps.AddParameter($arg.name, $arg.value)
            } else {
                [void]$ps.AddArgument($arg.value)
            }
        }
        $invoked = @($ps.Invoke())
        foreach ($item in $invoked) {
            if ($null -ne $item) { [void]$outBuf.Add($item.ToString()) }
        }
        # Match `powershell -File`: only an explicit `exit <N>` triggers SetShouldExit(N).
        # Native commands returning non-zero without `exit` leave ExitCode null -> 0.
        if ($null -ne $capHost.ExitCode) { $rc = [int]$capHost.ExitCode }
    } catch {
        [void]$errBuf.Add($_.Exception.Message)
        $rc = 1
    } finally {
        # Drain streams even when Invoke() throws so pre-throw Write-Host /
        # Write-Warning / non-terminating Write-Error messages are preserved.
        if ($ps.Streams.Information) {
            foreach ($info in $ps.Streams.Information) {
                if ($null -ne $info -and $null -ne $info.MessageData) {
                    [void]$outBuf.Add($info.MessageData.ToString())
                }
            }
        }
        if ($ps.Streams.Warning) {
            foreach ($warn in $ps.Streams.Warning) {
                if ($null -ne $warn) { [void]$outBuf.Add('WARNING: ' + $warn.ToString()) }
            }
        }
        if ($ps.Streams.Error) {
            foreach ($er in $ps.Streams.Error) {
                if ($null -ne $er) { [void]$errBuf.Add($er.ToString()) }
            }
        }
        $ps.Dispose()
        $rs.Dispose()
        # Restore process-wide env vars (case-sensitive compare via -cne so
        # 'abc' -> 'ABC' is restored) and working directory.
        $curEnv = [System.Environment]::GetEnvironmentVariables('Process')
        $toRemove = New-Object System.Collections.Generic.List[string]
        foreach ($entry in $curEnv.GetEnumerator()) {
            $k = [string]$entry.Key
            if (-not $savedEnv.ContainsKey($k)) { [void]$toRemove.Add($k) }
        }
        foreach ($k in $toRemove) {
            [System.Environment]::SetEnvironmentVariable($k, $null, 'Process')
        }
        foreach ($kv in $savedEnv.GetEnumerator()) {
            $cur = [System.Environment]::GetEnvironmentVariable($kv.Key, 'Process')
            if ($cur -cne $kv.Value) {
                [System.Environment]::SetEnvironmentVariable($kv.Key, $kv.Value, 'Process')
            }
        }
        [System.IO.Directory]::SetCurrentDirectory($savedCwd)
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
    """Convert CLI tokens into parameter specs for PowerShell splatting.

    Supports ``-Switch``, ``-Name value``, ``-Name:value`` (required when
    ``value`` starts with ``-``), ``-Name ''``, and positional arguments.
    """
    parsed: list[dict] = []
    i = 0
    while i < len(argv):
        tok = argv[i]
        if tok.startswith("-") and ":" in tok:
            name, val = tok[1:].split(":", 1)
            if not name:
                raise ValueError(f"invalid parameter token: {tok!r}")
            parsed.append({"kind": "named", "name": name, "value": val})
            i += 1
        elif tok.startswith("-") and len(tok) > 1 and tok[1].isalpha():
            name = tok[1:]
            if i + 1 < len(argv) and (argv[i + 1] == "" or not argv[i + 1].startswith("-")):
                parsed.append({"kind": "named", "name": name, "value": argv[i + 1]})
                i += 2
            else:
                parsed.append({"kind": "switch", "name": name})
                i += 1
        else:
            parsed.append({"kind": "pos", "value": tok})
            i += 1
    return parsed


def _reader_thread(stream, out_q: queue.Queue[str | None]) -> None:
    try:
        for line in stream:
            out_q.put(line)
    finally:
        out_q.put(None)


class WarmPowerShell:
    """Single reusable PowerShell host executing scripts in isolated Runspaces."""

    def __init__(self, ps_exe: str):
        self.ps_exe = ps_exe
        self._proc: subprocess.Popen[str] | None = None
        self._stdout_q: queue.Queue[str | None] | None = None
        self._stderr_lines: list[str] = []
        self._threads: list[threading.Thread] = []

    def start(self) -> None:
        if self._proc is None or self._proc.poll() is not None:
            self.close()
            self._proc = subprocess.Popen(
                [self.ps_exe, "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", _SERVER_SCRIPT],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            self._stdout_q = queue.Queue()
            self._stderr_lines = []
            stderr_q: queue.Queue[str | None] = queue.Queue()
            t_out = threading.Thread(target=_reader_thread, args=(self._proc.stdout, self._stdout_q), daemon=True)
            t_err = threading.Thread(target=_reader_thread, args=(self._proc.stderr, stderr_q), daemon=True)

            def _drain_stderr() -> None:
                while True:
                    item = stderr_q.get()
                    if item is None:
                        break
                    self._stderr_lines.append(item)

            t_drain = threading.Thread(target=_drain_stderr, daemon=True)
            t_out.start()
            t_err.start()
            t_drain.start()
            self._threads = [t_out, t_err, t_drain]

    def run_file(self, script: str | Path, args: list[str], timeout: float = 120) -> RunResult:
        self.start()
        assert self._proc and self._proc.stdin and self._stdout_q
        req = json.dumps({"script": str(script), "args": _parse_args(list(args))})
        deadline = time.monotonic() + timeout
        self._stderr_lines.clear()
        self._proc.stdin.write(req + "\n")
        self._proc.stdin.flush()
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                self._kill()
                raise subprocess.TimeoutExpired(cmd=[self.ps_exe, str(script), *args], timeout=timeout)
            try:
                line = self._stdout_q.get(timeout=remaining)
            except queue.Empty:
                self._kill()
                raise subprocess.TimeoutExpired(cmd=[self.ps_exe, str(script), *args], timeout=timeout)
            if line is None:
                err = "".join(self._stderr_lines)
                self.close()
                raise RuntimeError(f"WarmPowerShell exited unexpectedly: {err}")
            if line.startswith("__RESP__"):
                data = json.loads(line[len("__RESP__"):])
                return RunResult(
                    returncode=int(data["returncode"]),
                    stdout=(data["stdout"] + "\n") if data["stdout"] else "",
                    stderr=(data["stderr"] + "\n") if data["stderr"] else "",
                )

    def _kill(self) -> None:
        proc = self._proc
        if proc is not None:
            try:
                proc.kill()
                proc.wait(timeout=5)
            except Exception:
                pass
            self._close_pipes(proc)
            self._proc = None
            self._stdout_q = None

    @staticmethod
    def _close_pipes(proc: subprocess.Popen[str]) -> None:
        for stream in (proc.stdin, proc.stdout, proc.stderr):
            if stream is not None:
                try:
                    stream.close()
                except Exception:
                    pass

    def close(self) -> None:
        proc = self._proc
        if proc is not None:
            try:
                if proc.poll() is None and proc.stdin:
                    proc.stdin.write("__QUIT__\n")
                    proc.stdin.flush()
                    proc.wait(timeout=5)
            except Exception:
                try:
                    proc.kill()
                    proc.wait(timeout=5)
                except Exception:
                    pass
            finally:
                self._close_pipes(proc)
                self._proc = None
                self._stdout_q = None
