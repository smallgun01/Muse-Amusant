"""Secret and private-identifier scan for text about to be committed (stdlib only).

Run once before each commit (lean policy, .kiro/specs/jellii-unleashed/tasks.md):

  python scripts/v2/scan_secrets.py              # files staged in the index (their staged content)
  python scripts/v2/scan_secrets.py --rev HEAD   # files changed by one commit (content at that commit)
  python scripts/v2/scan_secrets.py PATH ...     # given working-tree files
  python scripts/v2/scan_secrets.py --all        # every tracked and untracked-not-ignored file, working-tree content

Generic checks (no private values in this file): MAC addresses, IPv4 addresses
outside documentation/loopback ranges, UUIDs (allowed in .kiro/specs/**.meta.json,
Kiro's own task metadata), long hex values given to secret-named keys, long
base64/base64url token-like strings, known token prefixes, and SSID/password-like
assignments with a non-placeholder value.

Private values: one per line in a git-ignored list (default
.cache/v2/private-identifiers.txt; '#' starts a comment), matched
case-insensitively. Findings print file:line and the check name only; a private
value is never printed. A line containing "scan-secrets: allow" is skipped (use
for documented public examples and say why on that line).

Exit 0: clean; 1: findings; 2: usage or git error. Never talks to a network.
"""

from __future__ import annotations

import argparse
import fnmatch
import ipaddress
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_PRIVATE = ROOT / ".cache" / "v2" / "private-identifiers.txt"
ALLOW_MARK = "scan-secrets: allow"
MAX_BYTES = 2 * 1024 * 1024

MAC = re.compile(r"(?<![0-9A-Fa-f:-])[0-9A-Fa-f]{2}(?:([:-])[0-9A-Fa-f]{2})(?:\1[0-9A-Fa-f]{2}){4}(?![0-9A-Fa-f:-])")
MAC_PLACEHOLDERS = {"00:00:00:00:00:00", "ff:ff:ff:ff:ff:ff", "aa:bb:cc:dd:ee:ff", "12:34:56:78:9a:bc"}
IPV4 = re.compile(r"(?<![\d.])(?:\d{1,3}\.){3}\d{1,3}(?![\d.])")
IPV4_ALLOWED = [ipaddress.ip_network(n) for n in (
    "192.0.2.0/24", "198.51.100.0/24", "203.0.113.0/24",  # RFC 5737 documentation ranges
    "127.0.0.0/8", "0.0.0.0/32", "255.255.255.255/32")]
UUID = re.compile(r"(?<![0-9A-Fa-f-])[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}(?![0-9A-Fa-f-])")
UUID_ALLOWED_PATHS = (".kiro/specs/*.meta.json", ".kiro/specs/*/*.meta.json", ".kiro/specs/*/.config.kiro")
# Only the "token-like base64 string" check is skipped, and only for the hedgehog sprite frames
# (base64 text of 64x64 palette-index images, task 10). Every other check still applies there.
B64_EXEMPT_PATHS = ("patches/v2/0010-amusant-companion-hedgehog.patch",
                    "patches/sticks3-hedgehog-animation.patch", "design/hedgehog-states.svg")  # v1 sprite frames
# A long hex value given to a secret-named key ("token = ...", "secret": "...", Bearer ...); public hashes
# and commit IDs elsewhere on a line are not findings.
SECRET_HEX = re.compile(r"(?i)(token|secret|passw\w*|pwd|psk|api[_-]?key|private[_-]?key|credential|bearer)\w*[\"']?"
                        r"\s*(?:[:=]\s*[\"']?|\s)(?:bearer\s+)?[0-9a-f]{32,}(?![0-9a-f])")
B64_LONG = re.compile(r"(?<![A-Za-z0-9+/_-])[A-Za-z0-9+/_-]{40,}={0,2}(?![A-Za-z0-9+/_=-])")
TOKEN_PREFIX = re.compile(r"\b(mgst_[A-Za-z0-9_-]{12,}|ghp_[A-Za-z0-9]{20,}|github_pat_\w{20,}|AKIA[0-9A-Z]{16}"
                          r"|xox[abprs]-[A-Za-z0-9-]{10,}|sk-[A-Za-z0-9]{20,})")
ASSIGN = re.compile(r"(?i)\b(ssid|wifi[_-]?pass(?:word)?|password|passwd|passphrase|psk)\b[\"']?\s*[:=]\s*"
                    r"(\"[^\"]*\"|'[^']*'|[^\s,;)]+)")
PLACEHOLDER = re.compile(r"(?i)^(|<[^>]*>|\{[^}]*\}|\$\{?\w+\}?|%\w|x+|\*+|\.\.\.|-|none|null|nil|true|false|redacted\w*"
                         r"|example\w*|your[\w-]*|changeme|placeholder|secret|password|pass|ssid|test\w*|dummy\w*"
                         r"|os\.environ.*|env.*|getenv.*|input.*|args?\.\w+|self\.\w+|\w+\(.*|s\.\w+|cfg\.\w+)$")


def is_placeholder(value: str) -> bool:
    v = value.strip().strip("\"'")
    return bool(PLACEHOLDER.match(v)) or not re.search(r"[A-Za-z0-9]", v)


def ip_allowed(text: str) -> bool:
    try:
        ip = ipaddress.ip_address(text)
    except ValueError:
        return True  # not an address (e.g. 999.1.1.1 or a version-like string)
    return any(ip in net for net in IPV4_ALLOWED)


