"""Task 10 tests: the ported v1 companion patches (0007-0011) and the Beta variant.

Python stdlib unittest, same conventions as test_v2_tooling.py. Checks against the pinned SDK or
real build output run only when .cache/v2 has them (a skip is NOT RUN, not PASS).
Run: python -m unittest discover -s tests/v2 -p "test_*.py" -v
"""
from __future__ import annotations

import base64
import hashlib
import json
import re
import shutil
import subprocess
import sys
import unittest
from pathlib import Path

import test_v2_tooling as base   # helpers only; no TestCase class is imported by name

v2 = base.v2
ROOT = base.ROOT
MANIFEST = base.MANIFEST
SDK_PROJECT = base.SDK_PROJECT
COMPANION = [e for e in MANIFEST["seam_patches"] if e.get("group") == "companion"]

EXPECTED = {
    "0007": ("LAZY_BLE", {"esp32/main/app.c"}),
    "0008": ("CJK_TC", {"esp32/components/muse/CMakeLists.txt", "esp32/components/muse/muse_lang.c",
                         "esp32/components/muse/muse_subs.c", "esp32/components/muse/muse_ui.c"}),
    "0009": ("ELEVENLABS", {"esp32/components/muse/CMakeLists.txt", "esp32/components/muse/muse_chat_session.cpp",
                             "esp32/components/muse/muse_eleven.cpp", "esp32/components/muse/muse_eleven.h",
                             "esp32/components/muse/muse_input.c"}),
    "0010": ("HEDGEHOG", {"esp32/avatar/muse_hedgehog_sprite.h", "esp32/avatar/muse_pixel.c"}),
    "0011": ("LIFECYCLE", {"esp32/components/muse/muse_chat.h", "esp32/components/muse/muse_chat_session.cpp",
                            "esp32/components/muse/muse_menu.c", "esp32/components/muse/muse_voice.c"}),
}
V1_PATCHES = ["lazy-ble", "noto-tc", "elevenlabs", "hedgehog-animation", "integration-lifecycle"]


def entry(number: str) -> dict:
    return next(e for e in COMPANION if f"/{number}-" in e["file"])


def text(number: str) -> str:
    return base.patch_text(entry(number))


def ungated_added(patch: str, path: str, gate: str) -> list[str]:
    """Added lines of one file that are not inside an `#if ... CONFIG_AMUSANT_COMPANION_<gate>` branch.
    The off-branch of the gate (`#else`, or an `#if !GATE` block) holds upstream's own code and is fine."""
    token = f"CONFIG_AMUSANT_COMPANION_{gate}"
    stack: list[list] = []   # [kind, in_else] with kind in on / off / other
    bad = []
    for raw in v2.added_lines(patch, path):
        s = raw.strip()
        if s.startswith(("#if", "#ifdef", "#ifndef")):
            kind = "off" if f"!{token}" in s else "on" if token in s else "other"
            stack.append([kind, False])
            if token in s:
                continue
        elif s.startswith("#elif"):
            if stack:
                stack[-1] = ["off" if f"!{token}" in s else "on" if token in s else "other", False]
            continue
        elif s.startswith("#else"):
            if stack:
                stack[-1][1] = True
            continue
        elif s.startswith("#endif"):
            if stack:
                stack.pop()
            continue
        if token in s:
            continue   # the gate test itself
        ok = any((k == "on" and not e) or k == "off" or (k == "on" and e) for k, e in stack)
        if not ok and s:
            bad.append(raw)
    return bad


