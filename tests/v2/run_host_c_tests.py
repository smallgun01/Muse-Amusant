"""Builds and runs the Amusant v2 host C tests (tests/v2/*_test.c).

Needs a host C compiler: $CC, gcc, clang or cc on PATH. With none it prints
NOT RUN and exits 2 (nothing is installed by this script). A test that needs the git-ignored
SDK cache (.cache/v2/sdk, amusant_muse_test for cJSON) is SKIPPED with the reason when it is absent. The first output
line names the compiler and its version, so a log records which host compiler ran.

--cross-check compiles the same sources with the ESP-IDF target compiler
(xtensa-esp32s3-elf-gcc, after export.ps1) as a warning-free compile check.
That proves the code compiles, not that the tests pass: it cannot run them.
"""

from __future__ import annotations

import argparse
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
INCLUDE = ROOT / "components" / "amusant" / "include"
# The ESP-IDF-free sources (every test links all of them; the ESP bindings amusant_diag.c, amusant_ir_esp.c,
# amusant_ir_console.c, amusant_store_esp.c, amusant_muse_esp.c and amusant_tools_menu.c are not host code).
SOURCES = [ROOT / "components" / "amusant" / name for name in (
    "amusant_diag_format.c", "amusant_nec.c", "amusant_lease.c", "amusant_records.c", "amusant_ir.c", "amusant_broker.c",
    "amusant_store.c", "amusant_tools.c", "amusant_muse.c", "amusant_ir_presets.c", "amusant_ir_long.c", "amusant_ir_dump.c",
    "amusant_ir_ext_rx.c", "amusant_ir_ext_tx.c", "amusant_ir_sendcap.c", "amusant_ir_learn_long.c")]
# The Muse adapter parses and builds JSON: its test uses the SDK's own cJSON (the copy the device links).
CJSON_DIR = ROOT / ".cache" / "v2" / "sdk" / "esp32" / "managed_components" / "espressif__cjson" / "cJSON"
CJSON_TESTS = {"amusant_muse_test"}
# Tests that build the sources with the preset gate on (the other tests build them with it off, as the default image does).
PRESET_DEFINE = "-DCONFIG_AMUSANT_IR_PRESETS=1"
PRESET_TESTS = {"amusant_presets_test", "amusant_long_test", "amusant_ir_learn_long_test", "amusant_store_learn_long_test"}
LEARN_LONG_DEFINE = "-DCONFIG_AMUSANT_IR_LEARN_LONG=1"
LEARN_LONG_TESTS = {"amusant_ir_learn_long_test", "amusant_store_learn_long_test"}
# The raw dump test builds them with the dump gate on (CONFIG_AMUSANT_IR_RAW_DUMP); the others build with it off.
DUMP_DEFINE = "-DCONFIG_AMUSANT_IR_RAW_DUMP=1"
DUMP_TESTS = {"amusant_ir_dump_test"}
# The external receiver tests build them with the gate on (CONFIG_AMUSANT_IR_EXT_RX); the others build with it off.
EXT_RX_DEFINE = "-DCONFIG_AMUSANT_IR_EXT_RX=1"
EXT_RX_TESTS = {"amusant_ir_ext_rx_test", "amusant_tools_ext_rx_test"}
# The capture-only G10 dump test builds with both RAW_DUMP and EXT_RX on (AMUSANT_IR_EXT_DUMP).
EXT_DUMP_TESTS = {"amusant_ir_ext_dump_test"}
# The external emitter tests build them with the TX and RX gates and presets on (CONFIG_AMUSANT_IR_EXT_TX, EXT_RX, PRESETS).
EXT_TX_DEFINE = "-DCONFIG_AMUSANT_IR_EXT_TX=1"
EXT_TX_TESTS = {"amusant_ir_ext_tx_test"}
MUSE_JSON = ROOT / "components" / "amusant" / "amusant_muse_json.c"
TESTS = sorted((ROOT / "tests" / "v2").glob("*_test.c"))
STUBS = ROOT / "tests" / "v2" / "host_stubs"  # ESP-IDF header stand-ins for the board seam test only
BOARD_PATCH = ROOT / "patches" / "v2" / "0002-amusant-board-pmic-lock-ir-seam.patch"
BOARD_FILE = "esp32/components/muse/boards/board_m5stack_sticks3.c"
SEAM_BEGIN = "/* The codec owns the amp's desired state"   # first and last added lines of the host-testable part
SEAM_END = "/* Read-only snapshot of the PMIC registers"


