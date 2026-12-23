# Jellii Unleashed (Amusant v2): G0 foundation audit
> **Historical record** (state of 2026-12-13 to 2026-12-14, checkpoint G0, before the G1 work was merged to `main`). Current status: [`gate-g1.md`](gate-g1.md); rules: [`AGENTS.md`](../../AGENTS.md).

Task 1 of the Jellii Unleashed spec (`.kiro/specs/jellii-unleashed/`).
Audit date: 2026-12-13 (workstation clock). Author: Kiro implementation
session; this is **not** an independent review.

Evidence labels used throughout:

- **VERIFIED**: observed in this session; the command or file is cited.
- **HISTORICAL**: taken from earlier logs, README or docs; not re-measured.
- **ASSUMED**: working assumption, not checked.
- **UNRESOLVED**: needs an owner decision, hardware, or later task.

Gate statuses use PASS / FAIL / BLOCKED / NOT RUN.

No firmware sources or patches were modified. Nothing was pushed, flashed,
erased or sent to CI.

Follow-up records (same day, owner-approved, VERIFIED) that this audit now
summarizes and links instead of repeating:

- [`toolchain.md`](toolchain.md): ESP-IDF v6.0.3 installed at the upstream
  CI pin, smoke build PASS.
- [`device-baseline.md`](device-baseline.md): read-only probe of the
  StickS3 on `COM5` and a double-read full 8 MB backup.
- [`build-baseline.md`](build-baseline.md) (task 2): v2 build entry,
  source manifest, feature gates, local builds of the unmodified candidate
  and the v2 variants, diagnostic snapshot and tests.

The original audit pass did not connect or probe a device; the device facts
below come from `device-baseline.md`.

## 1. Repository state (VERIFIED)

Commands: `git status --porcelain=v1 -b`, `git rev-parse HEAD`,
`git branch --list -a -vv`, `git worktree list`, `git stash list`,
`git reflog -n 15`.