class CompanionManifestTests(unittest.TestCase):
    def test_five_ordered_companion_patches_after_the_seams(self):
        self.assertEqual([Path(e["file"]).name[:4] for e in COMPANION], ["0007", "0008", "0009", "0010", "0011"])
        series = [Path(e["file"]).name[:4] for e in MANIFEST["seam_patches"]]
        self.assertEqual(series, sorted(series))
        self.assertEqual(len(base.SEAM_PATCHES), 6)
        for e in COMPANION:
            self.assertTrue((ROOT / e["file"]).is_file())
            self.assertEqual(hashlib.sha256(v2.to_lf((ROOT / e["file"]).read_bytes())).hexdigest(), e["sha256_lf"])

    def test_only_beta_applies_the_companion_group(self):
        for name, spec in MANIFEST["variants"].items():
            self.assertEqual(bool(spec.get("companion_patches")), name in ("Beta", "BetaRail"), name)
            self.assertEqual(bool(spec.get("cjk_tc_font")), name in ("Beta", "BetaRail"), name)
        beta = MANIFEST["variants"]["Beta"]
        irmuse = MANIFEST["variants"]["IrMuse"]
        self.assertEqual(beta["extra_defaults"][:-1], irmuse["extra_defaults"])
        self.assertEqual(beta["extra_defaults"][-1], "config/sdkconfig.muse-amusant-v2-companion")
        rail = MANIFEST["variants"]["BetaRail"]
        self.assertEqual(rail["extra_defaults"][:-1], beta["extra_defaults"])
        self.assertEqual(rail["extra_defaults"][-1], "config/sdkconfig.muse-amusant-v2-rail")
        rcfg = v2.parse_sdkconfig((ROOT / "config" / "sdkconfig.muse-amusant-v2-rail").read_text(encoding="utf-8"))
        # the rail switch plus what only a rail image can use: transmit presets (docs/v2/ir-tx-presets.md), the raw dump,
        # the external receiver (docs/v2/ir-ext-rx.md), the external emitters (docs/v2/ir-ext-tx.md) and learned long frames (task 24)
        self.assertEqual(dict(rcfg), {"CONFIG_AMUSANT_IR_RAIL_ALLOWED": "y", "CONFIG_AMUSANT_IR_PRESETS": "y",
                                      "CONFIG_AMUSANT_IR_RAW_DUMP": "y", "CONFIG_AMUSANT_IR_EXT_RX": "y",
                                      "CONFIG_AMUSANT_IR_EXT_TX": "y", "CONFIG_AMUSANT_IR_LEARN_LONG": "y"})
        # BetaRail differs from Beta only by the symbols this overlay turns on
        self.assertEqual(set(v2.V2_VARIANT_SYMBOLS["BetaRail"]) - set(v2.V2_VARIANT_SYMBOLS["Beta"]), set(rcfg))

    def test_companion_overlay_turns_on_the_parity_set_and_not_the_ir_rail(self):
        cfg = v2.parse_sdkconfig((ROOT / "config" / "sdkconfig.muse-amusant-v2-companion").read_text(encoding="utf-8"))
        on = sorted(k for k, v in cfg.items() if v == "y" and k.startswith("CONFIG_AMUSANT"))
        self.assertEqual(on, sorted(k for k in v2.V2_VARIANT_SYMBOLS["Beta"] if "COMPANION" in k))
        self.assertNotIn("CONFIG_AMUSANT_IR_RAIL_ALLOWED", cfg)
        self.assertNotIn("CONFIG_MUSE_REALTIME_VOICE", cfg)   # voice admission (#310) is not assumed fixed
        self.assertEqual(cfg["CONFIG_MUSE_CJK_FONT"], "y")
        self.assertEqual(cfg["CONFIG_MUSE_CJK_FONT_NOTO"], "n")

    def test_v1_files_are_unchanged(self):
        if not shutil.which("git"):
            self.skipTest("git not found")
        paths = [f"patches/sticks3-{n}.patch" for n in V1_PATCHES] + ["scripts/Build-StickS3.ps1",
                 "config/sdkconfig.muse-amusant-poc", "config/sdkconfig.muse-amusant-noto-tc",
                 "licenses/NotoSansCJKtc-OFL.txt", "scripts/fonts/prepare_noto_tc.py", "scripts/fonts/convert_noto_tc.py"]
        r = subprocess.run(["git", "diff", "--quiet", "HEAD", "--", *paths], cwd=ROOT, capture_output=True)
        self.assertEqual(r.returncode, 0, "a v1 file differs from HEAD")

    def test_kconfig_gates_default_off_and_depend_on_the_master(self):
        kconfig = (ROOT / "components" / "amusant" / "Kconfig").read_text(encoding="utf-8")
        blocks = {m.group(1): m.group(2) for m in re.finditer(r"config (AMUSANT_COMPANION\w*)\n(.*?)(?=\n    config |\nendmenu)", kconfig, re.S)}
        self.assertEqual(set(blocks), {"AMUSANT_COMPANION"} | {f"AMUSANT_COMPANION_{g}" for g, _ in EXPECTED.values()})
        for name, body in blocks.items():
            self.assertIn("default n", body, name)
            self.assertRegex(body, r"depends on (MUSE_BOARD_M5STACK_STICKS3|AMUSANT_COMPANION)", name)

    def test_build_scripts_read_the_companion_fields_from_the_manifest(self):
        build = (ROOT / "scripts" / "v2" / "Build-AmusantV2.ps1").read_text(encoding="utf-8")
        wrapper = (ROOT / "scripts" / "v2" / "Invoke-AmusantBuildAwake.ps1").read_text(encoding="utf-8")
        self.assertNotIn("ValidateSet", build)   # the variant set comes from sources.json (VariantContractTests)
        self.assertNotIn("ValidateSet", wrapper)
        self.assertIn("companion_patches", build)
        self.assertIn("cjk_tc_font", build)


