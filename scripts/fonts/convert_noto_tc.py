"""Run the pinned LVGL converter without embedding local filesystem paths."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import subprocess


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--node", type=Path, required=True)
    parser.add_argument("--converter", type=Path, required=True)
    parser.add_argument("--font", type=Path, required=True)
    parser.add_argument("--symbols", type=Path, required=True)
    args = parser.parse_args()

    font = args.font.resolve()
    symbols_path = args.symbols.resolve()
    converter = args.converter.resolve()
    node = args.node.resolve()
    work_dir = font.parent
    output_name = "muse_font_cjk_tc_16.c"
    symbols = symbols_path.read_text(encoding="utf-8")
    command = [
        str(node), str(converter),
        "--font", font.name,
        "--size", "16",
        "--bpp", "2",
        "--no-compress",
        "--no-kerning",
        "--symbols", symbols,
        "--format", "lvgl",
        "--lv-font-name", "muse_font_cjk_tc_16",
        "-o", output_name,
    ]
    subprocess.run(command, cwd=work_dir, check=True, env=os.environ.copy())
    output = work_dir / output_name
    generated = output.read_text(encoding="utf-8")
    if "muse_font_cjk_tc_16" not in generated:
        raise SystemExit("Generated source has the wrong LVGL font symbol")
    generated, includes = re.subn(
        r'#include\s+"lvgl/lvgl\.h"', '#include "lvgl.h"', generated, count=1
    )
    if includes != 1:
        raise SystemExit("Generated source did not contain the expected LVGL include")
    if re.search(r"\b[A-Za-z]:[\\/](?:Users|home)[\\/]|/(?:Users|home)/", generated):
        raise SystemExit("Generated source contains a local absolute path")
    output.write_text(generated, encoding="utf-8")
    print(f"Generated {output_name}: {output.stat().st_size} bytes")


if __name__ == "__main__":
    main()
