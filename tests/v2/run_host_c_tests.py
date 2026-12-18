"""Builds and runs the Amusant v2 host C tests (tests/v2/*_test.c).

Needs a host C compiler: $CC, gcc, clang or cc on PATH. With none it prints
NOT RUN and exits 2 (nothing is installed by this script). The first output
line names the compiler and its version, so a log records which host compiler ran.

--cross-check compiles the same sources with the ESP-IDF target compiler
(xtensa-esp32s3-elf-gcc, after export.ps1) as a warning-free compile check.
That proves the code compiles, not that the tests pass: it cannot run them.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
INCLUDE = ROOT / "components" / "amusant" / "include"
# The ESP-IDF-free sources (every test links all of them; the ESP bindings amusant_diag.c, amusant_ir_esp.c
# and amusant_ir_console.c are not host code).
SOURCES = [ROOT / "components" / "amusant" / name for name in (
    "amusant_diag_format.c", "amusant_nec.c", "amusant_lease.c", "amusant_ir.c", "amusant_broker.c")]
TESTS = sorted((ROOT / "tests" / "v2").glob("*_test.c"))
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-Wformat=2", "-O1"]


def find_host_cc() -> str | None:
    for cand in [os.environ.get("CC"), "gcc", "clang", "cc"]:
        if cand and shutil.which(cand):
            return shutil.which(cand)
    return None


def run_host() -> int:
    cc = find_host_cc()
    if not cc:
        print("NOT RUN: no host C compiler ($CC, gcc, clang, cc) on PATH")
        return 2
    ver = subprocess.run([cc, "--version"], capture_output=True, text=True)
    print("host compiler:", cc, "|", (ver.stdout.splitlines() or ["?"])[0])
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for test in TESTS:
            exe = Path(tmp) / (test.stem + ".exe")
            cmd = [cc, *FLAGS, f"-I{INCLUDE}", str(test), *map(str, SOURCES), "-o", str(exe)]
            print("+", " ".join(cmd))
            if subprocess.run(cmd).returncode != 0:
                failed += 1
                continue
            if subprocess.run([str(exe)]).returncode != 0:
                failed += 1
    print(f"host C tests: {len(TESTS)} test program(s), " + ("FAIL" if failed else "PASS"))
    return 1 if failed else 0


def run_cross() -> int:
    cc = shutil.which("xtensa-esp32s3-elf-gcc")
    if not cc:
        print("NOT RUN: xtensa-esp32s3-elf-gcc not on PATH (activate ESP-IDF first)")
        return 2
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for src in [*SOURCES, *TESTS]:
            obj = Path(tmp) / (src.stem + ".o")
            cmd = [cc, *FLAGS, "-mlongcalls", f"-I{INCLUDE}", "-c", str(src), "-o", str(obj)]
            print("+", " ".join(cmd))
            if subprocess.run(cmd).returncode != 0:
                failed += 1
    print("target cross-compile check: " + ("FAIL" if failed else "PASS (compiled only, not executed)"))
    return 1 if failed else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cross-check", action="store_true")
    args = ap.parse_args()
    return run_cross() if args.cross_check else run_host()


if __name__ == "__main__":
    sys.exit(main())