class CompanionPatchTests(unittest.TestCase):
    def test_each_patch_touches_only_its_files(self):
        for number, (gate, files) in EXPECTED.items():
            self.assertEqual(set(v2.patch_files(text(number))), files, number)

    def test_added_code_is_behind_its_own_gate(self):
        allowed_ungated = {
            # 0011: helper definitions whose bodies are gated inside, and the three guard sites
            "0011": ("Whether the reply position", "paced silence", "muse_hatch_turn_audio_active(size_t played);",
                     "reply_error(", "reply_error_active", "static bool reply_error_active(void)", "static void reply_error(const char *caption)",
                     "return false;", "go_idle(caption);", "{", "}"),
        }
        for number, (gate, files) in EXPECTED.items():
            patch = text(number)
            for path in files:
                if not path.endswith((".c", ".cpp", ".h")) or path.endswith(("muse_eleven.cpp", "muse_eleven.h", "muse_hedgehog_sprite.h")):
                    continue   # new files are compiled only through their gated CMake line
                bad = ungated_added(patch, path, gate)
                bad = [b for b in bad if not any(a in b for a in allowed_ungated.get(number, ()))]
                if number == "0007":   # the gate is a term of a multi-line #if condition, plus its comment
                    bad = [b for b in bad if not (b.strip().startswith("//") or "CONFIG_MUSE_BOARD_" in b)]
                self.assertEqual(bad, [], f"{number} {path}")

    def test_new_sources_are_compiled_only_behind_their_gate(self):
        self.assertRegex(text("0009"), r"if\(CONFIG_AMUSANT_COMPANION_ELEVENLABS\)\n\+\s+list\(APPEND srcs \"muse_eleven\.cpp\"\)")
        self.assertRegex(text("0008"), r"if\(CONFIG_AMUSANT_COMPANION_CJK_TC\)")
        self.assertIn("../amusant/fonts/muse_font_cjk_tc_16.c", text("0008"))
        # the sprite header is only included behind the hedgehog gate
        px = v2.added_lines(text("0010"), "esp32/avatar/muse_pixel.c")
        i = px.index('#include "muse_hedgehog_sprite.h"')
        self.assertEqual(px[i - 1].strip(), "#if CONFIG_AMUSANT_COMPANION_HEDGEHOG")

    def test_lazy_ble_only_widens_the_eager_start_condition(self):
        patch = text("0007")
        removed = [l for l in patch.splitlines() if l.startswith("-") and not l.startswith("---")]
        self.assertEqual(len(removed), 1, removed)   # the last line of the #if condition, re-added with the new term
        added = "\n".join(v2.added_lines(patch, "esp32/main/app.c"))
        self.assertIn("!CONFIG_AMUSANT_COMPANION_LAZY_BLE", added)
        self.assertNotIn("start_ble_setup_server_if_needed(", added)   # no new call path: unpaired setup still starts BLE
    def test_noto_tc_font_chain_matches_in_every_consumer(self):
        patch = text("0008")
        for fn in ("muse_ui.c", "muse_subs.c", "muse_lang.c"):
            body = "\n".join(v2.added_lines(patch, f"esp32/components/muse/{fn}"))
            self.assertIn("CONFIG_AMUSANT_COMPANION_CJK_TC", body, fn)
            self.assertIn("LV_FONT_DECLARE(muse_font_cjk_tc_16)", body, fn)
        licence = (ROOT / "licenses" / "NotoSansCJKtc-OFL.txt").read_text(encoding="utf-8")
        self.assertIn("SIL OPEN FONT LICENSE", licence.upper())
        src = MANIFEST["cjk_tc_font"]
        self.assertIn("dce08bd4fd91aa8aa76ed8fea4b694c2dfb8550f67871e326843212ddbeb88b4", src["source"])
        self.assertTrue((ROOT / src["script"]).is_file())
        self.assertTrue((ROOT / src["license"]).is_file())
        gi = (ROOT / ".gitignore").read_text(encoding="utf-8")
        self.assertRegex(gi, r"(?m)^/?\.cache/?$", "the generated font lives in the ignored .cache")

    def test_elevenlabs_is_wired_serial_only_and_keeps_secrets_out(self):
        patch = text("0009")
        inp = "\n".join(v2.added_lines(patch, "esp32/components/muse/muse_input.c"))
        self.assertIn('strncmp(line, "tts.", 4)', inp)
        self.assertIn("muse_eleven_clear()", inp)
        self.assertIn("muse_eleven_configure(key, voice)", inp)
        # the hook sits in the '>' serial branch, after update.arm and before the BLE-allow-listed fallback
        self.assertIn("muse_local_press_console(line)", patch)
        self.assertNotIn("muse_ble_command", inp)
        eleven = "\n".join(v2.added_lines(patch, "esp32/components/muse/muse_eleven.cpp"))
        self.assertIn("mbedtls_platform_zeroize(j->key", eleven)
        self.assertIn("https://api.elevenlabs.io/", eleven)
        self.assertNotRegex(eleven, r"xi-api-key\"\s*,\s*\"[A-Za-z0-9_]{8,}")
        self.assertNotRegex(patch, r"sk_[0-9a-f]{20,}")
        self.assertIn("configured_key[KEY_MAX + 1] = {}", eleven)   # RAM only: no NVS and no sdkconfig key
        self.assertNotIn("nvs_", eleven)
        self.assertNotIn("CONFIG_", eleven)

    def test_no_residual_muse_hatch_guards_in_v2(self):
        # Upstream SDK b09e6df2 renamed CONFIG_MUSE_HATCH to CONFIG_MUSE_VOICE_SESSION.
        # sdkconfig.rename does not map preprocessor guards, Kconfig depends on, or CMakeLists.txt.
        for path in sorted((v2.ROOT / "patches" / "v2").glob("*.patch")):
            self.assertNotIn("CONFIG_MUSE_HATCH", path.read_text(encoding="utf-8"), str(path))
        for path in sorted((v2.ROOT / "components" / "amusant").rglob("*")):
            if path.is_file() and path.suffix in (".c", ".cpp", ".h", ".txt", "") and path.name != "__pycache__":
                if path.name in ("Kconfig", "CMakeLists.txt") or path.suffix in (".c", ".cpp", ".h"):
                    self.assertNotIn("CONFIG_MUSE_HATCH", path.read_text(encoding="utf-8"), str(path))
        for path in sorted((v2.ROOT / "config").glob("sdkconfig.muse-amusant-v2*")):
            self.assertNotIn("CONFIG_MUSE_HATCH", path.read_text(encoding="utf-8"), str(path))
        patch0009 = text("0009")
        self.assertEqual(patch0009.count("CONFIG_AMUSANT_COMPANION_ELEVENLABS && CONFIG_MUSE_VOICE_SESSION"), 7)

    def test_lifecycle_distinguishes_audible_speech_from_paced_silence(self):
        patch = text("0011")
        voice = "\n".join(v2.added_lines(patch, "esp32/components/muse/muse_voice.c"))
        self.assertIn("muse_settings_speaker_on() && muse_hatch_turn_audio_active(played)", voice)
        self.assertIn("audible ? MUSE_MODE_SPEAKING : MUSE_MODE_THINKING", voice)
        self.assertEqual(voice.count("&& !reply_error_active()"), 3)       # held note, late reply, note reply
        self.assertEqual(voice.count("reply_error("), 3)                    # definition + error + capped reply
        self.assertIn("error_age < 1.5f", voice)
        self.assertIn("error_age >= 1.5f", voice)
        chat = "\n".join(v2.added_lines(patch, "esp32/components/muse/muse_chat_session.cpp"))
        self.assertIn("s_msg_audio[s_turn.tts_msg].store(true)", chat)
        self.assertIn("reply_message_at(played)", chat)
        # R1-2: every added muse_menu.c block must require all three gate terms.
        guard = "#if CONFIG_AMUSANT_COMPANION_LIFECYCLE && CONFIG_MUSE_VOICE_SESSION && !CONFIG_MUSE_GADGET_BLE_STANDALONE"
        menu_added = v2.added_lines(patch, "esp32/components/muse/muse_menu.c")
        self.assertEqual(sum(1 for ln in menu_added if ln.strip() == guard), 6)
        depth = 0
        for ln in menu_added:
            s = ln.strip()
            if s.startswith("#if"):
                if depth == 0:
                    self.assertEqual(s, guard, f"unexpected unguarded muse_menu.c block: {s}")
                depth += 1
            elif s.startswith("#endif"):
                depth -= 1
            elif s:
                self.assertGreater(depth, 0, f"added muse_menu.c line outside full guard: {s}")
        self.assertEqual(depth, 0)

    def test_hedgehog_sprite_and_state_mapping(self):
        patch = text("0010")
        header = "\n".join(v2.added_lines(patch, "esp32/avatar/muse_hedgehog_sprite.h"))
        frames = {"IDLE": 3, "HAPPY": 4, "PAW": 6, "LISTENING": 4, "THINKING": 1, "SPEAKING": 4, "ERROR": 1}
        self.assertIn("#define HEDGEHOG_PIXELS 4096", header)
        pal = re.search(r"HEDGEHOG_PALETTE_565\[256\]\s*=\s*\{(.*?)\};", header, re.S)
        self.assertEqual(len(re.findall(r"0x[0-9A-F]{4}", pal.group(1))), 256)
        decoded = {}
        for group, count in frames.items():
            m = re.search(rf"HEDGEHOG_{group}_B64\[(\d+)\]\[HEDGEHOG_B64_LEN\]\s*=\s*\{{(.*?)\}};", header, re.S)
            self.assertIsNotNone(m, group)
            self.assertEqual(int(m.group(1)), count)
            enc = "".join(re.findall(r'"([A-Za-z0-9+/=]+)"', m.group(2)))
            self.assertEqual(len(enc), count * 5464, group)
            decoded[group] = [base64.b64decode(enc[i:i + 5464], validate=True) for i in range(0, len(enc), 5464)]
            self.assertTrue(all(len(f) == 4096 for f in decoded[group]), group)
        self.assertNotEqual(decoded["HAPPY"][0], decoded["IDLE"][0])
        self.assertNotEqual(decoded["PAW"][0], decoded["THINKING"][0])
        pix = "\n".join(v2.added_lines(patch, "esp32/avatar/muse_pixel.c"))
        sel = pix.split("static const char *hedgehog_frame_for_pose", 1)[1].split("static uint16_t hedgehog_dim565", 1)[0]
        for marker in ("HEDGEHOG_HAPPY_B64[frame]", "HEDGEHOG_LISTENING_B64[frame]", "HEDGEHOG_PAW_B64[frame]",
                       "HEDGEHOG_THINKING_B64[0]", "HEDGEHOG_SPEAKING_B64[frame]", "HEDGEHOG_ERROR_B64[0]"):
            self.assertIn(marker, sel)
        thinking = sel.split("case MUSE_MODE_THINKING:", 1)[1].split("case MUSE_MODE_SPEAKING:", 1)[0]
        self.assertIn("p->working > 0.5f", thinking)
        self.assertIn("muse_pixel_render_hedgehog(p);\n    return;", pix)
        self.assertNotRegex(patch, r"esp_flash_erase|esp_ota_write|GADGET_SDK_TOKEN=|WIFI_SSID=")


