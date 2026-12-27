"""Amusant v2 build helpers (stdlib only).

Used by scripts/v2/Build-AmusantV2.ps1 and tests/v2/test_v2_tooling.py.

  lf IN OUT                      LF-normalize a patch copy; prints its SHA-256
  check-sdk-tree --root SDK [--patch LF ...] [--allow-untracked PREFIX ...]
  applied-prefix --root SDK [--patch LF ...] [--allow-untracked PREFIX ...]
  check-config --variant V --sdkconfig F
  report --variant V --build-dir D --partitions CSV --out JSON --nm NM [--lock F]

Nothing here talks to a device or a network.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANIFEST_PATH = ROOT / "config" / "v2" / "sources.json"
SLOT_TARGET_FREE = 512 * 1024  # requirement 2.3: at least 512 KiB free app-slot capacity
SIG_BLOCK_SIZE = 4096
SIG_MAGIC = 0xE7  # Secure Boot v2 signature block magic byte
SIG_VERSION_RSA = 0x02
# ets_secure_boot_sig_block_t (ESP-IDF v6.0.3 esp_rom esp32s3/rom/secure_boot.h): magic, version,
# 2 reserved, image_digest[32], RSA-3072 key (776), signature[384], block_crc, 16 padding = 1216 B.
SIG_DIGEST_OFF = 4
SIG_CRC_OFF = 1196
REPORT_SCHEMA = 12  # 2: signature CRC/digest checks; 3: rmt / amusant_ir symbol counts and the amusant.ir word (IR core);
                    # 4: store / tools symbol counts; 5: Muse command counts and words, device guide size;
                    # 6: companion symbol counts and the tts provisioning words;
                    # 7: curated transmit preset symbol count (CONFIG_AMUSANT_IR_PRESETS)
                    # 8: raw IR dump symbol count (CONFIG_AMUSANT_IR_RAW_DUMP)
                    # 9: external IR receiver symbol count (CONFIG_AMUSANT_IR_EXT_RX)
                    # 10: capture-only external raw dump symbol count (AMUSANT_IR_EXT_DUMP)
                    # 11: external IR emitter (CONFIG_AMUSANT_IR_EXT_TX) and sendcap (AMUSANT_IR_SENDCAP) symbol counts
                    # 12: learned long-frame decoder (CONFIG_AMUSANT_IR_LEARN_LONG) symbol count


# --------------------------------------------------------------------------- patches

def to_lf(data: bytes) -> bytes:
    """CRLF -> LF only. A lone CR is content and is kept."""
    return data.replace(b"\r\n", b"\n")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def patch_files(patch_text: str) -> list[str]:
    """Paths (without a/ b/ prefix) that a git patch touches."""
    files = []
    for line in patch_text.splitlines():
        m = re.match(r"^diff --git a/(\S+) b/(\S+)$", line)
        if m:
            files.append(m.group(2))
    return files


def added_lines(patch_text: str, path: str) -> list[str]:
    """Added lines ('+' stripped) of one file in a git patch."""
    out, current = [], None
    for line in patch_text.splitlines():
        m = re.match(r"^diff --git a/(\S+) b/(\S+)$", line)
        if m:
            current = m.group(2)
            continue
        if current == path and line.startswith("+") and not line.startswith("+++"):
            out.append(line[1:])
    return out


# --------------------------------------------------------------------------- SDK tree guard

def _git(root: Path, *args: str, env: dict | None = None) -> subprocess.CompletedProcess:
    # core.autocrlf=false per call: compare bytes as checked out, without changing any git config.
    return subprocess.run(["git", "-c", "core.autocrlf=false", "-C", str(root), *args],
                          capture_output=True, text=True, env=env)


def is_allowed_untracked(path: str, allowed_prefixes: list[str]) -> bool:
    """True if an untracked path lies under one of the allowed directory prefixes."""
    for prefix in allowed_prefixes:
        p = prefix.rstrip("/") + "/"
        if path == prefix.rstrip("/") or path.startswith(p):
            return True
    return False


def sdk_tree_problems(root: Path, patches_lf: list[Path], allowed_untracked: list[str]) -> list[str]:
    """Content check of the SDK checkout: the working tree must equal HEAD with exactly
    the given (LF) seam patches applied, byte for byte, and hold no untracked,
    non-ignored file outside the allowed prefixes. Returns problems (empty = clean).

    The expected tree is built in a throw-away index (GIT_INDEX_FILE): HEAD, then
    `git apply --cached` of each patch. `git diff` of the working tree against that
    index then lists every file whose content differs (foreign hunks in a seam file
    included). Nothing in the checkout or its real index is changed."""
    problems: list[str] = []
    with tempfile.TemporaryDirectory() as tmp:
        env = dict(os.environ, GIT_INDEX_FILE=str(Path(tmp) / "expected.index"))
        r = _git(root, "read-tree", "HEAD", env=env)
        if r.returncode != 0:
            return [f"git read-tree HEAD failed: {r.stderr.strip()}"]
        for patch in patches_lf:
            r = _git(root, "apply", "--cached", str(patch), env=env)
            if r.returncode != 0:
                return [f"seam patch {Path(patch).name} does not apply to HEAD: {r.stderr.strip()}"]
        _git(root, "update-index", "-q", "--refresh", env=env)  # stat-only differences are not changes
        r = _git(root, "diff", "--name-status", "--no-renames", env=env)
        if r.returncode != 0:
            return [f"git diff failed: {r.stderr.strip()}"]
        for line in r.stdout.splitlines():
            if line.strip():
                status, _, path = line.partition("\t")
                problems.append(f"tracked file differs from HEAD + seam patches: {status} {path}")
        # Untracked is judged against the expected index too: a file a seam patch creates
        # (companion patches add new sources) is expected, not foreign.
        r = _git(root, "ls-files", "--others", "--exclude-standard", env=env)
        if r.returncode != 0:
            return problems + [f"git ls-files failed: {r.stderr.strip()}"]
        for path in r.stdout.splitlines():
            if path and not is_allowed_untracked(path, allowed_untracked):
                problems.append(f"untracked file: {path}")
    return problems


def applied_prefix(root: Path, patches_lf: list[Path], allowed_untracked: list[str]) -> int:
    """Number k of leading seam patches applied: the checkout equals HEAD plus
    patches[:k] exactly (sdk_tree_problems). Stacked patches touching the same
    file (0001 and 0003 in main/muse_glue.c) cannot be detected one by one with
    `git apply --reverse --check`, so whole prefixes are compared. -1 if the
    checkout matches no prefix (someone's work: the caller must not touch it)."""
    for k in range(len(patches_lf), -1, -1):
        if not sdk_tree_problems(root, patches_lf[:k], allowed_untracked):
            return k
    return -1


# --------------------------------------------------------------------------- sdkconfig

def parse_sdkconfig(text: str) -> dict[str, str]:
    """CONFIG_X=value -> {'CONFIG_X': 'value'}; '# CONFIG_X is not set' -> 'n'."""
    values: dict[str, str] = {}
    for raw in text.splitlines():
        line = raw.strip()
        m = re.match(r"^(CONFIG_[A-Za-z0-9_]+)=(.*)$", line)
        if m:
            values[m.group(1)] = m.group(2)
            continue
        m = re.match(r"^# (CONFIG_[A-Za-z0-9_]+) is not set$", line)
        if m:
            values[m.group(1)] = "n"
    return values


def normalized_sdkconfig(text: str) -> str:
    """Settings only (no comments except 'is not set', no blank lines), LF, sorted."""
    v = parse_sdkconfig(text)
    return "".join(f"{k}={v[k]}\n" for k in sorted(v))


def is_on(cfg: dict[str, str], key: str) -> bool:
    return cfg.get(key) == "y"


COMMON_REQUIRED = {
    "CONFIG_MUSE_BOARD_M5STACK_STICKS3": "y",
    "CONFIG_ESPTOOLPY_FLASHSIZE_8MB": "y",
    "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME": '"partitions_muse_8mb.csv"',
    "CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES": "y",
}
COMMON_FORBIDDEN_ON = [
    "CONFIG_SECURE_BOOT",            # hardware Secure Boot: never enabled here
    "CONFIG_SECURE_FLASH_ENC_ENABLED",
    "CONFIG_MUSE_WASM_APPS",         # WAMR runtime: G4 only
    "CONFIG_MUSE_GADGET_BLE_HID",    # BLE HID: G4 only
]


SUPPORTED_MANIFEST_SCHEMA = 1  # config/v2/sources.json "schema"; changing it changes this tool, the build script and the tests together


def load_manifest(path: Path = MANIFEST_PATH) -> dict:
    manifest = json.loads(path.read_text(encoding="utf-8"))
    if manifest.get("schema") != SUPPORTED_MANIFEST_SCHEMA:
        raise ValueError(f"{path.name}: schema {manifest.get('schema')!r} is not supported (this tool reads schema "
                         f"{SUPPORTED_MANIFEST_SCHEMA}); see docs/v2/build-baseline.md, Changing a pin")
    return manifest


def variant_symbols(manifest: dict, variant: str, root: Path = ROOT) -> list[str]:
    """CONFIG_AMUSANT* symbols a variant turns on: the =y entries of its extra_defaults overlays, in manifest
    order, later files overriding earlier ones. config/v2/sources.json is the only place a variant is declared."""
    state: dict[str, str] = {}
    for rel in manifest["variants"][variant]["extra_defaults"]:
        state.update(parse_sdkconfig((root / rel).read_text(encoding="utf-8")))
    return sorted(k for k, v in state.items() if k.startswith("CONFIG_AMUSANT") and v == "y")


MANIFEST_SPECS = load_manifest()["variants"]
MANIFEST_VARIANTS = tuple(MANIFEST_SPECS)
# Amusant symbols that must be on, per overlay variant (every other CONFIG_AMUSANT* off). Derived, not typed.
V2_VARIANT_SYMBOLS = {name: variant_symbols(load_manifest(), name) for name in MANIFEST_VARIANTS
                      if load_manifest()["variants"][name]["overlay_component"]}
DIAG_SYMBOL = "CONFIG_AMUSANT_DIAG"
IR_SYMBOL = "CONFIG_AMUSANT_IR"


def variants_with(symbol: str) -> tuple[str, ...]:
    """The variants whose overlay files turn `symbol` on (derived from the manifest, never typed)."""
    return tuple(name for name, symbols in V2_VARIANT_SYMBOLS.items() if symbol in symbols)


IR_VARIANTS = variants_with(IR_SYMBOL)


def pinned_off_by(symbol: str, manifest: dict = None, root: Path = ROOT) -> list[str]:
    """Symbols that an overlay turning `symbol` on pins to off explicitly ("# CONFIG_X is not set"), derived from the
    manifest's overlay files. For the IR overlay these are the measurement-image rules: the 5 V rail stays refused and
    RMT code stays out of IRAM. The overlay is the one place they are written; this tool and the tests read them."""
    manifest = manifest or load_manifest()
    keys: set[str] = set()
    for spec in manifest["variants"].values():
        for rel in spec["extra_defaults"]:
            cfg = parse_sdkconfig((root / rel).read_text(encoding="utf-8"))
            if cfg.get(symbol) == "y":
                keys |= {k for k, v in cfg.items() if v == "n"}
    return sorted(keys)


# Scope: the variants whose overlay turns CONFIG_AMUSANT_IR on (IR_VARIANTS). Every other variant rejects the same
# symbols through the exact Amusant symbol set it must have (check_config).
IR_ON_MUST_BE_OFF = pinned_off_by(IR_SYMBOL)
TOOLS_VARIANTS = variants_with("CONFIG_AMUSANT_TOOLS")
MUSE_VARIANTS = variants_with("CONFIG_AMUSANT_IR_MUSE")
# Native tools use the menu's own labels, never the app view (and so never WAMR). The tools overlay pins the app view
# off; every v2 variant rejects it, so neither the "Run apps"/"Apps" menu rows nor a WAMR dependency can appear.
V2_FORBIDDEN_ON = pinned_off_by("CONFIG_AMUSANT_TOOLS")
COMPANION_SYMBOL = "CONFIG_AMUSANT_COMPANION"
COMPANION_VARIANTS = variants_with(COMPANION_SYMBOL)
def required_by(symbol: str, manifest: dict = None, root: Path = ROOT) -> dict[str, str | None]:
    """Non-Amusant sdkconfig values that an overlay turning `symbol` on sets (the companion overlay: the v1 CJK caption
    baseline). Derived from the manifest's overlay files, never typed: `y` wants "y", `n` or "is not set" wants None
    (the key must not be on), anything else wants that exact value."""
    manifest = manifest or load_manifest()
    want: dict[str, str | None] = {}
    for spec in manifest["variants"].values():
        for rel in spec["extra_defaults"]:
            cfg = parse_sdkconfig((root / rel).read_text(encoding="utf-8"))
            if cfg.get(symbol) == "y":
                want.update({k: (None if v == "n" else v) for k, v in cfg.items() if not k.startswith("CONFIG_AMUSANT")})
    return want
COMPANION_REQUIRED = required_by(COMPANION_SYMBOL)
PRESETS_SYMBOL = "CONFIG_AMUSANT_IR_PRESETS"
RAIL_SYMBOL = "CONFIG_AMUSANT_IR_RAIL_ALLOWED"
EXT_RX_SYMBOL = "CONFIG_AMUSANT_IR_EXT_RX"
EXT_TX_SYMBOL = "CONFIG_AMUSANT_IR_EXT_TX"
LEARN_LONG_SYMBOL = "CONFIG_AMUSANT_IR_LEARN_LONG"


def check_config(cfg: dict[str, str], variant: str) -> list[str]:
    """Returns a list of problems (empty = pass)."""
    problems = []
    for key, want in COMMON_REQUIRED.items():
        if cfg.get(key) != want:
            problems.append(f"{key} is {cfg.get(key)!r}, want {want!r}")
    for key in COMMON_FORBIDDEN_ON:
        if is_on(cfg, key):
            problems.append(f"{key}=y is not allowed")
    token = cfg.get("CONFIG_GADGET_SDK_TOKEN")
    if token not in (None, '""'):
        problems.append("CONFIG_GADGET_SDK_TOKEN must be empty (tokens are provisioned at runtime)")
    amusant_keys = sorted(k for k in cfg if k.startswith("CONFIG_AMUSANT"))
    spec = MANIFEST_SPECS.get(variant)
    if spec is not None and not spec["overlay_component"]:   # the pristine candidate: no overlay, no Amusant symbol
        if amusant_keys:
            problems.append(f"{variant} build has Amusant symbols: {amusant_keys}")
    elif variant in V2_VARIANT_SYMBOLS:
        if "CONFIG_AMUSANT" not in cfg:
            problems.append("Amusant Kconfig not loaded (component missing?)")
        if is_on(cfg, "CONFIG_HOMEHUB_OTA_ENABLED"):
            problems.append("CONFIG_HOMEHUB_OTA_ENABLED must be off in v2 builds")
        on = [k for k in amusant_keys if is_on(cfg, k)]
        want_on = V2_VARIANT_SYMBOLS[variant]
        if sorted(on) != sorted(want_on):
            problems.append(f"Amusant symbols on: {on}, want {want_on}")
        if IR_SYMBOL in want_on:
            for key in IR_ON_MUST_BE_OFF:
                if key in want_on:
                    continue   # a variant may turn on only a switch its own overlay set declares (BetaRail: the rail)
                if is_on(cfg, key):
                    problems.append(f"{key}=y is not allowed in the {variant} variant")
        for key in V2_FORBIDDEN_ON:
            if is_on(cfg, key):
                problems.append(f"{key}=y is not allowed in v2 variants (native tools use the menu)")
        # Kconfig: AMUSANT_IR_PRESETS depends on AMUSANT_IR_RAIL_ALLOWED (the presets and the long-frame encoder exist
        # only where the 5 V rail may be switched on, BetaRail). Checked here too, whatever the variant.
        if is_on(cfg, PRESETS_SYMBOL) and not is_on(cfg, RAIL_SYMBOL):
            problems.append(f"{PRESETS_SYMBOL}=y needs {RAIL_SYMBOL}=y (presets are BetaRail only)")
        # Kconfig: AMUSANT_IR_EXT_RX depends on AMUSANT_IR_RAIL_ALLOWED too (the external receiver gate is BetaRail only,
        # design 8.11). Which variants may turn it on is the exact symbol set above: the rail overlay's.
        if is_on(cfg, EXT_RX_SYMBOL) and not is_on(cfg, RAIL_SYMBOL):
            problems.append(f"{EXT_RX_SYMBOL}=y needs {RAIL_SYMBOL}=y (the external receiver is BetaRail only)")
        # Kconfig: AMUSANT_IR_EXT_TX depends on AMUSANT_IR_RAIL_ALLOWED too (the external emitter gate is BetaRail only, design 8.9
        # and 8.11). Which variants may turn it on is the exact symbol set above: the rail overlay's.
        if is_on(cfg, EXT_TX_SYMBOL) and not is_on(cfg, RAIL_SYMBOL):
            problems.append(f"{EXT_TX_SYMBOL}=y needs {RAIL_SYMBOL}=y (the external emitters are BetaRail only)")
        # Kconfig: AMUSANT_IR_LEARN_LONG depends on AMUSANT_IR_EXT_RX && AMUSANT_IR_STORE (task 24, design 11.7).
        if is_on(cfg, LEARN_LONG_SYMBOL):
            if not is_on(cfg, EXT_RX_SYMBOL):
                problems.append(f"{LEARN_LONG_SYMBOL}=y needs {EXT_RX_SYMBOL}=y (learned long frames require external RX)")
            if not is_on(cfg, "CONFIG_AMUSANT_IR_STORE"):
                problems.append(f"{LEARN_LONG_SYMBOL}=y needs CONFIG_AMUSANT_IR_STORE=y (learned long frames require the store)")
        if COMPANION_SYMBOL in want_on:
            for key, want in COMPANION_REQUIRED.items():
                got = cfg.get(key)
                if (want is None and is_on(cfg, key)) or (want is not None and got != want):
                    problems.append(f"{key} is {got!r}, the companion variants want {want if want else 'unset'!r}")
    else:
        problems.append(f"unknown variant {variant}")
    return problems


# --------------------------------------------------------------------------- image / partitions

def partition_size(csv_text: str, name: str) -> int:
    rows = csv.reader(l for l in csv_text.splitlines() if l.strip() and not l.lstrip().startswith("#"))
    sizes = [int(r[4].strip(), 0) for r in rows if len(r) >= 5 and r[0].strip() == name]
    if len(sizes) != 1:
        raise ValueError(f"expected exactly one {name} partition")
    return sizes[0]


def signature_block(image: bytes) -> dict:
    """Describes a trailing Secure Boot v2 (RSA) signature sector, if present.

    Checked without the key: magic and version of the first block, its CRC32 over
    the first 1196 bytes (as esp_secure_boot_verify_sbv2_signature_block does), and
    that its image_digest equals SHA-256 of everything before the sector (the
    4 KiB-padded unsigned image, as espsecure signs it). The RSA signature itself
    is not verified here."""
    info = {"aligned_4k": len(image) % SIG_BLOCK_SIZE == 0, "present": False,
            "crc_ok": False, "digest_ok": False}
    if len(image) >= 2 * SIG_BLOCK_SIZE and info["aligned_4k"]:
        blk = image[-SIG_BLOCK_SIZE:]
        info["present"] = blk[0] == SIG_MAGIC and blk[1] == SIG_VERSION_RSA
        info["magic"] = blk[0]
        info["version"] = blk[1]
        stored_crc = struct.unpack_from("<I", blk, SIG_CRC_OFF)[0]
        info["crc_ok"] = info["present"] and stored_crc == (zlib.crc32(blk[:SIG_CRC_OFF]) & 0xFFFFFFFF)
        digest = hashlib.sha256(image[:-SIG_BLOCK_SIZE]).digest()
        info["digest_ok"] = info["present"] and blk[SIG_DIGEST_OFF:SIG_DIGEST_OFF + 32] == digest
    return info


def signature_problems(sig: dict) -> list[str]:
    problems = []
    if not sig.get("aligned_4k"):
        problems.append("signed image is not 4 KiB aligned")
    if not sig.get("present"):
        problems.append("no Secure Boot v2 RSA signature sector at the end of the app image")
    else:
        if not sig.get("crc_ok"):
            problems.append("signature block CRC32 mismatch")
        if not sig.get("digest_ok"):
            problems.append("signature block image digest does not match the image")
    return problems


def slot_report(image_len: int, slot: int) -> dict:
    free = slot - image_len
    return {
        "app_bytes": image_len,
        "slot_bytes": slot,
        "free_bytes": free,
        "free_kib": round(free / 1024, 1),
        "free_pct": round(100.0 * free / slot, 1),
        "meets_512kib_target": free >= SLOT_TARGET_FREE,
        "fits": free >= 0,
    }


def elf_static_writable(data: bytes) -> int:
    if data[:6] != b"\x7fELF\x01\x01":
        raise ValueError("expected little-endian ELF32")
    shoff = struct.unpack_from("<I", data, 32)[0]
    entsize, count = struct.unpack_from("<HH", data, 46)
    total = 0
    for i in range(count):
        hdr = struct.unpack_from("<IIIIIIIIII", data, shoff + i * entsize)
        if hdr[2] & 0x2 and hdr[2] & 0x1:  # SHF_ALLOC | SHF_WRITE (.data, .bss)
            total += hdr[5]
    return total


SYMBOL_PATTERNS = {
    "amusant": re.compile(r"^amusant_"),
    "wamr": re.compile(r"^(wasm_runtime_|wasm_|aot_|wamr_)"),
    "hid": re.compile(r"(^|_)(hid|hogp)(_|$)", re.IGNORECASE),
    # The IR service, its board seam and the RMT driver must link only with CONFIG_AMUSANT_IR.
    "amusant_ir": re.compile(r"^amusant_(ir|nec|lease|broker|board|record)_"),
    "rmt": re.compile(r"^rmt_"),
    # The IR store (and its owner-wipe hook) and the Tools pages link only with their gates.
    "amusant_store": re.compile(r"^amusant_(store|owner)_"),
    "amusant_tools": re.compile(r"^amusant_tools_"),
    # The curated transmit presets (table and accessors) and the built-in long-frame table and encoder runner
    # (amusant_ir_long.c) link only with CONFIG_AMUSANT_IR_PRESETS.
    "amusant_presets": re.compile(r"^amusant_(preset|long)_"),
    # The raw IR timing dump (formatter, session, broker action hook) links only with CONFIG_AMUSANT_IR_RAW_DUMP.
    "amusant_ir_dump": re.compile(r"^amusant_ir_(dump_|set_dump_)"),
    # The external IR receiver (GPIO10 ownership layer, the service's external learn begin, the bench level accessor) links
    # only with CONFIG_AMUSANT_IR_EXT_RX; capture-only external raw dump links separately (AMUSANT_IR_EXT_DUMP, schema 10).
    "amusant_ir_ext_rx": re.compile(r"^amusant_ir_(ext_rx_|ext_learn_|esp_ext_)"),
    "amusant_ir_ext_dump": re.compile(r"^amusant_ir_ext_dump_"),
    # The external IR emitters (GPIO9 ownership layer, ESP pin ops, send-time sampler, bench report, board vout5 sample)
    # link only with CONFIG_AMUSANT_IR_EXT_TX; sendcap links separately when both EXT_TX and EXT_RX are on (schema 11).
    "amusant_ir_ext_tx": re.compile(r"^amusant_(ir_ext_tx_|tx_sampler_|tx_report_|tx_gap_|ir_esp_tx_|ir_bench_tx_|board_vout5_)"),
    "amusant_ir_sendcap": re.compile(r"^amusant_(sendcap_|ir_sendcap)"),
    # Learned long-frame decoder (task 24, schema 12). Uses amusant_learnlong_ to stay disjoint from amusant_ir_ and amusant_long_.
    "amusant_ir_learn_long": re.compile(r"^amusant_learnlong_"),
    # The Muse command core, its cJSON adapter and its ESP binding link only with CONFIG_AMUSANT_IR_MUSE.
    "amusant_muse": re.compile(r"^amusant_muse_"),
    # The ported companion patches. Each links only with its gate (companion variants only).
    "companion_eleven": re.compile(r"^muse_eleven_"),
    "companion_hedgehog": re.compile(r"^(HEDGEHOG_|hedgehog_|muse_pixel_render_hedgehog)"),
    "companion_tc_font": re.compile(r"^muse_font_cjk_tc_16"),
    "companion_lifecycle": re.compile(r"^muse_hatch_turn_audio_active$"),
}
COMPANION_KEYS = ("companion_eleven", "companion_hedgehog", "companion_tc_font", "companion_lifecycle")
# Wired provisioning words of the optional ElevenLabs path: in the image only with its gate.
COMPANION_WORDS = (b"tts.set=", b"tts.clear")
# The registered Muse command names; they must be in the image only with the Muse gate.
MUSE_COMMAND_WORDS = (b"ir.list", b"ir.send")


def symbol_counts(nm_output: str) -> dict[str, int]:
    names = [parts[-1] for parts in (l.split() for l in nm_output.splitlines()) if len(parts) >= 2]
    return {k: sum(1 for n in names if p.search(n)) for k, p in SYMBOL_PATTERNS.items()}


def link_problems(variant: str, counts: dict[str, int] | None, has_diag_word: bool,
                  has_ir_word: bool = False, has_muse_words: bool | None = None,
                  has_tts_words: bool | None = None) -> list[str]:
    """Link-level rules (all fail the build): no WAMR and no BLE HID symbols in any variant (R7: G4 only);
    Amusant code only in a variant that turns an Amusant feature on, and the amusant.diag console word
    only in a variant that turns CONFIG_AMUSANT_DIAG on; IR service, board seam and RMT driver code and the
    amusant.ir word only in a variant that turns CONFIG_AMUSANT_IR on. The rmt/amusant_ir counts are required
    for such a variant and checked whenever present (reports before schema 3 lack them)."""
    if counts is None:
        return ["symbol counts missing (nm output required)"]
    problems = []
    symbols = V2_VARIANT_SYMBOLS.get(variant, [])
    ir_on = IR_SYMBOL in symbols
    tools_on = "CONFIG_AMUSANT_TOOLS" in symbols
    for key in ("amusant", "wamr", "hid") + (("amusant_ir", "rmt") if ir_on else ()) \
            + (("amusant_store", "amusant_tools") if tools_on else ()):
        if key not in counts:
            problems.append(f"symbol count {key!r} missing")
    if counts.get("wamr", 0):
        problems.append(f"{counts['wamr']} WAMR symbols linked (MUSE_WASM_APPS is G4 only)")
    if counts.get("hid", 0):
        problems.append(f"{counts['hid']} BLE HID symbols linked (MUSE_GADGET_BLE_HID is G4 only)")
    if DIAG_SYMBOL in symbols:
        if not counts.get("amusant", 0):
            problems.append(f"{variant} build links no amusant_* symbol")
        if not has_diag_word:
            problems.append(f"{variant} image lacks the amusant.diag console word")
    else:
        if counts.get("amusant", 0):
            problems.append(f"{variant} build links {counts['amusant']} amusant_* symbols (feature off must link none)")
        if has_diag_word:
            problems.append(f"{variant} image contains the amusant.diag console word")
    if ir_on:
        if not counts.get("amusant_ir", 0):
            problems.append(f"{variant} build links no IR service symbol")
        if not counts.get("rmt", 0):
            problems.append(f"{variant} build links no RMT driver symbol")
        if not has_ir_word:
            problems.append(f"{variant} image lacks the amusant.ir bench word")
    else:
        for key, what in (("amusant_ir", "IR service/board seam"), ("rmt", "RMT driver")):
            if counts.get(key, 0):
                problems.append(f"{variant} build links {counts[key]} {what} symbols (IR off must link none)")
        if has_ir_word:
            problems.append(f"{variant} image contains the amusant.ir bench word")
    # Store and Tools code only with their gates; checked whenever the counts are present (schema 4).
    for key, what in (("amusant_store", "IR store/owner-wipe"), ("amusant_tools", "Tools page")):
        if tools_on:
            if not counts.get(key, 0):
                problems.append(f"{variant} build links no {what} symbol")
        elif counts.get(key, 0):
            problems.append(f"{variant} build links {counts[key]} {what} symbols (feature off must link none)")
    # The preset table only with its gate (schema 7); checked whenever the count is present.
    if "amusant_presets" in counts:
        if "CONFIG_AMUSANT_IR_PRESETS" in symbols:
            if not counts["amusant_presets"]:
                problems.append(f"{variant} build links no preset symbol (gate on)")
        elif counts["amusant_presets"]:
            problems.append(f"{variant} build links {counts['amusant_presets']} preset symbols (gate off must link none)")
    # The raw dump code only with its gate (schema 8); checked whenever the count is present.
    if "amusant_ir_dump" in counts:
        if "CONFIG_AMUSANT_IR_RAW_DUMP" in symbols:
            if not counts["amusant_ir_dump"]:
                problems.append(f"{variant} build links no raw dump symbol (gate on)")
        elif counts["amusant_ir_dump"]:
            problems.append(f"{variant} build links {counts['amusant_ir_dump']} raw dump symbols (gate off must link none)")
    # The external emitter code only with its gate (schema 11); checked whenever the count is present.
    if "amusant_ir_ext_tx" in counts:
        if EXT_TX_SYMBOL in symbols:
            if not counts["amusant_ir_ext_tx"]:
                problems.append(f"{variant} build links no external emitter symbol (gate on)")
        elif counts["amusant_ir_ext_tx"]:
            problems.append(f"{variant} build links {counts['amusant_ir_ext_tx']} external emitter symbols (gate off must link none)")
    # The send-and-capture code only with both EXT_TX and EXT_RX (schema 11); checked whenever the count is present.
    if "amusant_ir_sendcap" in counts:
        if EXT_TX_SYMBOL in symbols and EXT_RX_SYMBOL in symbols:
            if not counts["amusant_ir_sendcap"]:
                problems.append(f"{variant} build links no sendcap symbol (both gates on)")
        elif counts["amusant_ir_sendcap"]:
            problems.append(f"{variant} build links {counts['amusant_ir_sendcap']} sendcap symbols (gate off must link none)")
    # The external receiver code only with its gate (schema 9); checked whenever the count is present.
    if "amusant_ir_ext_rx" in counts:
        if EXT_RX_SYMBOL in symbols:
            if not counts["amusant_ir_ext_rx"]:
                problems.append(f"{variant} build links no external receiver symbol (gate on)")
        elif counts["amusant_ir_ext_rx"]:
            problems.append(f"{variant} build links {counts['amusant_ir_ext_rx']} external receiver symbols (gate off must link none)")
    # The capture-only external raw dump only with both RAW_DUMP and EXT_RX (schema 10); checked whenever present.
    if "amusant_ir_ext_dump" in counts:
        if "CONFIG_AMUSANT_IR_RAW_DUMP" in symbols and EXT_RX_SYMBOL in symbols:
            if not counts["amusant_ir_ext_dump"]:
                problems.append(f"{variant} build links no external raw dump symbol (both gates on)")
        elif counts["amusant_ir_ext_dump"]:
            problems.append(f"{variant} build links {counts['amusant_ir_ext_dump']} external raw dump symbols (gate off must link none)")
    # The learned long-frame decoder only with its gate (schema 12); checked whenever present.
    if "amusant_ir_learn_long" in counts:
        if LEARN_LONG_SYMBOL in symbols:
            if not counts["amusant_ir_learn_long"]:
                problems.append(f"{variant} build links no learned long-frame symbol (gate on)")
        elif counts["amusant_ir_learn_long"]:
            problems.append(f"{variant} build links {counts['amusant_ir_learn_long']} learned long-frame symbols (gate off must link none)")
    # The Muse command code and the two registered command names only with the Muse gate (schema 5).
    if "amusant_muse" in counts or has_muse_words is not None:
        if "CONFIG_AMUSANT_IR_MUSE" in symbols:
            if not counts.get("amusant_muse", 0):
                problems.append(f"{variant} build links no Muse command symbol")
            if has_muse_words is False:
                problems.append(f"{variant} image lacks the ir.list/ir.send command names")
        else:
            if counts.get("amusant_muse", 0):
                problems.append(f"{variant} build links {counts['amusant_muse']} Muse command symbols (gate off must link none)")
            if has_muse_words:
                problems.append(f"{variant} image contains the ir.list/ir.send command names (gate off must not register them)")
    # Companion code only with its gate, and all of it there (checked whenever the counts are present).
    if any(key in counts for key in COMPANION_KEYS) or has_tts_words is not None:
        companion_on = COMPANION_SYMBOL in symbols
        for key in COMPANION_KEYS:
            if companion_on:
                if not counts.get(key, 0):
                    problems.append(f"{variant} build links no {key} symbol (companion code missing)")
            elif counts.get(key, 0):
                problems.append(f"{variant} build links {counts[key]} {key} symbols (companion gate off must link none)")
        if companion_on:
            if has_tts_words is False:
                problems.append(f"{variant} image lacks the wired tts.set/tts.clear provisioning words")
        elif has_tts_words:
            problems.append(f"{variant} image contains the tts provisioning words (companion gate off)")
    return problems


# --------------------------------------------------------------------------- commands

def cmd_lf(args) -> int:
    data = to_lf(Path(args.src).read_bytes())
    Path(args.dst).write_bytes(data)
    print(sha256_bytes(data))
    return 0


def cmd_check_sdk_tree(args) -> int:
    problems = sdk_tree_problems(Path(args.root), [Path(p) for p in args.patch], args.allow_untracked)
    for p in problems:
        print(f"sdk tree: {p}", file=sys.stderr)
    print("sdk tree: " + ("FAIL" if problems else "PASS (HEAD + %d seam patch(es), nothing else)" % len(args.patch)))
    return 1 if problems else 0


def cmd_applied_prefix(args) -> int:
    k = applied_prefix(Path(args.root), [Path(p) for p in args.patch], args.allow_untracked)
    print(k)
    return 0 if k >= 0 else 1


def cmd_check_config(args) -> int:
    cfg = parse_sdkconfig(Path(args.sdkconfig).read_text(encoding="utf-8"))
    problems = check_config(cfg, args.variant)
    for p in problems:
        print(f"config check: {p}", file=sys.stderr)
    print("config check: " + ("FAIL" if problems else "PASS"))
    return 1 if problems else 0


def cmd_report(args) -> int:
    build = Path(args.build_dir)
    desc = json.loads((build / "project_description.json").read_text(encoding="utf-8"))
    app_bin = build / desc["app_bin"]
    elf = build / desc["app_elf"]
    image = app_bin.read_bytes()
    sdk_text = (build / "sdkconfig").read_text(encoding="utf-8")
    cfg = parse_sdkconfig(sdk_text)
    slot = partition_size(Path(args.partitions).read_text(encoding="utf-8"), "ota_0")
    report = {
        "report_schema": REPORT_SCHEMA,
        "variant": args.variant,
        "project_version": desc.get("project_version"),
        "idf_ver": desc.get("git_revision") or desc.get("idf_ver"),
        "app_bin": desc["app_bin"],
        "app_bin_sha256": sha256_bytes(image),
        "signature_block": signature_block(image),
        **slot_report(len(image), slot),
        "elf_static_writable_bytes": elf_static_writable(elf.read_bytes()),
        "sdkconfig_sha256_raw": sha256_bytes((build / "sdkconfig").read_bytes()),
        "sdkconfig_sha256_normalized": sha256_bytes(normalized_sdkconfig(sdk_text).encode()),
        "config_problems": check_config(cfg, args.variant),
        "config": {k: cfg.get(k) for k in [
            "CONFIG_HOMEHUB_OTA_ENABLED", "CONFIG_CAPABILITIES_REGISTRY",
            "CONFIG_MUSE_WASM_APPS", "CONFIG_MUSE_GADGET_BLE_HID", "CONFIG_MUSE_BMI270_DRIVER",
"CONFIG_MUSE_APP_VIEW", "CONFIG_AMUSANT", "CONFIG_AMUSANT_DIAG", "CONFIG_AMUSANT_IR", "CONFIG_AMUSANT_IR_BENCH",
            "CONFIG_AMUSANT_IR_STORE", "CONFIG_AMUSANT_TOOLS", "CONFIG_AMUSANT_IR_PRESETS", "CONFIG_AMUSANT_IR_RAW_DUMP", "CONFIG_AMUSANT_IR_EXT_RX", "CONFIG_AMUSANT_IR_EXT_TX", "CONFIG_AMUSANT_IR_MUSE", "CONFIG_MUSE_DEVICE_GUIDE",
            "CONFIG_AMUSANT_COMPANION", "CONFIG_AMUSANT_COMPANION_LAZY_BLE", "CONFIG_AMUSANT_COMPANION_HEDGEHOG",
            "CONFIG_AMUSANT_COMPANION_CJK_TC", "CONFIG_AMUSANT_COMPANION_ELEVENLABS",
            "CONFIG_AMUSANT_COMPANION_LIFECYCLE", "CONFIG_MUSE_CJK_FONT", "CONFIG_MUSE_CJK_FONT_NOTO",
            "CONFIG_MUSE_REALTIME_VOICE", "CONFIG_HOMEHUB_BLE_PERSISTENT",
            "CONFIG_AMUSANT_IR_RAIL_ALLOWED", "CONFIG_RMT_ENCODER_FUNC_IN_IRAM", "CONFIG_RMT_TX_ISR_HANDLER_IN_IRAM",
            "CONFIG_RMT_RX_ISR_HANDLER_IN_IRAM", "CONFIG_SECURE_BOOT",
            "CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT", "CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES",
            "CONFIG_APP_REPRODUCIBLE_BUILD"]},
        "bin_contains_amusant_diag_word": b"amusant.diag" in image,
        "bin_contains_amusant_ir_word": b"amusant.ir" in image,
        "bin_contains_muse_command_words": all(w in image for w in MUSE_COMMAND_WORDS),
        "bin_contains_any_muse_command_word": any(w in image for w in MUSE_COMMAND_WORDS),
        "bin_contains_tts_words": all(w in image for w in COMPANION_WORDS),
        "bin_contains_any_tts_word": any(w in image for w in COMPANION_WORDS),
    }
    guides = sorted(build.rglob("muse_device_guide.md"))
    if guides:
        report["device_guide_bytes"] = len(guides[0].read_bytes())
    unsigned = app_bin.with_name(app_bin.stem + "-unsigned.bin")
    if unsigned.exists():
        report["unsigned_bin_bytes"] = unsigned.stat().st_size
    lock = Path(args.lock) if args.lock else None
    if lock and lock.exists():
        report["dependencies_lock_sha256"] = sha256_bytes(to_lf(lock.read_bytes()))
    out = subprocess.run([args.nm, str(elf)], capture_output=True, text=True, check=True).stdout
    report["symbol_counts"] = symbol_counts(out)
    report["signature_problems"] = signature_problems(report["signature_block"])
    report["link_problems"] = link_problems(args.variant, report["symbol_counts"],
                                            report["bin_contains_amusant_diag_word"],
                                            report["bin_contains_amusant_ir_word"],
                                            report["bin_contains_muse_command_words"]
                                            if args.variant in MUSE_VARIANTS else report["bin_contains_any_muse_command_word"],
                                            report["bin_contains_tts_words"]
                                            if args.variant in COMPANION_VARIANTS else report["bin_contains_any_tts_word"])
    Path(args.out).write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    failed = [*report["config_problems"], *report["signature_problems"], *report["link_problems"]]
    if not report["fits"]:
        failed.append("signed image does not fit the ota_0 slot")
    for p in failed:
        print(f"report check: {p}", file=sys.stderr)
    print("report check: " + ("FAIL" if failed else "PASS"))
    return 1 if failed else 0


def component_sizes(size_json: dict) -> dict[str, dict[str, int]]:
    """{abbrev_name: {'total': n, <memory type>: n}} from `idf.py size-components --format json2`."""
    out = {}
    for entry in size_json.values():
        row = {"total": entry["size"]}
        for mem, info in entry.get("memory_types", {}).items():
            row[mem] = info["size"]
        out[entry["abbrev_name"]] = row
    return out


def compare_components(a: dict, b: dict) -> list[tuple[str, int, int, int]]:
    """(name, a_total, b_total, delta) for every component whose total differs, largest change first."""
    rows = []
    for name in sorted(set(a) | set(b)):
        ta, tb = a.get(name, {}).get("total", 0), b.get(name, {}).get("total", 0)
        if ta != tb:
            rows.append((name, ta, tb, tb - ta))
    return sorted(rows, key=lambda r: -abs(r[3]))


def cmd_compare(args) -> int:
    a = component_sizes(json.loads(Path(args.a).read_text(encoding="utf-8")))
    b = component_sizes(json.loads(Path(args.b).read_text(encoding="utf-8")))
    rows = compare_components(a, b)
    print("| Component | A bytes | B bytes | Delta |")
    print("|---|---:|---:|---:|")
    for name, ta, tb, d in rows:
        print(f"| {name} | {ta:,} | {tb:,} | {d:+,} |")
    if not rows:
        print("| (no component size differs) | | | 0 |")
    if args.top:
        print(f"\nLargest components in B (top {args.top}, total bytes):")
        for name, row in sorted(b.items(), key=lambda kv: -kv[1]["total"])[: args.top]:
            print(f"| {name} | {row['total']:,} | flash code {row.get('Flash Code', 0):,} | "
                  f"flash data {row.get('Flash Data', 0):,} | DIRAM {row.get('DIRAM', 0):,} |")
    return 0


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("lf")
    a.add_argument("src")
    a.add_argument("dst")
    a.set_defaults(fn=cmd_lf)
    t = sub.add_parser("check-sdk-tree", help="working tree must equal HEAD + the given seam patches")
    t.add_argument("--root", required=True)
    t.add_argument("--patch", action="append", default=[], help="LF seam patch expected to be applied")
    t.add_argument("--allow-untracked", action="append", default=[], help="directory prefix allowed untracked")
    t.set_defaults(fn=cmd_check_sdk_tree)
    ap = sub.add_parser("applied-prefix", help="how many leading seam patches the checkout has applied (-1: unknown state)")
    ap.add_argument("--root", required=True)
    ap.add_argument("--patch", action="append", default=[], help="LF seam patch, in manifest order")
    ap.add_argument("--allow-untracked", action="append", default=[], help="directory prefix allowed untracked")
    ap.set_defaults(fn=cmd_applied_prefix)
    c = sub.add_parser("check-config")
    c.add_argument("--variant", required=True)
    c.add_argument("--sdkconfig", required=True)
    c.set_defaults(fn=cmd_check_config)
    r = sub.add_parser("report")
    r.add_argument("--variant", required=True)
    r.add_argument("--build-dir", required=True)
    r.add_argument("--partitions", required=True)
    r.add_argument("--out", required=True)
    r.add_argument("--lock")
    r.add_argument("--nm", required=True, help="xtensa-esp32s3-elf-nm from the activated ESP-IDF toolchain")
    r.set_defaults(fn=cmd_report)
    cp = sub.add_parser("compare", help="per-component size delta between two size-components json2 files")
    cp.add_argument("a")
    cp.add_argument("b")
    cp.add_argument("--top", type=int, default=0)
    cp.set_defaults(fn=cmd_compare)
    args = p.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