def token_like(s: str) -> bool:
    core = s.rstrip("=")
    if re.fullmatch(r"[0-9A-Fa-f]+", core):
        return False  # hex: the HEX_LONG check decides
    if "/" in core and not re.search(r"[+=]", s) and core.count("/") >= 2:
        return False  # a path, not a token
    parts = re.split(r"[_-]", core)
    if len(parts) >= 4 and max(len(x) for x in parts) <= 12:
        return False  # an identifier or file name made of short words (sticks3_g0_..._8MB)
    classes = sum(bool(re.search(p, core)) for p in (r"[a-z]", r"[A-Z]", r"[0-9]"))
    return classes == 3


def load_private(path: Path | None) -> list[str]:
    if not path or not path.exists():
        return []
    out = []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        v = line.strip()
        if v and not v.startswith("#") and len(v) >= 4:
            out.append(v.lower())
    return out


def scan_text(path: str, text: str, private: list[str]) -> list[tuple[str, int, str]]:
    """(path, line, check) findings."""
    findings = []
    uuid_ok = any(fnmatch.fnmatch(path, pat) for pat in UUID_ALLOWED_PATHS)
    for no, line in enumerate(text.splitlines(), 1):
        if ALLOW_MARK in line:
            continue
        low = line.lower()
        for i, v in enumerate(private, 1):
            if v in low:
                findings.append((path, no, f"private identifier #{i}"))
        for m in MAC.finditer(line):
            if m.group(0).lower().replace("-", ":") not in MAC_PLACEHOLDERS:
                findings.append((path, no, "MAC address"))
        for m in IPV4.finditer(line):
            if not ip_allowed(m.group(0)):
                findings.append((path, no, "IPv4 address"))
        if not uuid_ok:
            for m in UUID.finditer(line):
                if set(m.group(0).replace("-", "")) != {"0"}:
                    findings.append((path, no, "UUID"))
        if SECRET_HEX.search(line):
            findings.append((path, no, "long hex value given to a secret-named key"))
        for m in (() if path in B64_EXEMPT_PATHS else B64_LONG.finditer(line)):
            if token_like(m.group(0)):
                findings.append((path, no, "token-like base64 string"))
        if TOKEN_PREFIX.search(line):
            findings.append((path, no, "known token prefix"))
        for m in ASSIGN.finditer(line):
            if not is_placeholder(m.group(2)):
                findings.append((path, no, f"{m.group(1).lower()} assignment"))
    return findings


def _git(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True)


def staged_files() -> list[tuple[str, bytes]]:
    r = _git("diff", "--cached", "--name-only", "--diff-filter=ACMR", "-z")
    if r.returncode:
        raise RuntimeError(r.stderr.decode(errors="replace"))
    out = []
    for name in filter(None, r.stdout.decode().split("\0")):
        blob = _git("show", f":{name}")
        if blob.returncode:
            raise RuntimeError(blob.stderr.decode(errors="replace"))
        out.append((name, blob.stdout))
    return out


def all_files() -> list[tuple[str, bytes]]:
    r = _git("ls-files", "-z", "--cached", "--others", "--exclude-standard")
    if r.returncode:
        raise RuntimeError(r.stderr.decode(errors="replace"))
    out = []
    for name in sorted(set(filter(None, r.stdout.decode().split("\0")))):
        p = ROOT / name
        if p.is_file():
            out.append((name, p.read_bytes()))
    return out


def rev_files(rev: str) -> list[tuple[str, bytes]]:
    r = _git("diff-tree", "--no-commit-id", "--name-only", "-r", "--diff-filter=ACMR", "-z", "--root", rev)
    if r.returncode:
        raise RuntimeError(r.stderr.decode(errors="replace"))
    out = []
    for name in filter(None, r.stdout.decode().split("\0")):
        blob = _git("show", f"{rev}:{name}")
        if blob.returncode:
            raise RuntimeError(blob.stderr.decode(errors="replace"))
        out.append((name, blob.stdout))
    return out


def scan(files: list[tuple[str, bytes]], private: list[str]) -> tuple[list[tuple[str, int, str]], int]:
    findings, scanned = [], 0
    for name, data in files:
        if len(data) > MAX_BYTES or b"\0" in data[:8192]:
            continue  # binary or very large: not text this scan understands
        scanned += 1
        findings += scan_text(name.replace("\\", "/"), data.decode("utf-8", errors="replace"), private)
    return findings, scanned


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="*", help="working-tree files (default: the staged files)")
    ap.add_argument("--all", action="store_true", help="scan the whole working tree (tracked + untracked, not ignored)")
    ap.add_argument("--rev", help="scan the files one commit changed, as of that commit")
    ap.add_argument("--private", type=Path, default=DEFAULT_PRIVATE, help="git-ignored private value list")
    args = ap.parse_args(argv)
    private = load_private(args.private)
    try:
        if args.paths:
            files = [(Path(p).resolve().relative_to(ROOT).as_posix() if Path(p).resolve().is_relative_to(ROOT)
                      else p, Path(p).read_bytes()) for p in args.paths]
        elif args.all:
            files = all_files()
        elif args.rev:
            files = rev_files(args.rev)
        else:
            files = staged_files()
    except (OSError, RuntimeError) as e:
        print(f"scan_secrets: {e}", file=sys.stderr)
        return 2
    findings, scanned = scan(files, private)
    for path, line, check in findings:
        print(f"{path}:{line}: {check}")
    where = f"--rev {args.rev}" if args.rev else ("paths" if args.paths else "all" if args.all else "staged")
    print(f"scan_secrets: {scanned} text file(s) ({where}), {len(private)} private value(s) loaded"
          f"{'' if args.private.exists() else ' (private list not found)'}: "
          f"{'FAIL, ' + str(len(findings)) + ' finding(s)' if findings else 'PASS'}")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
