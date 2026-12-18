"""Amusant v2 build-tooling and feature-off tests (Python stdlib unittest).

Run: python -m unittest discover -s tests/v2 -p "test_*.py" -v

Static checks run everywhere. Checks against the pinned SDK checkout run when
.cache/v2/sdk exists, and checks of real build output run when
scripts/v2/Build-AmusantV2.ps1 has written .cache/v2/evidence/<variant>/summary.json.
Otherwise they are skipped with the reason printed (a skip is NOT RUN, not PASS).
A summary that exists is checked in full: missing symbol counts fail, they do
not skip.
"""

from __future__ import annotations

import contextlib
import hashlib
import importlib.util
import io
import json
import re
import shutil
import struct
import sys
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("v2_tools", ROOT / "scripts" / "v2" / "v2_tools.py")
v2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(v2)

MANIFEST = json.loads((ROOT / "config" / "v2" / "sources.json").read_text(encoding="utf-8"))
EVIDENCE = ROOT / ".cache" / "v2" / "evidence"
SDK_PROJECT = ROOT / ".cache" / "v2" / "sdk" / "esp32"
# PR 1 ships exactly one seam patch (0001, the Diag console word). Later stacked PRs add their patches,
# variants, symbols and checks atomically; nothing for them is pre-declared here.
ALL_PATCHES = MANIFEST["seam_patches"]
SEAM_PATCHES = ALL_PATCHES
SEAM_ALLOWED_FILES = {
    "esp32/main/CMakeLists.txt", "esp32/main/muse_glue.c",  # 0001: the amusant.diag console word
}
PR1_VARIANTS = {"Upstream", "FeatureOff", "Diag"}
SCRIPTS = {name: (ROOT / "scripts" / "v2" / name).read_text(encoding="utf-8")
           for name in ("Build-AmusantV2.ps1", "Invoke-AmusantBuildAwake.ps1")}


def patch_text(entry) -> str:
    return v2.to_lf((ROOT / entry["file"]).read_bytes()).decode("utf-8")


class ManifestTests(unittest.TestCase):
    def test_pins(self):
        self.assertEqual(MANIFEST["sdk"]["commit"], "6649734181e019e242607db6569e344e70c6f59a")
        self.assertEqual(MANIFEST["idf"]["version"], "v6.0.3")
        self.assertEqual(MANIFEST["idf"]["commit"], "76f5dedd9950a3012fee8fb7d5586df21fc67802")
        self.assertTrue(MANIFEST["sdk"]["checkout_dir"].startswith(".cache/"), "SDK cache must be git-ignored")

    def test_patch_hashes_match_lf_bytes(self):
        self.assertTrue(SEAM_PATCHES)
        for entry in ALL_PATCHES:
            data = v2.to_lf((ROOT / entry["file"]).read_bytes())
            self.assertEqual(hashlib.sha256(data).hexdigest(), entry["sha256_lf"], entry["file"])

    def test_variant_overlays_exist(self):
        for name, spec_ in MANIFEST["variants"].items():
            for extra in spec_["extra_defaults"]:
                self.assertTrue((ROOT / extra).is_file(), f"{name}: {extra}")
        self.assertEqual(MANIFEST["variants"]["Upstream"]["extra_defaults"], [])
        self.assertFalse(MANIFEST["variants"]["Upstream"]["seam_patches"])
        self.assertFalse(MANIFEST["variants"]["Upstream"]["overlay_component"])

    def test_pr1_variant_set(self):
        """PR 1 supports exactly Upstream, FeatureOff and Diag; a later PR changes this set together with its code."""
        self.assertEqual(set(MANIFEST["variants"]), PR1_VARIANTS)
        self.assertEqual([e["file"] for e in ALL_PATCHES], ["patches/v2/0001-amusant-diag-console-seam.patch"])


