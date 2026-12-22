#!/usr/bin/env python3
"""Listen-only serial capture for the combined gate session (docs/v2/gate-g1.md).

Opens the port with DTR/RTS deasserted (no reset), writes nothing by default,
reopens after USB re-enumeration, and logs every line with the elapsed time and
the host clock. The raw log is written to a git-ignored directory
(default <repo>/.cache/v2/evidence/session); it can hold the Wi-Fi name,
addresses and ids, so it is never committed. Use summarize.py for a redacted
extract.

Optional, wired console only: --send LINE types one allowed read-only bench word
after the port opens (repeat the switch, or give "a;b" / "a,b", for several). Allowed lines:
  >amusant.diag   >amusant.ir status   >amusant.ir cancel
Learn and send actuate hardware: the owner types those in a terminal or in the
device menu; this script refuses them. Sending needs a free port, so do not run
it together with another monitor.

    python scripts/v2/session/capture.py --tag beta-boot --duration 120
    python scripts/v2/session/capture.py --tag beta-idle --send ">amusant.diag" --duration 60
"""
from __future__ import annotations

import argparse
import re
import sys
import time
from datetime import datetime
from pathlib import Path

ALLOWED_SEND = (">amusant.diag", ">amusant.ir status", ">amusant.ir cancel")


def is_allowed_send(line: str) -> bool:
    return line.strip() in ALLOWED_SEND


def split_send_words(values) -> list[str]:
    """Flatten --send values. `powershell -File` passes -Send ">a",">b" as ONE string ">a,>b",
    so every value is also split on ";" and ","; none of the allowed words contains either."""
    out: list[str] = []
    for v in values or []:
        out += [w.strip() for w in re.split(r"[;,]", v) if w.strip()]
    return out


def format_line(elapsed: float, now: datetime, text: str) -> str:
    return f"[{elapsed:9.3f} {now:%H:%M:%S}] {text}"


class LineSplitter:
    """Accumulates bytes and yields complete lines (CR, LF or CRLF); keeps the partial tail."""

    def __init__(self) -> None:
        self._buf = b""

    def feed(self, data: bytes) -> list[str]:
        self._buf += data
        out: list[str] = []
        while True:
            idx = min((i for i in (self._buf.find(b"\n"), self._buf.find(b"\r")) if i >= 0), default=-1)
            if idx < 0:
                break
            raw, self._buf = self._buf[:idx], self._buf[idx + 1:]
            text = raw.decode("utf-8", errors="replace")
            if text:
                out.append(text)
        return out

    def flush(self) -> list[str]:
        text = self._buf.decode("utf-8", errors="replace")
        self._buf = b""
        return [text] if text else []


# Repo root = three levels above this file (scripts/v2/session/capture.py). Capture.ps1 derives the
# same root with three Split-Path -Parent steps from its own folder; tests/v2/test_session_hardening.py
# (WrapperResolvesSameEvidenceDir) checks that both agree.
REPO_ROOT = Path(__file__).resolve().parents[3]
EVIDENCE_REL = Path(".cache") / "v2" / "evidence" / "session"
TAG_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]{0,63}")


def validate_tag(tag: str) -> str:
    """Strict allowlist for the file-name prefix: no separator, drive letter, colon, leading dash or '..'."""
    if not isinstance(tag, str) or not TAG_RE.fullmatch(tag) or ".." in tag or tag.endswith("."):
        raise ValueError(f"invalid --tag {tag!r}: use 1-64 characters of A-Z a-z 0-9 . _ - (start with a letter or digit)")
    return tag


def validate_port(port: str) -> str:
    if not re.fullmatch(r"COM[0-9]{1,3}", port) and not re.fullmatch(r"/dev/tty[A-Za-z0-9]{1,16}", port):
        raise argparse.ArgumentTypeError(f"invalid port {port!r}")
    return port


def _is_within(child: Path, parent: Path) -> bool:
    try:
        child.relative_to(parent)
        return True
    except ValueError:
        return False


