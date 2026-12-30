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
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

from _ps_runner import WarmPowerShell

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("v2_tools", ROOT / "scripts" / "v2" / "v2_tools.py")
v2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(v2)

MANIFEST = json.loads((ROOT / "config" / "v2" / "sources.json").read_text(encoding="utf-8"))
EVIDENCE = ROOT / ".cache" / "v2" / "evidence"
SDK_PROJECT = ROOT / ".cache" / "v2" / "sdk" / "esp32"
# The v2 patch series: the seams (0001-0006, the rules below) and the task 10 companion patches
# (0007-0011, checked in test_companion.py). Per-seam rules apply to the seam group only.
ALL_PATCHES = MANIFEST["seam_patches"]
SEAM_PATCHES = [e for e in ALL_PATCHES if e.get("group", "seam") == "seam"]
SEAM_ALLOWED_FILES = {
    "esp32/main/CMakeLists.txt", "esp32/main/muse_glue.c",  # 0001, 0003: console words
    # 0002 (G1 task 4): PMIC lock and the IR rail/amp seam, the speaker-write hook, the header requirement
    "esp32/components/muse/CMakeLists.txt", "esp32/components/muse/boards/board_m5stack_sticks3.c",
    "esp32/components/muse/muse_audio.c",
    # 0004, 0005 (G1 task 5): the Tools row in the two-button menu, the owner-data wipe hook
    "esp32/components/muse/muse_menu.c", "esp32/main/owner_data.c",
    # 0006 (G1 task 6): the Muse commands. The only patch allowed near registration and dispatch.
    "esp32/main/noise_control.cpp", "esp32/main/app.c",
}
# Named files of the Muse stage (tests that exercise one named patch or file, like the named-variant tests).
MUSE_SEAM = "patches/v2/0006-amusant-muse-commands-seam.patch"
GUIDE_FILE = ROOT / "components" / "amusant" / "guide" / "muse-ir.md"
GUIDE_CFG_VALUE = '"components/amusant/guide/muse-ir.md"'
SCRIPTS = {name: (ROOT / "scripts" / "v2" / name).read_text(encoding="utf-8")
           for name in ("Build-AmusantV2.ps1", "Invoke-AmusantBuildAwake.ps1")}


KCONFIG_NAMES = set(re.findall(r"(?m)^    config (\w+)", (ROOT / "components" / "amusant" / "Kconfig").read_text(encoding="utf-8")))


def patch_text(entry) -> str:
    return v2.to_lf((ROOT / entry["file"]).read_bytes()).decode("utf-8")


class ManifestTests(unittest.TestCase):
    def test_pins(self):
        self.assertEqual(MANIFEST["sdk"]["commit"], "b09e6df2566593e463a9181512e1d3314ec480c9")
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

    def test_manifest_matches_the_files_in_the_tree(self):
        """Derived, not typed (R1-5): each stacked PR changes the manifest together with its files, and this stays true.
        Every patch on disk is declared, in file order; every v2 overlay file is used by a variant."""
        on_disk = sorted(p.relative_to(ROOT).as_posix() for p in (ROOT / "patches" / "v2").glob("*.patch"))
        self.assertEqual([e["file"] for e in ALL_PATCHES], on_disk)
        overlays = {p.relative_to(ROOT).as_posix() for p in (ROOT / "config").glob("sdkconfig.muse-amusant-v2*")}
        used = {rel for spec_ in MANIFEST["variants"].values() for rel in spec_["extra_defaults"]}
        self.assertEqual(used, overlays)
        self.assertEqual(len({e["file"][len("patches/v2/"):len("patches/v2/") + 4] for e in ALL_PATCHES}), len(ALL_PATCHES),
                         "patch numbers are unique")


class VariantContractTests(unittest.TestCase):
    """sources.json is the single source of truth for the variant set (R1-4)."""

    def test_v2_tools_derives_its_variants_from_the_manifest(self):
        self.assertEqual(set(v2.MANIFEST_VARIANTS), set(MANIFEST["variants"]))
        self.assertEqual(set(v2.V2_VARIANT_SYMBOLS), set(MANIFEST["variants"]) - {"Upstream"})
        self.assertEqual(v2.V2_VARIANT_SYMBOLS["FeatureOff"], [])
        self.assertEqual(v2.V2_VARIANT_SYMBOLS["Diag"], ["CONFIG_AMUSANT", "CONFIG_AMUSANT_DIAG"])
        for name, symbols in v2.V2_VARIANT_SYMBOLS.items():  # no symbol outside the Kconfig of this tree
            for symbol in symbols:
                self.assertIn(symbol[len("CONFIG_"):], KCONFIG_NAMES, f"{name}: {symbol}")

    def test_scripts_hard_code_no_variant_list(self):
        for name, text in SCRIPTS.items():
            self.assertFalse("ValidateSet" in text, f"{name}: the variant set must come from sources.json")
            self.assertTrue("sources.json" in text, name)
    def test_every_documented_variant_example_is_declared(self):
        """Derived (R1-5): a '-Variant X' in a script, AGENTS.md or docs/v2 names a variant the manifest declares."""
        texts = {**{f"scripts/v2/{n}": t_ for n, t_ in SCRIPTS.items()}, "AGENTS.md": (ROOT / "AGENTS.md").read_text(encoding="utf-8")}
        for doc in sorted((ROOT / "docs" / "v2").glob("*.md")):
            texts[doc.relative_to(ROOT).as_posix()] = doc.read_text(encoding="utf-8")
        for name, text in texts.items():
            for used_name in re.findall(r"-Variant\s+(\w+)", text):
                self.assertIn(used_name, MANIFEST["variants"], f"{name}: -Variant {used_name}")

    def test_build_script_help_does_not_repeat_the_variant_list(self):
        """R1-5: the help text names no variant; the refusal message lists the manifest's variants and descriptions."""
        script = SCRIPTS["Build-AmusantV2.ps1"]
        doc = script.split("#>")[0]
        for name in MANIFEST["variants"]:
            self.assertFalse(re.search(rf"^\s+{name}\s+- ", doc, flags=re.M), f"help lists {name}")
        self.assertIn("$manifest.variants.PSObject.Properties", script.split("#>", 1)[1])
        self.assertIn("$($_.Value.description)", script)

    def test_manifest_schema_is_checked_by_both_entry_points(self):
        self.assertEqual(MANIFEST["schema"], v2.SUPPORTED_MANIFEST_SCHEMA)
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "sources.json"
            p.write_text(json.dumps(dict(MANIFEST, schema=2)), encoding="utf-8")
            with self.assertRaises(ValueError):
                v2.load_manifest(p)
        self.assertTrue("$manifest.schema -ne 1" in SCRIPTS["Build-AmusantV2.ps1"])

    def test_unknown_variant_is_refused_by_the_tooling(self):
        problems = v2.check_config(base_cfg(), "NoSuchVariant")
        self.assertEqual(problems[-1], "unknown variant NoSuchVariant")
        self.assertNotIn("NoSuchVariant", v2.MANIFEST_VARIANTS)

    @unittest.skipUnless(sys.platform == "win32" and shutil.which("powershell"), "Windows PowerShell 5.1 only (NOT RUN elsewhere)")
    def test_scripts_refuse_a_variant_not_in_the_manifest(self):
        ps = WarmPowerShell("powershell")
        try:
            first = next(iter(MANIFEST["variants"]))
            for name in SCRIPTS:
                for bad in ("NoSuchVariant", "x" + first):
                    r = ps.run_file(ROOT / "scripts" / "v2" / name, ["-Variant", bad])
                    self.assertNotEqual(r.returncode, 0, f"{name} -Variant {bad}")
                    self.assertTrue("not declared in config/v2/sources.json" in r.stdout + r.stderr, f"{name} -Variant {bad}")
                    if name == "Build-AmusantV2.ps1":  # the refusal lists what the manifest declares, with descriptions
                        shown = re.sub(r"\s+", " ", r.stdout + r.stderr)
                        for vname, vspec in MANIFEST["variants"].items():
                            self.assertIn(vname, shown)
                            self.assertIn(re.sub(r"\s+", "", vspec["description"])[:40], re.sub(r"\s+", "", shown))   # the console wraps lines
        finally:
            ps.close()

    def test_build_script_serializes_builds_on_the_shared_sdk_cache(self):
        text = SCRIPTS["Build-AmusantV2.ps1"]
        self.assertTrue("[IO.FileShare]::None" in text)   # exclusive OS lock, released if the process dies
        self.assertTrue("prepare.marker" in text)        # half-prepared tree from a crashed run is reported
        self.assertTrue(text.index("build.lock") < text.index("applied-prefix"), "lock must precede any tree change")


WIN_PS = unittest.skipUnless(sys.platform == "win32" and shutil.which("powershell"),
                             "Windows PowerShell 5.1 only (NOT RUN elsewhere: junction semantics are Windows-specific)")
TOOL_DIRS = ("tools/node-v24.24.0-win-x64", "noto-tc-font-build/node_modules/lv_font_conv",
             "noto-tc-font-build/python/fontTools", "noto-tc-font-build/npm-cache/_logs")