class VariantContractTests(unittest.TestCase):
    """sources.json is the single source of truth for the variant set (R1-4)."""

    def test_v2_tools_derives_its_variants_from_the_manifest(self):
        self.assertEqual(set(v2.MANIFEST_VARIANTS), set(MANIFEST["variants"]))
        self.assertEqual(set(v2.V2_VARIANT_SYMBOLS), set(MANIFEST["variants"]) - {"Upstream"})
        self.assertEqual(v2.V2_VARIANT_SYMBOLS["FeatureOff"], [])
        self.assertEqual(v2.V2_VARIANT_SYMBOLS["Diag"], ["CONFIG_AMUSANT", "CONFIG_AMUSANT_DIAG"])

    def test_scripts_hard_code_no_variant_list(self):
        for name, text in SCRIPTS.items():
            self.assertFalse("ValidateSet" in text, f"{name}: the variant set must come from sources.json")
            self.assertTrue("sources.json" in text, name)
            for gone in ("IrOn", "IrTools", "IrMuse", "BetaRail", "Beta "):
                self.assertFalse(gone in text, f"{name}: variant {gone!r} is not part of this PR")

    def test_build_script_documents_exactly_the_manifest_variants(self):
        doc = SCRIPTS["Build-AmusantV2.ps1"].split("#>")[0]
        documented = set(re.findall(r"^\s{9}(\w+)\s+- ", doc, flags=re.M))
        self.assertEqual(documented, set(MANIFEST["variants"]))

    def test_manifest_schema_is_checked_by_both_entry_points(self):
        self.assertEqual(MANIFEST["schema"], v2.SUPPORTED_MANIFEST_SCHEMA)
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "sources.json"
            p.write_text(json.dumps(dict(MANIFEST, schema=2)), encoding="utf-8")
            with self.assertRaises(ValueError):
                v2.load_manifest(p)
        self.assertTrue("$manifest.schema -ne 1" in SCRIPTS["Build-AmusantV2.ps1"])

    def test_unknown_variant_is_refused_by_the_tooling(self):
        problems = v2.check_config(base_cfg(), "IrOn")
        self.assertEqual(problems[-1], "unknown variant IrOn")
        self.assertNotIn("IrOn", v2.MANIFEST_VARIANTS)

    @unittest.skipUnless(sys.platform == "win32" and shutil.which("powershell"), "Windows PowerShell 5.1 only (NOT RUN elsewhere)")
    def test_scripts_refuse_a_variant_not_in_the_manifest(self):
        for name in SCRIPTS:
            for bad in ("IrOn", "BetaRail"):
                r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                                    str(ROOT / "scripts" / "v2" / name), "-Variant", bad],
                                   capture_output=True, text=True, timeout=120)
                self.assertNotEqual(r.returncode, 0, f"{name} -Variant {bad}")
                self.assertTrue("not declared in config/v2/sources.json" in r.stdout + r.stderr, f"{name} -Variant {bad}")

    def test_build_script_serializes_builds_on_the_shared_sdk_cache(self):
        text = SCRIPTS["Build-AmusantV2.ps1"]
        self.assertTrue("[IO.FileShare]::None" in text)   # exclusive OS lock, released if the process dies
        self.assertTrue("prepare.marker" in text)        # half-prepared tree from a crashed run is reported
        self.assertTrue(text.index("build.lock") < text.index("applied-prefix"), "lock must precede any tree change")

    def test_no_later_stage_contract_in_the_tooling(self):
        tools = (ROOT / "scripts" / "v2" / "v2_tools.py").read_text(encoding="utf-8")
        for gone in ("RAIL_ALLOWED", "BetaRail", "IR_VARIANTS", "0002", "0011", "AMUSANT_IR"):
            self.assertFalse(gone in tools, gone)
        text = (ROOT / "scripts" / "v2" / "compile_check.py").read_text(encoding="utf-8")
        for gone in ("amusant_ir", "amusant_muse", "amusant_tools", "amusant_store", "amusant_broker", "AMUSANT_IR"):
            self.assertFalse(gone in text, f"compile_check.py: {gone}")


class LineEndingTests(unittest.TestCase):
    """ADR-4: the v2 script normalizes patch copies, so a CRLF checkout still applies."""

    def test_crlf_to_lf(self):
        self.assertEqual(v2.to_lf(b"a\r\nb\r\n"), b"a\nb\n")

    def test_idempotent_and_keeps_lone_cr(self):
        self.assertEqual(v2.to_lf(b"a\nb\rc\n"), b"a\nb\rc\n")
        once = v2.to_lf(b"x\r\n\r\ny")
        self.assertEqual(v2.to_lf(once), once)

    def test_crlf_copy_of_real_patch_has_pinned_hash(self):
        for entry in SEAM_PATCHES:
            lf = v2.to_lf((ROOT / entry["file"]).read_bytes())
            crlf = lf.replace(b"\n", b"\r\n")
            self.assertEqual(hashlib.sha256(v2.to_lf(crlf)).hexdigest(), entry["sha256_lf"])


