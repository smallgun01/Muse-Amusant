"""Offline contract gates for the pinned StickS3 lazy-BLE recovery patch.

These checks are intentionally source-only. The workflow also runs
`git apply --check`, compiles the complete ESP-IDF firmware and packages
fresh images. A passing build does not prove hardware behavior.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
PATCH = ROOT / "patches" / "sticks3-lazy-ble.patch"


class StickS3LazyBlePatchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.patch = PATCH.read_text(encoding="utf-8")

    def test_exactly_two_upstream_files_changed(self):
        paths = re.findall(r"^diff --git a/(.+?) b/\1$", self.patch, re.MULTILINE)
        self.assertEqual(paths, [
            "esp32/main/app.c",
            "esp32/components/muse/muse_ble.c",
        ])

    def test_paired_sticks3_defers_ble_without_disabling_other_boards(self):
        p = self.patch
        self.assertIn("+    !CONFIG_MUSE_BOARD_M5STACK_STICKS3", p)
        self.assertIn("CONFIG_MUSE_BOARD_CROWPANEL_ADVANCE_43", p)
        self.assertIn("+        // Unpaired boards still start BLE at boot to allow first-time setup.", p)
        # Unified diff intentionally contains the removed preprocessor block;
        # the call is re-added under the new StickS3 exclusion guard.
        self.assertIn("-        start_ble_setup_server_if_needed();", p)
        self.assertIn("+        start_ble_setup_server_if_needed();", p)
        self.assertNotIn("CONFIG_HOMEHUB_BLE_PERSISTENT", p)

    def test_8k_vm_task_remains_internal_and_logs_failure(self):
        p = self.patch
        self.assertIn("xTaskCreate(hatch_vm_task, \"muse_vm\", 8192", p)
        self.assertIn("+        ESP_LOGE(TAG, \"muse_vm task not created:", p)
        self.assertNotIn("xTaskCreateWithCaps", p)

    def test_stopped_ble_bond_clear_is_persistent_and_race_safe(self):
        p = self.patch
        for marker in (
            '#define NIMBLE_BOND_NS "nimble_bond"',
            'nvs_open(NIMBLE_BOND_NS, NVS_READWRITE, &h)',
            'nvs_erase_all(h)',
            'nvs_commit(h)',
            's_forget_pending = true;',
            'if (s_forget_pending) {',
            'ble_store_clear();',
        ):
            self.assertIn(marker, p)
        self.assertIn("+        return;", p)

    def test_no_flash_or_security_critical_settings(self):
        for forbidden in (
            "esp_efuse",
            "esp_flash_erase",
            "erase_flash",
            "CONFIG_SECURE_BOOT=",
            "CONFIG_FLASH_ENCRYPTION=",
            "CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y",
        ):
            self.assertNotIn(forbidden, self.patch)


if __name__ == "__main__":
    unittest.main()