class CompanionToolingTests(unittest.TestCase):
    def cfg(self, **extra):
        cfg = {k: v for k, v in v2.COMMON_REQUIRED.items()}
        cfg["CONFIG_AMUSANT"] = "y"
        cfg["CONFIG_HOMEHUB_OTA_ENABLED"] = "n"
        for k in v2.V2_VARIANT_SYMBOLS["Beta"]:
            cfg[k] = "y"
        cfg.update({"CONFIG_MUSE_CJK_FONT": "y", "CONFIG_LV_USE_FONT_PLACEHOLDER": "y", "CONFIG_MUSE_VOICE_SESSION": "y",
                    "CONFIG_AMUSANT_IR_RAIL_ALLOWED": "n", "CONFIG_MUSE_APP_VIEW": "n"})
        cfg.update(extra)
        return cfg

    def test_beta_config_passes_and_each_requirement_is_enforced(self):
        self.assertEqual(v2.check_config(self.cfg(), "Beta"), [])
        rail_only = sorted(set(v2.V2_VARIANT_SYMBOLS["BetaRail"]) - set(v2.V2_VARIANT_SYMBOLS["Beta"]))
        railcfg = self.cfg(**{k: "y" for k in rail_only})
        self.assertEqual(v2.check_config(railcfg, "BetaRail"), [])   # the rail switch and what needs it (presets, raw dump)
        self.assertTrue(v2.check_config(self.cfg(CONFIG_AMUSANT_IR_RAIL_ALLOWED="y"), "BetaRail"))   # all are needed
        self.assertTrue(v2.check_config(self.cfg(CONFIG_AMUSANT_IR_PRESETS="y"), "Beta"))   # Beta has no presets
        self.assertTrue(v2.check_config(railcfg, "Beta"))            # Beta still refuses the rail
        self.assertTrue(v2.check_config(self.cfg(), "BetaRail"))     # BetaRail needs it
        for key, bad in (("CONFIG_AMUSANT_IR_RAIL_ALLOWED", "y"), ("CONFIG_AMUSANT_COMPANION_HEDGEHOG", "n"),
                         ("CONFIG_AMUSANT_COMPANION_LAZY_BLE", "n"), ("CONFIG_MUSE_CJK_FONT", "n"),
                         ("CONFIG_MUSE_CJK_FONT_NOTO", "y"), ("CONFIG_MUSE_APP_VIEW", "y"),
                         ("CONFIG_RMT_TX_ISR_HANDLER_IN_IRAM", "y")):
            self.assertTrue(v2.check_config(self.cfg(**{key: bad}), "Beta"), key)

    def test_companion_gates_are_rejected_in_every_other_variant(self):
        for variant in ("FeatureOff", "Diag", "IrOn", "IrTools", "IrMuse"):
            on = {k: "y" for k in v2.V2_VARIANT_SYMBOLS[variant]}
            cfg = {**{k: "y" for k in v2.COMMON_REQUIRED if v2.COMMON_REQUIRED[k] == "y"}, **{k: v for k, v in v2.COMMON_REQUIRED.items() if v != "y"},
                   "CONFIG_AMUSANT": "y", **on, "CONFIG_AMUSANT_COMPANION_HEDGEHOG": "y"}
            self.assertTrue(any("Amusant symbols on" in p for p in v2.check_config(cfg, variant)), variant)

    def counts(self, **kw):
        c = {"amusant": 9, "wamr": 0, "hid": 0, "amusant_ir": 5, "rmt": 4, "amusant_store": 3, "amusant_tools": 3,
             "amusant_muse": 3, "companion_eleven": 6, "companion_hedgehog": 4, "companion_tc_font": 1,
             "companion_lifecycle": 1}
        c.update(kw)
        return c

    def test_beta_link_rules(self):
        self.assertEqual(v2.link_problems("Beta", self.counts(), True, True, True, True), [])
        for key in v2.COMPANION_KEYS:
            self.assertTrue(v2.link_problems("Beta", self.counts(**{key: 0}), True, True, True, True), key)
        self.assertTrue(v2.link_problems("Beta", self.counts(), True, True, True, False))   # tts words missing

    def test_off_builds_must_link_no_companion_code(self):
        off = self.counts(companion_eleven=0, companion_hedgehog=0, companion_tc_font=0, companion_lifecycle=0)
        self.assertEqual(v2.link_problems("IrMuse", off, True, True, True, False), [])
        for key in v2.COMPANION_KEYS:
            self.assertTrue(v2.link_problems("IrMuse", dict(off, **{key: 2}), True, True, True, False), key)
        self.assertTrue(v2.link_problems("IrMuse", off, True, True, True, True))             # tts words in an off image
        self.assertTrue(v2.link_problems("Diag", self.counts(amusant_ir=0, rmt=0, amusant_store=0, amusant_tools=0, amusant_muse=0), True, False, False, False))

    def test_symbol_patterns_match_the_companion_code(self):
        nm = "\n".join(["00000000 r HEDGEHOG_PALETTE_565", "00000000 t hedgehog_decode_frame", "00000000 T muse_eleven_begin",
                        "00000000 D muse_font_cjk_tc_16", "00000000 T muse_hatch_turn_audio_active", "00000000 T app_main"])
        c = v2.symbol_counts(nm)
        self.assertEqual((c["companion_hedgehog"], c["companion_eleven"], c["companion_tc_font"], c["companion_lifecycle"]), (2, 1, 1, 1))

