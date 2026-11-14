"""Compile and run the actual LVGL font lookup and Muse caption paging code."""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import tempfile


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--lvgl", type=Path, required=True)
    args = parser.parse_args()

    sdk = args.sdk.resolve()
    lvgl = args.lvgl.resolve()
    muse = sdk / "esp32/components/muse"
    test = Path(__file__).with_name("noto_tc_caption.c").resolve()
    sources = [
        test,
        lvgl / "src/font/lv_font.c",
        lvgl / "src/font/fmt_txt/lv_font_fmt_txt.c",
        lvgl / "src/font/lv_font_unscii_16.c",
        lvgl / "src/misc/lv_utils.c",
        lvgl / "src/stdlib/builtin/lv_string_builtin.c",
        muse / "muse_text.c",
        muse / "muse_chat_text.c",
        muse / "fonts/muse_font_cjk_tc_16.c",
    ]
    with tempfile.TemporaryDirectory(prefix="noto-tc-caption-") as temp:
        executable = Path(temp) / "caption-test"
        command = [
            args.cc, "-std=c11", "-D_DEFAULT_SOURCE=1",
            "-Werror=implicit-function-declaration", "-O1", "-Wall", "-Wextra",
            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
            "-DLV_CONF_SKIP=1", "-DLV_USE_FONT_PLACEHOLDER=1",
            "-DLV_FONT_UNSCII_16=1", "-DLV_LVGL_H_INCLUDE_SIMPLE=1",
            "-DCONFIG_MUSE_BOARD_SENSECAP_WATCHER=0",
            "-I", str(lvgl.parent), "-I", str(lvgl), "-I", str(muse),
            *(str(source) for source in sources), "-o", str(executable),
        ]
        subprocess.run(command, check=True)
        subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    main()

