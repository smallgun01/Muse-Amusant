"""Compile-only check of Amusant ESP-side sources between builds (lean policy).

Reuses the exact compiler command lines of the last real build
(<sdk>/esp32/build-amusant-v2/compile_commands.json, any v2 variant) and
compiles the overlay sources and the patched upstream seam files with the
IDF target compiler, passing the feature symbols that build's sdkconfig.h
lacks as -D flags. It proves the code compiles for the target with the real
include paths and warning flags; it does not link, size or run anything and
does not replace the gate builds. Windows only (CommandLineToArgvW), like
the build entry. Nothing here touches a device or a network.

Run: python scripts/v2/compile_check.py
"""

from __future__ import annotations

import ctypes
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / ".cache" / "v2" / "sdk" / "esp32"
CC_JSON = SDK / "build-amusant-v2" / "compile_commands.json"
IDF = Path(os.environ.get("IDF_PATH", r"C:\esp\v6.0.3\esp-idf"))
INC = (ROOT / "components" / "amusant" / "include").as_posix()
NVS_INC = (IDF / "components" / "nvs_flash" / "include").as_posix()
# cJSON of the pinned SDK (managed component, as the device links it): a build tree without the Muse gate links no
# cJSON (CMakeLists.txt), so its compile command lacks the path.
CJSON_INC = (SDK / "managed_components" / "espressif__cjson" / "cJSON").as_posix()
ALL_ON = ("-DCONFIG_AMUSANT=1 -DCONFIG_AMUSANT_DIAG=1 -DCONFIG_AMUSANT_IR=1 -DCONFIG_AMUSANT_IR_BENCH=1 "
          "-DCONFIG_AMUSANT_IR_STORE=1 -DCONFIG_AMUSANT_TOOLS=1 -DCONFIG_AMUSANT_IR_MUSE=1")
COMPONENT_SOURCES = ("amusant_diag_format.c", "amusant_diag.c", "amusant_store.c", "amusant_store_esp.c",
                     "amusant_tools.c", "amusant_tools_menu.c", "amusant_ir_esp.c", "amusant_ir_console.c",
                     "amusant_nec.c", "amusant_lease.c", "amusant_records.c", "amusant_ir.c", "amusant_broker.c",
                     "amusant_muse.c", "amusant_muse_json.c",
                     "amusant_muse_esp.c")
# (compile-command template, path under the SDK project) of the upstream files the seam patches touch.
SEAM_FILES = (("main/muse_glue.c", "main/muse_glue.c"), ("muse/muse_menu.c", "components/muse/muse_menu.c"),
              ("main/owner_data.c", "main/owner_data.c"), ("main/app.c", "main/app.c"),
              ("main/noise_control.cpp", "main/noise_control.cpp"))


def argv_w(cmd: str) -> list[str]:
    """The command line split as Windows (and ninja's cmd /C) splits it."""
    f = ctypes.windll.shell32.CommandLineToArgvW
    f.restype = ctypes.POINTER(ctypes.c_wchar_p)
    n = ctypes.c_int()
    p = f(ctypes.c_wchar_p(cmd), ctypes.byref(n))
    return [p[i] for i in range(n.value)]


def defined_in_build(name: str) -> bool:
    hdr = SDK / "build-amusant-v2" / "config" / "sdkconfig.h"
    return hdr.exists() and re.search(rf"^#define {name}\b", hdr.read_text(encoding="utf-8"), re.M) is not None


def compile_one(cc: list[dict], template: str, src: str, extra: str) -> bool:
    e = next((x for x in cc if x["file"].replace("\\", "/").endswith(template)), None)
    if e is None:
        print(f"FAIL: no compile command for {template} in {CC_JSON}")
        return False
    exe, rest = e["command"].split(" ", 1)
    out = (Path(tempfile.gettempdir()) / (Path(src).stem + ".amusant-check.o")).as_posix()
    rest = re.sub(r"-o \S+", lambda m: f"-o {out}", rest)
    rest = re.sub(r"-c \S+", lambda m: f"-c {src}", rest)
    r = subprocess.run(argv_w(f"{exe} {extra} {rest}"), cwd=e["directory"], capture_output=True, text=True)
    own = [l for l in r.stderr.splitlines() if ("error" in l or "warning:" in l) and "deprecated" not in l]
    status = "FAIL" if r.returncode else ("WARN" if own else "OK")
    note = f" ({len(r.stderr.splitlines())} lines of upstream deprecation warnings)" if r.stderr.strip() and not own else ""
    print(f"{status}: {Path(src).name} [{extra.count('-D')} -D]{note}")
    for line in (own or r.stderr.splitlines()[-20:] if r.returncode else own)[:20]:
        print("   ", line)
    return r.returncode == 0


def main() -> int:
    if not CC_JSON.exists():
        print(f"NOT RUN: {CC_JSON} missing (no earlier v2 build)")
        return 2
    cc = json.loads(CC_JSON.read_text(encoding="utf-8"))
    # Only symbols the build's sdkconfig.h does not define (no redefinition).
    on = " ".join(d for d in ALL_ON.split() if not defined_in_build(d[2:].split("=")[0]))
    ok = True
    for name in COMPONENT_SOURCES:
        ok &= compile_one(cc, "amusant/amusant_diag.c", (ROOT / "components" / "amusant" / name).as_posix(),
                          f"{on} -I{INC} -I{NVS_INC} -I{CJSON_INC}")
    for template, rel in SEAM_FILES:
        src = (SDK / rel).as_posix()
        ok &= compile_one(cc, template, src, f"{on} -I{INC}")  # features on
        ok &= compile_one(cc, template, src, "")               # as the build's own config
    print("compile check: " + ("PASS (compiled only; not linked, sized or run)" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