class NotoTcCaptionRegression(unittest.TestCase):
    """The v1 host regression (glyph lookup and caption pagination), unchanged, against the candidate's pager."""

    def test_glyphs_and_pagination(self):
        cc = shutil.which("gcc") or shutil.which("clang") or shutil.which("cc")
        if not cc:
            self.skipTest("no host C compiler on PATH (NOT RUN)")
        r = subprocess.run([sys.executable, str(ROOT / "tests" / "v2" / "run_noto_tc_caption.py"), "--cc", cc],
                           capture_output=True, text=True)
        if r.returncode == 77:
            self.skipTest("pinned SDK cache or generated Noto TC font missing (NOT RUN)")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


def beta_report():
    path = ROOT / ".cache" / "v2" / "evidence" / "Beta" / "summary.json"
    return json.loads(path.read_text(encoding="utf-8")) if path.exists() else None


class BetaBuildEvidenceTests(unittest.TestCase):
    @unittest.skipUnless(beta_report(), "Beta build NOT RUN")
    def test_beta_image(self):
        rep = beta_report()
        self.assertEqual(rep["config_problems"], [])
        self.assertEqual(rep["signature_problems"], [])
        self.assertEqual(rep["link_problems"], [])
        self.assertTrue(rep["fits"])
        self.assertTrue(rep["meets_512kib_target"])
        self.assertTrue(rep["signature_block"]["present"])
        cfg = rep["config"]
        self.assertEqual(cfg["CONFIG_AMUSANT_IR_RAIL_ALLOWED"], "n")   # IR rail off by default
        self.assertNotEqual(cfg.get("CONFIG_MUSE_REALTIME_VOICE"), "y")
        for k in ("HEDGEHOG", "CJK_TC", "ELEVENLABS", "LIFECYCLE", "LAZY_BLE"):
            self.assertEqual(cfg[f"CONFIG_AMUSANT_COMPANION_{k}"], "y", k)
        for key in v2.COMPANION_KEYS:
            self.assertGreater(rep["symbol_counts"][key], 0, key)
        self.assertTrue(rep["bin_contains_tts_words"])


if __name__ == "__main__":
    unittest.main()