class FeatureOffSeamTests(unittest.TestCase):
    """Feature off must not change registration, dispatch or any compiled C code."""

    def test_patches_touch_only_the_known_seams(self):
        for entry in SEAM_PATCHES:
            files = set(v2.patch_files(patch_text(entry)))
            self.assertTrue(files)
            self.assertLessEqual(files, SEAM_ALLOWED_FILES, entry["file"])


    def test_registration_and_command_code_untouched(self):
        for entry in SEAM_PATCHES:
            text = patch_text(entry)
            for path in v2.patch_files(text):
                self.assertNotIn("noise_control", path)  # build_register_json(), device.health
                self.assertNotEqual(path, "esp32/main/app.c")  # on_ws_command()
            self.assertNotIn("build_register_json", text)
            self.assertNotIn("add_command", text)

    def test_added_c_lines_are_gated(self):
        for entry in SEAM_PATCHES:
            text = patch_text(entry)
            for path in v2.patch_files(text):
                if not path.endswith((".c", ".cpp", ".h")):
                    continue
                depth = 0
                for line in v2.added_lines(text, path):
                    s = line.strip()
                    if s.startswith("#if CONFIG_AMUSANT_"):
                        depth += 1
                    elif s.startswith("#endif") and depth:
                        depth -= 1
                    elif depth == 0:
                        self.fail(f"{path}: ungated added line: {line!r}")
                self.assertEqual(depth, 0, path)


    def test_kconfig_defaults_off(self):
        kconfig = (ROOT / "components" / "amusant" / "Kconfig").read_text(encoding="utf-8")
        blocks = re.split(r"^\s*config\s+", kconfig, flags=re.M)[1:]
        self.assertTrue(blocks)
        for block in blocks:
            name = block.split()[0]
            self.assertTrue(name.startswith("AMUSANT"), name)
            self.assertRegex(block, r"\n\s*default n\b", name)
            self.assertNotRegex(block, r"\n\s*select\s", f"{name} must not select other features yet")
        self.assertEqual([b.split()[0] for b in blocks], ["AMUSANT", "AMUSANT_DIAG"])

    def test_overlays(self):
        base = v2.parse_sdkconfig((ROOT / "config" / "sdkconfig.muse-amusant-v2").read_text(encoding="utf-8"))
        self.assertEqual([k for k, val in base.items() if k.startswith("CONFIG_AMUSANT") and val == "y"], [])
        self.assertEqual(base.get("CONFIG_HOMEHUB_OTA_ENABLED"), "n")
        diag = v2.parse_sdkconfig((ROOT / "config" / "sdkconfig.muse-amusant-v2-diag").read_text(encoding="utf-8"))
        self.assertEqual(diag, {"CONFIG_AMUSANT": "y", "CONFIG_AMUSANT_DIAG": "y"})
        merged = {**base, **diag}
        self.assertEqual(sorted(k for k, val in merged.items() if k.startswith("CONFIG_AMUSANT") and val == "y"),
                         sorted(v2.V2_VARIANT_SYMBOLS["Diag"]))

    def test_component_compiles_nothing_when_off(self):
        """Every source is added only inside an if(CONFIG_AMUSANT_...) block."""
        cmake = (ROOT / "components" / "amusant" / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertRegex(cmake, r'set\(amusant_srcs ""\)')
        depth, sources = 0, 0
        for line in cmake.splitlines():
            code = line.split("#")[0].strip()
            if re.match(r"^if\((NOT )?CONFIG_AMUSANT_\w+\)$", code):
                depth += 1
            elif code == "endif()":
                depth -= 1
            for src in re.findall(r'"([^"]+\.c)"', code):
                sources += 1
                self.assertGreater(depth, 0, f"{src} is compiled with every Amusant feature off")
        self.assertEqual(depth, 0)
        self.assertEqual(sources, 2)  # amusant_diag_format.c, amusant_diag.c
        on_disk = {p.name for p in (ROOT / "components" / "amusant").glob("*.c")}
        self.assertEqual(on_disk, set(re.findall(r'"([^"]+\.c)"', cmake)))


def base_cfg(**extra) -> dict:
    cfg = {
        "CONFIG_MUSE_BOARD_M5STACK_STICKS3": "y",
        "CONFIG_ESPTOOLPY_FLASHSIZE_8MB": "y",
        "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME": '"partitions_muse_8mb.csv"',
        "CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES": "y",
        "CONFIG_GADGET_SDK_TOKEN": '""',
        "CONFIG_AMUSANT": "n",
        "CONFIG_AMUSANT_DIAG": "n",
        "CONFIG_HOMEHUB_OTA_ENABLED": "n",
    }
    cfg.update(extra)
    return cfg


class ConfigCheckTests(unittest.TestCase):
    def test_parse_not_set_and_values(self):
        cfg = v2.parse_sdkconfig('CONFIG_A=y\n# CONFIG_B is not set\n# comment\nCONFIG_C="x"\n')
        self.assertEqual(cfg, {"CONFIG_A": "y", "CONFIG_B": "n", "CONFIG_C": '"x"'})

    def test_feature_off_passes(self):
        self.assertEqual(v2.check_config(base_cfg(), "FeatureOff"), [])

    def test_diag_requires_both_symbols(self):
        self.assertEqual(v2.check_config(base_cfg(CONFIG_AMUSANT="y", CONFIG_AMUSANT_DIAG="y"), "Diag"), [])
        self.assertTrue(v2.check_config(base_cfg(CONFIG_AMUSANT="y"), "Diag"))
        self.assertTrue(v2.check_config(base_cfg(CONFIG_AMUSANT="y", CONFIG_AMUSANT_DIAG="y"), "FeatureOff"))

    def test_forbidden_features_fail(self):
        for key in ["CONFIG_MUSE_WASM_APPS", "CONFIG_MUSE_GADGET_BLE_HID", "CONFIG_SECURE_BOOT",
                    "CONFIG_HOMEHUB_OTA_ENABLED"]:
            self.assertTrue(v2.check_config(base_cfg(**{key: "y"}), "FeatureOff"), key)

    def test_token_must_be_empty(self):
        self.assertTrue(v2.check_config(base_cfg(CONFIG_GADGET_SDK_TOKEN='"mgst_x"'), "FeatureOff"))


    def test_upstream_has_no_amusant_symbols(self):
        cfg = {k: v for k, v in base_cfg().items() if not k.startswith("CONFIG_AMUSANT")}
        cfg["CONFIG_HOMEHUB_OTA_ENABLED"] = "y"  # upstream Muse profile turns it on
        self.assertEqual(v2.check_config(cfg, "Upstream"), [])
        self.assertTrue(v2.check_config(base_cfg(), "Upstream"))

    def test_normalized_ignores_comments_and_order(self):
        a = "# header\nCONFIG_B=1\nCONFIG_A=y\n"
        b = "CONFIG_A=y\r\n\r\n# other header\r\nCONFIG_B=1\r\n"
        self.assertEqual(v2.normalized_sdkconfig(a), v2.normalized_sdkconfig(b))


class ImageReportTests(unittest.TestCase):
    def test_slot_target_boundary(self):
        slot = 0x3E0000
        self.assertTrue(v2.slot_report(slot - 512 * 1024, slot)["meets_512kib_target"])
        self.assertFalse(v2.slot_report(slot - 512 * 1024 + 1, slot)["meets_512kib_target"])
        self.assertFalse(v2.slot_report(slot + 1, slot)["fits"])

    def test_partition_size(self):
        csv_text = "# Name, Type, SubType, Offset, Size\nnvs, data, nvs, 0x11000, 0xC000\nota_0, app, ota_0, 0x20000, 0x3E0000\n"
        self.assertEqual(v2.partition_size(csv_text, "ota_0"), 0x3E0000)
        with self.assertRaises(ValueError):
            v2.partition_size(csv_text + "ota_0, app, ota_0, 0x400000, 0x3E0000\n", "ota_0")

    @unittest.skipUnless((SDK_PROJECT / "partitions_muse_8mb.csv").exists(), "pinned SDK not fetched")
    def test_real_partition_table_slot(self):
        text = (SDK_PROJECT / "partitions_muse_8mb.csv").read_text(encoding="utf-8")
        self.assertEqual(v2.partition_size(text, "ota_0"), 0x3E0000)
        self.assertEqual(v2.partition_size(text, "ota_1"), 0x3E0000)

    def test_signature_block_detection(self):
        body = bytes(8192)
        sig = bytes([0xE7, 0x02]) + bytes(4094)
        self.assertTrue(v2.signature_block(body + sig)["present"])
        self.assertFalse(v2.signature_block(body + bytes(4096))["present"])
        self.assertFalse(v2.signature_block(body + b"\x00")["aligned_4k"])

    def test_symbol_counts(self):
        nm = ("4200a000 T amusant_diag_console\n4200b000 T wasm_runtime_init\n3fc90000 B s_hid_state\n"
              "4200c000 T amusant_diag_format\n         U printf\n")
        self.assertEqual(v2.symbol_counts(nm), {"amusant": 2, "wamr": 1, "hid": 1})

    def test_compare_components(self):
        a = {"x": {"abbrev_name": "liba.a", "size": 10, "memory_types": {"DIRAM": {"size": 4}}},
             "y": {"abbrev_name": "libb.a", "size": 5, "memory_types": {}}}
        b = {"x": {"abbrev_name": "liba.a", "size": 10, "memory_types": {"DIRAM": {"size": 4}}},
             "z": {"abbrev_name": "libc.a", "size": 7, "memory_types": {}}}
        rows = v2.compare_components(v2.component_sizes(a), v2.component_sizes(b))
        self.assertEqual(rows, [("libc.a", 0, 7, 7), ("libb.a", 5, 0, -5)])


def signed_image(body_len: int = 8192) -> bytearray:
    """A synthetic signed app: 4 KiB-aligned body + a sector whose first block has
    the RSA magic/version, the body's SHA-256 and a valid CRC32 (key and signature zero)."""
    body = bytes((i * 7) & 0xFF for i in range(body_len))
    blk = bytearray(b"\xff" * 4096)
    blk[0:4] = bytes([0xE7, 0x02, 0, 0])
    blk[4:36] = hashlib.sha256(body).digest()
    blk[36:1196] = bytes(1160)
    struct.pack_into("<I", blk, 1196, zlib.crc32(bytes(blk[:1196])) & 0xFFFFFFFF)
    return bytearray(body) + blk


class SignatureAndLinkCheckTests(unittest.TestCase):
    def test_valid_signature_sector(self):
        info = v2.signature_block(bytes(signed_image()))
        self.assertTrue(info["present"] and info["crc_ok"] and info["digest_ok"], info)
        self.assertEqual(v2.signature_problems(info), [])

    def test_missing_or_corrupt_signature_fails(self):
        self.assertTrue(v2.signature_problems(v2.signature_block(bytes(8192) + bytes(4096))))  # no magic
        self.assertTrue(v2.signature_problems(v2.signature_block(bytes(signed_image()) + b"\x00")))  # unaligned
        bad_crc = signed_image()
        bad_crc[-4096 + 1196] ^= 0x01
        self.assertIn("signature block CRC32 mismatch", v2.signature_problems(v2.signature_block(bytes(bad_crc))))
        bad_body = signed_image()
        bad_body[100] ^= 0x01  # body changed after signing: digest no longer matches
        self.assertIn("signature block image digest does not match the image",
                      v2.signature_problems(v2.signature_block(bytes(bad_body))))

    def test_link_rules(self):
        clean = {"amusant": 0, "wamr": 0, "hid": 0}
        self.assertEqual(v2.link_problems("Upstream", clean, False), [])
        self.assertEqual(v2.link_problems("FeatureOff", clean, False), [])
        self.assertEqual(v2.link_problems("Diag", dict(clean, amusant=3), True), [])
        self.assertTrue(v2.link_problems("Diag", clean, True))  # no amusant code linked
        self.assertTrue(v2.link_problems("Diag", dict(clean, amusant=3), False))  # no console word
        self.assertTrue(v2.link_problems("FeatureOff", dict(clean, amusant=1), False))
        self.assertTrue(v2.link_problems("FeatureOff", clean, True))
        for variant in ("Upstream", "FeatureOff", "Diag"):
            self.assertTrue(v2.link_problems(variant, dict(clean, amusant=3, wamr=1), True), variant)
            self.assertTrue(v2.link_problems(variant, dict(clean, amusant=3, hid=2), True), variant)


    def test_symbol_counts_are_required(self):
        self.assertEqual(v2.link_problems("FeatureOff", None, False), ["symbol counts missing (nm output required)"])
        self.assertTrue(v2.link_problems("FeatureOff", {"amusant": 0, "wamr": 0}, False))  # hid missing
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            v2.main(["report", "--variant", "Diag", "--build-dir", "b", "--partitions", "p", "--out", "o"])


# --------------------------------------------------------------------------- SDK tree guard

def git(root: Path, *args: str) -> str:
    r = subprocess.run(["git", "-c", "core.autocrlf=false", "-c", "user.name=t", "-c", "user.email=t@t",
                        "-C", str(root), *args], capture_output=True, text=True)
    if r.returncode != 0:
        raise AssertionError(f"git {args}: {r.stderr}")
    return r.stdout


SEAM_BASE = "".join(f"line {i}\n" for i in range(1, 41))


@unittest.skipUnless(shutil.which("git"), "git not on PATH")
class SdkTreeGuardTests(unittest.TestCase):
    """v2_tools.sdk_tree_problems on a scratch repository (real git, no fakes)."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "sdk"
        (self.root / "main").mkdir(parents=True)
        git(self.root, "init", "-q")
        (self.root / ".gitignore").write_bytes(b"build-*/\n")
        (self.root / "main" / "glue.c").write_bytes(SEAM_BASE.encode())
        (self.root / "main" / "other.c").write_bytes(b"int other;\n")
        git(self.root, "add", "-A")
        git(self.root, "commit", "-q", "-m", "base")
        # The seam: one added line near the top of glue.c, taken as a patch.
        glue = self.root / "main" / "glue.c"
        glue.write_bytes(SEAM_BASE.replace("line 5\n", "line 5\n#if SEAM\n#endif\n").encode())
        self.patch = Path(self.tmp.name) / "seam.patch"
        self.patch.write_bytes(git(self.root, "diff").encode())
        git(self.root, "checkout", "-q", "--", ".")

    def tearDown(self):
        self.tmp.cleanup()

    def apply_seam(self):
        git(self.root, "apply", str(self.patch))

    def problems(self, patches, allowed=()):
        return v2.sdk_tree_problems(self.root, patches, list(allowed))

    def test_pristine_tree_without_patches_is_clean(self):
        self.assertEqual(self.problems([]), [])

    def test_exactly_the_seam_is_clean(self):
        self.apply_seam()
        self.assertEqual(self.problems([self.patch]), [])

    def test_seam_applied_but_not_expected(self):
        self.apply_seam()
        self.assertEqual(self.problems([]), ["tracked file differs from HEAD + seam patches: M main/glue.c"])

    def test_seam_expected_but_missing(self):
        self.assertEqual(self.problems([self.patch]), ["tracked file differs from HEAD + seam patches: M main/glue.c"])

    def test_foreign_hunk_in_a_seam_file_is_caught(self):
        self.apply_seam()
        glue = self.root / "main" / "glue.c"
        glue.write_bytes(glue.read_bytes().replace(b"line 35\n", b"line 35 edited by someone\n"))
        # The old name-based guard accepted this: reverse --check still succeeds.
        subprocess.run(["git", "-C", str(self.root), "apply", "--reverse", "--check", str(self.patch)], check=True)
        self.assertEqual(self.problems([self.patch]), ["tracked file differs from HEAD + seam patches: M main/glue.c"])

    def test_edit_outside_the_seam_files_is_caught(self):
        self.apply_seam()
        (self.root / "main" / "other.c").write_bytes(b"int other = 1;\n")
        self.assertEqual(self.problems([self.patch]), ["tracked file differs from HEAD + seam patches: M main/other.c"])

    def test_deleted_file_is_caught(self):
        (self.root / "main" / "other.c").unlink()
        self.assertEqual(self.problems([]), ["tracked file differs from HEAD + seam patches: D main/other.c"])

    def test_untracked_files(self):
        (self.root / "components" / "amusant").mkdir(parents=True)
        (self.root / "components" / "amusant" / "x.c").write_bytes(b"x\n")
        (self.root / "components" / "stray").mkdir(parents=True)
        (self.root / "components" / "stray" / "y.c").write_bytes(b"y\n")
        (self.root / "build-v2").mkdir()
        (self.root / "build-v2" / "out.o").write_bytes(b"o")  # ignored by the SDK's .gitignore
        self.assertEqual(self.problems([], ["components/amusant"]), ["untracked file: components/stray/y.c"])
        self.assertEqual(sorted(self.problems([])),
                         ["untracked file: components/amusant/x.c", "untracked file: components/stray/y.c"])
        # A prefix is a directory, not a name prefix.
        self.assertTrue(self.problems([], ["components/amu"]))

    def test_checkout_and_real_index_untouched(self):
        self.apply_seam()
        before = (self.root / "main" / "glue.c").read_bytes()
        self.problems([self.patch])
        self.assertEqual((self.root / "main" / "glue.c").read_bytes(), before)
        self.assertEqual(git(self.root, "diff", "--cached", "--name-only"), "")

    def test_applied_prefix_of_stacked_patches(self):
        """Two patches touching adjacent lines of one file (as a later stacked seam can in
        muse_glue.c): `git apply --reverse --check` of the first alone fails once the second
        is on, so the build entry counts the applied prefix by content instead."""
        self.apply_seam()
        glue = self.root / "main" / "glue.c"
        glue.write_bytes(glue.read_bytes().replace(b"#endif\n", b"#endif\n#if SEAM2\n#endif\n"))
        second = Path(self.tmp.name) / "seam2.patch"
        idx = Path(self.tmp.name) / "idx"
        env_idx = {"GIT_INDEX_FILE": str(idx)}
        import os
        subprocess.run(["git", "-C", str(self.root), "read-tree", "HEAD"], env=dict(os.environ, **env_idx), check=True)
        subprocess.run(["git", "-c", "core.autocrlf=false", "-C", str(self.root), "apply", "--cached", str(self.patch)],
                       env=dict(os.environ, **env_idx), check=True)
        second.write_bytes(subprocess.run(["git", "-c", "core.autocrlf=false", "-C", str(self.root), "diff"],
                                          env=dict(os.environ, **env_idx), capture_output=True, check=True).stdout)
        patches = [self.patch, second]
        self.assertEqual(v2.applied_prefix(self.root, patches, []), 2)
        r = subprocess.run(["git", "-C", str(self.root), "apply", "--reverse", "--check", str(self.patch)],
                           capture_output=True)
        self.assertNotEqual(r.returncode, 0, "the first patch alone no longer reverse-applies")
        git(self.root, "apply", "--reverse", str(second))
        self.assertEqual(v2.applied_prefix(self.root, patches, []), 1)
        git(self.root, "apply", "--reverse", str(self.patch))
        self.assertEqual(v2.applied_prefix(self.root, patches, []), 0)
        (self.root / "main" / "other.c").write_bytes(b"int other = 2;\n")  # someone's edit: no prefix matches
        self.assertEqual(v2.applied_prefix(self.root, patches, []), -1)

    def test_patch_that_does_not_apply(self):
        bad = Path(self.tmp.name) / "bad.patch"
        bad.write_bytes(self.patch.read_bytes().replace(b" line 4\n", b" line 4 changed\n"))
        self.assertTrue(self.problems([bad])[0].startswith("seam patch bad.patch does not apply to HEAD"))


@unittest.skipUnless((SDK_PROJECT / "main" / "mg_glue.c").exists(), "pinned SDK not fetched (.cache/v2/sdk)")
class PinnedSdkTreeTests(unittest.TestCase):
    def test_cache_is_in_a_clean_variant_state(self):
        sdk = ROOT / MANIFEST["sdk"]["checkout_dir"]
        overlay = MANIFEST["overlay_component"]["destination"]
        with tempfile.TemporaryDirectory() as tmp:
            lfs = []
            for entry in ALL_PATCHES:
                lf = Path(tmp) / (Path(entry["file"]).name + ".lf")
                lf.write_bytes(v2.to_lf((ROOT / entry["file"]).read_bytes()))
                lfs.append(lf)
            prefix = v2.applied_prefix(sdk, lfs, [overlay])   # any leading run of the series
            pristine = v2.sdk_tree_problems(sdk, [], [])
        self.assertTrue(prefix >= 0 or pristine == [],
                        f"SDK cache is neither the Upstream nor a patch-series state (prefix {prefix}): {pristine}")


# --------------------------------------------------------------------------- wired-only console words


def c_function_body(source: str, signature: str) -> str:
    start = source.find(signature)
    if start < 0:
        raise AssertionError(f"{signature!r} not found in the pinned SDK")
    i = source.index("{", start)
    depth = 0
    for j in range(i, len(source)):
        if source[j] == "{":
            depth += 1
        elif source[j] == "}":
            depth -= 1
            if depth == 0:
                return source[i:j + 1]
    raise AssertionError(f"unbalanced braces after {signature!r}")


def amusant_console_words() -> set[str]:
    words = set()
    for path in (ROOT / "components" / "amusant").rglob("*.[ch]"):
        words |= set(re.findall(r'#define\s+AMUSANT_\w*_WORD\s+"([^"]+)"', path.read_text(encoding="utf-8")))
    return words


class AmusantConsoleWordTests(unittest.TestCase):
    def test_words_are_declared_centrally(self):
        words = amusant_console_words()
        self.assertEqual(words, {"amusant.diag"})
        for path in (ROOT / "components" / "amusant").rglob("*.c"):
            text = re.sub(r'#define\s+AMUSANT_\w*_WORD\s+"[^"]+"', "", path.read_text(encoding="utf-8"))
            self.assertNotIn('"amusant.', text, f"{path.name}: console word literal outside an AMUSANT_*_WORD define")

    def test_every_console_handler_checks_the_wired_source(self):
        """Review condition 4: each Amusant console handler refuses lines that are not from the wired console task."""
        handlers = {"amusant_diag.c": "bool amusant_diag_console("}
        for name, sig in handlers.items():
            body = c_function_body((ROOT / "components" / "amusant" / name).read_text(encoding="utf-8"), sig)
            self.assertIn("amusant_diag_wired_source(", body, name)
            self.assertIn("pcTaskGetName(NULL)", body, name)
            self.assertIn("error wired-only", body, name)
            self.assertLess(body.index("amusant_diag_wired_source("), body.index("return true;"), name)


# --------------------------------------------------------------------------- build output

def evidence(variant: str):
    path = EVIDENCE / variant / "summary.json"
    return json.loads(path.read_text(encoding="utf-8")) if path.exists() else None


class BuildEvidenceTests(unittest.TestCase):
    """Real build output (skipped, with the reason, until the corresponding build has run)."""

    def check_common(self, variant, rep):
        self.assertEqual(rep["config_problems"], [])
        self.assertTrue(rep["fits"])
        self.assertTrue(rep["signature_block"]["present"], "upstream signs app images (no hardware Secure Boot)")
        self.assertEqual(rep["slot_bytes"], 0x3E0000)
        self.assertIn("symbol_counts", rep, "summary without nm symbol counts (nm is required)")
        self.assertEqual(rep["symbol_counts"]["wamr"], 0, "WAMR linked into core")
        self.assertEqual(rep["symbol_counts"]["hid"], 0, "BLE HID linked into core")
        self.assertEqual(v2.link_problems(variant, rep["symbol_counts"], rep["bin_contains_amusant_diag_word"]), [])

    def check_schema2(self, variant):
        rep = evidence(variant)
        if rep is None:
            self.skipTest(f"{variant} build NOT RUN")
        if rep.get("report_schema", 1) < 2:
            self.skipTest(f"{variant} summary predates the signature CRC/digest checks (report schema 1); rebuild to check")
        self.assertTrue(rep["signature_block"]["crc_ok"])
        self.assertTrue(rep["signature_block"]["digest_ok"])
        self.assertEqual(rep["signature_problems"], [])
        self.assertEqual(rep["link_problems"], [])

    @unittest.skipUnless(evidence("Upstream"), "Upstream build NOT RUN")
    def test_upstream(self):
        rep = evidence("Upstream")
        self.check_common("Upstream", rep)
        self.assertFalse(rep["bin_contains_amusant_diag_word"])
        self.assertEqual(rep["symbol_counts"]["amusant"], 0)

    @unittest.skipUnless(evidence("FeatureOff"), "FeatureOff build NOT RUN")
    def test_feature_off_links_no_amusant_code(self):
        rep = evidence("FeatureOff")
        self.check_common("FeatureOff", rep)
        self.assertFalse(rep["bin_contains_amusant_diag_word"])
        self.assertEqual(rep["symbol_counts"]["amusant"], 0)

    @unittest.skipUnless(evidence("Diag"), "Diag build NOT RUN")
    def test_diag_links_the_console_word(self):
        rep = evidence("Diag")
        self.check_common("Diag", rep)
        self.assertTrue(rep["bin_contains_amusant_diag_word"])
        self.assertGreater(rep["symbol_counts"]["amusant"], 0)


    def test_upstream_signature_sector(self):
        self.check_schema2("Upstream")

    def test_feature_off_signature_sector(self):
        self.check_schema2("FeatureOff")

    def test_diag_signature_sector(self):
        self.check_schema2("Diag")


if __name__ == "__main__":
    unittest.main()