GOOD_FONT = b"/* pinned font */"
class FontToolCleanupTests(unittest.TestCase):
    """Prepare-NotoTcFont.ps1 -CleanupOnly and the existing-font check. Each test runs a COPY of the script inside a fake
    repository in the OS temp dir (the script derives its repo root from its own location), so no real repository, no
    network and no tools are involved. Junction cases put a 'victim' tree with sentinel files behind the link."""
    @classmethod
    def setUpClass(cls):
        cls._ps = WarmPowerShell("powershell") if (sys.platform == "win32" and shutil.which("powershell")) else None
    @classmethod
    def tearDownClass(cls):
        if cls._ps is not None:
            cls._ps.close()
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="prep-font-test-"))
        self.links: list[Path] = []
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.addCleanup(self._remove_links)             # runs first (LIFO): links go before their parent tree
    def _remove_links(self):
        for link in reversed(self.links):
            subprocess.run(["cmd", "/c", "rmdir", str(link)], capture_output=True)   # removes the link, never its target
    def _junction(self, link: Path, target: Path):
        mk = subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target)], capture_output=True, text=True)
        if mk.returncode != 0:
            self.skipTest("could not create a junction (not permitted here): " + mk.stdout + mk.stderr)
        self.links.append(link)
    def _layout(self, root: Path) -> Path:
        script = root / "scripts" / "v2" / "Prepare-NotoTcFont.ps1"
        script.parent.mkdir(parents=True)
        shutil.copyfile(ROOT / "scripts" / "v2" / "Prepare-NotoTcFont.ps1", script)
        (root / "config" / "v2").mkdir(parents=True)
        (root / "config" / "v2" / "sources.json").write_text(json.dumps(
            {"cjk_tc_font": {"generated_sha256": hashlib.sha256(GOOD_FONT).hexdigest()}}), encoding="utf-8")
        c = root / ".cache" / "v2"
        for d in TOOL_DIRS + ("fonts",):
            (c / d).mkdir(parents=True)
            (c / d / "f.txt").write_text("x", encoding="utf-8")
        for keep in ("noto-tc-font-build/NotoSansCJKtc-Regular.otf", "noto-tc-font-build/noto_tc_subset.json",
                     "noto-tc-font-build/noto_tc_symbols.txt", "noto-tc-font-build/muse_font_cjk_tc_16.c"):
            (c / keep).write_text("keep", encoding="utf-8")
        return script
    @staticmethod
    def _files(root: Path) -> list[str]:
        return sorted(str(p.relative_to(root)) for p in root.rglob("*") if p.is_file())
    def _run(self, script: Path, *args: str):
        assert self._ps is not None
        return self._ps.run_file(script, list(args))
    def _victim(self) -> tuple[Path, list[str]]:
        victim = self.tmp / "victim"
        self._layout(victim)
        return victim, self._files(victim)
    def _assert_refused(self, r, repo: Path, victim: Path, before: list[str], repo_before: list[str]):
        out = r.stdout + r.stderr
        self.assertNotEqual(r.returncode, 0, out)
        self.assertIn("Refusing to delete", out)
        self.assertIn("junction or symbolic link", out)
        self.assertIn("nothing was deleted", out)
        self.assertEqual(self._files(victim), before, "the victim tree behind the link was modified")
        self.assertEqual(self._files(repo), repo_before, "a refused cleanup must not delete anything (no partial state)")
    @WIN_PS
    def test_cleanup_removes_only_the_tool_dirs(self):
        script = self._layout(self.tmp / "repo")
        (self.tmp / "outside").mkdir()
        (self.tmp / "outside" / "precious.txt").write_text("keep", encoding="utf-8")
        r = self._run(script, "-CleanupOnly")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        c = self.tmp / "repo" / ".cache" / "v2"
        for gone in ("tools", "noto-tc-font-build/node_modules", "noto-tc-font-build/python", "noto-tc-font-build/npm-cache"):
            self.assertFalse((c / gone).exists(), gone)
        for kept in ("noto-tc-font-build/NotoSansCJKtc-Regular.otf", "noto-tc-font-build/noto_tc_subset.json",
                     "noto-tc-font-build/noto_tc_symbols.txt", "fonts/f.txt"):
            self.assertTrue((c / kept).exists(), kept)
        self.assertTrue((self.tmp / "outside" / "precious.txt").exists())
    @WIN_PS
    def test_cleanup_with_absent_tool_dirs_succeeds(self):
        script = self._layout(self.tmp / "repo")
        shutil.rmtree(self.tmp / "repo" / ".cache" / "v2" / "tools")
        r = self._run(script, "-CleanupOnly")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
    @WIN_PS
    def test_cleanup_refuses_a_junction_inside_a_tool_dir(self):
        repo = self.tmp / "repo"
        script = self._layout(repo)
        victim, before = self._victim()
        self._junction(repo / ".cache" / "v2" / "tools" / "node-v24.24.0-win-x64" / "escape", victim)
        repo_before = self._files(repo)
        self._assert_refused(self._run(script, "-CleanupOnly"), repo, victim, before, repo_before)
    @WIN_PS
    def test_cleanup_refuses_when_the_target_itself_is_a_junction(self):
        repo = self.tmp / "repo"
        script = self._layout(repo)
        victim, before = self._victim()
        shutil.rmtree(repo / ".cache" / "v2" / "tools")
        self._junction(repo / ".cache" / "v2" / "tools", victim / ".cache" / "v2" / "tools")
        repo_before = self._files(repo)
        self._assert_refused(self._run(script, "-CleanupOnly"), repo, victim, before, repo_before)
    def _ancestor_case(self, ancestor: str):
        repo = self.tmp / "repo"
        script = self._layout(repo)
        victim, before = self._victim()
        link = repo / ancestor
        shutil.rmtree(link)                  # replace the real directory by a junction to the same-named victim directory
        self._junction(link, victim / ancestor)
        repo_before = self._files(repo)
        self._assert_refused(self._run(script, "-CleanupOnly"), repo, victim, before, repo_before)
    @WIN_PS
    def test_cleanup_refuses_when_cache_is_a_junction(self):
        self._ancestor_case(".cache")
    @WIN_PS
    def test_cleanup_refuses_when_cache_v2_is_a_junction(self):
        self._ancestor_case(".cache/v2")
    @WIN_PS
    def test_cleanup_refuses_when_the_font_build_dir_is_a_junction(self):
        self._ancestor_case(".cache/v2/noto-tc-font-build")
    @WIN_PS
    def test_cleanup_refuses_when_the_repo_root_is_reached_through_a_junction(self):
        repo = self.tmp / "repo"
        self._layout(repo)
        victim, before = self._victim()      # unused target; keeps the same assertions
        self._junction(self.tmp / "via_link", repo)
        repo_before = self._files(repo)
        r = self._run(self.tmp / "via_link" / "scripts" / "v2" / "Prepare-NotoTcFont.ps1", "-CleanupOnly")
        self._assert_refused(r, repo, victim, before, repo_before)
    @WIN_PS
    def test_existing_font_is_reused_only_if_its_sha256_matches_the_pin(self):
        repo = self.tmp / "repo"
        script = self._layout(repo)
        font = repo / ".cache" / "v2" / "fonts" / "muse_font_cjk_tc_16.c"
        font.write_bytes(b"/* tampered */")
        r = self._run(script)
        self.assertNotEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("manifest pin", r.stdout + r.stderr)
        self.assertTrue((repo / ".cache" / "v2" / "tools").exists(), "a refused font check must not start the cleanup")
        font.write_bytes(GOOD_FONT)
        r = self._run(script)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("Already generated, SHA-256 matches the pin", r.stdout)
    def test_script_structure_cleanup_safety_and_params(self):
        text = (ROOT / "scripts" / "v2" / "Prepare-NotoTcFont.ps1").read_text(encoding="utf-8")
        remove = text.split("function Remove-FontTools", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("Test-DeleteTarget", remove)                  # Remove-FontTools calls the ancestor check
        self.assertIn("nothing was deleted", remove)
        check = text.split("function Test-DeleteTarget", 1)[1].split("\nfunction Remove-FontTools", 1)[0]
        for needle in ("Get-Item -LiteralPath $current -Force", "ReparsePoint", "GetPathRoot", "GetFullPath",
                       "$allowedToolDirs -notcontains", "GetFileSystemInfos"):
            self.assertIn(needle, check, needle)
        self.assertNotIn("Get-ChildItem", check)                    # the subtree walk never follows links
        self.assertIn("[switch]$NoCleanup", text)
        self.assertNotIn("CleanupTools", text)
        self.assertIn("$env:PATH = $originalPath", text)            # PATH restored in finally
        self.assertTrue(text.index("finally {\n    $env:PATH") > text.index("$originalPath = $env:PATH"))
        self.assertIn("Remove-FontTools", text.split("finally {\n    $env:PATH", 1)[1])   # cleanup also runs after a failure
        self.assertIn("manifest pin", text.split("if (Test-Path -LiteralPath $out)", 1)[1].split("return", 1)[0])
        self.assertIn('--cache (Join-Path $fontDir "npm-cache")', text)
        self.assertIn("--no-cache-dir", text)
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
            if entry["file"] == MUSE_SEAM:
                continue  # checked below
            text = patch_text(entry)
            for path in v2.patch_files(text):
                self.assertNotIn("noise_control", path)  # build_register_json(), device.health
                self.assertNotEqual(path, "esp32/main/app.c")  # on_ws_command()
            self.assertNotIn("build_register_json", text)
            self.assertNotIn("add_command", text)

    def test_muse_seam_is_additive_and_gated_by_its_own_symbol(self):
        """Task 6: 0006 only adds lines (identity, handshake and every other command stay as they are),
        every one behind CONFIG_AMUSANT_IR_MUSE, in exactly the two files the seams need."""
        entry = next(e for e in SEAM_PATCHES if e["file"] == MUSE_SEAM)
        text = patch_text(entry)
        self.assertEqual(set(v2.patch_files(text)), {"esp32/main/noise_control.cpp", "esp32/main/app.c"})
        body = [l for l in text.splitlines() if l.startswith(("+", "-")) and not l.startswith(("+++", "---"))]
        self.assertTrue(body)
        self.assertEqual([l for l in body if l.startswith("-")], [], "the seam removes nothing")
        for path in v2.patch_files(text):
            depth = 0
            for line in v2.added_lines(text, path):
                s = line.strip()
                if s.startswith("#if CONFIG_AMUSANT_IR_MUSE"):
                    depth += 1
                elif s.startswith("#endif") and depth:
                    depth -= 1
                else:
                    self.assertGreater(depth, 0, f"{path}: ungated added line: {line!r}")
            self.assertEqual(depth, 0, path)
        added = "\n".join(l[1:] for l in body)
        for forbidden in ("handshake", "identity_", "node_id", "proof", "device.unpair", "device.health"):
            self.assertNotIn(forbidden, added)
        self.assertEqual(added.count("amusant_muse_advertise("), 1)
        self.assertEqual(added.count("amusant_muse_session_started("), 2)
        self.assertEqual(added.count("amusant_muse_command("), 1)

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

    def test_cmake_seams_only_add_the_component(self):
        """Requirements cannot depend on Kconfig, so CMake seams are unconditional: they may only
        name the amusant component (headers only when every feature is off)."""
        seen = set()
        for entry in SEAM_PATCHES:
            text = patch_text(entry)
            for path in v2.patch_files(text):
                if not path.endswith("CMakeLists.txt"):
                    continue
                seen.add(path)
                added = [l.split("#")[0].strip() for l in v2.added_lines(text, path)]
                for a in (a for a in added if a):
                    self.assertRegex(a, r"^(amusant|list\(APPEND \w+ amusant\))$", f"{path}: {a!r}")
        self.assertEqual(seen, {"esp32/main/CMakeLists.txt", "esp32/components/muse/CMakeLists.txt"})

    def test_kconfig_defaults_off(self):
        kconfig = (ROOT / "components" / "amusant" / "Kconfig").read_text(encoding="utf-8")
        blocks = re.split(r"^\s*config\s+", kconfig, flags=re.M)[1:]
        self.assertTrue(blocks)
        for block in blocks:
            name = block.split()[0]
            self.assertTrue(name.startswith("AMUSANT"), name)
            self.assertRegex(block, r"\n\s*default n\b", name)
            self.assertNotRegex(block, r"\n\s*select\s", f"{name} must not select other features yet")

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
        self.assertEqual(sources, 26)  # diag 2, IR 6, store 2, tools 2, presets 2 (table, long frames), learn_long 2 (decoder, shared long fallback), raw dump 1, external receiver 1, external emitter 2 + sendcap 1, Muse 3, bench console 1 and its diag_format fallback 1
        on_disk = {p.name for p in (ROOT / "components" / "amusant").glob("*.c")}
        self.assertEqual(on_disk, set(re.findall(r'"([^"]+\.c)"', cmake)))

    def test_ir_only_drivers_are_linked_only_when_ir_is_on(self):
        """Should-fix: PRIV_REQUIRES names no IR-only driver (an off build must not pull them); they are linked after the
        registration, inside if(CONFIG_AMUSANT_IR), where the Kconfig value is known."""
        cmake = "\n".join(l.split("#")[0] for l in (ROOT / "components" / "amusant" / "CMakeLists.txt")
                          .read_text(encoding="utf-8").splitlines())
        reg = cmake[cmake.index("idf_component_register("):]
        reg = reg[:reg.index("\n)")]
        self.assertNotRegex(reg, r"esp_driver_(rmt|gpio)")
        tail = cmake[cmake.index(reg) + len(reg):]
        self.assertRegex(tail, r"if\(CONFIG_AMUSANT_IR\)[\s\S]*esp_driver_rmt[\s\S]*esp_driver_gpio[\s\S]*target_link_libraries"
                               r"\(\$\{COMPONENT_LIB\} PRIVATE[\s\S]*endif\(\)")
        self.assertEqual(len(re.findall(r"esp_driver_rmt", cmake)), 1)

    def test_overlays(self):
        base = v2.parse_sdkconfig((ROOT / "config" / "sdkconfig.muse-amusant-v2").read_text(encoding="utf-8"))
        self.assertEqual([k for k, val in base.items() if k.startswith("CONFIG_AMUSANT") and val == "y"], [])
        self.assertEqual(base.get("CONFIG_HOMEHUB_OTA_ENABLED"), "n")
        diag = v2.parse_sdkconfig((ROOT / "config" / "sdkconfig.muse-amusant-v2-diag").read_text(encoding="utf-8"))
        self.assertEqual(diag, {"CONFIG_AMUSANT": "y", "CONFIG_AMUSANT_DIAG": "y"})
        ir = v2.parse_sdkconfig((ROOT / "config" / "sdkconfig.muse-amusant-v2-ir").read_text(encoding="utf-8"))
        self.assertEqual(sorted(k for k, val in ir.items() if k.startswith("CONFIG_AMUSANT") and val == "y"),
                         sorted(v2.V2_VARIANT_SYMBOLS["IrOn"]))
        # The must-stay-off list is derived from this overlay (R1-5); what must never be dropped from it is the rail.
        self.assertEqual(v2.IR_ON_MUST_BE_OFF, v2.pinned_off_by(v2.IR_SYMBOL))
        self.assertIn("CONFIG_AMUSANT_IR_RAIL_ALLOWED", v2.IR_ON_MUST_BE_OFF)
        self.assertEqual(sorted(k for k, val in ir.items() if val == "n"), v2.IR_ON_MUST_BE_OFF)
        tools = v2.parse_sdkconfig((ROOT / "config" / "sdkconfig.muse-amusant-v2-tools").read_text(encoding="utf-8"))
        # the tools overlay turns the store and the pages on and pins the app view off (the rule v2_tools derives)
        self.assertEqual(tools, {"CONFIG_AMUSANT_IR_STORE": "y", "CONFIG_AMUSANT_TOOLS": "y", "CONFIG_MUSE_APP_VIEW": "n"})
        self.assertEqual(v2.V2_FORBIDDEN_ON, ["CONFIG_MUSE_APP_VIEW"])
        merged = {**base, **diag, **ir, **tools}
        self.assertEqual(sorted(k for k, val in merged.items() if k.startswith("CONFIG_AMUSANT") and val == "y"),
                         sorted(v2.V2_VARIANT_SYMBOLS["IrTools"]))
        self.assertEqual(MANIFEST["variants"]["IrTools"]["extra_defaults"][-1], "config/sdkconfig.muse-amusant-v2-tools")
        muse = v2.parse_sdkconfig((ROOT / "config" / "sdkconfig.muse-amusant-v2-muse").read_text(encoding="utf-8"))
        self.assertEqual(muse, {"CONFIG_AMUSANT_IR_MUSE": "y",
                                "CONFIG_MUSE_DEVICE_GUIDE": GUIDE_CFG_VALUE})
        merged = {**merged, **muse}
        self.assertEqual(sorted(k for k, val in merged.items() if k.startswith("CONFIG_AMUSANT") and val == "y"),
                         sorted(v2.V2_VARIANT_SYMBOLS["IrMuse"]))
        self.assertEqual(MANIFEST["variants"]["IrMuse"]["extra_defaults"][-1], "config/sdkconfig.muse-amusant-v2-muse")
        self.assertEqual(MANIFEST["variants"]["IrMuse"]["extra_defaults"][:-1], MANIFEST["variants"]["IrTools"]["extra_defaults"])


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

    def test_ir_on_variant(self):
        on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS["IrOn"]}
        off = {k: "n" for k in v2.IR_ON_MUST_BE_OFF}
        self.assertEqual(v2.check_config(base_cfg(**on, **off), "IrOn"), [])
        for key in v2.IR_ON_MUST_BE_OFF:  # the measurement image never allows the rail or IRAM RMT code
            self.assertTrue(v2.check_config(base_cfg(**on, **dict(off, **{key: "y"})), "IrOn"), key)
        self.assertTrue(v2.check_config(base_cfg(**on, **off), "Diag"))  # IR symbols on in Diag
        self.assertTrue(v2.check_config(base_cfg(CONFIG_AMUSANT="y", CONFIG_AMUSANT_DIAG="y"), "IrOn"))

    def test_rail_allowed_is_rejected_in_every_variant(self):
        """R1-6: AGENTS.md invariant 4. The rail is accepted only by the variant whose own overlay set turns it on
        (BetaRail, the second gate-session image; Beta and every other variant reject it). Variants whose overlay turns
        CONFIG_AMUSANT_IR on reject it by the pinned-off list (IR_VARIANTS); every other variant rejects it through its
        exact Amusant symbol set (and the pristine one for having any Amusant symbol)."""
        rail = "CONFIG_AMUSANT_IR_RAIL_ALLOWED"
        self.assertEqual(set(v2.IR_VARIANTS), {n for n, s in v2.V2_VARIANT_SYMBOLS.items() if v2.IR_SYMBOL in s})
        self.assertEqual(v2.variants_with(rail), ("BetaRail",))   # one rail-allowed image, and Beta is not it
        for name in MANIFEST["variants"]:
            on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS.get(name, [])}
            ok = {k: "n" for k in v2.IR_ON_MUST_BE_OFF if k not in on} if name in v2.IR_VARIANTS else {}
            needs = {k: (v or "n") for k, v in v2.COMPANION_REQUIRED.items()} if v2.COMPANION_SYMBOL in on else {}
            pristine = not MANIFEST["variants"][name]["overlay_component"]
            good = base_cfg(**on, **ok, **needs) if not pristine else {k: v for k, v in base_cfg().items() if not k.startswith("CONFIG_AMUSANT")}
            if not pristine:
                self.assertEqual(v2.check_config(good, name), [], name)
            if name in v2.variants_with(rail):
                self.assertEqual(v2.check_config(dict(good, **{rail: "n"}), name)[:1], [
                    f"Amusant symbols on: {sorted(k for k in on if k != rail)}, want {sorted(on)}"], name)   # the image needs its switch
                continue
            bad = dict(good, **{rail: "y"})
            self.assertTrue(v2.check_config(bad, name), f"{name} accepts {rail}=y")
        # the explicit list applies only to IR variants: it is what stops the IRAM RMT options there
        for name in set(MANIFEST["variants"]) - set(v2.IR_VARIANTS) - {n for n, s in MANIFEST["variants"].items() if not s["overlay_component"]}:
            for key in v2.IR_ON_MUST_BE_OFF:
                self.assertFalse(any("is not allowed in the" in p for p in v2.check_config(base_cfg(**{key: "y"}), name)))

    def test_ir_tools_variant(self):
        on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS["IrTools"]}
        off = {k: "n" for k in v2.IR_ON_MUST_BE_OFF}
        self.assertEqual(v2.check_config(base_cfg(**on, **off), "IrTools"), [])
        for key in v2.IR_ON_MUST_BE_OFF:
            self.assertTrue(v2.check_config(base_cfg(**on, **dict(off, **{key: "y"})), "IrTools"), key)
        self.assertTrue(v2.check_config(base_cfg(**on, **off), "IrOn"))  # store/tools on in IrOn
        ir_only = {k: "y" for k in v2.V2_VARIANT_SYMBOLS["IrOn"]}
        self.assertTrue(v2.check_config(base_cfg(**ir_only, **off), "IrTools"))  # store/tools missing

    def test_ir_muse_variant(self):
        on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS["IrMuse"]}
        off = {k: "n" for k in v2.IR_ON_MUST_BE_OFF}
        self.assertEqual(v2.check_config(base_cfg(**on, **off), "IrMuse"), [])
        for key in v2.IR_ON_MUST_BE_OFF:
            self.assertTrue(v2.check_config(base_cfg(**on, **dict(off, **{key: "y"})), "IrMuse"), key)
        self.assertTrue(v2.check_config(base_cfg(**on, **off), "IrTools"))  # Muse gate on in IrTools
        tools_only = {k: "y" for k in v2.V2_VARIANT_SYMBOLS["IrTools"]}
        self.assertTrue(v2.check_config(base_cfg(**tools_only, **off), "IrMuse"))  # Muse gate missing

    def test_app_view_is_never_on_in_v2(self):
        """Task 5: native tools use the menu; MUSE_APP_VIEW would add the Run apps/Apps rows. The rule is derived from
        the tools overlay (V2_FORBIDDEN_ON) and applies to every non-pristine variant."""
        on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS["IrTools"]}
        off = {k: "n" for k in v2.IR_ON_MUST_BE_OFF}
        for key in v2.V2_FORBIDDEN_ON:
            self.assertTrue(v2.check_config(base_cfg(**on, **off, **{key: "y"}), "IrTools"))
            self.assertTrue(v2.check_config(base_cfg(**{key: "y"}), "FeatureOff"))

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

    def test_compare_components(self):
        a = {"x": {"abbrev_name": "liba.a", "size": 10, "memory_types": {"DIRAM": {"size": 4}}},
             "y": {"abbrev_name": "libb.a", "size": 5, "memory_types": {}}}
        b = {"x": {"abbrev_name": "liba.a", "size": 10, "memory_types": {"DIRAM": {"size": 4}}},
             "z": {"abbrev_name": "libc.a", "size": 7, "memory_types": {}}}
        rows = v2.compare_components(v2.component_sizes(a), v2.component_sizes(b))
        self.assertEqual(rows, [("libc.a", 0, 7, 7), ("libb.a", 5, 0, -5)])

    def test_symbol_counts(self):
        nm = ("4200a000 T amusant_diag_console\n4200b000 T wasm_runtime_init\n3fc90000 B s_hid_state\n"
              "4200c000 T amusant_ir_send\n4200d000 T amusant_board_rail_claim\n4200e000 T rmt_transmit\n"
              "4200f000 T amusant_nec_decode\n         U printf\n")
        self.assertEqual(v2.symbol_counts(nm), {"amusant": 4, "wamr": 1, "hid": 1, "amusant_ir": 3, "rmt": 1,
                                                "amusant_store": 0, "amusant_tools": 0, "amusant_presets": 0, "amusant_ir_dump": 0, "amusant_ir_ext_rx": 0, "amusant_ir_ext_dump": 0, "amusant_ir_ext_tx": 0, "amusant_ir_sendcap": 0, "amusant_ir_learn_long": 0, "amusant_muse": 0,
                          "companion_eleven": 0, "companion_hedgehog": 0, "companion_tc_font": 0,
                          "companion_lifecycle": 0})
        nm2 = "1 T amusant_store_save\n2 T amusant_owner_forget\n3 T amusant_tools_key\n4 T amusant_ir_esp_submit\n"
        c = v2.symbol_counts(nm2)
        self.assertEqual((c["amusant_store"], c["amusant_tools"], c["amusant_ir"]), (2, 1, 1))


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

    def test_ir_link_rules(self):
        """With IR off no IR service, board seam or RMT code and no amusant.ir word; IrOn needs all."""
        clean = {"amusant": 0, "wamr": 0, "hid": 0, "amusant_ir": 0, "rmt": 0}
        ir_on = dict(clean, amusant=40, amusant_ir=30, rmt=12)
        self.assertEqual(v2.link_problems("IrOn", ir_on, True, True), [])
        self.assertEqual(v2.link_problems("Diag", dict(clean, amusant=5), True, False), [])
        for variant in ("Upstream", "FeatureOff", "Diag"):
            base = dict(clean, amusant=5) if variant == "Diag" else clean
            self.assertTrue(v2.link_problems(variant, dict(base, rmt=1), variant == "Diag"), variant)
            self.assertTrue(v2.link_problems(variant, dict(base, amusant_ir=1, amusant=base["amusant"] + 1),
                                             variant == "Diag"), variant)
            self.assertTrue(v2.link_problems(variant, base, variant == "Diag", True), variant)
        self.assertTrue(v2.link_problems("IrOn", dict(ir_on, rmt=0), True, True))
        self.assertTrue(v2.link_problems("IrOn", dict(ir_on, amusant_ir=0), True, True))
        self.assertTrue(v2.link_problems("IrOn", ir_on, True, False))
        self.assertTrue(v2.link_problems("IrOn", ir_on, False, True))
        self.assertTrue(v2.link_problems("IrOn", {"amusant": 40, "wamr": 0, "hid": 0}, True, True))  # counts required
        # A schema-2 summary (no rmt/amusant_ir keys) of an IR-off variant still passes.
        self.assertEqual(v2.link_problems("FeatureOff", {"amusant": 0, "wamr": 0, "hid": 0}, False), [])

    def test_store_and_tools_link_rules(self):
        """Task 5: store/owner-wipe and Tools code link only in IrTools; IrTools needs both."""
        clean = {"amusant": 0, "wamr": 0, "hid": 0, "amusant_ir": 0, "rmt": 0, "amusant_store": 0, "amusant_tools": 0}
        ir_on = dict(clean, amusant=40, amusant_ir=30, rmt=12)
        tools = dict(ir_on, amusant=60, amusant_store=12, amusant_tools=9)
        self.assertEqual(v2.link_problems("IrTools", tools, True, True), [])
        self.assertEqual(v2.link_problems("IrOn", ir_on, True, True), [])
        self.assertTrue(v2.link_problems("IrTools", dict(tools, amusant_store=0), True, True))
        self.assertTrue(v2.link_problems("IrTools", dict(tools, amusant_tools=0), True, True))
        self.assertTrue(v2.link_problems("IrTools", dict(tools, rmt=0), True, True))
        self.assertTrue(v2.link_problems("IrTools", {k: v for k, v in tools.items() if k != "amusant_tools"}, True, True))
        for variant, counts in (("IrOn", ir_on), ("Diag", dict(clean, amusant=5)), ("FeatureOff", clean)):
            for key in ("amusant_store", "amusant_tools"):
                self.assertTrue(v2.link_problems(variant, dict(counts, **{key: 1}), variant != "FeatureOff",
                                                 variant == "IrOn"), (variant, key))

    def test_muse_link_rules(self):
        """Task 6: the Muse command code and the registered names only with the Muse gate; IrMuse needs both."""
        clean = {"amusant": 0, "wamr": 0, "hid": 0, "amusant_ir": 0, "rmt": 0, "amusant_store": 0, "amusant_tools": 0,
                 "amusant_muse": 0}
        tools = dict(clean, amusant=60, amusant_ir=30, rmt=12, amusant_store=12, amusant_tools=9)
        muse = dict(tools, amusant=75, amusant_muse=14)
        self.assertEqual(v2.link_problems("IrMuse", muse, True, True, True), [])
        self.assertEqual(v2.link_problems("IrTools", tools, True, True, False), [])
        self.assertTrue(v2.link_problems("IrMuse", dict(muse, amusant_muse=0), True, True, True))
        self.assertTrue(v2.link_problems("IrMuse", muse, True, True, False))   # command names missing from the image
        self.assertTrue(v2.link_problems("IrTools", dict(tools, amusant_muse=1), True, True, False))
        self.assertTrue(v2.link_problems("IrTools", tools, True, True, True))  # names present with the gate off
        for variant, counts in (("IrOn", dict(tools, amusant_store=0, amusant_tools=0)), ("Diag", dict(clean, amusant=5)),
                                ("FeatureOff", clean)):
            self.assertTrue(v2.link_problems(variant, dict(counts, amusant_muse=1), variant != "FeatureOff",
                                             variant == "IrOn", False), variant)
            self.assertTrue(v2.link_problems(variant, counts, variant != "FeatureOff", variant == "IrOn", True), variant)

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

    @classmethod
    def setUpClass(cls):
        cls._tmpl_tmp = tempfile.TemporaryDirectory()
        cls._tmpl_root = Path(cls._tmpl_tmp.name) / "sdk"
        (cls._tmpl_root / "main").mkdir(parents=True)
        git(cls._tmpl_root, "init", "-q")
        (cls._tmpl_root / ".gitignore").write_bytes(b"build-*/\n")
        (cls._tmpl_root / "main" / "glue.c").write_bytes(SEAM_BASE.encode())
        (cls._tmpl_root / "main" / "other.c").write_bytes(b"int other;\n")
        git(cls._tmpl_root, "add", "-A")
        git(cls._tmpl_root, "commit", "-q", "-m", "base")
        # The seam: one added line near the top of glue.c, taken as a patch.
        glue = cls._tmpl_root / "main" / "glue.c"
        glue.write_bytes(SEAM_BASE.replace("line 5\n", "line 5\n#if SEAM\n#endif\n").encode())
        cls._tmpl_patch = Path(cls._tmpl_tmp.name) / "seam.patch"
        cls._tmpl_patch.write_bytes(git(cls._tmpl_root, "diff").encode())
        git(cls._tmpl_root, "checkout", "-q", "--", ".")

    @classmethod
    def tearDownClass(cls):
        cls._tmpl_tmp.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "sdk"
        shutil.copytree(self._tmpl_root, self.root)
        self.patch = Path(self.tmp.name) / "seam.patch"
        shutil.copyfile(self._tmpl_patch, self.patch)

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
        """Two patches touching adjacent lines of one file (like seams 0001 and 0003 in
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
            prefix = v2.applied_prefix(sdk, lfs, [overlay])   # any leading run of the series (seams, then companion)
            pristine = v2.sdk_tree_problems(sdk, [], [])
        self.assertTrue(prefix >= 0 or pristine == [],
                        f"SDK cache is neither the Upstream nor a patch-series state (prefix {prefix}): {pristine}")


# --------------------------------------------------------------------------- ADR-6 board seam

BOARD_FILE = SDK_PROJECT / "components" / "muse" / "boards" / "board_m5stack_sticks3.c"


def c_functions(source: str) -> dict[str, str]:
    """Top-level C function bodies by name (enough for the board file's plain style)."""
    out = {}
    for m in re.finditer(r"^(?:static\s+)?[\w\s\*]+?\b(\w+)\(([^;{)]*)\)\s*\{", source, flags=re.M):
        out.setdefault(m.group(1), c_function_body(source, m.group(0)))  # first definition wins
    return out


class BoardSeamPatchTests(unittest.TestCase):
    """Static evidence for ADR-6 in seam 0002 (no hardware): everything is gated on
    CONFIG_AMUSANT_IR, the upstream RMW body becomes the raw variant only through the
    gated macro, and the speaker hook sits in the shared write path."""

    @classmethod
    def setUpClass(cls):
        entry = next(e for e in SEAM_PATCHES if "0002" in e["file"])
        cls.text = patch_text(entry)
        cls.board_added = v2.added_lines(cls.text, "esp32/components/muse/boards/board_m5stack_sticks3.c")

    def test_lock_wraps_the_upstream_rmw(self):
        added = "\n".join(self.board_added)
        self.assertIn("#define pmic_update pmic_update_raw", added)
        self.assertIn("#undef pmic_update", added)
        self.assertLess(added.index("#define pmic_update pmic_update_raw"), added.index("#undef pmic_update"))
        self.assertIn("xSemaphoreCreateMutexStatic(&s_pmic_lock_buf)", added)
        self.assertNotIn("pmic_write(", added, "the seam never writes PMIC registers except through the RMW")

    def test_audio_hook_in_the_shared_write_path(self):
        added = v2.added_lines(self.text, "esp32/components/muse/muse_audio.c")
        self.assertIn("    amusant_board_speaker_activity();   /* audio wins over an IR receive: the amp comes back on */",
                      added)
        self.assertEqual(sum("amusant_board_speaker_activity" in l for l in added), 1)


@unittest.skipUnless(BOARD_FILE.exists() and "CONFIG_AMUSANT_IR" in BOARD_FILE.read_text(encoding="utf-8"),
                     "pinned SDK not fetched or seam 0002 not applied in .cache/v2/sdk")
class PatchedBoardFileTests(unittest.TestCase):
    """The patched board file as built (IR on): every PMIC RMW is under the lock."""

    @classmethod
    def setUpClass(cls):
        src = BOARD_FILE.read_text(encoding="utf-8")
        # As compiled with CONFIG_AMUSANT_IR: the upstream body is named pmic_update_raw.
        cls.src = src.replace("#define pmic_update pmic_update_raw", "")
        cls.funcs = c_functions(cls.src)

    def test_raw_rmw_only_under_the_lock(self):
        raw_users = [n for n, b in self.funcs.items() if "pmic_update_raw(" in b]
        self.assertIn("amusant_board_rail_claim", raw_users)
        for name in raw_users:
            body = self.funcs[name]
            if name == "pmic_update":  # the locked wrapper itself
                self.assertLess(body.index("pmic_lock()"), body.index("pmic_update_raw("))
                continue
            self.assertIn("pmic_lock()", body, f"{name} calls the raw RMW without the board lock")
            self.assertLess(body.index("pmic_lock()"), body.index("pmic_update_raw("), name)
            self.assertIn("pmic_unlock()", body, name)

    def test_lock_exists_before_the_first_pmic_write_in_init(self):
        body = self.funcs["init"]
        self.assertLess(body.index("xSemaphoreCreateMutexStatic"), body.index("pmic_update("))

    def test_boost_on_only_in_the_claim_after_the_topology_check(self):
        on_users = [n for n, b in self.funcs.items() if "PMIC_PWR_5V_OUT, true" in b]
        self.assertEqual(on_users, ["amusant_board_rail_claim"])
        body = self.funcs["amusant_board_rail_claim"]
        self.assertLess(body.index("PMIC_SRC_5VINOUT"), body.index("PMIC_PWR_5V_OUT, true"))
        self.assertLess(body.index("cfg & PMIC_PWR_5V_OUT"), body.index("PMIC_PWR_5V_OUT, true"))
        self.assertIn("ESP_ERR_NOT_ALLOWED", body)
        self.assertIn("s_rail_fault = true", body)

    def test_codec_amp_goes_through_the_arbiter(self):
        self.assertIn("amp_from_codec(high)", self.funcs["pmic_gpio_set"])


# --------------------------------------------------------------------------- wired-only console words

C_STRING = re.compile(r'"((?:[^"\\\n]|\\.)*)"')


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
        self.assertEqual(words, {"amusant.diag", "amusant.ir"})
        for path in (ROOT / "components" / "amusant").rglob("*.c"):
            text = re.sub(r'#define\s+AMUSANT_\w*_WORD\s+"[^"]+"', "", path.read_text(encoding="utf-8"))
            self.assertNotIn('"amusant.', text, f"{path.name}: console word literal outside an AMUSANT_*_WORD define")

    def test_every_console_handler_checks_the_wired_source(self):
        """Review condition 4: each Amusant console handler refuses lines that are not from the wired console task."""
        handlers = {"amusant_diag.c": "bool amusant_diag_console(", "amusant_ir_console.c": "bool amusant_ir_bench_console("}
        for name, sig in handlers.items():
            body = c_function_body((ROOT / "components" / "amusant" / name).read_text(encoding="utf-8"), sig)
            self.assertIn("amusant_diag_wired_source(", body, name)
            self.assertIn("pcTaskGetName(NULL)", body, name)
            self.assertIn("error wired-only", body, name)
            self.assertLess(body.index("amusant_diag_wired_source("), body.index("return true;"), name)

    def test_rx_diag_is_wired_bench_only_and_prints_no_decoded_values(self):
        """The rejected-capture diagnostic: bench gate, console-only output, raw levels and durations only."""
        comp = ROOT / "components" / "amusant"
        console = (comp / "amusant_ir_console.c").read_text(encoding="utf-8")
        body = c_function_body(console, "void amusant_ir_bench_rx_diag(")
        for bad in ("amusant_nec_decode", "->address", "->command", ".address", ".command", "fingerprint"):
            self.assertNotIn(bad, body)
        self.assertIn("RX_DIAG_SYMBOLS 12u", console)
        self.assertIn("char buf[352]", body)
        for name in ("amusant_ir_esp.c",):
            text = (comp / name).read_text(encoding="utf-8")
            hook = text.index(".rx_diag")
            self.assertIn("#if CONFIG_AMUSANT_IR_BENCH", text[max(0, hook - 80):hook])
        # only the bench console is built with the console file, and nothing sends the line anywhere else
        self.assertIn('if(CONFIG_AMUSANT_IR_BENCH)\n    list(APPEND amusant_srcs "amusant_ir_console.c")',
                      (comp / "CMakeLists.txt").read_text(encoding="utf-8").replace("\r\n", "\n"))
        for other in ("amusant_muse.c", "amusant_muse_esp.c", "amusant_muse_json.c", "amusant_broker.c", "amusant_tools.c"):
            self.assertNotIn("rx_diag", (comp / other).read_text(encoding="utf-8"), other)

    def test_seam_hooks_are_gated_per_feature(self):
        glue = "\n".join(l for e in SEAM_PATCHES for l in v2.added_lines(patch_text(e), "esp32/main/muse_glue.c"))
        self.assertIn("amusant_ir_bench_console(", glue)
        self.assertIn("amusant_diag_console(", glue)
        for entry in SEAM_PATCHES:
            text = patch_text(entry)
            lines = v2.added_lines(text, "esp32/main/muse_glue.c")
            gate = None
            for line in lines:
                s = line.strip()
                if s.startswith("#if CONFIG_AMUSANT_"):
                    gate = s.split()[1]
                elif s.startswith("#endif"):
                    gate = None
                elif "amusant_ir_bench_console(" in s:
                    self.assertEqual(gate, "CONFIG_AMUSANT_IR_BENCH")
                elif "amusant_diag_console(" in s:
                    self.assertEqual(gate, "CONFIG_AMUSANT_DIAG")


class IrRxPullUpAndSummaryTests(unittest.TestCase):
    """Repo files only (R1-7): no SDK cache needed, so these run in a clean checkout and in CI.
    rx2 fix: internal pull-up on the IR RX pin only, applied after the channel exists, restored on close;
    one bounded wired-only summary per learn; the PMIC peek is read-only and under the board lock."""

    comp = ROOT / "components" / "amusant"

    @classmethod
    def setUpClass(cls):
        cls.esp = (cls.comp / "amusant_ir_esp.c").read_text(encoding="utf-8")
        cls.console = (cls.comp / "amusant_ir_console.c").read_text(encoding="utf-8")

    def test_pull_up_on_rx_pin_only_after_channel_creation(self):
        calls = re.findall(r"gpio_set_pull_mode\(([^,]+),", self.esp)
        self.assertEqual(len(calls), 2, "one apply (open) and one restore (close)")
        self.assertEqual(set(calls), {"AMUSANT_IR_RX_GPIO"})
        self.assertNotIn("AMUSANT_IR_TX_GPIO", "".join(re.findall(r"gpio_(?:set_pull_mode|pullup_en)[^;]*;", self.esp)))
        self.assertNotIn("gpio_pullup_en", self.esp)
        body = c_function_body(self.esp, "static amusant_status_t port_rx_open(")
        self.assertLess(body.index("rmt_new_rx_channel("), body.index("gpio_set_pull_mode(AMUSANT_IR_RX_GPIO, GPIO_PULLUP_ONLY)"))
        self.assertLess(body.index("gpio_set_pull_mode("), body.index("rmt_enable("))

    def test_pull_restored_in_close_after_channel_delete(self):
        body = c_function_body(self.esp, "static void port_rx_close(")
        self.assertLess(body.index("rmt_del_channel("), body.index("gpio_set_pull_mode(AMUSANT_IR_RX_GPIO"))
        self.assertIn("s_rx_pull_applied = false", body)
        self.assertIn("GPIO_FLOATING", body)
        # every failed open goes through the same close
        self.assertIn("port_rx_close(ctx)", c_function_body(self.esp, "static amusant_status_t port_rx_open("))

    def test_summary_comes_from_the_service_for_every_source(self):
        """rx3: the summary is the IR service's rx_summary hook (bench word and Tools UI alike), not the bench reply."""
        reply = c_function_body(self.console, "static void on_reply(")
        self.assertNotIn("summary(", reply.replace("per-learn summary comes", ""))
        hook = self.esp.index(".rx_summary = amusant_ir_bench_rx_summary")
        self.assertGreater(self.esp[:hook].rfind("#if CONFIG_AMUSANT_IR_BENCH"), self.esp[:hook].rfind("#endif"))
        ir = (self.comp / "amusant_ir.c").read_text(encoding="utf-8")
        self.assertEqual(ir.count("ir->port.rx_summary("), 1, "one call site (learn_summary)")
        self.assertIn("learn_summary(ir, &s)", c_function_body(ir, "static amusant_status_t learn_end("))
        self.assertIn("learn_summary(ir, &res)", c_function_body(ir, "static amusant_status_t learn_fail("))
        begin = c_function_body(ir, "amusant_status_t amusant_ir_learn_begin(")
        self.assertNotIn("return fail(", begin, "every failed start of a learn is summarized")
        # the hook never gets the decoded frame
        self.assertIn("memset(&s.frame, 0, sizeof(s.frame))", c_function_body(ir, "static amusant_status_t learn_end("))
        for other in ("amusant_muse.c", "amusant_muse_esp.c", "amusant_broker.c", "amusant_tools.c", "amusant_tools_menu.c"):
            self.assertNotIn("rx_summary", (self.comp / other).read_text(encoding="utf-8"), other)

    def test_summary_is_bounded_and_decode_free(self):
        body = c_function_body(self.console, "void amusant_ir_bench_rx_summary(")
        for field in ("captures=", "rejects=", "pin_pre=", "pin_ms=[", "pin_open=", "pin_close=", "toggles=", "rmt_syms=",
                      "settle_ms=", "settle_discards=", "settle_syms=", "settle_edges=", "pull_up=", "pad_pre=[pu:",
                      "pad_rx=[pu:", "ext5v_open=", "ext5v_close=", "pwr_src_pre=", "pwr_src_open=", "cfg06_open=",
                      '"pmic_pre"', '"pmic_open"', '"pmic_close"'):
            self.assertIn(field, body)
        self.assertIn("vout5_mv:", self.console)
        self.assertIn("#define RX_SUMMARY_MAX 1024u", self.console)
        self.assertIn("MALLOC_CAP_SPIRAM", body)
        self.assertIn("heap_caps_free(buf)", body)
        self.assertIn("cap -= 1; /* room for the newline */", body)
        self.assertEqual(body.count("fputs("), 1, "one write per line")
        for bad in ("amusant_nec_decode", "address", "command", "fingerprint", "res->frame"):
            self.assertNotIn(bad, body)
        # the per-learn reject counts restart for the next learn, whatever its source
        self.assertLess(body.index("fputs("), body.index("s_rx_rejects = 0"))

    def test_pmic_snapshot_is_read_only_under_the_lock_and_bench_gated(self):
        entry = next(e for e in SEAM_PATCHES if "0002" in e["file"])
        added = "\n".join(v2.added_lines(patch_text(entry), "esp32/components/muse/boards/board_m5stack_sticks3.c"))
        self.assertNotIn("amusant_board_pmic_peek", added)
        body = c_function_body(added, "esp_err_t amusant_board_pmic_snapshot(")
        self.assertLess(body.index("pmic_lock()"), body.index("pmic_read("))
        self.assertNotIn("pmic_update", body)
        self.assertNotIn("pmic_write", body)
        self.assertLess(body.rindex("pmic_read("), body.index("pmic_unlock()"))
        self.assertIn("&& err == ESP_OK", body, "stops at the first failed read")
        for reg in ("PMIC_PWR_SRC", "PMIC_PWR_CFG", "0x09", "PMIC_GPIO_DIR", "PMIC_GPIO_OUT", "PMIC_GPIO_OD", "0x16",
                    "PMIC_VIN_MV", "0x26"):
            self.assertIn(reg, body)
        calls = list(re.finditer(r"amusant_board_pmic_snapshot\(", self.esp))
        self.assertEqual(len(calls), 1, "one wrapper (pmic_snap)")
        for m in [*calls, *re.finditer(r"pmic_snap\(", self.esp)]:
            before = self.esp[:m.start()]
            self.assertGreater(before.rfind("#if CONFIG_AMUSANT_IR_BENCH"), before.rfind("#endif"))

    def test_rail_writes_unchanged_and_only_on_the_ir_rail_path(self):
        """rx3 research: M5Unified's StickS3 setExtOutput() is one RMW of PWR_CFG bit 3, which is what the claim and
        release already do; rx3 adds no PMIC write. The claim no longer sleeps (the IR binding settles)."""
        entry = next(e for e in SEAM_PATCHES if "0002" in e["file"])
        added = "\n".join(v2.added_lines(patch_text(entry), "esp32/components/muse/boards/board_m5stack_sticks3.c"))
        claim = c_function_body(added, "esp_err_t amusant_board_rail_claim(")
        self.assertNotIn("vTaskDelay", claim)
        self.assertEqual(added.count("PMIC_PWR_5V_OUT, true"), 1)
        release = c_function_body(added, "esp_err_t amusant_board_rail_release(")
        self.assertLess(release.index("pmic_lock()"), release.index("PMIC_PWR_5V_OUT, false"))
        self.assertNotIn("pmic_write(", added)
        writers = [p.name for p in self.comp.rglob("*.c") if "amusant_board_rail_claim(" in p.read_text(encoding="utf-8")]
        self.assertEqual(writers, ["amusant_ir_esp.c"])
        self.assertIn("if(CONFIG_AMUSANT_IR)", (self.comp / "CMakeLists.txt").read_text(encoding="utf-8"))
        # Rail-off images (every variant but BetaRail): the service policy refuses before any port call (host test: denied paths)
        self.assertIn(".rail_allowed = IR_RAIL_ALLOWED", self.esp)
        self.assertIn("#if CONFIG_AMUSANT_IR_RAIL_ALLOWED\n#define IR_RAIL_ALLOWED true", self.esp.replace("\r\n", "\n"))

    def test_rx_settle_discards_and_rearms_and_rmt_matches_the_vendor_example(self):
        self.assertIn("#define AMUSANT_IR_RX_SETTLE_MS 500u", (self.comp / "include" / "amusant_ir_esp.h").read_text(encoding="utf-8"))
        self.assertIn("#define AMUSANT_IR_TX_SETTLE_MS 50u", (self.comp / "include" / "amusant_ir_esp.h").read_text(encoding="utf-8"))
        self.assertIn("#define IR_RX_MEM_SYMBOLS 128u", self.esp)
        self.assertIn("#define IR_RX_MIN_NS 1000u", self.esp)
        self.assertIn("#define IR_RX_MAX_NS 20000000u", self.esp)
        self.assertIn(".mem_block_symbols = IR_RX_MEM_SYMBOLS", c_function_body(self.esp, "static amusant_status_t port_rx_open("))
        settle = c_function_body(self.esp, "static esp_err_t rx_settle(")
        self.assertIn("AMUSANT_IR_RX_SETTLE_MS", settle)
        self.assertIn("discarded: keep listening", settle)
        self.assertNotIn("decode", settle)
        self.assertLess(settle.index("rmt_disable("), settle.index("rmt_enable("), "a pending receive is stopped first")
        self.assertIn("s_rx_done = false", settle[settle.index("rmt_enable("):])
        opened = c_function_body(self.esp, "static amusant_status_t port_rx_open(")
        self.assertLess(opened.index("rmt_enable("), opened.index("rx_settle()"))
        self.assertLess(opened.index("gpio_set_pull_mode("), opened.index("rx_settle()"))
        tx = c_function_body(self.esp, "static amusant_status_t port_tx_open(")
        self.assertLess(tx.index("wait_after_rail(AMUSANT_IR_TX_SETTLE_MS)"), tx.index("rmt_new_tx_channel("))
        # the pull-up and the settle are not bench-only; the diagnostics are
        state = self.esp[self.esp.index("/* RMT: valid only between"):self.esp.index("uint32_t amusant_ir_esp_now_ms(")]
        pull = state.index("static bool s_rx_pull_applied")
        self.assertGreater(state.index("#if CONFIG_AMUSANT_IR_BENCH"), pull, "pull-up state is outside the bench gate")


@unittest.skipUnless((SDK_PROJECT / "main" / "mg_glue.c").exists(), "pinned SDK not fetched (.cache/v2/sdk)")
class BleAllowListTests(unittest.TestCase):
    """Review condition 4: no Amusant console word may be reachable over BLE.

    Upstream's ble_console() (Nordic UART bench lines, run on the NimBLE host with
    muse_input_line_wireless() false) and ble_bench_input() (!IN words, queued to
    the input task) pass allow-listed lines to the console hooks. An Amusant word
    must match none of their exact or prefix entries."""

    @classmethod
    def setUpClass(cls):
        cls.mg_glue = (SDK_PROJECT / "main" / "mg_glue.c").read_text(encoding="utf-8")
        cls.muse_input = (SDK_PROJECT / "components" / "muse" / "muse_input.c").read_text(encoding="utf-8")

    def allow_list_literals(self) -> dict[str, list[str]]:
        out = {}
        for sig in ("static bool ble_console(char *line)", "static int ble_bench_input(char *line)"):
            out[sig] = C_STRING.findall(c_function_body(self.mg_glue, sig))
            self.assertTrue(out[sig], sig)
        return out

    def test_allow_lists_parsed(self):
        lits = self.allow_list_literals()
        self.assertIn("ui.md5=", lits["static bool ble_console(char *line)"])
        self.assertIn("session.ping", lits["static int ble_bench_input(char *line)"])
        self.assertIn("tap=", lits["static int ble_bench_input(char *line)"])

    def test_no_amusant_word_is_on_a_ble_allow_list(self):
        words = amusant_console_words()
        self.assertTrue(words)
        # Whole bench lines too: a prefix entry must not admit "amusant.ir learn" either.
        words |= {f"amusant.ir {sub}" for sub in ("status", "learn", "learn ext", "cancel", "send", "dump", "dump 5", "dump 30", "dump 60",
                                                 "dump ext", "dump ext 5", "dump ext 30", "dump ext 60",
                                                 "sendcap", "sendcap ir1", "sendcap ir1 nosample", "sendcap bench")}
        for sig, literals in self.allow_list_literals().items():
            for word in words:
                for lit in literals:
                    self.assertFalse(lit and (word == lit or word.startswith(lit)),
                                     f"{word!r} matches {lit!r} in {sig}")

    def test_tts_words_are_not_on_a_ble_allow_list(self):
        """The wired ElevenLabs provisioning words (patch 0009, PR 4): the key travels over the physical console only."""
        for sig, literals in self.allow_list_literals().items():
            for word in ("tts.set=KEY,VOICE", "tts.set=", "tts.clear"):
                for lit in literals:
                    self.assertFalse(lit and (word == lit or word.startswith(lit)), f"{word!r} matches {lit!r} in {sig}")
    def test_console_line_callers_are_known(self):
        """A new caller of muse_input_console_line() in a future pin needs review."""
        callers = set()
        tops = [p for p in SDK_PROJECT.iterdir() if p.is_dir() and not p.name.startswith(("build", "managed_components", "."))]
        for top in tops:
            for path in top.rglob("*.c"):
                text = path.read_text(encoding="utf-8", errors="replace")
                if re.search(r"\bmuse_input_console_line\s*\(", text):
                    callers.add(path.relative_to(SDK_PROJECT).as_posix())
        self.assertEqual(callers, {"main/mg_glue.c", "components/muse/muse_input.c",
                                   "components_mosaico/muse_mosaico_iris/muse_mosaico_iris.c"})

    def test_wired_console_task_name(self):
        """The positive wired check compares the calling task with upstream's serial task."""
        header = (ROOT / "components" / "amusant" / "include" / "amusant_diag.h").read_text(encoding="utf-8")
        name = re.search(r'#define\s+AMUSANT_WIRED_CONSOLE_TASK\s+"([^"]+)"', header).group(1)
        self.assertRegex(self.muse_input, r'xTaskCreate\(\s*serial_task\s*,\s*"' + re.escape(name) + '"')
        self.assertEqual(len(re.findall(r'xTaskCreate[A-Za-z]*\([^,]+,\s*"' + re.escape(name) + '"', self.muse_input)), 1)
        body = c_function_body(self.muse_input, "static void serial_task(void *arg)")
        self.assertIn("console_command(line, whole)", body)
        self.assertIn("MUSE_LINE_WIRED", body)
        self.assertLessEqual(len(name), 15, "configMAX_TASK_NAME_LEN is 16 including NUL")


# --------------------------------------------------------------------------- task 5: Tools seam, owner wipe, store sources

AMUSANT_DIR = ROOT / "components" / "amusant"
MENU_FILE = SDK_PROJECT / "components" / "muse" / "muse_menu.c"
INPUT_FILE = SDK_PROJECT / "components" / "muse" / "muse_input.c"
OWNER_FILE = SDK_PROJECT / "main" / "owner_data.c"


def seam_text(number: str) -> str:
    return patch_text(next(e for e in SEAM_PATCHES if f"/{number}-" in e["file"]))


def gated_lines(added: list[str]) -> list[tuple[str | None, str]]:
    """(innermost CONFIG_AMUSANT_* gate or None, line) for each added line."""
    out, stack = [], []
    for line in added:
        s = line.strip()
        if s.startswith("#if CONFIG_AMUSANT_"):
            stack.append(s.split()[1])
        elif s.startswith("#endif") and stack:
            stack.pop()
        else:
            out.append((stack[-1] if stack else None, line))
    return out


class ToolsMenuSeamTests(unittest.TestCase):
    """Seam 0004: one Tools row; text on the menu's own labels; input routing untouched."""

    @classmethod
    def setUpClass(cls):
        cls.text = seam_text("0004")
        cls.added = v2.added_lines(cls.text, "esp32/components/muse/muse_menu.c")

    def test_only_the_menu_file(self):
        self.assertEqual(set(v2.patch_files(self.text)), {"esp32/components/muse/muse_menu.c"})

    def test_no_lvgl_object_and_no_app_view(self):
        added = "\n".join(self.added)
        self.assertNotRegex(added, r"\blv_\w+\(", "the Tools page must not create LVGL objects")
        self.assertNotIn("muse_app_view", added)
        self.assertNotIn("MUSE_APP_VIEW", added)
        self.assertNotIn("WASM", added)

    def test_every_hook_is_gated_by_tools(self):
        for gate, line in gated_lines(self.added):
            if line.strip():
                self.assertEqual(gate, "CONFIG_AMUSANT_TOOLS", line)

    def test_row_after_wifi_outside_the_left_right_rows(self):
        """handle() lets Left/Right adjust rows up to ITEM_WIFI; the Tools row comes after it."""
        self.assertRegex(self.text, r"\n     ITEM_WIFI,\n\+#if CONFIG_AMUSANT_TOOLS\n\+    ITEM_TOOLS,")
        self.assertEqual(sum(l.strip().startswith("ITEM_TOOLS,") for l in self.added), 1)

    def test_close_cancels_and_idle_close_waits(self):
        added = "\n".join(self.added)
        self.assertIn("amusant_tools_menu_close();", added)
        self.assertIn("amusant_tools_menu_busy()", added)
        self.assertIn("s_last_key = now;", added)
        self.assertIn("_Static_assert((int)MUSE_MENU_DOWN == (int)AMUSANT_TOOLS_KEY_DOWN", added)

    def test_input_and_app_view_untouched(self):
        touched = {p for e in SEAM_PATCHES for p in v2.patch_files(patch_text(e))}
        for path in ("esp32/components/muse/muse_input.c", "esp32/components/muse/muse_app_view.c",
                     "esp32/components/muse/muse_app_view.h", "esp32/components/muse/muse_ui.c",
                     "esp32/components/muse/Kconfig", "esp32/components/muse/muse_settings.c"):
            self.assertNotIn(path, touched)


@unittest.skipUnless(INPUT_FILE.exists(), "pinned SDK not fetched (.cache/v2/sdk)")
class UpstreamInputPriorityTests(unittest.TestCase):
    """What the Tools design relies on in the pinned upstream (static): the pairing prompt takes the
    press before the menu, and the talk key is push-to-talk only while the menu is closed."""

    @classmethod
    def setUpClass(cls):
        cls.src = INPUT_FILE.read_text(encoding="utf-8")

    def test_talk_key(self):
        body = c_function_body(self.src, "static void talk_input(unsigned ev)")
        prompt, menu = body.index("if (pairing_prompt)"), body.index("} else if (muse_menu_is_open()) {")
        ptt = body.index("post(MUSE_PTT_DOWN, false)")
        self.assertLess(prompt, menu)
        self.assertLess(menu, ptt)
        branch = body[menu:ptt]
        self.assertIn("muse_menu_key(MUSE_MENU_SELECT)", branch)
        self.assertIn("swallow = true", branch)  # the press and its release are the menu's, never PTT

    def test_side_key(self):
        body = c_function_body(self.src, "static void aux_key(bool pressed, bool edge, bool injected)")
        self.assertLess(body.index("MUSE_LINK_CONFIRM"), body.index("menu_button(pressed, edge)"))
        self.assertIn("muse_menu_key(MUSE_MENU_DOWN)", c_function_body(self.src, "static void menu_button(bool pressed, bool edge)"))


@unittest.skipUnless(MENU_FILE.exists() and "CONFIG_AMUSANT_TOOLS" in MENU_FILE.read_text(encoding="utf-8"),
                     "pinned SDK not fetched or seam 0004 not applied in .cache/v2/sdk")
class PatchedMenuFileTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.src = MENU_FILE.read_text(encoding="utf-8")

    def test_enum_order_and_left_right_guard(self):
        enum = self.src[self.src.index("typedef enum {\n    ITEM_VOLUME"):self.src.index("} item_t;")]
        self.assertLess(enum.index("ITEM_WIFI,"), enum.index("ITEM_TOOLS,"))
        self.assertIn("s_sel <= ITEM_WIFI", c_function_body(self.src, "static void handle(muse_menu_key_t key)"))

    def test_close_hook_before_the_view_closes(self):
        body = c_function_body(self.src, "void muse_menu_close(void)")
        self.assertLess(body.index("amusant_tools_menu_close();"), body.index("s_view = VIEW_CLOSED;"))


class OwnerWipeSeamTests(unittest.TestCase):
    """Seam 0005: the store's wipe runs inside upstream's owner forget, gated, and fails it closed."""

    @classmethod
    def setUpClass(cls):
        cls.text = seam_text("0005")
        cls.added = v2.added_lines(cls.text, "esp32/main/owner_data.c")

    def test_only_owner_data_and_gated(self):
        self.assertEqual(set(v2.patch_files(self.text)), {"esp32/main/owner_data.c"})
        for gate, line in gated_lines(self.added):
            if line.strip():
                self.assertEqual(gate, "CONFIG_AMUSANT_IR_STORE", line)
        added = "\n".join(self.added)
        self.assertIn('#include "amusant_store_esp.h"', added)
        self.assertIn("bool amusant_erased = amusant_owner_forget(why);", added)
        self.assertIn("erased = erased && amusant_erased;", added)
        hdr = (AMUSANT_DIR / "include" / "amusant_store_esp.h").read_text(encoding="utf-8")
        self.assertIn("bool amusant_owner_forget(const char *why);", hdr)

    @unittest.skipUnless(OWNER_FILE.exists() and "CONFIG_AMUSANT_IR_STORE" in OWNER_FILE.read_text(encoding="utf-8"),
                         "pinned SDK not fetched or seam 0005 not applied")
    def test_order_in_forget(self):
        body = c_function_body(OWNER_FILE.read_text(encoding="utf-8"),
                               "static bool forget(const char *why, bool forget_wifi, bool owned)")
        order = [body.index(s) for s in ("amusant_owner_forget(why)", "sweep(EARLY, forget_wifi)",
                                          "erased = erased && amusant_erased", "return erased && recorded")]
        self.assertEqual(order, sorted(order))

    @unittest.skipUnless((SDK_PROJECT / "components" / "muse" / "muse_owner_keys.h").exists(), "pinned SDK not fetched")
    def test_upstream_sweep_also_covers_the_namespace(self):
        """The namespace is on no keep list, so upstream's own NVS sweep erases it too."""
        keys = (SDK_PROJECT / "components" / "muse" / "muse_owner_keys.h").read_text(encoding="utf-8")
        self.assertNotIn("amusant", keys)


class StoreAndToolsSourceTests(unittest.TestCase):
    def test_portable_sources_are_offline_and_esp_free(self):
        for name in ("amusant_store.c", "amusant_tools.c", "include/amusant_store.h", "include/amusant_tools.h"):
            text = (AMUSANT_DIR / name).read_text(encoding="utf-8")
            for bad in ('#include "esp_', "freertos", "lvgl", '#include "nvs', '#include "muse_', "noise_",
                        "wifi", "http", "socket", "muse_link"):
                self.assertNotIn(bad, text, f"{name}: {bad}")

    def test_nvs_only_on_the_internal_stack_store_task(self):
        src = (AMUSANT_DIR / "amusant_store_esp.c").read_text(encoding="utf-8")
        create = src[src.index("xTaskCreatePinnedToCoreWithCaps(store_task"):]
        self.assertIn("MALLOC_CAP_INTERNAL", create[:create.index(";")])
        funcs = c_functions(src)
        self.assertIn("kv_set", funcs)
        for name, body in funcs.items():
            if re.search(r"\bnvs_\w+\(", body):
                self.assertTrue(name.startswith("kv_"), f"{name} calls NVS outside the port")
        for other in ("amusant_ir_esp.c", "amusant_tools_menu.c", "amusant_tools.c", "amusant_ir_console.c"):
            self.assertNotRegex((AMUSANT_DIR / other).read_text(encoding="utf-8"), r"\bnvs_\w+\(", other)

    def test_names_fit_nvs(self):
        hdr = (AMUSANT_DIR / "include" / "amusant_store_esp.h").read_text(encoding="utf-8")
        ns = re.search(r'#define AMUSANT_STORE_NVS_NAMESPACE "([^"]+)"', hdr).group(1)
        self.assertLessEqual(len(ns), 15)  # NVS_KEY_NAME_MAX_SIZE 16 including NUL
        core = (AMUSANT_DIR / "include" / "amusant_store.h").read_text(encoding="utf-8")
        for key in re.findall(r'#define AMUSANT_STORE_KEY_\w+ "([^"]+)"', core):
            self.assertLessEqual(len(key), 15)

    def test_tools_glue_draws_nothing(self):
        text = (AMUSANT_DIR / "amusant_tools_menu.c").read_text(encoding="utf-8")
        self.assertNotIn("lvgl", text)
        self.assertNotRegex(text, r"\blv_\w+\(")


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
        muse_words = None
        if rep.get("report_schema", 1) >= 5:
            muse_words = rep["bin_contains_muse_command_words" if variant in v2.MUSE_VARIANTS
                             else "bin_contains_any_muse_command_word"]
        self.assertEqual(v2.link_problems(variant, rep["symbol_counts"], rep["bin_contains_amusant_diag_word"],
                                          rep.get("bin_contains_amusant_ir_word", False), muse_words), [])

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

    @unittest.skipUnless(evidence("IrOn"), "IrOn build NOT RUN")
    def test_ir_on_links_the_ir_service(self):
        rep = evidence("IrOn")
        self.check_common("IrOn", rep)
        self.assertGreaterEqual(rep["report_schema"], 3)
        self.assertTrue(rep["bin_contains_amusant_diag_word"] and rep["bin_contains_amusant_ir_word"])
        self.assertGreater(rep["symbol_counts"]["amusant_ir"], 0)
        self.assertGreater(rep["symbol_counts"]["rmt"], 0)
        self.assertTrue(rep["meets_512kib_target"])
        self.assertNotEqual(rep["config"]["CONFIG_AMUSANT_IR_RAIL_ALLOWED"], "y")
        self.assertEqual(rep["link_problems"], [])

    @unittest.skipUnless(evidence("IrTools"), "IrTools build NOT RUN (first built by task 6)")
    def test_ir_tools_links_store_and_tools(self):
        rep = evidence("IrTools")
        self.check_common("IrTools", rep)
        self.assertGreaterEqual(rep["report_schema"], 4)
        self.assertGreater(rep["symbol_counts"]["amusant_store"], 0)
        self.assertGreater(rep["symbol_counts"]["amusant_tools"], 0)
        self.assertNotEqual(rep["config"]["CONFIG_MUSE_APP_VIEW"], "y")
        self.assertEqual(rep["link_problems"], [])

    @unittest.skipUnless(evidence("IrMuse"), "IrMuse build NOT RUN")
    def test_ir_muse_links_the_commands(self):
        rep = evidence("IrMuse")
        self.check_common("IrMuse", rep)
        self.assertGreaterEqual(rep["report_schema"], 5)
        self.assertGreater(rep["symbol_counts"]["amusant_muse"], 0)
        self.assertTrue(rep["bin_contains_muse_command_words"])
        self.assertTrue(rep["meets_512kib_target"])
        self.assertNotEqual(rep["config"]["CONFIG_AMUSANT_IR_RAIL_ALLOWED"], "y")
        self.assertLessEqual(rep["device_guide_bytes"], 4096)
        self.assertEqual(rep["link_problems"], [])

    def test_ir_off_schema3_evidence_links_no_ir_code(self):
        """Any IR-off summary written with schema 3 must show 0 IR service and 0 RMT symbols."""
        checked = 0
        for variant in ("Upstream", "FeatureOff", "Diag"):
            rep = evidence(variant)
            if rep and rep.get("report_schema", 1) >= 3:
                checked += 1
                self.assertEqual(rep["symbol_counts"]["amusant_ir"], 0, variant)
                self.assertEqual(rep["symbol_counts"]["rmt"], 0, variant)
                self.assertFalse(rep["bin_contains_amusant_ir_word"], variant)
        if not checked:
            self.skipTest("no IR-off build with report schema 3 yet")

    def test_upstream_signature_sector(self):
        self.check_schema2("Upstream")

    def test_feature_off_signature_sector(self):
        self.check_schema2("FeatureOff")

    def test_diag_signature_sector(self):
        self.check_schema2("Diag")



class MuseGuideTests(unittest.TestCase):
    """Task 6: the IR-aware device guide (shipped in the overlay, selected by the Muse overlay only)."""

    @staticmethod
    def stripped(text: str) -> str:
        # upstream's cmake/device_guide.cmake drops a leading HTML comment and leading newlines
        if text.startswith("<!--"):
            text = text[text.index("-->") + 3:]
        return text.lstrip("\r\n")

    def test_guide_fits_the_4096_byte_limit(self):
        guide = self.stripped(GUIDE_FILE.read_text(encoding="utf-8"))
        self.assertTrue(0 < len(guide.encode("utf-8")) <= 4096, len(guide.encode("utf-8")))

    def test_guide_names_only_registered_commands(self):
        guide = GUIDE_FILE.read_text(encoding="utf-8")
        import re as _re
        mentioned = set(_re.findall(r"`(ir\.[a-z_]+)`", guide))
        self.assertEqual(mentioned, {"ir.list", "ir.send"})
        self.assertIn("Tools", guide)

    def test_kconfig_entries_are_well_formed(self):
        """A `config` line must stand alone (a merged line broke the first Muse build at kconfgen)."""
        import re as _re
        lines = (ROOT / "components" / "amusant" / "Kconfig").read_text(encoding="utf-8").splitlines()
        for n, line in enumerate(lines, 1):
            if line.lstrip().startswith("config "):
                self.assertRegex(line, r"^    config [A-Z0-9_]+$", f"Kconfig:{n}")
        names = [l.split()[1] for l in lines if l.startswith("    config ")]
        self.assertIn("AMUSANT_IR_MUSE", names)
        self.assertEqual(len(names), len(set(names)))
        muse = lines.index("    config AMUSANT_IR_MUSE")
        self.assertIn("        depends on AMUSANT_TOOLS", lines[muse:muse + 5])
        self.assertIn("        default n", lines[muse:muse + 5])

    def test_only_the_muse_overlay_selects_it(self):
        for name in ("sdkconfig.muse-amusant-v2", "sdkconfig.muse-amusant-v2-diag", "sdkconfig.muse-amusant-v2-ir",
                     "sdkconfig.muse-amusant-v2-tools"):
            self.assertNotIn("MUSE_DEVICE_GUIDE", (ROOT / "config" / name).read_text(encoding="utf-8"))



class HostCPortabilityTests(unittest.TestCase):
    """The host C tests build with -std=c11, where glibc hides POSIX-only functions (MinGW and newlib expose them, so a local
    run misses them; CI on Linux fails with implicit-declaration errors). Keep the compiled sources to ISO C."""
    POSIX_ONLY = ("strnlen", "strdup", "strndup", "strcasecmp", "strncasecmp", "strtok_r", "strlcpy", "strlcat", "bzero")
    def test_no_posix_only_calls_in_host_compiled_c(self):
        pat = re.compile(r"\b(" + "|".join(self.POSIX_ONLY) + r")\b")
        files = sorted((ROOT / "components" / "amusant").glob("*.c")) + sorted((ROOT / "tests" / "v2").glob("*.c"))
        self.assertTrue(files)
        hits = []
        for path in files:
            for no, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                code = re.sub(r"/\*.*?\*/|//.*", "", line)  # comments may name them
                m = pat.search(code)
                if m:
                    hits.append(f"{path.relative_to(ROOT).as_posix()}:{no}: {m.group(1)}")
        self.assertEqual(hits, [], "POSIX-only function in host-compiled C (not ISO C11):\n" + "\n".join(hits))
class PresetGateTests(unittest.TestCase):
    """Curated transmit presets (docs/v2/ir-tx-presets.md): CONFIG_AMUSANT_IR_PRESETS is a fixed table linked and shown
    only where the 5 V rail can be allowed (the only images that can transmit), and nothing of it exists in any other build."""
    SYM = "CONFIG_AMUSANT_IR_PRESETS"
    def test_gate_is_derived_from_overlays_and_only_where_transmit_is_possible(self):
        rail = "CONFIG_AMUSANT_IR_RAIL_ALLOWED"
        with_presets = v2.variants_with(self.SYM)
        self.assertTrue(with_presets, "no variant offers the presets")
        self.assertEqual(with_presets, v2.variants_with(rail))   # presets exactly where the rail switch is on
        for name in with_presets:                                 # and they need the store and the Tools pages
            self.assertIn("CONFIG_AMUSANT_IR_STORE", v2.V2_VARIANT_SYMBOLS[name])
            self.assertIn("CONFIG_AMUSANT_TOOLS", v2.V2_VARIANT_SYMBOLS[name])
        self.assertEqual(len(with_presets), 1)                    # one image, never the default or Beta
        for name, spec in MANIFEST["variants"].items():
            if name not in with_presets:
                for rel in spec["extra_defaults"]:
                    cfg = v2.parse_sdkconfig((ROOT / rel).read_text(encoding="utf-8"))
                    self.assertNotEqual(cfg.get(self.SYM), "y", f"{name}: {rel}")
    def test_kconfig_default_off_and_dependencies(self):
        text = (ROOT / "components" / "amusant" / "Kconfig").read_text(encoding="utf-8")
        block = text[text.index("    config AMUSANT_IR_PRESETS"):]
        block = block[:block.index("\n    config ", 10)]
        self.assertIn("default n", block)
        # Council R1-2: bound to the rail switch, so no image without the rail (Beta and below) can carry the presets.
        deps = re.findall(r"(?m)^\s+depends on (.+)$", block)
        self.assertEqual(deps, ["AMUSANT_IR_STORE && AMUSANT_TOOLS && AMUSANT_IR_RAIL_ALLOWED"])
    def test_presets_without_rail_are_rejected_and_beta_has_none(self):
        rail = "CONFIG_AMUSANT_IR_RAIL_ALLOWED"
        self.assertEqual(v2.variants_with(self.SYM), ("BetaRail",))
        self.assertNotIn(self.SYM, v2.V2_VARIANT_SYMBOLS["Beta"])
        self.assertNotIn(rail, v2.V2_VARIANT_SYMBOLS["Beta"])
        for name in v2.V2_VARIANT_SYMBOLS:
            on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS[name]}
            ok = {k: "n" for k in v2.IR_ON_MUST_BE_OFF if k not in on} if name in v2.IR_VARIANTS else {}
            needs = {k: (v or "n") for k, v in v2.COMPANION_REQUIRED.items()} if v2.COMPANION_SYMBOL in on else {}
            cfg = dict(base_cfg(**on, **ok, **needs), **{self.SYM: "y", rail: "n"})
            problems = v2.check_config(cfg, name)
            self.assertTrue(any("needs CONFIG_AMUSANT_IR_RAIL_ALLOWED=y" in p for p in problems), f"{name}: {problems}")
        # BetaRail as shipped (presets and rail both on) passes the rule.
        on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS["BetaRail"]}
        ok = {k: "n" for k in v2.IR_ON_MUST_BE_OFF if k not in on}
        needs = {k: (v or "n") for k, v in v2.COMPANION_REQUIRED.items()}
        self.assertEqual(v2.check_config(base_cfg(**on, **ok, **needs), "BetaRail"), [])
    def test_cmake_lists_the_table_only_under_its_gate(self):
        text = (ROOT / "components" / "amusant" / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertEqual(text.count("amusant_ir_presets.c"), 1)
        self.assertEqual(text.count("amusant_ir_long.c"), 2)   # presets gate + LEARN_LONG fallback (shared encoder, task 24)
        self.assertRegex(text, r'if\(CONFIG_AMUSANT_IR_PRESETS\)\s+list\(APPEND amusant_srcs "amusant_ir_presets\.c" "amusant_ir_long\.c"\)\s+endif\(\)')
    def test_check_config_rejects_the_gate_outside_its_variant(self):
        for name in v2.V2_VARIANT_SYMBOLS:
            on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS[name]}
            ok = {k: "n" for k in v2.IR_ON_MUST_BE_OFF if k not in on} if name in v2.IR_VARIANTS else {}
            needs = {k: (v or "n") for k, v in v2.COMPANION_REQUIRED.items()} if v2.COMPANION_SYMBOL in on else {}
            good = base_cfg(**on, **ok, **needs)
            self.assertEqual(v2.check_config(good, name), [], name)
            if name in v2.variants_with(self.SYM):
                self.assertTrue(v2.check_config({k: v for k, v in good.items() if k != self.SYM}, name), name)
            else:
                self.assertTrue(v2.check_config(dict(good, **{self.SYM: "y"}), name), f"{name} accepts the presets")
    def test_link_rules(self):
        keys = ("amusant", "wamr", "hid", "amusant_ir", "rmt", "amusant_store", "amusant_tools", "amusant_muse",
                "amusant_presets", "companion_eleven", "companion_hedgehog", "companion_tc_font", "companion_lifecycle")
        for name, symbols in v2.V2_VARIANT_SYMBOLS.items():
            counts = {k: 0 for k in keys}
            if v2.DIAG_SYMBOL in symbols:
                counts["amusant"] = 80
            if v2.IR_SYMBOL in symbols:
                counts.update(amusant_ir=30, rmt=12)
            if "CONFIG_AMUSANT_TOOLS" in symbols:
                counts.update(amusant_store=12, amusant_tools=9)
            if "CONFIG_AMUSANT_IR_MUSE" in symbols:
                counts["amusant_muse"] = 14
            if v2.COMPANION_SYMBOL in symbols:
                counts.update({k: 3 for k in ("companion_eleven", "companion_hedgehog", "companion_tc_font", "companion_lifecycle")})
            diag, ir = v2.DIAG_SYMBOL in symbols, v2.IR_SYMBOL in symbols
            muse = name in v2.MUSE_VARIANTS
            tts = name in v2.COMPANION_VARIANTS
            if self.SYM in symbols:
                good = dict(counts, amusant_presets=2)
                self.assertEqual(v2.link_problems(name, good, diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(good, amusant_presets=0), diag, ir, muse, tts), name)
            else:
                self.assertEqual(v2.link_problems(name, dict(counts, amusant_presets=0), diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(counts, amusant_presets=1), diag, ir, muse, tts), name)
    def test_symbol_pattern_matches_the_table_functions_only(self):
        nm = "1 T amusant_preset_count\n2 T amusant_preset_get\n3 T amusant_preset_frame\n4 T amusant_tools_key\n5 T amusant_store_save\n"
        self.assertEqual(v2.symbol_counts(nm)["amusant_presets"], 3)
        nm += "6 T amusant_long_tx_run\n7 T amusant_long_find\n8 T amusant_frame_holdable\n"
        self.assertEqual(v2.symbol_counts(nm)["amusant_presets"], 5)   # the long-frame code counts with the presets
    def test_off_build_of_the_tools_model_has_no_preset_code(self):
        """Compiles amusant_tools.c as the gate-off image does and as the gate-on image does, and compares the objects."""
        cc = shutil.which("gcc") or shutil.which("cc") or shutil.which("clang")
        nm = shutil.which("nm")
        if not cc or not nm:
            self.skipTest("NOT RUN: needs a host C compiler and nm on PATH")
        inc = ROOT / "components" / "amusant" / "include"
        src = ROOT / "components" / "amusant" / "amusant_tools.c"
        with tempfile.TemporaryDirectory() as tmp:
            objs = {}
            for tag, defs in (("off", []), ("on", ["-DCONFIG_AMUSANT_IR_PRESETS=1"])):
                out = Path(tmp) / f"{tag}.o"
                r = subprocess.run([cc, "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", *defs, f"-I{inc}", "-c", str(src), "-o", str(out)],
                                   capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stderr)
                objs[tag] = (subprocess.run([nm, str(out)], capture_output=True, text=True, check=True).stdout, out.read_bytes())
            self.assertNotIn("amusant_preset", objs["off"][0])
            self.assertNotIn(b"Add preset", objs["off"][1])
            self.assertNotIn(b"PRESETS", objs["off"][1])
            self.assertIn("amusant_preset_get", objs["on"][0])
            self.assertIn(b"Add preset", objs["on"][1])
    def test_only_the_gated_sources_name_the_table(self):
        """No other firmware source reaches the table: the store, broker, Muse and console code never include it."""
        for path in (ROOT / "components" / "amusant").glob("*.c"):
            if path.name in ("amusant_ir_presets.c", "amusant_tools.c", "amusant_ir_long.c"):
                continue
            text = path.read_text(encoding="utf-8").replace("\r\n", "\n")
            if path.name in ("amusant_ir_esp.c", "amusant_ir_sendcap.c"):   # long-frame hooks, only inside their gate (may nest #if gates inside)
                kept, count, depth = [], 0, 0
                for line in text.splitlines(keepends=True):
                    s = line.strip()
                    if depth == 0 and s in ("#if CONFIG_AMUSANT_IR_PRESETS",
                                            "#if CONFIG_AMUSANT_IR_PRESETS || CONFIG_AMUSANT_IR_LEARN_LONG"):
                        depth, count = 1, count + 1
                    elif depth:
                        depth += s.startswith(("#if", "#ifdef", "#ifndef")) - s.startswith("#endif")
                    else:
                        kept.append(line)
                self.assertEqual(depth, 0)
                want = 3 if path.name == "amusant_ir_esp.c" else 2
                self.assertEqual(count, want, f"{path.name}: expected {want} #if CONFIG_AMUSANT_IR_PRESETS blocks")
                text = "".join(kept)
            self.assertNotIn("preset", text.lower(), path.name)
            self.assertNotIn("amusant_long_", text, path.name)
        tools = (ROOT / "components" / "amusant" / "amusant_tools.c").read_text(encoding="utf-8")
        self.assertEqual(tools.count('#include "amusant_ir_presets.h"'), 1)
        self.assertIn('#if CONFIG_AMUSANT_IR_PRESETS\n#include "amusant_ir_presets.h"', tools.replace("\r\n", "\n"))
    def test_table_has_no_raw_timings_or_input_path(self):
        text = (ROOT / "components" / "amusant" / "amusant_ir_presets.c").read_text(encoding="utf-8")
        code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        for banned in ("mark_us", "space_us", "uint32_t *", "char *buf", "scanf", "strtol", "for (uint16_t", "address++"):
            self.assertNotIn(banned, code)
        self.assertLessEqual(len(re.findall(r"^\s*\{\"", code, flags=re.M)), 8)
    def test_long_frames_are_fixed_and_have_no_input_path(self):
        """Built-in long frames (owner-approved change, docs/v2/ir-tx-presets.md): fixed compiled-in payloads only; no
        parser, no remote-supplied bytes or timings, no sweep. The IR service reaches them only by a reference."""
        text = (ROOT / "components" / "amusant" / "amusant_ir_long.c").read_text(encoding="utf-8")
        code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        for banned in ("scanf", "strtol", "strtoul", "atoi", "sscanf", "address++", "malloc", "for (uint16_t ref"):
            self.assertNotIn(banned, code)
        self.assertEqual(len(re.findall(r"static const uint8_t k_\w+\[43\]", code)), 2)
        self.assertLessEqual(len(re.findall(r"^\s*\{AMUSANT_LONG_PROTO_", code, flags=re.M)), 8 + 1)
        ir = (ROOT / "components" / "amusant" / "amusant_ir.c").read_text(encoding="utf-8")
        self.assertIn("tx_send_long(ir->port.ctx, frame->address", ir)   # only a reference crosses the service
        self.assertNotIn("amusant_ir_long.h", ir)
        hdr = (ROOT / "components" / "amusant" / "include" / "amusant_ir.h").read_text(encoding="utf-8")
        self.assertRegex(hdr, r"tx_send_long\)\(void \*ctx, uint16_t ref, uint32_t timeout_ms\)")
        esp = (ROOT / "components" / "amusant" / "amusant_ir_esp.c").read_text(encoding="utf-8")
        self.assertNotIn("with_dma = true", esp)
