"""Device identity record for the restore tools (stdlib only; never talks to a device).

The restore script reads the identity of the chip on the serial port with two read-only
esptool commands (`esptool read-mac`, `esptool flash-id`, esptool 5.7) and compares it with a
record that was written when the backup was taken. A different chip, a swapped board or a
missing record stops the restore before anything is written.

The record is a small JSON file kept OUTSIDE the repository (it holds the chip's MAC address).
This module refuses to write one inside the repository and never prints identity values:
results name the field that matched or differed, nothing else.

  python device_identity.py write    --out FILE --read-mac-output F1 --flash-id-output F2 [--image-sha256 HEX] [--force]
  python device_identity.py validate --record FILE
  python device_identity.py check    --record FILE --read-mac-output F1 --flash-id-output F2 [--expect-sha256 HEX]

F1 / F2 are files holding the text esptool printed. Exit 0: ok; 1: mismatch or unreadable;
2: usage error.
"""
from __future__ import annotations

import argparse
import datetime
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SCHEMA = 1
# Fields compared against the device (all required in a record).
COMPARED = ("mac", "chip", "flash_manufacturer", "flash_device", "flash_size")
ANSI = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")
MAC_LINE = re.compile(r"^\s*MAC:\s+((?:[0-9a-fA-F]{2}:){5,7}[0-9a-fA-F]{2})\s*$", re.M)
CHIP_LINE = re.compile(r"^\s*Chip type:\s+(\S.*?)\s*$", re.M)
MANUF_LINE = re.compile(r"^\s*Manufacturer:\s+([0-9a-fA-F]{2})\s*$", re.M)
DEVICE_LINE = re.compile(r"^\s*Device:\s+([0-9a-fA-F]{4})\s*$", re.M)
SIZE_LINE = re.compile(r"^\s*Detected flash size:\s+(\S+)\s*$", re.M)
SHA256 = re.compile(r"^[0-9a-f]{64}$")


def parse_esptool_output(read_mac_text: str, flash_id_text: str) -> dict[str, str]:
    """Identity fields found in the output of `esptool read-mac` and `esptool flash-id`.
    A field that is not found is absent from the result (the comparison then fails closed)."""
    mac_text = ANSI.sub("", read_mac_text)
    flash_text = ANSI.sub("", flash_id_text)
    out: dict[str, str] = {}
    for key, rx, text in (("mac", MAC_LINE, mac_text),
                          ("flash_manufacturer", MANUF_LINE, flash_text), ("flash_device", DEVICE_LINE, flash_text),
                          ("flash_size", SIZE_LINE, flash_text)):
        m = rx.search(text)
        if m:
            out[key] = m.group(1).lower() if key in ("mac", "flash_manufacturer", "flash_device") else m.group(1)
    # The chip line is printed by both commands; they must agree when both are present.
    m1, m2 = CHIP_LINE.search(mac_text), CHIP_LINE.search(flash_text)
    disagree = bool(m1 and m2 and m1.group(1) != m2.group(1))
    if (m1 or m2) and not disagree:
        out["chip"] = (m1 or m2).group(1)
    return out


def compare(expected: dict, actual: dict) -> list[str]:
    """Names of the fields that differ or could not be read. Values are never returned."""
    problems = []
    for key in COMPARED:
        want, got = expected.get(key), actual.get(key)
        if not want:
            problems.append(f"{key}: missing in the record")
        elif got is None:
            problems.append(f"{key}: not read from the device")
        elif want != got:
            problems.append(f"{key}: differs")
    return problems


def record_problems(rec: object) -> list[str]:
    if not isinstance(rec, dict):
        return ["record is not a JSON object"]
    problems = []
    if rec.get("schema") != SCHEMA:
        problems.append(f"schema is not {SCHEMA}")
    for key in COMPARED:
        if not isinstance(rec.get(key), str) or not rec[key]:
            problems.append(f"{key}: missing or empty")
    sha = rec.get("image_sha256")
    if sha is not None and not (isinstance(sha, str) and SHA256.match(sha)):
        problems.append("image_sha256: not 64 lowercase hex digits")
    return problems


