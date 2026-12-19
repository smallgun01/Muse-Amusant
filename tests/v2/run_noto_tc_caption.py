"""v2 port of tests/run_noto_tc_caption.py: the unchanged v1 host regression
(tests/noto_tc_caption.c) compiled against the pinned candidate SDK's real LVGL font code
and caption pager (muse_text.c, muse_chat_text.c) and the generated Noto TC font from
scripts/v2/Prepare-NotoTcFont.ps1. Exit 0 = glyph lookup and pagination pass; exit 77 =
inputs missing (SDK cache or generated font), reported as SKIP by the unit-test wrapper.

Usage: python tests/v2/run_noto_tc_caption.py [--cc gcc]
"""
from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / ".cache" / "v2" / "sdk"
FONT = ROOT / ".cache" / "v2" / "fonts" / "muse_font_cjk_tc_16.c"
SKIP = 77


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cc", default="gcc")
    args = parser.parse_args()
    muse = SDK / "esp32" / "components" / "muse"
    lvgl = SDK / "esp32" / "managed_components" / "lvgl__lvgl"
    if not (muse / "muse_text.c").exists() or not (lvgl / "src" / "font" / "lv_font.c").exists() or not FONT.exists():
        print("skip: pinned SDK cache or generated Noto TC font missing")
        return SKIP
    sources = [
        ROOT / "tests" / "noto_tc_caption.c",
        lvgl / "src/font/lv_font.c",
        lvgl / "src/font/fmt_txt/lv_font_fmt_txt.c",
        lvgl / "src/font/lv_font_unscii_16.c",
        lvgl / "src/misc/lv_utils.c",
        lvgl / "src/stdlib/builtin/lv_string_builtin.c",
        muse / "muse_text.c",
        muse / "muse_chat_text.c",
        FONT,
        Path(__file__).with_name("host_lvgl_stubs.c"),
    ]
    with tempfile.TemporaryDirectory(prefix="noto-tc-caption-") as temp:
        exe = Path(temp) / "caption-test.exe"
        command = [
            args.cc, "-std=c11", "-D_DEFAULT_SOURCE=1", "-Werror=implicit-function-declaration", "-O1",
            "-Wall", "-Wextra", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
            "-DLV_CONF_SKIP=1", "-DLV_USE_FONT_PLACEHOLDER=1", "-DLV_FONT_UNSCII_16=1",
            "-DLV_LVGL_H_INCLUDE_SIMPLE=1", "-DCONFIG_MUSE_BOARD_SENSECAP_WATCHER=0",
            "-include", str(Path(__file__).with_name("host_strlcpy.h")),
            "-I", str(lvgl.parent), "-I", str(lvgl), "-I", str(muse),
            *(str(s) for s in sources), "-o", str(exe),
        ]
        subprocess.run(command, check=True)
        subprocess.run([str(exe)], check=True)
    print("noto-tc caption regression: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