class RawDumpGateTests(unittest.TestCase):
    """Raw IR timing dump (docs/v2/ir-raw-dump.md): CONFIG_AMUSANT_IR_RAW_DUMP, the wired bench word ">amusant.ir dump <s>".
    A gated, rail-only, wired-only developer aid that prints timing values; nothing of it exists in any other build."""
    SYM = "CONFIG_AMUSANT_IR_RAW_DUMP"
    comp = ROOT / "components" / "amusant"
    def src(self, name: str) -> str:
        return (self.comp / name).read_text(encoding="utf-8").replace("\r\n", "\n")
    def test_gate_is_only_in_the_rail_overlay(self):
        rail = "CONFIG_AMUSANT_IR_RAIL_ALLOWED"
        with_dump = v2.variants_with(self.SYM)
        self.assertEqual(len(with_dump), 1)
        self.assertEqual(with_dump, v2.variants_with(rail))
        for name in with_dump:
            self.assertIn("CONFIG_AMUSANT_IR_BENCH", v2.V2_VARIANT_SYMBOLS[name])
        for name, spec in MANIFEST["variants"].items():
            if name not in with_dump:
                for rel in spec["extra_defaults"]:
                    cfg = v2.parse_sdkconfig((ROOT / rel).read_text(encoding="utf-8"))
                    self.assertNotEqual(cfg.get(self.SYM), "y", f"{name}: {rel}")
    def test_kconfig_default_off_and_dependencies(self):
        text = self.src("Kconfig")
        block = text[text.index("    config AMUSANT_IR_RAW_DUMP"):]
        block = block[:block.index("\n    config ", 10)]
        self.assertIn("default n", block)
        self.assertIn("depends on AMUSANT_IR_BENCH && AMUSANT_IR_RAIL_ALLOWED", block)
    def test_check_config_rejects_the_gate_outside_its_variant(self):
        for name in v2.V2_VARIANT_SYMBOLS:
            on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS[name]}
            ok = {k: "n" for k in v2.IR_ON_MUST_BE_OFF if k not in on} if name in v2.IR_VARIANTS else {}
            needs = {k: (v or "n") for k, v in v2.COMPANION_REQUIRED.items()} if v2.COMPANION_SYMBOL in on else {}
            good = base_cfg(**on, **ok, **needs)
            self.assertEqual(v2.check_config(good, name), [], name)
            if name in v2.variants_with(self.SYM):
                self.assertTrue(v2.check_config({k: v for k, v in good.items() if k != self.SYM}, name), name)
            else:
                self.assertTrue(v2.check_config(dict(good, **{self.SYM: "y"}), name), f"{name} accepts the raw dump")
    def test_cmake_lists_the_formatter_only_under_its_gate(self):
        text = (self.comp / "CMakeLists.txt").read_text(encoding="utf-8").replace("\r\n", "\n")
        self.assertEqual(text.count("amusant_ir_dump.c"), 1)
        self.assertRegex(text, r'if\(CONFIG_AMUSANT_IR_RAW_DUMP\)\s+list\(APPEND amusant_srcs "amusant_ir_dump\.c"\)\s+endif\(\)')
    def test_link_rules(self):
        keys = ("amusant", "wamr", "hid", "amusant_ir", "rmt", "amusant_store", "amusant_tools", "amusant_muse",
                "amusant_presets", "amusant_ir_dump", "companion_eleven", "companion_hedgehog", "companion_tc_font", "companion_lifecycle")
        for name, symbols in v2.V2_VARIANT_SYMBOLS.items():
            counts = {k: 0 for k in keys}
            if v2.DIAG_SYMBOL in symbols:
                counts["amusant"] = 80
            if v2.IR_SYMBOL in symbols:
                counts.update(amusant_ir=30, rmt=12)
            if "CONFIG_AMUSANT_TOOLS" in symbols:
                counts.update(amusant_store=12, amusant_tools=9)
            if "CONFIG_AMUSANT_IR_PRESETS" in symbols:
                counts["amusant_presets"] = 2
            if "CONFIG_AMUSANT_IR_MUSE" in symbols:
                counts["amusant_muse"] = 14
            if v2.COMPANION_SYMBOL in symbols:
                counts.update({k: 3 for k in ("companion_eleven", "companion_hedgehog", "companion_tc_font", "companion_lifecycle")})
            diag, ir = v2.DIAG_SYMBOL in symbols, v2.IR_SYMBOL in symbols
            muse = name in v2.MUSE_VARIANTS
            tts = name in v2.COMPANION_VARIANTS
            if self.SYM in symbols:
                good = dict(counts, amusant_ir_dump=4)
                self.assertEqual(v2.link_problems(name, good, diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(good, amusant_ir_dump=0), diag, ir, muse, tts), name)
            else:
                self.assertEqual(v2.link_problems(name, dict(counts, amusant_ir_dump=0), diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(counts, amusant_ir_dump=1), diag, ir, muse, tts), name)
    def test_symbol_pattern_matches_the_dump_functions_only(self):
        nm = ("1 T amusant_ir_dump_emit\n2 T amusant_ir_dump_begin\n3 T amusant_ir_set_dump_port\n4 T amusant_ir_dump_reason_name\n"
              "5 T amusant_ir_learn_begin\n6 T amusant_ir_send\n")
        self.assertEqual(v2.symbol_counts(nm)["amusant_ir_dump"], 4)
    def test_off_build_of_the_service_has_no_dump_code(self):
        """Compiles the service, the broker and the formatter with the gate off and on and compares the objects."""
        cc = shutil.which("gcc") or shutil.which("cc") or shutil.which("clang")
        nm = shutil.which("nm")
        if not cc or not nm:
            self.skipTest("NOT RUN: needs a host C compiler and nm on PATH")
        inc = self.comp / "include"
        with tempfile.TemporaryDirectory() as tmp:
            for tag, defs in (("off", []), ("on", ["-DCONFIG_AMUSANT_IR_RAW_DUMP=1"])):
                syms = ""
                for name in ("amusant_ir.c", "amusant_broker.c", "amusant_ir_dump.c"):
                    out = Path(tmp) / f"{tag}_{name}.o"
                    r = subprocess.run([cc, "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", *defs, f"-I{inc}", "-c",
                                        str(self.comp / name), "-o", str(out)], capture_output=True, text=True)
                    self.assertEqual(r.returncode, 0, r.stderr)
                    syms += subprocess.run([nm, str(out)], capture_output=True, text=True, check=True).stdout
                    if tag == "off":
                        self.assertNotIn(b"amusant.ir.raw", out.read_bytes())
                counts = v2.symbol_counts(syms)["amusant_ir_dump"]
                self.assertEqual(counts == 0, tag == "off", f"{tag}: {counts} dump symbols")
    def test_word_is_wired_only_and_bench_only(self):
        console = self.src("amusant_ir_console.c")
        body = c_function_body(console, "bool amusant_ir_bench_console(")
        self.assertIn("#if CONFIG_AMUSANT_IR_RAW_DUMP", body)
        self.assertLess(body.index("amusant_diag_wired_source("), body.index("submit_dump("))   # the wired check comes first
        self.assertIn("req.source = AMUSANT_SRC_BENCH;", c_function_body(console, "static void submit_dump("))
        broker = self.src("amusant_broker.c")
        self.assertIn("IS_DUMP_KIND(r->kind) && r->source != AMUSANT_SRC_BENCH", broker)
        for name in ("amusant_muse.c", "amusant_muse_esp.c", "amusant_muse_json.c", "amusant_tools.c", "amusant_tools_menu.c",
                     "amusant_store.c", "amusant_store_esp.c", "amusant_ir_presets.c"):
            path = self.comp / name
            if path.exists():
                text = path.read_text(encoding="utf-8")
                for bad in ("IR_DUMP", "dump_begin", "RAW_DUMP"):
                    self.assertNotIn(bad, text, name)
    def test_dump_prints_timings_only(self):
        for name in ("amusant_ir_dump.c", "include/amusant_ir_dump.h"):
            text = self.src(name)
            for bad in ("amusant_nec_decode", "fingerprint", "->address", "->command", ".address", ".command"):
                self.assertNotIn(bad, text, name)
        code = self.src("amusant_ir.c")
        start = code.index("static amusant_status_t dump_poll(")
        body = code[start:code.index("amusant_status_t amusant_ir_learn_poll(")]
        self.assertNotIn("nec_decode", body)
        self.assertIn("AMUSANT_IR_DUMP_MAX_CAPTURES", body)
