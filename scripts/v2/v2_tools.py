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

SLOT_TARGET_FREE = 512 * 1024  # requirement 2.3: at least 512 KiB free app-slot capacity
SIG_BLOCK_SIZE = 4096
SIG_MAGIC = 0xE7  # Secure Boot v2 signature block magic byte
SIG_VERSION_RSA = 0x02
# ets_secure_boot_sig_block_t (ESP-IDF v6.0.3 esp_rom esp32s3/rom/secure_boot.h): magic, version,
# 2 reserved, image_digest[32], RSA-3072 key (776), signature[384], block_crc, 16 padding = 1216 B.
SIG_DIGEST_OFF = 4
SIG_CRC_OFF = 1196
REPORT_SCHEMA = 5  # 3: rmt / amusant_ir symbol counts and the amusant.ir word (G1 task 4); 4: store / tools (task 5); 5: Muse commands (task 6)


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


# Amusant symbols that must be on, per v2 variant (every other CONFIG_AMUSANT* off).
V2_VARIANT_SYMBOLS = {
    "FeatureOff": [],
    "Diag": ["CONFIG_AMUSANT", "CONFIG_AMUSANT_DIAG"],
    "IrOn": ["CONFIG_AMUSANT", "CONFIG_AMUSANT_DIAG", "CONFIG_AMUSANT_IR", "CONFIG_AMUSANT_IR_BENCH"],
    "IrTools": ["CONFIG_AMUSANT", "CONFIG_AMUSANT_DIAG", "CONFIG_AMUSANT_IR", "CONFIG_AMUSANT_IR_BENCH",
                "CONFIG_AMUSANT_IR_STORE", "CONFIG_AMUSANT_TOOLS"],
    "IrMuse": ["CONFIG_AMUSANT", "CONFIG_AMUSANT_DIAG", "CONFIG_AMUSANT_IR", "CONFIG_AMUSANT_IR_BENCH",
               "CONFIG_AMUSANT_IR_STORE", "CONFIG_AMUSANT_TOOLS", "CONFIG_AMUSANT_IR_MUSE"],
    # Task 10: IrMuse plus the ported v1 companion patches. The IR rail stays refused.
    "Beta": ["CONFIG_AMUSANT", "CONFIG_AMUSANT_DIAG", "CONFIG_AMUSANT_IR", "CONFIG_AMUSANT_IR_BENCH",
             "CONFIG_AMUSANT_IR_STORE", "CONFIG_AMUSANT_TOOLS", "CONFIG_AMUSANT_IR_MUSE",
             "CONFIG_AMUSANT_COMPANION", "CONFIG_AMUSANT_COMPANION_LAZY_BLE", "CONFIG_AMUSANT_COMPANION_HEDGEHOG",
             "CONFIG_AMUSANT_COMPANION_CJK_TC", "CONFIG_AMUSANT_COMPANION_ELEVENLABS",
             "CONFIG_AMUSANT_COMPANION_LIFECYCLE"],
}
# BetaRail (gate session, second image) = Beta + the rail switch; nothing else differs.
V2_VARIANT_SYMBOLS["BetaRail"] = V2_VARIANT_SYMBOLS["Beta"] + ["CONFIG_AMUSANT_IR_RAIL_ALLOWED"]
# Extra sdkconfig values the Beta image needs (the v1 CJK caption baseline; Unifont replaced by Noto TC).
BETA_REQUIRED = {
    "CONFIG_MUSE_CJK_FONT": "y",
    "CONFIG_MUSE_CJK_FONT_NOTO": None,       # not set
    "CONFIG_LV_USE_FONT_PLACEHOLDER": "y",
    "CONFIG_MUSE_HATCH": "y",
}
# IrOn/IrTools are measurement images: the 5 V rail stays refused, RMT code stays out of IRAM.
IR_ON_MUST_BE_OFF = [
    "CONFIG_AMUSANT_IR_RAIL_ALLOWED",
    "CONFIG_RMT_ENCODER_FUNC_IN_IRAM",
    "CONFIG_RMT_TX_ISR_HANDLER_IN_IRAM",
    "CONFIG_RMT_RX_ISR_HANDLER_IN_IRAM",
]
# Native tools draw on the menu's own labels (task 5): the app view stays off in every v2 variant,
# so neither its "Run apps"/"Apps" menu rows nor any WAMR dependency can appear.
V2_FORBIDDEN_ON = ["CONFIG_MUSE_APP_VIEW"]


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
    if variant == "Upstream":
        if amusant_keys:
            problems.append(f"Upstream build has Amusant symbols: {amusant_keys}")
    elif variant in V2_VARIANT_SYMBOLS:
        if "CONFIG_AMUSANT" not in cfg:
            problems.append("Amusant Kconfig not loaded (component missing?)")
        if is_on(cfg, "CONFIG_HOMEHUB_OTA_ENABLED"):
            problems.append("CONFIG_HOMEHUB_OTA_ENABLED must be off in v2 builds")
        on = [k for k in amusant_keys if is_on(cfg, k)]
        want_on = V2_VARIANT_SYMBOLS[variant]
        if sorted(on) != sorted(want_on):
            problems.append(f"Amusant symbols on: {on}, want {want_on}")
        if variant in IR_VARIANTS:
            for key in IR_ON_MUST_BE_OFF:
                if variant == "BetaRail" and key == "CONFIG_AMUSANT_IR_RAIL_ALLOWED":
                    continue   # the one switch BetaRail adds (it is in V2_VARIANT_SYMBOLS)
                if is_on(cfg, key):
                    problems.append(f"{key}=y is not allowed in the {variant} variant")
        for key in V2_FORBIDDEN_ON:
            if is_on(cfg, key):
                problems.append(f"{key}=y is not allowed in v2 variants (native tools use the menu)")
        if variant in ("Beta", "BetaRail"):
            for key, want in BETA_REQUIRED.items():
                got = cfg.get(key)
                if (want is None and is_on(cfg, key)) or (want is not None and got != want):
                    problems.append(f"{key} is {got!r}, Beta wants {want if want else 'unset'!r}")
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
    # G1 task 4: the IR service, its board seam and the RMT driver must link only with CONFIG_AMUSANT_IR.
    "amusant_ir": re.compile(r"^amusant_(ir|nec|lease|broker|board|record)_"),
    "rmt": re.compile(r"^rmt_"),
    # G1 task 5: the IR store (and its owner-wipe hook) and the Tools pages link only with their gates.
    "amusant_store": re.compile(r"^amusant_(store|owner)_"),
    "amusant_tools": re.compile(r"^amusant_tools_"),
    # G1 task 6: the Muse command core, its cJSON adapter and its ESP binding link only with CONFIG_AMUSANT_IR_MUSE.
    "amusant_muse": re.compile(r"^amusant_muse_"),
    # Task 10: the ported companion patches. Each links only with its gate (Beta only).
    "companion_eleven": re.compile(r"^muse_eleven_"),
    "companion_hedgehog": re.compile(r"^(HEDGEHOG_|hedgehog_|muse_pixel_render_hedgehog)"),
    "companion_tc_font": re.compile(r"^muse_font_cjk_tc_16"),
    "companion_lifecycle": re.compile(r"^muse_hatch_turn_audio_active$"),
}
IR_VARIANTS = ("IrOn", "IrTools", "IrMuse", "Beta", "BetaRail")
TOOLS_VARIANTS = ("IrTools", "IrMuse", "Beta", "BetaRail")
MUSE_VARIANTS = ("IrMuse", "Beta", "BetaRail")
COMPANION_VARIANTS = ("Beta", "BetaRail")
COMPANION_KEYS = ("companion_eleven", "companion_hedgehog", "companion_tc_font", "companion_lifecycle")
# Wired provisioning words of the optional ElevenLabs path: in the image only with its gate.
COMPANION_WORDS = (b"tts.set=", b"tts.clear")
# The registered command names; they must be in the image only with the Muse gate.
MUSE_COMMAND_WORDS = (b"ir.list", b"ir.send")


