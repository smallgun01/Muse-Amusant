"""Contract checks for the StickS3 hedgehog renderer patch."""

import base64
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[1]
PATCH = ROOT / "patches" / "sticks3-hedgehog-animation.patch"
EXPECTED_FRAMES = {
    "IDLE": 3,
    "HAPPY": 4,
    "PAW": 6,
    "LISTENING": 4,
    "THINKING": 1,
    "SPEAKING": 4,
    "ERROR": 1,
}


def added_header(patch_text: str) -> str:
    marker = "+++ b/esp32/avatar/muse_hedgehog_sprite.h\n"
    start = patch_text.index(marker) + len(marker)
    end = patch_text.find("\ndiff --git ", start)
    section = patch_text[start:] if end < 0 else patch_text[start:end]
    return "\n".join(
        line[1:]
        for line in section.splitlines()
        if line.startswith("+") and not line.startswith("+++")
    )


class StickS3HedgehogPatchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.patch = PATCH.read_text(encoding="utf-8")
        cls.header = added_header(cls.patch)

    def test_patch_only_changes_the_avatar_renderer_and_new_sprite_asset(self):
        paths = re.findall(r"^diff --git a/(.+?) b/\1$", self.patch, re.MULTILINE)
        self.assertEqual(
            paths,
            ["esp32/avatar/muse_hedgehog_sprite.h", "esp32/avatar/muse_pixel.c"],
        )

    def test_renderer_is_gated_to_sticks3_and_maps_the_animation_modes(self):
        for marker in (
            "#if CONFIG_MUSE_BOARD_M5STACK_STICKS3",
            "muse_pixel_render_hedgehog(p);",
            "HEDGEHOG_PAW_B64[frame]",
            "HEDGEHOG_LISTENING_B64[frame]",
            "HEDGEHOG_THINKING_B64[0]",
            "HEDGEHOG_SPEAKING_B64[frame]",
            "HEDGEHOG_ERROR_B64[0]",
        ):
            self.assertIn(marker, self.patch)

    def test_each_frame_decodes_to_a_64_by_64_palette_index_buffer(self):
        self.assertIn("#define HEDGEHOG_PIXELS 4096", self.header)
        palette = re.search(
            r"HEDGEHOG_PALETTE_565\[256\]\s*=\s*\{(.*?)\};",
            self.header,
            re.DOTALL,
        )
        self.assertIsNotNone(palette)
        self.assertEqual(len(re.findall(r"0x[0-9A-F]{4}", palette.group(1))), 256)

        for group, expected in EXPECTED_FRAMES.items():
            match = re.search(
                rf"HEDGEHOG_{group}_B64\[(\d+)\]\[HEDGEHOG_B64_LEN\]\s*=\s*\{{(.*?)\}};",
                self.header,
                re.DOTALL,
            )
            self.assertIsNotNone(match, group)
            self.assertEqual(int(match.group(1)), expected)
            chunks = re.findall(r'"([A-Za-z0-9+/=]+)"', match.group(2))
            encoded = "".join(chunks)
            self.assertEqual(len(encoded), expected * 5464)
            for offset in range(0, len(encoded), 5464):
                frame = base64.b64decode(encoded[offset : offset + 5464], validate=True)
                self.assertEqual(len(frame), 4096)

    def test_patch_contains_no_device_flash_or_owner_credentials(self):
        for forbidden in (
            "esp_flash_erase",
            "esp_ota_write",
            "GADGET_SDK_TOKEN=",
            "WIFI_SSID=",
        ):
            self.assertNotIn(forbidden, self.patch)

    def test_happy_and_working_select_distinct_frames(self):
        def decode(group):
            match = re.search(rf"HEDGEHOG_{group}_B64\[(\d+)\]\[HEDGEHOG_B64_LEN\]\s*=\s*\{{(.*?)\}};", self.header, re.DOTALL)
            self.assertIsNotNone(match, group)
            encoded = "".join(re.findall(r'"([A-Za-z0-9+/=]+)"', match.group(2)))
            return [base64.b64decode(encoded[i:i+5464], validate=True) for i in range(0, len(encoded), 5464)]

        self.assertNotEqual(decode("HAPPY")[0], decode("IDLE")[0])
        self.assertNotEqual(decode("PAW")[0], decode("THINKING")[0])
        selector = self.patch.split("static const char *hedgehog_frame_for_pose", 1)[1].split("static uint16_t hedgehog_dim565", 1)[0]
        idle = selector.split("case MUSE_MODE_IDLE:", 1)[1].split("case MUSE_MODE_LISTENING:", 1)[0]
        thinking = selector.split("case MUSE_MODE_THINKING:", 1)[1].split("case MUSE_MODE_SPEAKING:", 1)[0]
        self.assertIn("p->happy > 0.0f", idle)
        self.assertIn("HEDGEHOG_HAPPY_B64[frame]", idle)
        self.assertNotIn("HEDGEHOG_PAW_B64", idle)
        self.assertIn("p->working > 0.5f", thinking)
        self.assertIn("HEDGEHOG_PAW_B64[frame]", thinking)
        self.assertIn("HEDGEHOG_THINKING_B64[0]", thinking)


if __name__ == "__main__":
    unittest.main()