class ExtRxGateTests(unittest.TestCase):
    """External IR receiver on Grove G10 (docs/v2/ir-ext-rx.md, requirements 4.14 and 4.15, design 8.11 and 10):
    CONFIG_AMUSANT_IR_EXT_RX is default off, BetaRail only, owns GPIO10 only and never an output, and nothing of it exists in any
    other build. The pin states of each gate combination are in tests/v2/amusant_ir_ext_rx_test.c; here the config rules."""
    SYM = "CONFIG_AMUSANT_IR_EXT_RX"
    TX_SYM = "CONFIG_AMUSANT_IR_EXT_TX"   # the emitter gate of task 21: enabled in BetaRail only, alongside EXT_RX
    comp = ROOT / "components" / "amusant"
    def src(self, name: str) -> str:
        return (self.comp / name).read_text(encoding="utf-8").replace("\r\n", "\n")
    def good_cfg(self, name: str) -> dict:
        on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS[name]}
        ok = {k: "n" for k in v2.IR_ON_MUST_BE_OFF if k not in on} if name in v2.IR_VARIANTS else {}
        needs = {k: (v or "n") for k, v in v2.COMPANION_REQUIRED.items()} if v2.COMPANION_SYMBOL in on else {}
        return base_cfg(**on, **ok, **needs)
    def test_gate_is_only_in_the_rail_overlay(self):
        rail = "CONFIG_AMUSANT_IR_RAIL_ALLOWED"
        self.assertEqual(v2.variants_with(self.SYM), ("BetaRail",))
        self.assertEqual(v2.variants_with(self.SYM), v2.variants_with(rail))
        for name, spec in MANIFEST["variants"].items():
            if name != "BetaRail":
                for rel in spec["extra_defaults"]:
                    cfg = v2.parse_sdkconfig((ROOT / rel).read_text(encoding="utf-8"))
                    self.assertNotEqual(cfg.get(self.SYM), "y", f"{name}: {rel}")
        self.assertNotIn(self.SYM, v2.V2_VARIANT_SYMBOLS["Beta"])
        self.assertIn(self.SYM, v2.V2_VARIANT_SYMBOLS["BetaRail"])
        # the sdkconfig of the rail overlay is the only file that sets it (no new variant, no other overlay)
        for path in (ROOT / "config").glob("sdkconfig.*"):
            text = path.read_text(encoding="utf-8")
            self.assertEqual(f"{self.SYM}=y" in text, path.name == "sdkconfig.muse-amusant-v2-rail", path.name)
    def test_kconfig_default_off_and_depends_on_the_rail(self):
        text = self.src("Kconfig")
        block = text[text.index("    config AMUSANT_IR_EXT_RX"):]
        block = block[:block.index("\n    config ", 10)]
        self.assertIn("default n", block)
        self.assertEqual(re.findall(r"(?m)^\s+depends on (.+)$", block), ["AMUSANT_IR_RAIL_ALLOWED"])
        self.assertNotRegex(block, r"(?i)\bpin\s+choice|int\s+\"|config AMUSANT_IR_EXT_RX_GPIO")   # the pin is a constant, not a Kconfig choice
    def test_check_config_rejects_the_gate_outside_its_variant_and_without_the_rail(self):
        for name in v2.V2_VARIANT_SYMBOLS:
            good = self.good_cfg(name)
            self.assertEqual(v2.check_config(good, name), [], name)
            if name in v2.variants_with(self.SYM):
                self.assertTrue(v2.check_config({k: v for k, v in good.items() if k != self.SYM}, name), name)
            else:
                self.assertTrue(v2.check_config(dict(good, **{self.SYM: "y"}), name), f"{name} accepts the external receiver")
            problems = v2.check_config(dict(good, **{self.SYM: "y", "CONFIG_AMUSANT_IR_RAIL_ALLOWED": "n"}), name)
            self.assertTrue(any("needs CONFIG_AMUSANT_IR_RAIL_ALLOWED=y" in p for p in problems), f"{name}: {problems}")
    def test_the_four_gate_combinations(self):
        """design 8.11, config-rule test per combination (TX = emitter gate of task 21, RX = this gate)."""
        for name in v2.V2_VARIANT_SYMBOLS:
            base = self.good_cfg(name)
            # 1. TX off, RX off: accepted in every variant whose overlays do not turn either Grove gate on (BetaRail carries both)
            off_off = {k: v for k, v in base.items() if k not in (self.SYM, self.TX_SYM)}
            self.assertEqual(v2.check_config(off_off, name) == [], name != "BetaRail", name)
            # 2. TX on, RX off: rejected in every variant (BetaRail expects both Grove gates; every other variant forbids both)
            cfg = {k: v for k, v in base.items() if k != self.SYM}
            self.assertTrue(v2.check_config(dict(cfg, **{self.TX_SYM: "y"}), name), f"{name}: TX-only accepted")
            # 3. TX off, RX on: rejected in every variant (BetaRail expects both Grove gates; every other variant forbids both)
            cfg_rx = {k: v for k, v in base.items() if k != self.TX_SYM}
            self.assertTrue(v2.check_config(dict(cfg_rx, **{self.SYM: "y"}), name), f"{name}: RX-only accepted")
            # 4. TX on, RX on: accepted in BetaRail only
            both = v2.check_config(dict(base, **{self.SYM: "y", self.TX_SYM: "y"}), name)
            self.assertEqual(both == [], name == "BetaRail", f"{name}: {both}")
        # the same four, for the gates as shipped: BetaRail is the one image with both Grove gates and the rail
        beta = v2.V2_VARIANT_SYMBOLS["BetaRail"]
        self.assertIn(self.SYM, beta)
        self.assertIn(self.TX_SYM, beta)
        self.assertIn("CONFIG_AMUSANT_IR_RAIL_ALLOWED", beta)
    def test_cmake_lists_the_pin_layer_only_under_its_gate(self):
        text = (self.comp / "CMakeLists.txt").read_text(encoding="utf-8").replace("\r\n", "\n")
        self.assertEqual(text.count("amusant_ir_ext_rx.c"), 1)
        self.assertRegex(text, r'if\(CONFIG_AMUSANT_IR_EXT_RX\)\s+list\(APPEND amusant_srcs "amusant_ir_ext_rx\.c"\)\s+endif\(\)')
    def test_link_rules(self):
        keys = ("amusant", "wamr", "hid", "amusant_ir", "rmt", "amusant_store", "amusant_tools", "amusant_muse",
                "amusant_presets", "amusant_ir_dump", "amusant_ir_ext_rx", "amusant_ir_ext_dump", "companion_eleven", "companion_hedgehog",
                "companion_tc_font", "companion_lifecycle")
        for name, symbols in v2.V2_VARIANT_SYMBOLS.items():
            counts = {k: 0 for k in keys}
            if v2.DIAG_SYMBOL in symbols:
                counts["amusant"] = 80
            if v2.IR_SYMBOL in symbols:
                counts.update(amusant_ir=30, rmt=12)
            if "CONFIG_AMUSANT_TOOLS" in symbols:
                counts.update(amusant_store=12, amusant_tools=9)
            if "CONFIG_AMUSANT_IR_PRESETS" in symbols:
                counts["amusant_presets"] = 2
            if "CONFIG_AMUSANT_IR_RAW_DUMP" in symbols:
                counts["amusant_ir_dump"] = 4
            if "CONFIG_AMUSANT_IR_MUSE" in symbols:
                counts["amusant_muse"] = 14
            if v2.COMPANION_SYMBOL in symbols:
                counts.update({k: 3 for k in ("companion_eleven", "companion_hedgehog", "companion_tc_font", "companion_lifecycle")})
            diag, ir = v2.DIAG_SYMBOL in symbols, v2.IR_SYMBOL in symbols
            muse = name in v2.MUSE_VARIANTS
            tts = name in v2.COMPANION_VARIANTS
            if self.SYM in symbols:
                ext_dump = 1 if "CONFIG_AMUSANT_IR_RAW_DUMP" in symbols else 0
                good = dict(counts, amusant_ir_ext_rx=5, amusant_ir_ext_dump=ext_dump)
                self.assertEqual(v2.link_problems(name, good, diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(good, amusant_ir_ext_rx=0), diag, ir, muse, tts), name)
                if ext_dump:
                    self.assertTrue(v2.link_problems(name, dict(good, amusant_ir_ext_dump=0), diag, ir, muse, tts), name)
            else:
                self.assertEqual(v2.link_problems(name, dict(counts, amusant_ir_ext_rx=0, amusant_ir_ext_dump=0), diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(counts, amusant_ir_ext_rx=1), diag, ir, muse, tts), name)
                self.assertTrue(v2.link_problems(name, dict(counts, amusant_ir_ext_dump=1), diag, ir, muse, tts), name)
        self.assertGreaterEqual(v2.REPORT_SCHEMA, 10)
    def test_symbol_pattern_matches_the_gate_functions_only(self):
        nm = ("1 T amusant_ir_ext_rx_open\n2 T amusant_ir_ext_rx_close\n3 T amusant_ir_ext_rx_is_open\n4 T amusant_ir_ext_learn_begin\n"
              "5 T amusant_ir_esp_ext_levels\n6 T amusant_ir_ext_dump_begin\n7 T amusant_ir_learn_begin\n8 T amusant_ir_send\n9 T amusant_ir_esp_submit\n")
        c = v2.symbol_counts(nm)
        self.assertEqual(c["amusant_ir_ext_rx"], 5)
        self.assertEqual(c["amusant_ir_ext_dump"], 1)
    def test_off_build_links_no_external_receiver_code(self):
        """Compiles the sources that carry the gate with it off and on: off has no symbol, no string and no pin call."""
        cc = shutil.which("gcc") or shutil.which("cc") or shutil.which("clang")
        nm = shutil.which("nm")
        if not cc or not nm:
            self.skipTest("NOT RUN: needs a host C compiler and nm on PATH")
        inc = self.comp / "include"
        with tempfile.TemporaryDirectory() as tmp:
            for tag, defs in (("off", []), ("on", ["-DCONFIG_AMUSANT_IR_EXT_RX=1"])):
                syms, data = "", b""
                for name in ("amusant_ir.c", "amusant_broker.c", "amusant_tools.c", "amusant_ir_ext_rx.c"):
                    out = Path(tmp) / f"{tag}_{name}.o"
                    r = subprocess.run([cc, "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", *defs, f"-I{inc}", "-c",
                                        str(self.comp / name), "-o", str(out)], capture_output=True, text=True)
                    self.assertEqual(r.returncode, 0, r.stderr)
                    syms += subprocess.run([nm, str(out)], capture_output=True, text=True, check=True).stdout
                    data += out.read_bytes()
                count = v2.symbol_counts(syms)["amusant_ir_ext_rx"]
                if tag == "off":
                    # amusant_ir_ext_rx.c is not in the off image (CMake), so its object is excluded from the count
                    off_syms = "".join(subprocess.run([nm, str(Path(tmp) / f"off_{n}.o")], capture_output=True, text=True, check=True).stdout
                                       for n in ("amusant_ir.c", "amusant_broker.c", "amusant_tools.c"))
                    self.assertEqual(v2.symbol_counts(off_syms)["amusant_ir_ext_rx"], 0)
                    self.assertNotIn(b"Learn (ext)", data)
                    self.assertNotIn(b"ext receiver", data)
                else:
                    self.assertGreater(count, 0)
                    self.assertIn(b"Learn (ext)", data)
    def test_pins_are_fixed_distinct_constants(self):
        hdr = self.src("include/amusant_grove_pins.h")
        self.assertRegex(hdr, r"#define AMUSANT_GROVE_G9_GPIO 9\b")
        self.assertRegex(hdr, r"#define AMUSANT_GROVE_G10_GPIO 10\b")
        self.assertIn("AMUSANT_GROVE_PINS_DISTINCT(AMUSANT_GROVE_G9_GPIO, AMUSANT_GROVE_G10_GPIO);", hdr)
        rx = self.src("include/amusant_ir_ext_rx.h")
        self.assertRegex(rx, r"#define AMUSANT_IR_EXT_RX_GPIO AMUSANT_GROVE_G10_GPIO\b")
        cc = shutil.which("gcc") or shutil.which("cc") or shutil.which("clang")
        if not cc:
            self.skipTest("NOT RUN: needs a host C compiler on PATH")
        inc = self.comp / "include"
        with tempfile.TemporaryDirectory() as tmp:
            for pins, ok in (("9, 10", True), ("10, 10", False), ("9, 9", False)):
                tu = Path(tmp) / "pins.c"
                tu.write_text(f'#include "amusant_grove_pins.h"\nAMUSANT_GROVE_PINS_DISTINCT({pins});\nint main(void) {{ return 0; }}\n', encoding="utf-8")
                r = subprocess.run([cc, "-std=c11", f"-I{inc}", "-c", str(tu), "-o", str(Path(tmp) / "pins.o")], capture_output=True, text=True)
                self.assertEqual(r.returncode == 0, ok, f"{pins}: {r.stderr}")
    def ext_region(self) -> str:
        esp = self.src("amusant_ir_esp.c")
        start = esp.index("/* ---- external receiver on GPIO10")
        return esp[start:esp.index("static void port_rx_close(void *ctx)")]
    def test_gpio10_is_only_an_input_and_g9_is_never_named(self):
        """Never an output: no direction, level, output signal or config call in any code of the gate; no mention of G9."""
        region = self.ext_region()
        code = re.sub(r"/\*.*?\*/", "", region, flags=re.S)
        for banned in ("gpio_set_direction", "gpio_set_level", "gpio_output_enable", "gpio_config", "GPIO_MODE_OUTPUT",
                       "GPIO_MODE_INPUT_OUTPUT", "esp_rom_gpio_connect_out_signal", "gpio_matrix_out", "gpio_set_pull_mode",
                       "gpio_pullup_en", "gpio_pulldown_en", "gpio_hold", "invert_out", "rmt_new_tx_channel", "GPIO9", "G9",
                       "AMUSANT_GROVE_G9", "AMUSANT_IR_TX_GPIO", "AMUSANT_IR_RX_GPIO"):
            self.assertNotIn(banned, code, banned)
        calls = set(re.findall(r"\b(gpio_\w+|rmt_\w+|esp_rom_gpio_\w+)\(", code))
        self.assertEqual(calls, {"rmt_new_rx_channel", "rmt_rx_register_event_callbacks", "rmt_enable", "gpio_get_level",
                                 "rmt_disable", "rmt_del_channel", "gpio_reset_pin", "gpio_pullup_dis"})
        release = c_function_body(self.src("amusant_ir_esp.c"), "static void ext_pin_release(")
        self.assertLess(release.index("gpio_reset_pin("), release.index("gpio_pullup_dis("))   # no pull is left behind
        for name in ("amusant_ir_ext_rx.c", "include/amusant_ir_ext_rx.h"):
            text = re.sub(r"/\*.*?\*/", "", self.src(name), flags=re.S)
            for banned in ("G9", "GPIO9", "AMUSANT_GROVE_G9", "gpio_", "rmt_", "output", "OUTPUT"):
                self.assertNotIn(banned, text, f"{name}: {banned}")
        # the rest of the binding has no output-side GPIO call either (the TX pin is the RMT driver's, and the pins of the
        # built-in path are unchanged)
        esp = self.src("amusant_ir_esp.c")
        for banned in ("gpio_set_direction", "gpio_set_level", "gpio_output_enable", "esp_rom_gpio_connect_out_signal"):
            self.assertNotIn(banned, esp, banned)
        # the pin layer is the only caller of the receiver channel on GPIO10, and nothing else names the constant
        for path in self.comp.glob("*.c"):
            if path.name not in ("amusant_ir_esp.c", "amusant_ir_ext_rx.c"):
                self.assertNotIn("AMUSANT_IR_EXT_RX_GPIO", path.read_text(encoding="utf-8"), path.name)
    def test_rx_hooks_run_only_inside_the_gate_and_the_pin_layer(self):
        esp = self.src("amusant_ir_esp.c")
        self.assertEqual(esp.count("amusant_ir_ext_rx_open("), 1)
        self.assertEqual(esp.count("amusant_ir_ext_rx_close("), 1)   # port_rx_close only: every exit path goes through it
        self.assertIn("amusant_ir_ext_rx_close(&s_ext, &k_ext_port);", c_function_body(esp, "static void port_rx_close(void *ctx)"))
        self.assertGreaterEqual(esp.count("#if CONFIG_AMUSANT_IR_EXT_RX\n"), 5)
        stripped, depth = [], 0
        for line in esp.splitlines():
            s = line.strip()
            if depth == 0 and s == "#if CONFIG_AMUSANT_IR_EXT_RX":
                depth = 1
            elif depth:
                depth += s.startswith(("#if", "#ifdef", "#ifndef")) - s.startswith("#endif")
            else:
                stripped.append(line)
        stripped = "\n".join(stripped)
        self.assertEqual(depth, 0)
        self.assertNotIn("ext_rx", stripped.lower().replace("config_amusant_ir_ext_rx", ""))
        self.assertNotIn("s_ext", stripped)
        self.assertNotIn("k_ext_port", stripped)
    def test_external_learn_claims_no_rail(self):
        ir = self.src("amusant_ir.c")
        body = c_function_body(ir, "amusant_status_t amusant_ir_ext_learn_begin(")
        for banned in ("rail_claim", "rail_release", "HAVE_RAIL", "RAIL_5V", "amusant_board_", "rx_open(", "dump"):
            self.assertNotIn(banned, body, banned)
        for needed in ("EXT_LEARN_LEASES", "audio_excl_begin", "rx_open_ext", "rx_arm"):
            self.assertIn(needed, body)
        leases = re.search(r"#define EXT_LEARN_LEASES \((.+?)\)", ir).group(1)
        self.assertEqual(sorted(re.findall(r"AMUSANT_LEASE_\w+", leases)), ["AMUSANT_LEASE_AUDIO_EXCL", "AMUSANT_LEASE_IR_RX"])
        # the long frame is reported as unsupported, not learned
        self.assertIn("AMUSANT_UNSUPPORTED", c_function_body(ir, "amusant_status_t amusant_ir_learn_poll("))
    def test_no_remote_party_reaches_the_external_learn(self):
        broker = self.src("amusant_broker.c")
        self.assertIn("r->kind != AMUSANT_ACT_IR_SEND || !b->policy.remote_enabled", broker)   # Muse: sends only
        self.assertNotIn("AMUSANT_ACT_IR_LEARN_EXT", c_function_body(broker, "static amusant_status_t source_allowed("))
        for name in ("amusant_muse.c", "amusant_muse_esp.c", "amusant_muse_json.c", "amusant_store.c", "amusant_store_esp.c",
                     "amusant_ir_presets.c", "amusant_ir_long.c"):
            path = self.comp / name
            if path.exists():
                text = path.read_text(encoding="utf-8")
                for bad in ("LEARN_EXT", "EXT_RX", "ext_learn"):
                    self.assertNotIn(bad, text, name)
        tools = self.src("amusant_tools.c")
        self.assertIn("req.source = AMUSANT_SRC_LOCAL_UI;", c_function_body(tools, "static void start_learn_ext("))
    def test_bench_argument_is_wired_only_bench_source(self):
        console = self.src("amusant_ir_console.c")
        body = c_function_body(console, "bool amusant_ir_bench_console(")
        self.assertIn('!strcmp(arg, "learn ext")', body)
        self.assertLess(body.index("amusant_diag_wired_source("), body.index('"learn ext"'))   # the wired check comes first
        self.assertIn("req.source = AMUSANT_SRC_BENCH;", c_function_body(console, "static void submit("))
        self.assertIn("#if CONFIG_AMUSANT_IR_EXT_RX\n    } else if (!strcmp(arg, \"learn ext\"))", console)
    def test_summary_names_the_source(self):
        console = self.src("amusant_ir_console.c")
        self.assertIn('".rx summary source=ext status=%s', console)
        self.assertIn('".rx summary source=builtin status=%s', console)
        self.assertIn("if (res->ext) {", c_function_body(console, "void amusant_ir_bench_rx_summary("))
        ext = c_function_body(console, "static void rx_summary_ext(")
        self.assertIn("char b[352];", ext)                 # one bounded line
        for bad in ("fingerprint", "->frame", ".address", ".command"):
            self.assertNotIn(bad, ext)
    def test_screen_text_has_the_30_cm_guidance_and_fits(self):
        tools = self.src("amusant_tools.c")
        self.assertIn('"30 cm or more"', tools)
        self.assertIn('item(v, "Learn (ext)", "Learn", A_LEARN_EXT, 0);', tools)
        self.assertLessEqual(len("Learn (ext)"), 13 - 2)   # AMUSANT_TOOLS_LINE_MAX minus the cursor
        for text in ("Aim remote at", "ext receiver,", "30 cm or more", "away. 1 key.", "Long frame", "Not supported"):
            self.assertLessEqual(len(text), 13, text)