def check_out_dir(out_dir: Path, repo_root: Path = REPO_ROOT) -> Path:
    """Raw logs may hold the Wi-Fi name and ids: allow the git-ignored <repo>/.cache or a folder outside the repo."""
    full = Path(out_dir).resolve()
    root = Path(repo_root).resolve()
    if _is_within(full, root) and not _is_within(full, root / ".cache"):
        raise ValueError(f"--out-dir {full} is inside the repository but outside .cache; use .cache or a folder outside the repo")
    return full


def log_path(out_dir: Path, tag: str, now: datetime) -> Path:
    """Validated tag; the resolved path must stay directly inside out_dir (fail closed)."""
    validate_tag(tag)
    base = Path(out_dir).resolve()
    path = (base / f"{tag}-{now:%Y%m%d-%H%M%S}.raw.log").resolve()
    if path.parent != base:
        raise ValueError(f"log path {path} escapes {base}")
    return path


def default_out_dir() -> Path:
    return REPO_ROOT / EVIDENCE_REL


def open_port(serial_mod, port: str):
    ser = serial_mod.Serial()
    ser.port = port
    ser.baudrate = 115200
    ser.timeout = 0.2
    ser.dtr = False   # set before open: no reset pulse
    ser.rts = False
    ser.open()
    return ser


def run(args) -> int:
    args.send = split_send_words(args.send)
    for line in args.send:
        if not is_allowed_send(line):
            print(f"refused: {line!r} is not an allowed read-only word {ALLOWED_SEND}", file=sys.stderr)
            return 2
    try:
        out_dir = check_out_dir(Path(args.out_dir) if args.out_dir else default_out_dir())
        path = log_path(out_dir, args.tag, datetime.now())
    except ValueError as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return 2
    import serial  # pyserial (ships with the ESP-IDF Python environment); imported after the argument checks
    out_dir.mkdir(parents=True, exist_ok=True)
    start = time.monotonic()
    deadline = start + args.duration if args.duration > 0 else None
    splitter = LineSplitter()
    pending_send = list(args.send or [])
    ser = None
    lines = 0
    with open(path, "w", encoding="utf-8", newline="\n") as log:
        def emit(text: str) -> None:
            nonlocal lines
            log.write(format_line(time.monotonic() - start, datetime.now(), text) + "\n")
            log.flush()
            lines += 1

        print(f"capture -> {path} (Ctrl+C to stop)")
        try:
            while deadline is None or time.monotonic() < deadline:
                if ser is None:
                    try:
                        ser = open_port(serial, args.port)
                        emit(f"### opened {args.port} (dtr=False rts=False, {'send-enabled' if pending_send else 'listen-only'})")
                        opened_at = time.monotonic()
                    except (serial.SerialException, OSError):
                        time.sleep(0.25)
                        continue
                try:
                    if pending_send and time.monotonic() - opened_at >= args.send_delay:
                        word = pending_send.pop(0)
                        ser.write((word + "\n").encode("ascii"))
                        emit(f"### sent {word}")
                    data = ser.read(4096)
                except (serial.SerialException, OSError):
                    emit("### port lost (re-enumeration?); reopening")
                    for t in splitter.flush():
                        emit(t)
                    try:
                        ser.close()
                    except Exception:
                        pass
                    ser = None
                    continue
                for text in splitter.feed(data):
                    emit(text)
        except KeyboardInterrupt:
            pass
        for t in splitter.flush():
            emit(t)
        emit("### closed")
    if ser is not None:
        ser.close()
    print(f"done: {lines} lines in {path}")
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default="COM5", type=validate_port)
    ap.add_argument("--tag", default="capture", help="file name prefix, e.g. beta-boot")
    ap.add_argument("--out-dir", default=None, help="default: <repo>/.cache/v2/evidence/session (git-ignored)")
    ap.add_argument("--duration", type=float, default=0, help="seconds; 0 = until Ctrl+C")
    ap.add_argument("--send", action="append", metavar="LINE", help=f"optional wired word, one of {ALLOWED_SEND}")
    ap.add_argument("--send-delay", type=float, default=3.0, help="seconds after the port opens before sending")
    return run(ap.parse_args(argv))


if __name__ == "__main__":
    sys.exit(main())