def board_seam_source() -> str:
    """The real EXT_5V claim/release and amp-exclusion code of seam 0002 (added lines of the board file), cut out of the
    patch so tests/v2/board_rail_test.c runs it against a fake PMIC instead of a copy. Only the I2C and lock layer is faked."""
    spec = importlib.util.spec_from_file_location("v2_tools", ROOT / "scripts" / "v2" / "v2_tools.py")
    v2 = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(v2)
    added = "\n".join(v2.added_lines(v2.to_lf(BOARD_PATCH.read_bytes()).decode("utf-8"), BOARD_FILE))
    return added[added.index(SEAM_BEGIN):added.index(SEAM_END)]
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
        (Path(tmp) / "board_seam.inc").write_text(board_seam_source(), encoding="utf-8", newline="\n")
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
            defs = ([PRESET_DEFINE] if test.stem in PRESET_TESTS else []) + ([DUMP_DEFINE] if test.stem in DUMP_TESTS else []) \
                   + ([EXT_RX_DEFINE] if test.stem in EXT_RX_TESTS else []) \
                   + ([DUMP_DEFINE, EXT_RX_DEFINE] if test.stem in EXT_DUMP_TESTS else []) \
                   + ([EXT_RX_DEFINE, EXT_TX_DEFINE, PRESET_DEFINE] if test.stem in EXT_TX_TESTS else []) \
                   + ([EXT_RX_DEFINE, LEARN_LONG_DEFINE] if test.stem in LEARN_LONG_TESTS else [])
            cmd = [cc, *FLAGS, *defs, f"-I{INCLUDE}", f"-I{STUBS}", f"-I{tmp}", str(test), *map(str, SOURCES), *extra, "-o", str(exe)]
            print("+", " ".join(cmd))
            if subprocess.run(cmd).returncode != 0:
                failed += 1
                continue
            if subprocess.run([str(exe)]).returncode != 0:
                failed += 1
    print(f"host C tests: {len(TESTS)} test program(s), " + ("FAIL" if failed else "PASS")
          + (f" ({len(skipped)} skipped: {', '.join(skipped)})" if skipped else ""))
    return 1 if failed else 0


def run_cross() -> int:
    cc = shutil.which("xtensa-esp32s3-elf-gcc")
    if not cc:
        print("NOT RUN: xtensa-esp32s3-elf-gcc not on PATH (activate ESP-IDF first)")
        return 2
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / "board_seam.inc").write_text(board_seam_source(), encoding="utf-8", newline="\n")
        have_cjson = (CJSON_DIR / "cJSON.c").exists()
        if not have_cjson:
            print("SKIPPED: amusant_muse_json.c and amusant_muse_test.c need the git-ignored SDK cache for cJSON")
        for src in [*SOURCES, *([MUSE_JSON] if have_cjson else []), *[t for t in TESTS if have_cjson or t.stem not in CJSON_TESTS]]:
            obj = Path(tmp) / (src.stem + ".o")
            cmd = [cc, *FLAGS, PRESET_DEFINE, DUMP_DEFINE, EXT_RX_DEFINE, EXT_TX_DEFINE, "-mlongcalls", f"-I{INCLUDE}", f"-I{STUBS}", f"-I{tmp}", f"-I{CJSON_DIR}", "-c", str(src), "-o", str(obj)]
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