class ExtTxGateTests(unittest.TestCase):
    """External IR emitters on Grove G9 (docs/v2/ir-ext-tx.md, requirements 4.9 to 4.13, design 8.4, 8.5, 8.9 to 8.11):
    CONFIG_AMUSANT_IR_EXT_TX is default off, depends on the rail switch, BetaRail only, owns GPIO9 only (output only),
    never names GPIO10, samples vout5_mv during sends, and adds the wired-only sendcap step only when both Grove gates are on."""
    SYM = "CONFIG_AMUSANT_IR_EXT_TX"
    RX_SYM = "CONFIG_AMUSANT_IR_EXT_RX"
    comp = ROOT / "components" / "amusant"
    def src(self, name: str) -> str:
        return (self.comp / name).read_text(encoding="utf-8").replace("\r\n", "\n")
    def good_cfg(self, name: str) -> dict:
        on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS[name]}
        ok = {k: "n" for k in v2.IR_ON_MUST_BE_OFF if k not in on} if name in v2.IR_VARIANTS else {}
        needs = {k: (v or "n") for k, v in v2.COMPANION_REQUIRED.items()} if v2.COMPANION_SYMBOL in on else {}
        return base_cfg(**on, **ok, **needs)
    def test_gate_is_only_in_the_rail_overlay(self):
        rail = "CONFIG_AMUSANT_IR_RAIL_ALLOWED"
        self.assertEqual(v2.variants_with(self.SYM), ("BetaRail",))
        self.assertEqual(v2.variants_with(self.SYM), v2.variants_with(rail))
        for name, spec in MANIFEST["variants"].items():
            if name != "BetaRail":
                for rel in spec["extra_defaults"]:
                    cfg = v2.parse_sdkconfig((ROOT / rel).read_text(encoding="utf-8"))
                    self.assertNotEqual(cfg.get(self.SYM), "y", f"{name}: {rel}")
        self.assertNotIn(self.SYM, v2.V2_VARIANT_SYMBOLS["Beta"])
        self.assertIn(self.SYM, v2.V2_VARIANT_SYMBOLS["BetaRail"])
        for path in (ROOT / "config").glob("sdkconfig.*"):
            text = path.read_text(encoding="utf-8")
            self.assertEqual(f"{self.SYM}=y" in text, path.name == "sdkconfig.muse-amusant-v2-rail", path.name)
    def test_kconfig_default_off_and_depends_on_the_rail(self):
        text = self.src("Kconfig")
        block = text[text.index("    config AMUSANT_IR_EXT_TX"):]
        block = block[:block.index("\n    config ", 10)]
        self.assertIn("default n", block)
        self.assertEqual(re.findall(r"(?m)^\s+depends on (.+)$", block), ["AMUSANT_IR_RAIL_ALLOWED"])
        self.assertNotRegex(block, r"(?i)\bpin\s+choice|int\s+\"|config AMUSANT_IR_EXT_TX_GPIO")
    def test_check_config_rejects_the_gate_outside_its_variant_and_without_the_rail(self):
        for name in v2.V2_VARIANT_SYMBOLS:
            good = self.good_cfg(name)
            self.assertEqual(v2.check_config(good, name), [], name)
            if name in v2.variants_with(self.SYM):
                self.assertTrue(v2.check_config({k: v for k, v in good.items() if k != self.SYM}, name), name)
            else:
                self.assertTrue(v2.check_config(dict(good, **{self.SYM: "y"}), name), f"{name} accepts the external emitters")
            problems = v2.check_config(dict(good, **{self.SYM: "y", "CONFIG_AMUSANT_IR_RAIL_ALLOWED": "n"}), name)
            self.assertTrue(any("needs CONFIG_AMUSANT_IR_RAIL_ALLOWED=y" in p for p in problems), f"{name}: {problems}")
    def test_cmake_lists_the_sources_only_under_their_gates(self):
        text = (self.comp / "CMakeLists.txt").read_text(encoding="utf-8").replace("\r\n", "\n")
        self.assertEqual(text.count("amusant_ir_ext_tx.c"), 1)
        self.assertEqual(text.count("amusant_ir_ext_tx_esp.c"), 1)
        self.assertEqual(text.count("amusant_ir_sendcap.c"), 1)
        self.assertRegex(
            text,
            r'if\(CONFIG_AMUSANT_IR_EXT_TX\)\s+list\(APPEND amusant_srcs "amusant_ir_ext_tx\.c" "amusant_ir_ext_tx_esp\.c"\)\s+'
            r'if\(CONFIG_AMUSANT_IR_EXT_RX\)\s+list\(APPEND amusant_srcs "amusant_ir_sendcap\.c"\)(?:[ \t]*#[^\n]*)?\s+endif\(\)\s+endif\(\)',
        )
    def test_link_rules(self):
        keys = ("amusant", "wamr", "hid", "amusant_ir", "rmt", "amusant_store", "amusant_tools", "amusant_muse",
                "amusant_presets", "amusant_ir_dump", "amusant_ir_ext_rx", "amusant_ir_ext_dump", "amusant_ir_ext_tx",
                "amusant_ir_sendcap", "companion_eleven", "companion_hedgehog", "companion_tc_font", "companion_lifecycle")
        for name, symbols in v2.V2_VARIANT_SYMBOLS.items():
            counts = {k: 0 for k in keys}
            if v2.DIAG_SYMBOL in symbols:
                counts["amusant"] = 80
            if v2.IR_SYMBOL in symbols:
                counts.update(amusant_ir=30, rmt=12)
            if "CONFIG_AMUSANT_TOOLS" in symbols:
                counts.update(amusant_store=12, amusant_tools=9)
            if "CONFIG_AMUSANT_IR_PRESETS" in symbols:
                counts["amusant_presets"] = 2
            if "CONFIG_AMUSANT_IR_RAW_DUMP" in symbols:
                counts["amusant_ir_dump"] = 4
            if "CONFIG_AMUSANT_IR_EXT_RX" in symbols:
                counts["amusant_ir_ext_rx"] = 5
            if "CONFIG_AMUSANT_IR_RAW_DUMP" in symbols and "CONFIG_AMUSANT_IR_EXT_RX" in symbols:
                counts["amusant_ir_ext_dump"] = 1
            if "CONFIG_AMUSANT_IR_MUSE" in symbols:
                counts["amusant_muse"] = 14
            if v2.COMPANION_SYMBOL in symbols:
                counts.update({k: 3 for k in ("companion_eleven", "companion_hedgehog", "companion_tc_font", "companion_lifecycle")})
            diag, ir = v2.DIAG_SYMBOL in symbols, v2.IR_SYMBOL in symbols
            muse = name in v2.MUSE_VARIANTS
            tts = name in v2.COMPANION_VARIANTS
            if self.SYM in symbols:
                sc = 2 if "CONFIG_AMUSANT_IR_EXT_RX" in symbols else 0
                good = dict(counts, amusant_ir_ext_tx=4, amusant_ir_sendcap=sc)
                self.assertEqual(v2.link_problems(name, good, diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(good, amusant_ir_ext_tx=0), diag, ir, muse, tts), name)
                if sc:
                    self.assertTrue(v2.link_problems(name, dict(good, amusant_ir_sendcap=0), diag, ir, muse, tts), name)
            else:
                self.assertEqual(v2.link_problems(name, dict(counts, amusant_ir_ext_tx=0, amusant_ir_sendcap=0), diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(counts, amusant_ir_ext_tx=1), diag, ir, muse, tts), name)
                self.assertTrue(v2.link_problems(name, dict(counts, amusant_ir_sendcap=1), diag, ir, muse, tts), name)
        self.assertGreaterEqual(v2.REPORT_SCHEMA, 11)
    def test_symbol_pattern_matches_the_gate_functions_only(self):
        nm = ("1 T amusant_ir_ext_tx_boot\n2 T amusant_tx_sampler_begin\n3 T amusant_tx_report_format\n"
              "4 T amusant_sendcap_compare\n5 T amusant_ir_sendcap\n6 T amusant_board_vout5_sample\n"
              "7 T amusant_ir_ext_rx_open\n8 T amusant_ir_ext_dump_begin\n9 T amusant_ir_send\n")
        c = v2.symbol_counts(nm)
        self.assertEqual(c["amusant_ir_ext_tx"], 4)
        self.assertEqual(c["amusant_ir_sendcap"], 2)
        self.assertEqual(c["amusant_ir_ext_rx"], 1)
        self.assertEqual(c["amusant_ir_ext_dump"], 1)
    def test_off_build_links_no_external_emitter_code(self):
        cc = shutil.which("gcc") or shutil.which("cc") or shutil.which("clang")
        nm = shutil.which("nm")
        if not cc or not nm:
            self.skipTest("NOT RUN: needs a host C compiler and nm on PATH")
        inc = self.comp / "include"
        with tempfile.TemporaryDirectory() as tmp:
            for tag, defs in (("off", []), ("on", ["-DCONFIG_AMUSANT_IR_EXT_TX=1", "-DCONFIG_AMUSANT_IR_EXT_RX=1"])):
                syms, data = "", b""
                for name in ("amusant_ir.c", "amusant_broker.c", "amusant_store.c", "amusant_ir_ext_tx.c", "amusant_ir_sendcap.c"):
                    out = Path(tmp) / f"{tag}_{name}.o"
                    r = subprocess.run([cc, "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", *defs, f"-I{inc}", "-c",
                                        str(self.comp / name), "-o", str(out)], capture_output=True, text=True)
                    self.assertEqual(r.returncode, 0, r.stderr)
                    syms += subprocess.run([nm, str(out)], capture_output=True, text=True, check=True).stdout
                    if tag == "off" and name in ("amusant_ir.c", "amusant_broker.c", "amusant_store.c"):
                        data += out.read_bytes()
                if tag == "off":
                    off_syms = "".join(subprocess.run([nm, str(Path(tmp) / f"off_{n}.o")], capture_output=True, text=True, check=True).stdout
                                       for n in ("amusant_ir.c", "amusant_broker.c", "amusant_store.c"))
                    self.assertEqual(v2.symbol_counts(off_syms)["amusant_ir_ext_tx"], 0)
                    self.assertNotIn(b"sendcap", data)
                else:
                    self.assertGreater(v2.symbol_counts(syms)["amusant_ir_ext_tx"], 0)
    def test_gpio9_is_fixed_output_only_and_g10_is_never_named(self):
        tx_hdr = self.src("include/amusant_ir_ext_tx.h")
        self.assertRegex(tx_hdr, r"#define AMUSANT_IR_EXT_TX_GPIO AMUSANT_GROVE_G9_GPIO\b")
        for name in ("amusant_ir_ext_tx.c", "include/amusant_ir_ext_tx.h", "amusant_ir_ext_tx_esp.c", "include/amusant_ir_ext_tx_esp.h"):
            code = re.sub(r"/\*.*?\*/", "", self.src(name), flags=re.S)
            for banned in ("G10", "GPIO10", "AMUSANT_GROVE_G10", "rmt_new_rx_channel", "GPIO_MODE_INPUT",
                           "GPIO_MODE_INPUT_OUTPUT", "gpio_input_enable", "gpio_set_direction"):
                self.assertNotIn(banned, code, f"{name}: {banned}")
        for path in self.comp.glob("*.c"):
            if path.name not in ("amusant_ir_ext_tx.c", "amusant_ir_ext_tx_esp.c"):
                self.assertNotIn("AMUSANT_IR_EXT_TX_GPIO", path.read_text(encoding="utf-8"), path.name)
    def test_sendcap_is_wired_only_and_bench_only(self):
        console = self.src("amusant_ir_console.c")
        body = c_function_body(console, "bool amusant_ir_bench_console(")
        self.assertIn("#if AMUSANT_IR_SENDCAP", body)
        self.assertLess(body.index("amusant_diag_wired_source("), body.index("submit_sendcap("))
        self.assertIn("req.source = AMUSANT_SRC_BENCH;", c_function_body(console, "static void submit_sendcap("))
        broker = self.src("amusant_broker.c")
        self.assertIn("r->kind == AMUSANT_ACT_IR_SENDCAP && r->source != AMUSANT_SRC_BENCH", broker)
        for name in ("amusant_muse.c", "amusant_muse_esp.c", "amusant_muse_json.c", "amusant_tools.c", "amusant_tools_menu.c"):
            text = (self.comp / name).read_text(encoding="utf-8")
            for bad in ("SENDCAP", "sendcap", "EXT_TX"):
                self.assertNotIn(bad, text, name)
    def test_doc_has_wiring_and_bench_procedure(self):
        doc = ROOT / "docs" / "v2" / "ir-ext-tx.md"
        if not doc.exists():
            self.skipTest("docs/v2/ir-ext-tx.md not written")
        text = doc.read_text(encoding="utf-8")
        for needle in ("G9", "G10", "EXT_5V", "BetaRail-extio4", ">amusant.ir sendcap", "4600", "20 ms", "4.13", "NOT MET"):
            self.assertIn(needle, text, needle)
