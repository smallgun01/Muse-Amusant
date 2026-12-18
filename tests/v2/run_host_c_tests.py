"""Builds and runs the Amusant v2 host C tests (tests/v2/*_test.c).

Needs a host C compiler: $CC, gcc, clang or cc on PATH. With none it prints
NOT RUN and exits 2 (nothing is installed by this script). A test that needs
the git-ignored SDK cache (.cache/v2/sdk, amusant_muse_test for cJSON) is
SKIPPED with the reason when the cache is absent (fresh clone, CI).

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
# The ESP-IDF-free sources (every test links all of them; the ESP bindings
# amusant_diag.c, amusant_ir_esp.c, amusant_ir_console.c, amusant_store_esp.c
# and amusant_tools_menu.c are not host code).
SOURCES = [ROOT / "components" / "amusant" / name for name in (
    "amusant_diag_format.c",)]
# The Muse adapter parses and builds JSON: its test uses the SDK's own cJSON (the copy the device links).
CJSON_DIR = ROOT / ".cache" / "v2" / "sdk" / "esp32" / "managed_components" / "espressif__cjson" / "cJSON"
CJSON_TESTS = {"amusant_muse_test"}
MUSE_JSON = ROOT / "components" / "amusant" / "amusant_muse_json.c"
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
    skipped: list[str] = []
    with tempfile.TemporaryDirectory() as tmp:
        for test in TESTS:
            exe = Path(tmp) / (test.stem + ".exe")
            extra: list[str] = []
            if test.stem in CJSON_TESTS:
                if not (CJSON_DIR / "cJSON.c").exists():
                    print(f"SKIPPED: {test.name} needs the git-ignored SDK cache "
                          f"({CJSON_DIR.relative_to(ROOT).as_posix()}); run Build-AmusantV2.ps1 -PrepareOnly")
                    skipped.append(test.stem)
                    continue
                cj = Path(tmp) / "cJSON.o"  # third-party code: compiled without our -Werror set
                if subprocess.run([cc, "-std=c11", "-O1", "-w", f"-I{CJSON_DIR}", "-c", str(CJSON_DIR / "cJSON.c"), "-o", str(cj)]).returncode != 0:
                    failed += 1
                    continue
                extra = [f"-I{CJSON_DIR}", str(MUSE_JSON), str(cj), "-lm"]
            cmd = [cc, *FLAGS, f"-I{INCLUDE}", str(test), *map(str, SOURCES), *extra, "-o", str(exe)]
            print("+", " ".join(cmd))
            if subprocess.run(cmd).returncode != 0:
                failed += 1
                continue
            if subprocess.run([str(exe)]).returncode != 0:
                failed += 1
    print("host C tests: " + ("FAIL" if failed else "PASS")
          + (f" ({len(skipped)} skipped: {', '.join(skipped)})" if skipped else ""))
    return 1 if failed else 0


def run_cross() -> int:
    cc = shutil.which("xtensa-esp32s3-elf-gcc")
    if not cc:
        print("NOT RUN: xtensa-esp32s3-elf-gcc not on PATH (activate ESP-IDF first)")
        return 2
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for src in [*SOURCES, *([MUSE_JSON] if MUSE_JSON.exists() else []), *TESTS]:
            obj = Path(tmp) / (src.stem + ".o")
            cmd = [cc, *FLAGS, "-mlongcalls", f"-I{INCLUDE}", f"-I{CJSON_DIR}", "-c", str(src), "-o", str(obj)]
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
