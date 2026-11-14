"""Report linked application size, partition headroom and static writable ELF."""

from __future__ import annotations

import argparse
import csv
from pathlib import Path
import struct


def elf_static_writable(path: Path) -> int:
    data = path.read_bytes()
    if data[:6] != b"\x7fELF\x01\x01":
        raise ValueError("Expected little-endian ELF32 firmware")
    shoff = struct.unpack_from("<I", data, 32)[0]
    entry_size, count, _ = struct.unpack_from("<HHH", data, 46)
    total = 0
    for index in range(count):
        header = struct.unpack_from("<IIIIIIIIII", data, shoff + index * entry_size)
        flags, size = header[2], header[5]
        if flags & 0x2 and flags & 0x1:  # SHF_ALLOC and SHF_WRITE; includes .bss
            total += size
    return total


def ota_capacity(path: Path) -> int:
    with path.open(encoding="utf-8", newline="") as stream:
        rows = csv.reader(line for line in stream if line.strip() and not line.lstrip().startswith("#"))
        matches = [row for row in rows if len(row) >= 5 and row[0].strip() == "ota_0" and row[1].strip() == "app"]
    if len(matches) != 1:
        raise ValueError("Expected exactly one ota_0 app partition")
    return int(matches[0][4].strip(), 0)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--variant", required=True)
    parser.add_argument("--app", type=Path, required=True)
    parser.add_argument("--elf", type=Path, required=True)
    parser.add_argument("--partitions", type=Path, required=True)
    args = parser.parse_args()

    app_bytes = args.app.stat().st_size
    capacity = ota_capacity(args.partitions)
    static_bytes = elf_static_writable(args.elf)
    if app_bytes > capacity:
        raise SystemExit(f"{args.variant}: app image exceeds ota_0 ({app_bytes} > {capacity})")
    print(
        f"| {args.variant} | {app_bytes:,} | {capacity - app_bytes:,} | "
        f"{static_bytes:,} |"
    )


if __name__ == "__main__":
    main()