class LearnLongGateTests(unittest.TestCase):
    """Task 24 learned long-frame decoder (CONFIG_AMUSANT_IR_LEARN_LONG; requirements 4.16-4.19, design 11.7):
    default off, depends on EXT_RX && STORE, BetaRail only, owns no GPIO pin, disjoint symbol bucket (schema 12)."""
    SYM = "CONFIG_AMUSANT_IR_LEARN_LONG"
    comp = ROOT / "components" / "amusant"
    def src(self, name: str) -> str:
        return (self.comp / name).read_text(encoding="utf-8").replace("\r\n", "\n")
    def good_cfg(self, name: str) -> dict:
        on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS[name]}
        ok = {k: "n" for k in v2.IR_ON_MUST_BE_OFF if k not in on} if name in v2.IR_VARIANTS else {}
        needs = {k: (v or "n") for k, v in v2.COMPANION_REQUIRED.items()} if v2.COMPANION_SYMBOL in on else {}
        return base_cfg(**on, **ok, **needs)
    def test_gate_is_only_in_the_rail_overlay(self):
        self.assertEqual(v2.variants_with(self.SYM), ("BetaRail",))
        for path in (ROOT / "config").glob("sdkconfig.*"):
            text = path.read_text(encoding="utf-8")
            self.assertEqual(f"{self.SYM}=y" in text, path.name == "sdkconfig.muse-amusant-v2-rail", path.name)
    def test_kconfig_default_off_and_exact_deps(self):
        text = self.src("Kconfig")
        block = text[text.index("    config AMUSANT_IR_LEARN_LONG"):]
        block = block[:block.index("\n    config ", 10)]
        self.assertIn("default n", block)
        self.assertEqual(re.findall(r"(?m)^\s+depends on (.+)$", block), ["AMUSANT_IR_EXT_RX && AMUSANT_IR_STORE"])
    def test_check_config_rejects_outside_variant_and_missing_deps(self):
        for name in v2.V2_VARIANT_SYMBOLS:
            good = self.good_cfg(name)
            self.assertEqual(v2.check_config(good, name), [], name)
            if name in v2.variants_with(self.SYM):
                self.assertTrue(v2.check_config({k: v for k, v in good.items() if k != self.SYM}, name), name)
            else:
                self.assertTrue(v2.check_config(dict(good, **{self.SYM: "y"}), name), name)
            p_rx = v2.check_config(dict(good, **{self.SYM: "y", "CONFIG_AMUSANT_IR_EXT_RX": "n"}), name)
            self.assertTrue(any("needs CONFIG_AMUSANT_IR_EXT_RX=y" in p for p in p_rx), f"{name}: {p_rx}")
            p_st = v2.check_config(dict(good, **{self.SYM: "y", "CONFIG_AMUSANT_IR_STORE": "n"}), name)
            self.assertTrue(any("needs CONFIG_AMUSANT_IR_STORE=y" in p for p in p_st), f"{name}: {p_st}")
    def test_cmake_gates_source_and_owns_no_gpio(self):
        cmake = self.src("CMakeLists.txt")
        self.assertEqual(cmake.count("amusant_ir_learn_long.c"), 1)
        self.assertIn("if(CONFIG_AMUSANT_IR_LEARN_LONG)", cmake)
        for name in ("amusant_ir_learn_long.c", "include/amusant_ir_learn_long.h"):
            text = self.src(name)
            for bad in ("GPIO9", "GPIO10", "G9_GPIO", "G10_GPIO", "gpio_set_", "rmt_new_", "MUSE_"):
                self.assertNotIn(bad, text, f"{name}: {bad}")
    def test_link_rules_and_disjoint_symbol_bucket(self):
        self.assertGreaterEqual(v2.REPORT_SCHEMA, 12)
        nm = ("1 T amusant_learnlong_decode\n2 T amusant_learnlong_validate_bytes\n"
              "3 T amusant_learnlong_format_hex\n4 T amusant_ir_ext_rx_open\n5 T amusant_long_tx_run_bytes\n")
        c = v2.symbol_counts(nm)
        self.assertEqual(c["amusant_ir_learn_long"], 3)
        self.assertEqual(c["amusant_ir_ext_rx"], 1)
        self.assertEqual(c["amusant_presets"], 1)
        self.assertEqual(c["amusant"], 5)
        for name, symbols in v2.V2_VARIANT_SYMBOLS.items():
            counts = {k: 0 for k in v2.SYMBOL_PATTERNS}
            if v2.DIAG_SYMBOL in symbols:
                counts["amusant"] = 80
            if v2.IR_SYMBOL in symbols:
                counts.update(amusant_ir=30, rmt=12)
            if "CONFIG_AMUSANT_TOOLS" in symbols:
                counts.update(amusant_store=12, amusant_tools=9)
            if "CONFIG_AMUSANT_IR_PRESETS" in symbols:
                counts["amusant_presets"] = 2
            if "CONFIG_AMUSANT_IR_RAW_DUMP" in symbols:
                counts["amusant_ir_dump"] = 4
            if "CONFIG_AMUSANT_IR_EXT_RX" in symbols:
                counts["amusant_ir_ext_rx"] = 5
            if "CONFIG_AMUSANT_IR_RAW_DUMP" in symbols and "CONFIG_AMUSANT_IR_EXT_RX" in symbols:
                counts["amusant_ir_ext_dump"] = 1
            if "CONFIG_AMUSANT_IR_EXT_TX" in symbols:
                counts["amusant_ir_ext_tx"] = 4
            if "CONFIG_AMUSANT_IR_EXT_TX" in symbols and "CONFIG_AMUSANT_IR_EXT_RX" in symbols:
                counts["amusant_ir_sendcap"] = 2
            if "CONFIG_AMUSANT_IR_MUSE" in symbols:
                counts["amusant_muse"] = 14
            if v2.COMPANION_SYMBOL in symbols:
                counts.update({k: 3 for k in v2.COMPANION_KEYS})
            diag, ir = v2.DIAG_SYMBOL in symbols, v2.IR_SYMBOL in symbols
            muse = name in v2.MUSE_VARIANTS
            tts = name in v2.COMPANION_VARIANTS
            if self.SYM in symbols:
                self.assertEqual(v2.link_problems(name, dict(counts, amusant_ir_learn_long=3), diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(counts, amusant_ir_learn_long=0), diag, ir, muse, tts), name)
            else:
                self.assertEqual(v2.link_problems(name, dict(counts, amusant_ir_learn_long=0), diag, ir, muse, tts), [], name)
                self.assertTrue(v2.link_problems(name, dict(counts, amusant_ir_learn_long=1), diag, ir, muse, tts), name)
    def test_console_long_readback_is_wired_only_and_not_in_muse(self):
        console = self.src("amusant_ir_console.c")
        body = c_function_body(console, "bool amusant_ir_bench_console(")
        self.assertIn("print_long(", body)
        self.assertLess(body.index("amusant_diag_wired_source("), body.index("print_long("))
        for name in ("amusant_muse.c", "amusant_muse_esp.c", "amusant_muse_json.c"):
            text = self.src(name)
            self.assertNotIn("LEARN_LONG", text, name)
            self.assertNotIn("learnlong", text, name)
class PinOwnershipDocTests(unittest.TestCase):
    """docs/v2/ir-ext-rx.md carries the wiring table and the warnings of the spec."""
    doc = (ROOT / "docs" / "v2" / "ir-ext-rx.md")
    def test_wiring_and_warnings(self):
        if not self.doc.exists():
            self.skipTest("docs/v2/ir-ext-rx.md not written")
        text = self.doc.read_text(encoding="utf-8")
        for needle in ("Hat2 pin 13", "3V3_L2", "G10", "3.3 V", "Grove 5 V", "30 cm", "bundled 4-pin", "BetaRail-extrx1",
                       ">amusant.ir learn ext", "NOT RUN"):
            self.assertIn(needle, text, needle)
if __name__ == "__main__":
    unittest.main()