| Item | Observed |
|---|---|
| Repository | `smallgun01/Muse-Amusant`, remote `origin` (HTTPS) |
| Checked-out branch | `feat/jellii-unleashed` (local only, no upstream tracking) |
| HEAD | `32256b6d291fe0a75f5f39d29a1cc7cb1cc4632f` |
| `main` / `origin/main` | both `32256b6d`, unchanged; matches design's observed v1 HEAD |
| Other remote ref | `origin/ci/docs-check-bootstrap-import-20261115` at `73830c8` |
| Worktrees | one (the primary checkout) |
| Stashes | none |
| Dirty state | only untracked `.kiro/` (the spec); no tracked-file modifications |
| History | 3 commits: initial, audited v1 source import, CI docs-check fix (#1) |

Reflog shows the clone at 2026-12-13 04:47 (+08:00) and
`checkout: moving from main to feat/jellii-unleashed` at 04:49. The branch
therefore came from the earlier, interrupted attempt at this task.

## 2. Isolation and leftovers from the earlier attempt

### Branch (VERIFIED, reused)

`feat/jellii-unleashed` already exists at the same commit as `main` and is
checked out in the primary worktree. The only uncommitted content is the
untracked spec. This satisfies the isolation requirement: `main` and all
remote refs are unchanged, and no tracking or push configuration exists.
I reused it instead of creating a second branch or worktree.

Consequence: building stable v1 from this checkout requires either
`git switch main` (safe while only `.kiro/` and `docs/v2/` are untracked)
or a separate `git worktree add <dir> main`. Neither was done.

### Ignored SDK audit directory (VERIFIED, reused)

`.cache/` is git-ignored (`.gitignore` line 2). The earlier attempt left
`.cache/v2-audit/`:

| Path | What it is | Status |
|---|---|---|
| `.cache/v2-audit/muse-gadget-sdk/` | Partial (`--filter=blob:none`), shallow clone of `facebookincubator/muse-gadget-sdk`, detached at `6649734181e019e242607db6569e344e70c6f59a`, no-cone sparse checkout of a few `esp32/` files. Shallow boundary holds both the v1 pin and the candidate. | Reused for all upstream reads below (`git show <sha>:<path>`, `git diff`, `git grep`). Its worktree was not modified. |
| `.cache/v2-audit/cand/`, `.cache/v2-audit/v1/` | Loose copies of selected upstream files | Not used as evidence; provenance unverified |
| `.cache/v2-audit/tree-candidate.txt`, `tree-v1.txt`, `cand-esp32-ci.yml` | File listings / CI copy | Not used as evidence |

Added by this session (also ignored): `.cache/v2-audit/parse_compare.py`,
`.cache/v2-audit/parse_commits.py` (read GitHub compare API output) and
`.cache/v2-audit/lf-patches/` (LF export of the committed patches, see
section 5). Nothing was deleted. Removing the loose copies is optional and
needs owner approval.

The device-baseline follow-up added, also ignored: the helper venv
`.cache/v2-audit/efuse-venv` (espefuse 5.4.0, `bitstring 4.4.0`) and the
local parsers `parse_flash.py` and `verify_dump.py`
([`device-baseline.md`](device-baseline.md) sections 1-2).

The v1 build cache `.cache/issue9-phase2-sdk/` used by
`scripts/Build-StickS3.ps1` does **not** exist in this clone.

## 3. Audited input manifest

### Muse-Amusant v1 inputs (VERIFIED, `git ls-files`)

| Input | Notes |
|---|---|
| `scripts/Build-StickS3.ps1` | Windows builder; pins SDK `55cbf482`; requires `idf.py` reporting v6.0.3; clones into `.cache/issue9-phase2-sdk`; applies patches idempotently (`apply --reverse --check` first); never flashes |
| `config/sdkconfig.muse-amusant-poc` | `MUSE_REALTIME_VOICE=y`, `HOMEHUB_OTA_ENABLED=n`, `MUSE_CJK_FONT=y` |
| `config/sdkconfig.muse-amusant-cjk-unifont`, `config/sdkconfig.muse-amusant-noto-tc` | One caption font per build |
| `patches/*.patch` (5) | See table below |
| `tests/` | Python unittest regressions for lazy-BLE, hedgehog, ElevenLabs, integration playback, Noto TC caption harness |
| `.github/workflows/build-sticks3.yml` | Token-free combined build in `espressif/idf:v6.0.3`; triggers on PR, push to `main`, manual dispatch |
| `.github/workflows/docs-check.yml`, `secret-scan.yml`, `evaluate-noto-tc.yml` | Docs/links, gitleaks, font evaluation |
| `scripts/Backup-Current-Flash.ps1` | Read-only double 8 MiB backup to ignored `backups/`, SHA-256 match |
| `docs/upstream-differences.md`, `README.md`, `NOTICE`, `licenses/NotoSansCJKtc-OFL.txt` | Rationale, attribution, font licence |

Patch manifest (committed LF blobs; `git ls-files -s patches`,
`git apply --numstat`):

| Order | Patch | Blob | LF bytes | Files touched |
|---|---|---|---:|---|
| 1 | `sticks3-lazy-ble.patch` | `a9ae84e0` | 5,020 | `main/app.c`, `components/muse/muse_ble.c` |
| 2 | `sticks3-noto-tc.patch` | `a3c911b3` | 4,515 | `muse/CMakeLists.txt`, `muse/Kconfig`, `muse/fonts/README.md`, `muse/muse_ui.c` |
| 3 | `sticks3-elevenlabs.patch` | `aec2844c` | 14,457 | `muse/CMakeLists.txt`, `muse_chat_session.cpp`, new `muse_eleven.cpp/.h`, `muse_input.c` |
| 4 | `sticks3-hedgehog-animation.patch` | `7600faa7` | 143,907 | new `avatar/muse_hedgehog_sprite.h`, `avatar/muse_pixel.c` |
| 5 | `sticks3-integration-lifecycle.patch` | `b221300e` | 9,104 | `muse_chat.h`, `muse_chat_session.cpp`, `muse_voice.c` |

The order is identical in `Build-StickS3.ps1` and `build-sticks3.yml`.

### Upstream revisions (VERIFIED)

| Role | SHA | Commit date | Subject |
|---|---|---|---|
| v1 pin | `55cbf4822976592002ee05579fca5eb1f79c676b` | 2026-11-09 | ESP-Mosaico: link again ... (#356) |
| v2 candidate | `6649734181e019e242607db6569e344e70c6f59a` | 2026-12-10 | Use stored node IDs consistently across ESP32, mg_link_setup, and Zephyr |

Both objects exist in the audit clone (`git cat-file -t`). GitHub compare
API (`/compare/55cbf482...66497341`, read-only) reports
`status=ahead, ahead_by=257, behind_by=0, merge_base=55cbf482`, so the
candidate is a direct descendant of the v1 pin. `git diff --name-only`
lists 2,625 changed files between them.

Relevant upstream commits inside that range (compare API, first 250 of 257
commits listed):

| Commit | Date | Subject |
|---|---|---|
| `497175e086` | 2026-11-15 | optional `gadget-` node ids for new setups; stored ids kept (#414) |
| `7978074102` | 2026-11-19 | StickS3: leave the DMA-capable RAM Link needs to register (#447) |
| `9bbab2c35d` | 2026-12-09 | the face shows what Muse is doing while idle (#661) |
| `48a8db53b0` | 2026-12-09 | Gadgets offer `gadget-` node ids; `homelink-` stays with Home Link (#575) |
| `6649734181` | 2026-12-11 | candidate HEAD, the #575 follow-up (design's #686) |

### Toolchain and dependency pins

| Item | Status | Evidence |
|---|---|---|
| ESP-IDF for v1 | VERIFIED v6.0.3 | `build-sticks3.yml` (`espressif/idf:v6.0.3`), `Build-StickS3.ps1` version check |
| ESP-IDF for candidate | VERIFIED v6.0.3, commit `76f5dedd9950a3012fee8fb7d5586df21fc67802`, image digest `sha256:54278f2c...a08f555` | candidate `.github/workflows/esp32.yml` lines 28-32; `esp32/AGENTS.md` |
| Candidate CI builds StickS3 | VERIFIED in matrix (`board: muse-m5stack-sticks3`) | `esp32.yml` line 373 |
| Component lock file | **VERIFIED absent**: no `dependencies.lock` in the candidate `esp32/` tree | `git ls-tree -r` |
| Managed component versions | Mixed. Exact: `lvgl/lvgl 9.6.0`, `esp_lvgl_adapter 0.6.4`, `bmi270_sensor ==0.4.1`, `i2c_bus ==1.5.2`, `cmake_utilities ==0.5.3`, WAMR git `25bd7eb6` (2.4.5). Ranges: `esp_websocket_client ~1.2`, `cjson ~1.7`, `esp_codec_dev ~1.5`, `littlefs ^1.23` and others | `esp32/main/idf_component.yml`, `components/muse/idf_component.yml`, `components/muse_apps/idf_component.yml` |
| Historical binary sizes in design | HISTORICAL (v1 3,215,360 B; candidate 2,297,856 B) | CI logs cited in design; not re-measured |

## 4. Local tools

The original audit pass (`Get-Command`, `--version`) found no ESP-IDF,
CMake, Ninja or Xtensa GCC. The owner then approved installing ESP-IDF
v6.0.3 only; the rows below reflect the state after that install.

| Tool | Status | Evidence |
|---|---|---|
| Git | VERIFIED 2.55.0.windows.5; system `core.autocrlf=true` | audit pass |
| Python | VERIFIED 3.13.15 (`python`, `py` launcher) | audit pass |
| ESP-IDF | **VERIFIED installed**: v6.0.3, commit `76f5dedd`, matches the upstream CI pin; `IDF_PATH=C:\esp\v6.0.3\esp-idf`, tools in the default `%USERPROFILE%\.espressif` | [`toolchain.md`](toolchain.md) sections 1-2 |
| CMake / Ninja | VERIFIED 4.0.3 / 1.12.1 (IDF-managed) | [`toolchain.md`](toolchain.md) section 4 |
| Xtensa GCC | VERIFIED `xtensa-esp32s3-elf-gcc` 15.2.0 (`esp-15.2.0_20251204`) | [`toolchain.md`](toolchain.md) section 4 |
| esptool | VERIFIED 5.7.0 in the IDF Python env; separately 5.5.0 in system Python and 5.4.0 in PlatformIO (the device probe used 5.4.0) | [`toolchain.md`](toolchain.md) section 4, [`device-baseline.md`](device-baseline.md) section 1 |
| espefuse | VERIFIED **broken** in the pre-existing Python envs (user site, `<WORK_DIR>\.venv`, PlatformIO): `bitstring 5.0.0` removed `BitStream`. A git-ignored helper venv `.cache/v2-audit/efuse-venv` (espefuse 5.4.0, `bitstring 4.4.0`) was used instead | [`device-baseline.md`](device-baseline.md) section 1 |
| Host `gcc` | **NOT FOUND** | audit pass |
| Node.js / npm (Noto TC generation) | **NOT FOUND** | audit pass |
| Docker | **NOT FOUND** | audit pass |
| GitHub CLI | NOT FOUND (not needed) | audit pass |

Activation is per session only: nothing was added to the persistent PATH or
environment, so each build shell must clear `PYTHONPATH` and dot-source
`C:\esp\v6.0.3\esp-idf\export.ps1` ([`toolchain.md`](toolchain.md)
section 3). The `hello_world` esp32s3 smoke build passed outside the repo
([`toolchain.md`](toolchain.md) section 5).

Consequence: firmware builds can now run locally. Task 2 has since built the
unmodified candidate and the v2 feature-off and diagnostic variants locally
([`build-baseline.md`](build-baseline.md), VERIFIED); no v1 build was run. C host tests that need host `gcc`, the Noto TC font
generation (Node.js) and the upstream container-based host tests (Docker)
still cannot run. The Python unittest regressions in `tests/` need only
Python and an SDK checkout.

## 5. Patch applicability against both revisions (VERIFIED)

Method (non-destructive): read each revision's tree into a temporary index
file with `GIT_INDEX_FILE=<tmp> git read-tree <sha>`, then run
`git apply --cached --check` and, on success, `git apply --cached` so later
patches see earlier ones. The audit clone's own index and worktree were not
touched; the temporary index files were deleted.

| Patch | On v1 pin `55cbf482` | On candidate `66497341` | First failing hunk on candidate |
|---|---|---|---|
| lazy-ble | PASS | **FAIL** | `main/app.c:2486`, `muse_ble.c:24` |
| noto-tc | PASS | **FAIL** | `fonts/README.md:39`, `muse_ui.c:566` |
| elevenlabs | PASS | **FAIL** | `muse/CMakeLists.txt:48`, `muse_chat_session.cpp:78`, `muse_input.c:38` |
| hedgehog-animation | PASS | **FAIL** | `avatar/muse_pixel.c:97` |
| integration-lifecycle | PASS | **FAIL** | `muse_chat_session.cpp:284`, `muse_voice.c:444` |

Size of upstream churn in the patch-touched files
(`git diff --stat 55cbf482 66497341`): 15 files, +13,174 / -1,213 lines,
including `main/app.c` (+3,842), `muse_ui.c` (+2,760), `muse_input.c`
(+2,591), `muse_voice.c` (+2,137), `muse_chat_session.cpp` (+1,307).
Every v1 patch needs a rebase or rework; none can be carried mechanically.
This matches design section 7 and is the main input to task 10.

**Line-ending hazard (VERIFIED).** With the system `core.autocrlf=true`,
the working-tree copies of `patches/*.patch` are CRLF (`git ls-files --eol`
shows `i/lf w/crlf`), and `git apply --check` of those copies fails even
against the v1 pin. The committed LF bytes apply cleanly. The Windows
builder `Build-StickS3.ps1` passes the working-tree paths to `git apply`, so
on this workstation it would fail at the first patch. The README notes the
Windows builder was never run end-to-end. Fix options for task 2 (owner
choice, see section 10): a `.gitattributes` rule `*.patch -text` (or
`eol=lf`), or have the builder read patch bytes from `git show HEAD:...`.

## 6. Flash layout, signing and owner state

### Partition table (VERIFIED)

`git show <sha>:esp32/partitions_muse_8mb.csv` for both revisions: identical
geometry; only a header comment changed.

| Name | Type/Subtype | Offset | Size |
|---|---|---|---|
| nvs | data/nvs | `0x11000` | `0xC000` (48 KiB) |
| otadata | data/ota | `0x1D000` | `0x2000` |
| phy_init | data/phy | `0x1F000` | `0x1000` |
| ota_0 | app/ota_0 | `0x20000` | `0x3E0000` (3,968 KiB) |
| ota_1 | app/ota_1 | `0x400000` | `0x3E0000` (3,968 KiB) |
| prod_data | data/0x40 | `0x7E0000` | `0x1000` |
| prod_bak | data/0x41 | `0x7E1000` | `0x1000` |

No `apps`, `files` or `mg_queue` partition.

On the device (VERIFIED, [`device-baseline.md`](device-baseline.md)
section 5): no table at `0x8000`; the table is at **`0x10000`**, MD5 valid,
and matches this CSV entry for entry. `otadata` selects `ota_0`; `ota_1`,
`phy_init`, `prod_data` and `prod_bak` are erased; `nvs` is non-empty.

### Device identity and running image (VERIFIED, redacted)

Device connected on `COM5`, probed read-only
([`device-baseline.md`](device-baseline.md) sections 3 and 6):

| Item | Value |
|---|---|
| Chip | ESP32-S3-PICO-1, revision v0.2 |
| Flash / PSRAM | 8 MB GigaDevice flash (quad), 8 MB embedded PSRAM (AP_3v3) |
| Running app (`ota_0`) | project `muse-gadget`, version `999.0.0`, IDF v6.0.3, compiled `Nov 13 2026 12:39:40`, 3,211,264 bytes |
| Source revision of the running app | **UNRESOLVED**: the descriptor has no Git SHA; it does not match the local builds in `C:\Muse-Amusant-Firmware`, any app-only backup, or (by 4,096 bytes) the 2026-11-14 v1 CI artifact |
| NVS | non-empty (10 FULL, 1 ACTIVE, 1 EMPTY page); deliberately **not decoded** |
| Pairing / registration state | **UNRESOLVED** (would need NVS decoding or a running-firmware check) |

MAC, custom MAC, unique ID and key-block contents are not recorded.

### Signing / flash encryption

- v1 README says not to enable Secure Boot or flash encryption, and the
  backup script runs `get-security-info` before reading. HISTORICAL.
- Device eFuse state (VERIFIED, [`device-baseline.md`](device-baseline.md)
  section 4): Secure Boot disabled, flash encryption disabled
  (`SPI_BOOT_CRYPT_CNT` = 0), no eFuse write- or read-protection, JTAG and
  serial download mode not disabled, key blocks empty, `SECURE_VERSION` 0.
  A plaintext whole-flash image is therefore restorable as-is; no eFuse
  change is needed or approved.
- The candidate embeds `MUSE_DEVICE_MODEL_ID` in every image's board
  description, and "updates refuse another model's image"
  (`esp32/main/Kconfig.projbuild` help text, VERIFIED). This affects OTA
  only; OTA stays disabled (`HOMEHUB_OTA_ENABLED=n`).

### SDK token (VERIFIED from v1 docs and CI)

The token is provisioned at runtime over serial (`>sdk_token=...`) and kept
in NVS. CI refuses an sdkconfig with a non-empty `CONFIG_GADGET_SDK_TOKEN`
and scans for secret-like keys before packaging. No token or credential was
read or copied in this session.

### Owner-data lifecycle (VERIFIED, candidate `esp32/main/owner_data.c`)

`owner_data_forget()` sweeps every NVS entry that is not on a keep list
(`swept()`: anything not in `MUSE_KEEP_KEYS` / `MUSE_KEEP_WIFI_KEYS` is
erased in the early phase). Wipe state uses persistent marks in namespace
`owner_data`, so an interrupted wipe resumes at restart, and a failed wipe
withholds the restart. Implication for G1: an Amusant NVS namespace is wiped
by default on unpair, reset or owner change, with no new hook. It must stay
off the keep lists, and Amusant code must refuse reads while
`owner_data_restart_owed()` or a wipe mark is pending. To confirm in task 5
with host tests.

### Node-ID / identity migration (VERIFIED in commits, impact UNRESOLVED)

The v1 pin predates #414, #575 and the candidate HEAD. The candidate HEAD
message describes boot-time unpair paths for "pre-#575 or proof-key-less"
setups (missing node ID or missing proof key), now gated behind committing
any pending update. A v1-paired StickS3 that boots the candidate image may
therefore unpair, which triggers the owner-data wipe and requires re-pairing
in the Muse App. Not tested; requires owner consent and the G0 flash plan.
Whether the connected device is currently paired is UNRESOLVED (see
"Device identity and running image" above).
The candidate StickS3 overlay also newly sets
`CONFIG_MUSE_DEVICE_MODEL_ID="muse-gadget-m5stack-sticks3"` (v1 had no such
symbol); what the Muse server does with a changed `model_id` for an existing
device is UNRESOLVED.

## 7. SDK seam inspection at the candidate (VERIFIED unless marked)

| Seam (design table) | Finding |
|---|---|
| `devices/sdkconfig.muse-m5stack-sticks3` | Includes #447 changes: `HOMEHUB_SETUP_TASKS_IN_PSRAM=y`, `SPIRAM_MALLOC_ALWAYSINTERNAL=1024`, `FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y` (replaces `SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY`); PM / tickless idle / light sleep enabled; `MUSE_SMALL_FULL_REPLY=y` |
| `boards/board_m5stack_sticks3.c` (454 lines) | I2C0 SDA 47 / SCL 48 created once in `init()` (`s_i2c`, static, no accessor). PMIC 0x6E at 100 kHz. `PMIC_PWR_CFG 0x06`, `PMIC_PWR_5V_OUT 0x08` (bit 3, "5 V out to Grove and IR"), `PMIC_PWR_LED 0x10` in the **same register**. Amp enable is PMIC GPIO3 (`PMIC_SPK BIT(3)`, reg `0x11`), driven by the codec through `pmic_gpio_set()`. Boot sets 5 V out off, LED off, amp off. Buttons GPIO11 (talk) / GPIO12 (aux). No IR, RMT or IMU code in this file. |
| PMIC concurrency | `pmic_update()` is an unlocked read-modify-write with 3 retries. The codec path (amp) and `read_power()` already call it from different contexts. Any EXT_5V writer must add a board-owned lock covering all PMIC RMW; this is a required seam patch for task 4 |
| `boards/bmi270_device.*`, `imu_events.*` | Present. `MUSE_BMI270_DRIVER` defaults `y` only for StopWatch family and ESP-VoCat, each also requiring `CAPABILITIES_REGISTRY`. StickS3 needs a Kconfig/CMake extension and its own axis map. Library uses 400 kHz, 200 ms timeout; worker samples at 100 Hz, ±8 g, ±2000 dps (`bmi270_device.md`) |
| `components/muse/Kconfig` | `MUSE_APP_VIEW` and `CAPABILITIES_REGISTRY` are hidden `bool`s with no prompt; only `components/muse_apps/Kconfig` (`MUSE_WASM_APPS`) selects them. An sdkconfig overlay cannot enable them; a new Amusant Kconfig symbol must `select` them |
| `components/muse/CMakeLists.txt` | `muse_app_view.c` compiled iff `CONFIG_MUSE_APP_VIEW`; `board_capabilities.c`, `bmi270_device.c`, `imu_events.c` iff `CONFIG_CAPABILITIES_REGISTRY` (lines 268-270, 357-361). `capabilities_registry` is always in `muse_priv_requires`; the registry component itself only `PRIV_REQUIRES esp_timer`. No circular dependency found between `muse` and `capabilities_registry` |
| `muse_menu.c` | `ITEM_APPS_ON` ("Run apps") and `ITEM_APPS` exist only `#if CONFIG_MUSE_APP_VIEW`. A separate Tools item is needed so native tools do not depend on the apps toggle |
| `muse_app_view.h` | Public API: `open(cbs)`, `close`, `is_open`, `lock/unlock`, `root`, `talk_to_muse`, `size`, `exit_button`, `buttons_present`, `set_nav`, `set_home`, `home`, `preempt(reason)`, `tick`, `buttons(ev)`, `power`. Whether it links without WAMR is UNRESOLVED until a feature-on build (task 2/5) |
| `capabilities_registry.h` | Single listener: `capabilities_registry_set_listener(data, event)`. Confirms design's fan-out note |
| `main/noise_control.cpp` | `build_register_json()` at line 1975; registration printed into a buffer grown from 2,048 to at most 8,192 bytes (lines 2412-2420), returning `NULL` (registration not sent) if larger. `device.health` / `device.guide` handled here |
| Link DMA reserve | `NOISE_TX_DMA_RESERVE_BYTES (16 * 1024)` (`noise_tunnel_internal.h:90`) compared against `heap_caps_get_free_size(MALLOC_CAP_DMA)` (**total** free DMA, not largest block), plus `NOISE_TX_DMA_CONTIGUOUS_BYTES = 2 KiB` largest-block floor (`noise_tunnel.cpp:48-74`) |
| `main/app.c` | `command_error()` at 3443; async results via `noise_ctrl_send_command_result(session_generation, request_id, result)`; `_async` marker read in `noise_control.cpp:2725`. Pattern matches `esp32/AGENTS.md` "Adding a command": advertise in `build_register_json()`, handle in `on_ws_command()`, validate params manually, never block the Noise task |
| `main/owner_data.c` | See section 6 |
| `components/muse_apps/` | WAMR 2.4.5 git pin; not needed for G0-G3 |
| RMT | `git grep` finds no `driver/rmt` / `rmt_new_*_channel` use anywhere in candidate `esp32/`. IR is new code; ESP-IDF's `esp_driver_rmt` must be added to the requiring component |

## 8. Hardware map check against vendor docs

Source: M5Stack StickS3 IR NEC example
(<https://docs.m5stack.com/en/arduino/m5sticks3/ir_nec>, fetched read-only;
content paraphrased).

| Item | Design | Vendor example / upstream | Status |
|---|---|---|---|
| IR TX | GPIO46 | `IR_SEND_PIN 46`, RMT 1 MHz, 38 kHz carrier, 33% duty | Matches (doc VERIFIED, hardware NOT RUN) |
| IR RX | GPIO42 | `IR_RECEIVE_PIN 42`, RMT RX 1 MHz, 1 µs to 20 ms signal range | Matches (doc VERIFIED, hardware NOT RUN) |
| Amp off during RX | required | Example calls `M5.Speaker.end()` "to avoid IR RX interference" | Matches |
| NEC standard vs extended | to determine | Example: address <= 0xFF is sent as standard (addr + ~addr); otherwise 16-bit extended; receiver checks only command/~command | Confirms the parser must keep both forms and record which one was learned |
| EXT_5V needed for IR | assumed shared rail | Upstream comment: reg 0x06 bit 3 is "5 V out to Grove and IR". The vendor example does not show an explicit rail write (M5Unified may do it in `M5.begin()`) | **UNRESOLVED**: whether TX and/or RX need EXT_5V on |
| GPIO46 strapping | not in design | GPIO46 is an ESP32-S3 strapping pin (ASSUMED from ESP32-S3 datasheet knowledge, not checked against the K150 schematic) | Keep TX idle-low and acquire RMT only after boot |
| BMI270 0x68, ES8311 0x18 on shared bus | design | Upstream uses `ES8311_CODEC_DEFAULT_ADDR` on `s_i2c`; BMI270 address for StickS3 not in upstream board file | UNRESOLVED until task 8 |

## 9. Resource baseline assumptions

| Item | Status |
|---|---|
| App slot 3,968 KiB; target >= 512 KiB free | VERIFIED slot size (source and device). VERIFIED local builds (task 2): unmodified candidate and v2 feature-off both 2,297,856 signed bytes, 1,724 KiB free ([`build-baseline.md`](build-baseline.md) section 4). The image currently on the device is 3,211,264 bytes, source unknown ([`device-baseline.md`](device-baseline.md) section 6) |
| Link: 16 KiB total-free DMA + 2 KiB largest DMA block | VERIFIED in source; runtime values NOT RUN |
| Registration hard limit 8,192-byte buffer | VERIFIED in source; actual serialized size NOT RUN (needs the runtime log line `link.register: %u bytes`, `noise_control.cpp:3620`; method in [`build-baseline.md`](build-baseline.md) section 5) |
| v1 lazy-BLE heap gains (~7 to ~38 KiB largest internal; ~12 to ~47 KiB DMA) | HISTORICAL, one unit |
| Whether #447 makes lazy-BLE unnecessary | UNRESOLVED; needs same-revision A/B on hardware (task 10) |
| Runtime PSRAM free | UNRESOLVED |
| Power / idle current | NOT RUN; no measurement equipment information |

## 10. Architecture decision records

Proposed; each needs owner acceptance at the G0 checkpoint (task 3).

- **ADR-1 Candidate pin.** Use `6649734181e019e242607db6569e344e70c6f59a`
  for v2. VERIFIED descendant of the v1 pin, same partition table, same
  ESP-IDF v6.0.3. Do not move to a newer `main` without a new decision.
- **ADR-2 Source strategy.** **Implemented in task 2** (SDK cache
  `.cache/v2/sdk`, entry `scripts/v2/Build-AmusantV2.ps1`, manifest
  `config/v2/sources.json`; [`build-baseline.md`](build-baseline.md)
  section 2). Source overlay (`components/amusant/` in this
  repo, materialized into the prepared SDK tree) plus a small ordered seam
  patch series under `patches/v2/`. Rationale: the five v1 patches already
  fail on the candidate, and new IR/broker code is easier to review as
  source than as patch hunks. v1 `patches/*.patch` and `Build-StickS3.ps1`
  stay untouched; v2 gets its own entry script and its own ignored SDK
  directory, for example `.cache/v2-sdk/`, not `.cache/issue9-phase2-sdk/`.
- **ADR-3 Dependency determinism.** Generate `dependencies.lock` on the
  first feature-off build and commit it under the v2 overlay (or record its
  hash in the gate report), because upstream has no lock and uses version
  ranges. **Implemented in task 2:** recorded by the first scripted build
  (Upstream) as `config/v2/dependencies.lock` and copied into the project
  before every later build; FeatureOff resolved to the same lock
  (LF SHA-256 `88b8e37b...87747655`).
- **ADR-4 Patch line endings.** **ACCEPTED by the owner (task 2), v2 only:**
  the v2 build script (`scripts/v2/Build-AmusantV2.ps1`) LF-normalizes each
  seam patch into a temporary copy, checks that copy's SHA-256 against
  `config/v2/sources.json`, and applies it with `git -c core.autocrlf=false`.
  No `.gitattributes` is added or changed; v1's `scripts/Build-StickS3.ps1`
  and the five v1 patches are unchanged, so the v1 Windows builder keeps the
  CRLF problem described in section 5. The v2 SDK checkout is also made with
  `core.autocrlf=false` per invocation (no git config change), so the tree is
  byte-identical to upstream. Rejected alternatives: `.gitattributes`
  (`*.patch -text`), which changes v1 checkout behaviour; reading patch bytes
  from Git objects, which ties the build to committed state.
- **ADR-5 Kconfig gating.** Add one top-level `AMUSANT_TOOLS` symbol
  (default `n`) that `select`s `MUSE_APP_VIEW`; motion support separately
  selects `CAPABILITIES_REGISTRY` and extends `MUSE_BMI270_DRIVER` for
  StickS3. Never enable `MUSE_WASM_APPS` for this.
- **ADR-6 PMIC ownership.** Add a board-owned PMIC lock and a narrow
  rail-lease API in `board_m5stack_sticks3.c`; Amusant never writes PMIC
  registers directly.
- **ADR-7 Owner data.** Rely on the upstream deny-by-default NVS sweep for
  Amusant records; keep Amusant keys off all keep lists; add host tests.
- **ADR-8 Worktree.** Keep `feat/jellii-unleashed` in the primary checkout.
  Use `git worktree add` for any v1 rebuild instead of switching branches
  while v2 work is uncommitted.

## 11. Risk register

| ID | Risk | Likelihood / impact | Mitigation |
|---|---|---|---|
| R1 | All five v1 patches fail on the candidate; rebasing on 13k changed lines may change behaviour | High / High | Per-patch rework in task 10; keep v1 on `main` as the working baseline |
| R2 | Booting the candidate on a v1-paired device unpairs it and wipes owner data (#575 path) | Medium / High | Full 8 MB backup now exists (section 12); expect re-pair, test only with consent. Current pairing state UNRESOLVED |
| R3 | No ESP-IDF locally; no builds, sizes or host C tests | Was Certain / High for task 2. **Resolved for ESP-IDF v6.0.3** (VERIFIED, [`toolchain.md`](toolchain.md)) | Residual: host `gcc`, Node.js and Docker still missing (separate owner decision, section 14 item 1); host C tests therefore NOT RUN. v2 firmware builds VERIFIED in task 2 ([`build-baseline.md`](build-baseline.md)) |
| R4 | CRLF patch copies break `git apply` on Windows | Certain on this workstation / Medium | ADR-4 accepted and implemented for v2 only (task 2). The v1 Windows builder still has the problem; unchanged by decision |
| R5 | Unlocked PMIC RMW shared by amp, LED, power reads and a future EXT_5V lease | Medium / High (wrong rail or amp state) | ADR-6 |
| R6 | IR power path unclear (EXT_5V on/off for TX/RX, backfeed with Grove/HAT attached) | Medium / High | Bare-device bench, vendor schematic check, fail closed |
| R7 | Native app view may pull in WAMR-only symbols or settings | Medium / Medium | Feature-on link test in task 2/5; fallback per design |
| R8 | Non-locked managed components drift between builds | Medium / Medium | ADR-3 (lock recorded in task 2) |
| R9 | Internal/DMA headroom after adding RMT, BMI270 and UI falls under the 16 KiB Link reserve | Medium / High | Measure per feature; lazy acquisition |
| R10 | Changed `model_id` on an existing registered device | Unknown / Medium | Verify against `protocols/DEVICE.md` and on hardware |
| R11 | Shared I2C: BMI270 library 400 kHz with 200 ms timeouts beside PMIC (100 kHz) and codec | Medium / Medium | Task 8 bus-contention tests |
| R12 | Pushing the branch or opening a PR triggers `build-sticks3.yml`, `docs-check.yml`, `secret-scan.yml` | Low (no push planned) / Low | Do not push without approval |

## 12. Rollback plan

1. Source: `main` at `32256b6d` is the stable v1 source; nothing in this
   task changed it. Deleting the local branch `feat/jellii-unleashed`
   (owner decision) fully reverts the Git side.
2. Ignored state: `.cache/v2-audit/` can be deleted without affecting v1.
3. Device: no device change was made (the probe was read-only). Before any
   future flash, take a fresh double-read whole-flash backup, review
   `get-security-info`, confirm the restore command and offsets, and expect
   that an app-only revert does not undo NVS changes (including a #575
   unpair or wipe).
4. G0 baseline backup (VERIFIED, [`device-baseline.md`](device-baseline.md)
   section 7):
   - File: `<BACKUP_DIR>\sticks3_g0_baseline_20261213_8MB.bin`
     (outside the repo), 8,388,608 bytes.
   - SHA-256:
     `869497B7DDDF9CA3DE71D400F171837B9A9529E5658D00FC89E46639183A8A25`.
   - Double-read verified: two independent reads had the same SHA-256; the
     temporary second read was deleted.
   - Matches none of the existing backups in `<WORK_DIR>` (hash
     comparison only; nothing moved or modified).
   - Contains private NVS data (possibly SDK token, Wi-Fi credentials,
     owner and pairing data). Local only; never commit, upload or attach.
   - The ignored in-repo `backups/` directory still does not exist in this
     clone; no backup is stored under the repository.
5. Restore: the whole-flash `write-flash` plus `verify-flash` commands are
   documented in [`device-baseline.md`](device-baseline.md) section 8.
   Restore is **NOT RUN** and has never been demonstrated on this device; it
   needs separate owner approval and must not be reported as verified.

## 13. Requirement status for task 1

| Req | Status | Evidence / gap |
|---|---|---|
| 1.1 Audit record, preserve work | PASS (local) | Sections 1-4; only untracked spec present and preserved |
| 1.2 Pinned upstream, deterministic workflow, attribution | PARTIAL at task 1; PASS (local) after task 2 | SDK pins verified; local ESP-IDF VERIFIED at the CI pin `76f5dedd` ([`toolchain.md`](toolchain.md)); lock recorded and CRLF handled in the v2 script (ADR-3, ADR-4); local builds in [`build-baseline.md`](build-baseline.md); `NOTICE` and licences untouched |
| 1.5 Flash map, image, backups, restore documented | PASS (flash map, security state, backup) / NOT RUN (restore test) | VERIFIED device flash map, image identity and double-read backup; restore procedure documented ([`device-baseline.md`](device-baseline.md) sections 5-8, section 12 here). Running image source revision UNRESOLVED |
| 1.6 Unavailable items marked, no workaround | PASS | Sections 4, 9, 14; espefuse was run from an isolated ignored venv instead of altering existing environments (section 4) |
| 2.3 Link reserve verified at chosen SHA | PASS (source) / NOT RUN (runtime) | Section 7 |
| 3.1 Reuse upstream drivers/UI/registry | PASS (plan) | Sections 7, 10 |
| 8.5 v1 patches evaluated individually | PARTIAL | Applicability checked (section 5); behavioural evaluation is task 10 |
| 10.1 No secrets in repo/report | PASS | No tokens, MACs, unique IDs or NVS contents recorded; the backup (which holds private NVS data) is outside the repo and only its hash is recorded |
| 10.4 No external actions | PASS | Only read-only fetches of public upstream data, plus the owner-approved ESP-IDF download/install and read-only device probe; nothing pushed, flashed or sent to CI |

## 14. Unresolved items needing owner decisions

1. **Toolchain**: ANSWERED. Owner approved ESP-IDF v6.0.3 only; installed
   and VERIFIED at commit `76f5dedd` ([`toolchain.md`](toolchain.md)).
   Still open: whether to install Node.js (Noto TC font), host `gcc` or
   Docker.
2. **CRLF fix** (ADR-4): ANSWERED, v2-only script fix (task 2).
3. **Source strategy** (ADR-2) and v2 SDK cache directory name: implemented
   in task 2 as overlay + seam patches, cache `.cache/v2/sdk`; still needs
   owner acceptance at the G0 checkpoint.
4. **Leftovers**: keep or delete `.cache/v2-audit/` loose copies.
5. **Device**: ANSWERED for availability (`COM5`), firmware identity,
   partition table, eFuse security state and backup location
   ([`device-baseline.md`](device-baseline.md); sections 6 and 12 here).
   Remaining open sub-questions:
   - source revision of the running image (`muse-gadget` 999.0.0,
     built Nov 13 2026);
   - whether the device is currently paired / registered;
   - whether to hash `<BACKUP_DIR>\kai-h0.2-known-good\`;
   - approval for a future whole-flash restore test.
6. **Re-pair acceptance**: whether a candidate flash that unpairs the device
   and wipes owner data (#575) is acceptable for G0 baseline measurements.
7. **IR power topology**: confirm from the K150 schematic whether IR TX/RX
   use EXT_5V, and that the first bench runs on a bare StickS3.
8. **Commit policy**: ANSWERED. Committed locally on
   `feat/jellii-unleashed` (`de3ecec`); not pushed.
9. **Independent review** of this audit before the G0 checkpoint.
10. **Helper state cleanup**: whether to keep the ignored
    `.cache/v2-audit/efuse-venv` and the 1.49 GB of already-extracted
    download archives in `%USERPROFILE%\.espressif\dist`
    ([`toolchain.md`](toolchain.md) section 6).