def symbol_counts(nm_output: str) -> dict[str, int]:
    names = [parts[-1] for parts in (l.split() for l in nm_output.splitlines()) if len(parts) >= 2]
    return {k: sum(1 for n in names if p.search(n)) for k, p in SYMBOL_PATTERNS.items()}


def link_problems(variant: str, counts: dict[str, int] | None, has_diag_word: bool,
                  has_ir_word: bool = False, has_muse_words: bool | None = None,
                  has_tts_words: bool | None = None) -> list[str]:
    """Link-level rules for the G0-G3 variants (all fail the build):
    no WAMR and no BLE HID symbols in any variant (R7: G4 only); Amusant code and the
    amusant.diag word only in Diag and IrOn; IR service, board seam and RMT driver
    code and the amusant.ir word only in IrOn. The rmt/amusant_ir counts are
    required for IrOn and checked whenever present (reports before schema 3 lack them)."""
    if counts is None:
        return ["symbol counts missing (nm output required)"]
    problems = []
    required = (("amusant", "wamr", "hid") + (("amusant_ir", "rmt") if variant in IR_VARIANTS else ())
                + (("amusant_store", "amusant_tools") if variant in TOOLS_VARIANTS else ()))
    for key in required:
        if key not in counts:
            problems.append(f"symbol count {key!r} missing")
    if counts.get("wamr", 0):
        problems.append(f"{counts['wamr']} WAMR symbols linked (MUSE_WASM_APPS is G4 only)")
    if counts.get("hid", 0):
        problems.append(f"{counts['hid']} BLE HID symbols linked (MUSE_GADGET_BLE_HID is G4 only)")
    if variant in ("Diag",) + IR_VARIANTS:
        if not counts.get("amusant", 0):
            problems.append(f"{variant} build links no amusant_* symbol")
        if not has_diag_word:
            problems.append(f"{variant} image lacks the amusant.diag console word")
    else:
        if counts.get("amusant", 0):
            problems.append(f"{variant} build links {counts['amusant']} amusant_* symbols (feature off must link none)")
        if has_diag_word:
            problems.append(f"{variant} image contains the amusant.diag console word")
    if variant in IR_VARIANTS:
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
    # Task 5: store and Tools code only in IrTools; checked whenever the counts are present (schema 4).
    for key, what in (("amusant_store", "IR store/owner-wipe"), ("amusant_tools", "Tools page")):
        if variant in TOOLS_VARIANTS:
            if not counts.get(key, 0):
                problems.append(f"{variant} build links no {what} symbol")
        elif counts.get(key, 0):
            problems.append(f"{variant} build links {counts[key]} {what} symbols (feature off must link none)")
    # Task 6: the Muse command code and the two registered command names only with the Muse gate (schema 5).
    if "amusant_muse" in counts or has_muse_words is not None:
        if variant in MUSE_VARIANTS:
            if not counts.get("amusant_muse", 0):
                problems.append(f"{variant} build links no Muse command symbol")
            if has_muse_words is False:
                problems.append(f"{variant} image lacks the ir.list/ir.send command names")
        else:
            if counts.get("amusant_muse", 0):
                problems.append(f"{variant} build links {counts['amusant_muse']} Muse command symbols (gate off must link none)")
            if has_muse_words:
                problems.append(f"{variant} image contains the ir.list/ir.send command names (gate off must not register them)")
    # Task 10: companion code only in Beta, and all of it there (checked whenever the counts are present).
    if any(k in counts for k in COMPANION_KEYS) or has_tts_words is not None:
        for key in COMPANION_KEYS:
            if variant in COMPANION_VARIANTS:
                if not counts.get(key, 0):
                    problems.append(f"{variant} build links no {key} symbol (companion code missing)")
            elif counts.get(key, 0):
                problems.append(f"{variant} build links {counts[key]} {key} symbols (companion gate off must link none)")
        if variant in COMPANION_VARIANTS:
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
            "CONFIG_HOMEHUB_OTA_ENABLED", "CONFIG_MUSE_APP_VIEW", "CONFIG_CAPABILITIES_REGISTRY",
            "CONFIG_MUSE_WASM_APPS", "CONFIG_MUSE_GADGET_BLE_HID", "CONFIG_MUSE_BMI270_DRIVER",
            "CONFIG_AMUSANT", "CONFIG_AMUSANT_DIAG", "CONFIG_AMUSANT_IR", "CONFIG_AMUSANT_IR_BENCH",
            "CONFIG_AMUSANT_IR_STORE", "CONFIG_AMUSANT_TOOLS", "CONFIG_AMUSANT_IR_MUSE", "CONFIG_MUSE_DEVICE_GUIDE",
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