def inside_repo(path: Path) -> bool:
    try:
        path.resolve().relative_to(ROOT)
        return True
    except ValueError:
        return False


def load_record(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


def make_record(actual: dict[str, str], image_sha256: str | None = None, now: datetime.datetime | None = None) -> dict:
    rec = {"schema": SCHEMA, **{k: actual[k] for k in COMPARED},
           "created_utc": (now or datetime.datetime.now(datetime.timezone.utc)).strftime("%Y-%m-%dT%H:%M:%SZ")}
    if image_sha256:
        rec["image_sha256"] = image_sha256.lower()
    return rec


def cmd_write(a) -> int:
    actual = parse_esptool_output(Path(a.read_mac_output).read_text(encoding="utf-8", errors="replace"),
                                  Path(a.flash_id_output).read_text(encoding="utf-8", errors="replace"))
    missing = [k for k in COMPARED if k not in actual]
    if missing:
        print(f"device identity: not written, could not read: {', '.join(missing)}", file=sys.stderr)
        return 1
    out = Path(a.out)
    if inside_repo(out):
        print("device identity: refusing to write inside the repository (the record holds the chip's MAC address); "
              "choose a path outside it", file=sys.stderr)
        return 1
    if out.exists() and not a.force:
        print("device identity: the output file exists; pass --force to replace it", file=sys.stderr)
        return 1
    if a.image_sha256 and not SHA256.match(a.image_sha256.lower()):
        print("device identity: --image-sha256 is not 64 hex digits", file=sys.stderr)
        return 2
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(make_record(actual, a.image_sha256), indent=2) + "\n", encoding="utf-8")
    print("device identity: record written (values not shown)")
    return 0


def cmd_validate(a) -> int:
    try:
        rec = load_record(Path(a.record))
    except (OSError, ValueError) as e:
        print(f"device identity: record unreadable: {type(e).__name__}", file=sys.stderr)
        return 1
    problems = record_problems(rec)
    for p in problems:
        print(f"device identity: record problem: {p}", file=sys.stderr)
    if not problems:
        print("device identity: record valid; would compare " + ", ".join(COMPARED)
              + (", image_sha256" if rec.get("image_sha256") else ""))
    return 1 if problems else 0


def cmd_check(a) -> int:
    try:
        rec = load_record(Path(a.record))
    except (OSError, ValueError) as e:
        print(f"device identity: record unreadable: {type(e).__name__}", file=sys.stderr)
        return 1
    problems = record_problems(rec)
    actual = parse_esptool_output(Path(a.read_mac_output).read_text(encoding="utf-8", errors="replace"),
                                  Path(a.flash_id_output).read_text(encoding="utf-8", errors="replace"))
    if not problems:
        problems = compare(rec, actual)
    if not problems and rec.get("image_sha256") and a.expect_sha256 and rec["image_sha256"] != a.expect_sha256.lower():
        problems.append("image_sha256: the record's backup hash differs from -ExpectedSha256")
    for key in COMPARED:
        state = "MISMATCH" if any(p.startswith(f"{key}:") for p in problems) else "match"
        print(f"device identity: {key}: {state}")
    for p in problems:
        print(f"device identity: {p}", file=sys.stderr)
    print("device identity: " + ("FAIL (refusing to write)" if problems else "PASS (the chip is the one in the record)"))
    return 1 if problems else 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    w = sub.add_parser("write")
    w.add_argument("--out", required=True)
    w.add_argument("--read-mac-output", required=True)
    w.add_argument("--flash-id-output", required=True)
    w.add_argument("--image-sha256")
    w.add_argument("--force", action="store_true")
    w.set_defaults(fn=cmd_write)
    v = sub.add_parser("validate")
    v.add_argument("--record", required=True)
    v.set_defaults(fn=cmd_validate)
    c = sub.add_parser("check")
    c.add_argument("--record", required=True)
    c.add_argument("--read-mac-output", required=True)
    c.add_argument("--flash-id-output", required=True)
    c.add_argument("--expect-sha256")
    c.set_defaults(fn=cmd_check)
    args = ap.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
