"""Host-independent checks for the reviewed firmware patch."""
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PATCH = ROOT / "patches" / "sticks3-elevenlabs.patch"
DIAGNOSTIC = ROOT / "scripts" / "Check-ElevenLabs.py"


class ElevenLabsPatchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.patch = PATCH.read_text(encoding="utf-8")

    def test_applies_to_pinned_sdk(self):
        upstream = os.environ.get("MUSE_SDK")
        if not upstream:
            self.skipTest("set MUSE_SDK to a clean pinned checkout")
        subprocess.run(["git", "-C", upstream, "apply", "--check", str(PATCH)], check=True)

    def test_secret_is_runtime_only_and_redirects_disabled(self):
        p = self.patch
        self.assertIn('cfg.disable_auto_redirect = true', p)
        self.assertIn('cfg.crt_bundle_attach = esp_crt_bundle_attach', p)
        self.assertIn('mbedtls_platform_zeroize(j->key', p)
        self.assertIn('mbedtls_platform_zeroize(line, SERIAL_LINE)', p)
        self.assertNotIn("CONFIG_ELEVENLABS_API_KEY", p)
        self.assertNotIn("CONFIG_MUSE_LOCAL_TTS_KEY", p)
        self.assertIn('muse_eleven_configured', p)
        self.assertIn('@tts fetch=%s http=%d bytes=%u', p)
        self.assertIn('@tts playback=invalid_mp3', p)
        self.assertNotIn('printf("@tts fetch=%s http=%d bytes=%u\\n", j->text', p)

    def test_size_and_failure_are_bounded(self):
        p = self.patch
        self.assertIn('AUDIO_MAX = 96 * 1024', p)
        self.assertIn('len > TEXT_MAXIMUM', p)
        self.assertIn('cfg.timeout_ms = 10000;', p)
        self.assertIn('strlen(reply) == m.len', p)
        self.assertIn('s_turn.silent = true', p)
        self.assertIn('muse_eleven_cancel()', p)

    def test_provider_error_output_is_whitelisted(self):
        spec = importlib.util.spec_from_file_location("eleven_diag", DIAGNOSTIC)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        error = b'{"detail":{"status":"invalid_output_format","message":"synthetic reply"}}'
        self.assertEqual(module.safe_error_code(error), "invalid_output_format")
        unknown = b'{"detail":{"status":"synthetic private phrase","message":"do not print"}}'
        self.assertEqual(module.safe_error_code(unknown), "provider_rejected")
        source = DIAGNOSTIC.read_text(encoding="utf-8")
        self.assertIn('getpass.getpass("ElevenLabs API key (hidden): ")', source)
        self.assertIn('request.headers.pop("Xi-api-key", None)', source)
        self.assertIn('TEST_TEXT = "Hello from a short local TTS check."', source)
        self.assertIn('"model_id": "eleven_v4"', source)
        self.assertNotIn("print(error.read", source)

    def test_provider_client_with_fake_transport(self):
        source = os.environ.get("MUSE_ELEVEN_SOURCE")
        compiler = shutil.which("g++")
        if not source or not compiler:
            self.skipTest("requires g++ and MUSE_ELEVEN_SOURCE pointing to patched SDK component")
        tests = Path(__file__).parent
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            headers = [
                "cJSON.h", "esp_crt_bundle.h", "esp_heap_caps.h", "esp_http_client.h",
                "esp_timer.h", "freertos/FreeRTOS.h", "freertos/task.h",
                "mbedtls/platform_util.h",
            ]
            for name in headers:
                path = tmp / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('#include "eleven_stubs.h"\n', encoding="utf-8")
            exe = tmp / "eleven-test"
            subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra",
                            "-I", str(tmp), "-I", str(tests), "-I", source,
                            str(Path(source) / "muse_eleven.cpp"), str(tests / "eleven_harness.cpp"),
                            "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
