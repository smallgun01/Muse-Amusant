"""Create the pinned Big5 Han + Traditional Chinese auxiliary glyph list."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

from fontTools.ttLib import TTFont


FONT_REVISION = "f8d157532fbfaeda587e826d4cd5b21a49186f7c"
FONT_SHA256 = "dce08bd4fd91aa8aa76ed8fea4b694c2dfb8550f67871e326843212ddbeb88b4"
EXPECTED_HAN = 13_061
EXPECTED_AUXILIARY = 360
AUXILIARY_RANGES = (
    (0x3000, 0x3040),  # CJK punctuation
    (0x3100, 0x3130),  # Bopomofo
    (0x31A0, 0x31C0),  # Bopomofo Extended
    (0xFF00, 0xFFF0),  # Fullwidth forms
)


def big5_han() -> set[int]:
    codepoints: set[int] = set()
    for lead in range(0x81, 0xFF):
        for trail in (*range(0x40, 0x7F), *range(0xA1, 0xFF)):
            try:
                decoded = bytes((lead, trail)).decode("big5")
            except UnicodeDecodeError:
                continue
            if len(decoded) == 1 and 0x4E00 <= ord(decoded) <= 0x9FFF:
                codepoints.add(ord(decoded))
    return codepoints


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--font", type=Path, required=True)
    parser.add_argument("--symbols", type=Path, required=True)
    parser.add_argument("--manifest", type=Path)
    args = parser.parse_args()

    font_path = args.font.resolve()
    digest = hashlib.sha256(font_path.read_bytes()).hexdigest()
    if digest != FONT_SHA256:
        raise SystemExit(f"Noto font SHA-256 mismatch: {digest}")

    supported = set(TTFont(font_path, lazy=True).getBestCmap())
    han = big5_han() & supported
    auxiliary = {
        cp
        for start, stop in AUXILIARY_RANGES
        for cp in range(start, stop)
        if cp in supported and cp not in han
    }
    if len(han) != EXPECTED_HAN or len(auxiliary) != EXPECTED_AUXILIARY:
        raise SystemExit(
            "Unexpected subset coverage: "
            f"{len(han)} Big5 Han / {len(auxiliary)} auxiliary glyphs"
        )

    codepoints = sorted(han | auxiliary)
    args.symbols.parent.mkdir(parents=True, exist_ok=True)
    args.symbols.write_text("".join(map(chr, codepoints)), encoding="utf-8")
    manifest = {
        "source_revision": FONT_REVISION,
        "source_sha256": digest,
        "size_px": 16,
        "bpp": 2,
        "han": len(han),
        "auxiliary": len(auxiliary),
        "total": len(codepoints),
        "missing_big5_han": len(big5_han() - supported),
    }
    if args.manifest:
        args.manifest.parent.mkdir(parents=True, exist_ok=True)
        args.manifest.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(manifest, sort_keys=True))


if __name__ == "__main__":
    main()
