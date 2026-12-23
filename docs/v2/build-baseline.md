# Jellii Unleashed (Amusant v2): task 2 build baseline
> **Historical record** (state of 2026-12-13 to 2026-12-14, checkpoint G0, before the G1 work was merged to `main`). Current status: [`gate-g1.md`](gate-g1.md); rules: [`AGENTS.md`](../../AGENTS.md).

Task 2 of `.kiro/specs/jellii-unleashed/tasks.md`: deterministic v2
preparation, feature flags and diagnostic baseline. Recorded 2026-12-13
(workstation clock, +08:00). Author: Kiro implementation session; **not an
independent review**.

Labels: **VERIFIED** (observed in this session, command shown),
**HISTORICAL** (earlier logs/docs, not re-measured), **ASSUMED**,
**UNRESOLVED**. Statuses: PASS / FAIL / BLOCKED / NOT RUN.

Scope kept: no device connected or opened (COM5 untouched), nothing flashed,
erased or written to hardware, nothing pushed, no CI triggered, no git config
change, no `.gitattributes`, v1 files unchanged, no new tools installed.

## 1. What was added

| Path | Purpose |
|---|---|
| `scripts/v2/Build-AmusantV2.ps1` | v2 entry point (variants `Upstream`, `FeatureOff`, `Diag`). v1's `scripts/Build-StickS3.ps1` is untouched |
| `scripts/v2/v2_tools.py` | Stdlib helper: patch LF normalization, sdkconfig checks, size/slot/signature report, ELF symbol scan, component comparison |
| `config/v2/sources.json` | Source manifest: SDK URL + commit, ESP-IDF version + commit, build dir, variants, overlay component, seam patches with LF SHA-256 |
| `config/v2/dependencies.lock` | Component-manager lock produced by the first scripted build (ADR-3), reused by later builds |
| `config/sdkconfig.muse-amusant-v2` | v2 base overlay: every Amusant feature off, `CONFIG_HOMEHUB_OTA_ENABLED=n` |
| `config/sdkconfig.muse-amusant-v2-diag` | Feature overlay: `CONFIG_AMUSANT=y`, `CONFIG_AMUSANT_DIAG=y` |
| `components/amusant/` | Overlay component (Kconfig, CMake, `amusant_diag.h`, `amusant_diag_format.c`, `amusant_diag.c`) |
| `patches/v2/0001-amusant-diag-console-seam.patch` | The only seam patch: `main/CMakeLists.txt` (+1 line), `main/muse_glue.c` (gated console word) |
| `tests/v2/test_v2_tooling.py` | Python unittest: manifest, LF handling, feature-off seam checks, config checks, report helpers, real build evidence |
| `tests/v2/amusant_diag_test.c`, `tests/v2/run_host_c_tests.py` | C unit tests of the snapshot formatter and their runner |

## 2. Source strategy (ADR-2, decided)

One canonical strategy: **source overlay plus an ordered seam patch series**.

- Overlay: `components/amusant/` is copied to
  `.cache/v2/sdk/esp32/components/amusant/` with a marker file. The script
  only deletes that directory if its own marker is present.
- Seam patches: listed in order in `config/v2/sources.json`, each pinned by
  the SHA-256 of its LF bytes. Before use the script LF-normalizes the
  working-tree copy into `.cache/v2/tmp/`, checks the hash, then
  `git apply --reverse --check` (already applied?) or `git apply --check`
  then `git apply`, then `git diff --check`. Re-running is idempotent.
  **Since G1 task 4** (three seam patches, 0001 and 0003 both in
  `main/muse_glue.c`): the applied state is the longest prefix of the series
  that the checkout equals byte for byte (`v2_tools.py applied-prefix`);
  missing patches are applied in order, and the Upstream variant reverses
  them newest first. A checkout matching no prefix stops the script
  ([`build-g1-ir.md`](build-g1-ir.md)).
- Tree guard (content-based since the G0 close-out, review issue 3):
  `v2_tools.py check-sdk-tree` builds the expected tree in a throw-away
  index (HEAD, then `git apply --cached` of each applied LF seam patch) and
  diffs the working tree against it, so any byte outside the seam hunks,
  including a foreign hunk inside a seam-touched file, is reported. Untracked
  non-ignored files are refused except under the marker-owned overlay
  directory (`esp32/components/amusant`); ignored build output (`build-*/`)
  is not checked. The guard runs before preparation and again after it
  (Upstream: pristine and nothing untracked). Any problem stops the script
  without touching the checkout. The ESP-IDF checkout must also have no
  tracked or submodule changes (`git status --porcelain`). Unit tests:
  `SdkTreeGuardTests` (scratch git repository) and `PinnedSdkTreeTests`.
- `Upstream` reverses the seam patches and removes the overlay, so the same
  checkout builds the unmodified candidate.
- SDK cache: `.cache/v2/sdk` (git-ignored, `.gitignore` line 2), a shallow
  fetch of the exact commit, checked out with `git -c core.autocrlf=false`
  (per invocation; git config unchanged). VERIFIED: `git ls-files --eol`
  shows `i/lf w/lf` and `git status --porcelain` is empty after checkout.
- Line endings (ADR-4, accepted by the owner): handled only inside the v2
  script as above. The committed patch is LF; a CRLF checkout produces the
  same pinned hash after normalization (unit test
  `test_crlf_copy_of_real_patch_has_pinned_hash`).

### Stale configuration and caching

- One build directory, `esp32/build-amusant-v2` (matches upstream's ignored
  `build-*/`). The script writes a fingerprint (variant, defaults list,
  SHA-256 of every defaults file, IDF commit, SDK commit; since the G0
  close-out also the overlay `Kconfig`, each seam patch's LF SHA-256 and the
  committed lock) into it and
  **wipes the whole directory** when the fingerprint differs or is missing,
  so `sdkconfig` is always regenerated from the defaults after any change.
- Object reuse comes from ccache (`--ccache`, `CCACHE_DIR=.cache/v2/ccache`).
  It only helps when `sdkconfig.h` is identical: VERIFIED the scripted
  `Upstream` rebuild after the identical pre-warm build took 755 s instead of
  2,705 s. `FeatureOff` and `Diag` change `sdkconfig.h`, so they were cold
  builds (2,027 s for FeatureOff).

## 3. Feature gates

`components/amusant/Kconfig`, menu "Amusant v2 (Jellii Unleashed)":

| Symbol | Default | Depends on | Effect |
|---|---|---|---|
| `AMUSANT` | n | `MUSE_BOARD_M5STACK_STICKS3` | Master switch; compiles nothing by itself |
| `AMUSANT_DIAG` | n | `AMUSANT` | Adds the wired console word `amusant.diag` (section 6) |

Neither selects any other symbol. Later tasks added the IR gates and `AMUSANT_TOOLS`. As merged, `AMUSANT_TOOLS` does not
select `MUSE_APP_VIEW` ([`ir-store-ui.md`](ir-store-ui.md) section on the menu). The motion gates are cancelled (owner, 2026-12-23) and do not exist.

Configuration guards checked after every build by
`v2_tools.py check-config` (fails the build on violation):
`MUSE_BOARD_M5STACK_STICKS3=y`, `ESPTOOLPY_FLASHSIZE_8MB=y`, partition CSV
`partitions_muse_8mb.csv`, `SECURE_BOOT_BUILD_SIGNED_BINARIES=y`;
`SECURE_BOOT`, `SECURE_FLASH_ENC_ENABLED`, `MUSE_WASM_APPS` and
`MUSE_GADGET_BLE_HID` must not be `y`; `GADGET_SDK_TOKEN` must be empty;
Upstream has no `AMUSANT*` symbols; v2 variants have OTA off and exactly the
expected Amusant symbols on.

The one deliberate difference from the upstream StickS3 profile in a
feature-off build is `CONFIG_HOMEHUB_OTA_ENABLED=n` (upstream
`devices/sdkconfig.muse` line 36 sets it `y`). Reason: same policy as v1
(`config/sdkconfig.muse-amusant-poc`) and the design's "no automatic OTA":
the Muse App must not replace the experimental image during BLE setup.
VERIFIED normalized-sdkconfig diff Upstream -> FeatureOff (only these keys
differ): `CONFIG_AMUSANT` absent -> `n`, `CONFIG_HOMEHUB_OTA_ENABLED` `y` ->
`n`, `CONFIG_HOMEHUB_OTA_BOOT` `n` -> absent (depends on OTA).

## 4. Builds

All builds: ESP-IDF v6.0.3 at `76f5dedd9950a3012fee8fb7d5586df21fc67802`
(script verifies both), target esp32s3, SDK
`6649734181e019e242607db6569e344e70c6f59a`, board defaults
`sdkconfig.defaults;devices/sdkconfig.muse;devices/sdkconfig.muse-m5stack-sticks3`
(identical to the upstream CI matrix entry `muse-m5stack-sticks3`), one
local machine, no CI. Command (fresh `powershell.exe -NoProfile`):

```powershell
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
. C:\esp\v6.0.3\esp-idf\export.ps1
.\scripts\v2\Build-AmusantV2.ps1 -Variant Upstream    # or FeatureOff, Diag
```

The script runs
`idf.py -B build-amusant-v2 -DIDF_TARGET=esp32s3 -DSDKCONFIG=build-amusant-v2/sdkconfig -DSDKCONFIG_DEFAULTS=<defaults> --ccache build`
in `.cache/v2/sdk/esp32`, then `idf.py size`, `size-components` (text and
`--format json2`). Evidence per variant in the ignored
`.cache/v2/evidence/<variant>/` (`summary.json`, `sdkconfig`, `size.txt`,
`size-components.txt/.json`, `build-info.txt`); logs in `.cache/v2/logs/`.

### Signing

Upstream `sdkconfig.defaults` lines 109-115 enable
`SECURE_SIGNED_APPS_NO_SECURE_BOOT` with the RSA scheme and
`SECURE_BOOT_BUILD_SIGNED_BINARIES` using the repository's shared
`dev_signing_key.pem` (a dev build, `HOMEHUB_DEV_BUILD`). So the produced
`muse-gadget.bin` **is signed** (Secure Boot v2 signature sector appended)
even though hardware Secure Boot is off on the device
([`device-baseline.md`](device-baseline.md) section 4) and off in the build
(`CONFIG_SECURE_BOOT=n`). The signature is checked by the firmware's own OTA
path, not by the ROM at boot. VERIFIED per build: image length is 4 KiB
aligned and its last 4,096 bytes start with magic `0xE7`, version `0x02`
(RSA); the unsigned image (`muse-gadget-unsigned.bin`) is 4,096 bytes
shorter.

### Results (VERIFIED)

| Item | Upstream (unmodified candidate) | FeatureOff (v2) | Diag (v2) |
|---|---:|---:|---:|
| Firmware version string | `1.0.0+g66497341` | `1.0.0+g66497341.dirty` | `1.0.0+g66497341.dirty` |
| Signed `muse-gadget.bin` bytes | 2,297,856 (`0x231000`) | 2,297,856 (`0x231000`) | 2,297,856 (`0x231000`) |
| Unsigned image bytes | 2,293,760 | 2,293,760 | 2,293,760 |
| `ota_0` slot | 4,063,232 (`0x3E0000`) | 4,063,232 | 4,063,232 |
| Free in slot | 1,765,376 B = 1,724.0 KiB (43.4%) | 1,765,376 B = 1,724.0 KiB (43.4%) | 1,765,376 B = 1,724.0 KiB (43.4%) |
| >= 512 KiB free target (req. 2.3) | PASS | PASS | PASS |
| `idf.py size` "Total image size" | 2,269,929 | 2,258,709 | 2,260,405 |
| Flash code / flash data | 1,655,948 / 482,388 | 1,647,968 / 479,148 | 1,649,088 / 479,724 |
| DIRAM used | 174,365 (51.02% of 341,760) | 174,349 | 174,349 |
| External RAM (static) | 30,172 | 30,172 | 30,172 |
| `amusant_*` / WAMR / HID symbols in ELF | 0 / 0 / 0 | 0 / 0 / 0 | 3 / 0 / 0 |
| `amusant.diag` string in image | no | no | yes |
| sdkconfig SHA-256 (normalized) | `ba087ba7...0da1724` | `b18257c7...451aff23` | `0ff536b5...5eab514` |
| Build time | 2,705 s cold (pre-warm), 755 s scripted (ccache hits) | 2,027 s (cold) | 1,749 s (cold) |
| Result | PASS | PASS | PASS |

Full hashes (SHA-256):

| Artifact | Upstream | FeatureOff | Diag |
|---|---|---|---|
| `muse-gadget.bin` | `b59ea77639d8ec6973e31e1dd9e8974458118ea33c8b4e03bd867c8388ee0c74` | `fb96765b643434f547bcfaea53a176d13267a5328491faa4809a857408a5637e` | `880a36eefe49989db6e627f5e8d4a5ee87ace3218e6ee4a9ed44f3cd908edfe9` |
| `sdkconfig` (raw file) | `ecde9a9054a60597194929d1ba97139d910d9b1afb5642640292630f71218a3b` | `734b89e701bf6b222358b9b138ea7f33a0baff814da82065ee1be97bdfdc69be` | `9626a1ebeb99487e889a0763b2e301fb753233bab45b7c325e7691648c7e7bd3` |
| `sdkconfig` (normalized: settings only, sorted, LF) | `ba087ba746591ad196896defd115069048c55d79bb441100840a0e9b80da1724` | `b18257c7c433bdd25c4da8d12f27edc28da7f29ab62717f08850939b451aff23` | `0ff536b5aeda119b27dae346875546ac47183671e8b01f8db2b5eb5753eab514` |
| `dependencies.lock` (LF) | `88b8e37b76d042bc22aa3c9c4895357bdc2c8e06bb38a19374d13def87747655` | same | same |
| `partitions_muse_8mb.csv` | `2a9dc804c86705fe01bfef4f56b51ae7221ddc6b53622df853a94ede1fcb8009` | same | same |

### G0 close-out Diag rebuild (VERIFIED, 2026-12-14)

After the review fixes (issues 1-5) the Diag variant was rebuilt once with
the stricter build entry: `.cache/v2/tmp/run-diag-rebuild.ps1` ran
`Build-AmusantV2.ps1 -Variant Diag` after `export.ps1`, log
`.cache/v2/evidence/diag-rebuild-g0-closeout.log` (git-ignored), finished
15:29:53 (+08:00), 879 s with ccache. No flash, erase or serial access.

| Item | Close-out Diag | Earlier Diag (task 2, flashed in B1) |
|---|---:|---:|
| Signed `muse-gadget.bin` | 2,297,856 B (`0x231000`) | 2,297,856 B |
| Unsigned image | 2,293,760 B | 2,293,760 B |
| Free in `ota_0` (signed) | 1,765,376 B = 1,724.0 KiB (43.4%) | same |
| `idf.py size` total image size | 2,260,529 B | 2,260,405 B |
| Flash code / flash data | 1,649,212 / 479,724 | 1,649,088 / 479,724 |
| DIRAM used | 174,349 | 174,349 |
| `amusant_*` / WAMR / HID symbols | 5 / 0 / 0 (adds `amusant_diag_signed_app_len`, `amusant_diag_wired_source`) | 3 / 0 / 0 |
| `muse-gadget.bin` SHA-256 | `0e003e948f0ed297222083d7bb6842ae7bb777003dfac25f18fd6def17a87c61` | `880a36eefe49989db6e627f5e8d4a5ee87ace3218e6ee4a9ed44f3cd908edfe9` |
| sdkconfig SHA-256 raw / normalized | `9626a1eb...7e7bd3` / `0ff536b5...5eab514` (unchanged) | same |
| Warnings | 169, all upstream; 0 in `components/amusant/` or `main/muse_glue.c` | 169 |

Checks that passed in this build (each one fails the build on violation):

- SDK tree guard before and after preparation: `sdk tree: PASS (HEAD + 1
  seam patch(es), nothing else)`; ESP-IDF tracked tree clean.
- `xtensa-esp32s3-elf-nm` found (now required).
- `dependencies.lock` not rewritten by the build (LF SHA-256
  `88b8e37b...747655`, equal to `config/v2/dependencies.lock`).
- `check-config`: PASS.
- `report` (schema 2): fits the slot; signature sector present, 4 KiB
  aligned, magic `0xE7`, version 2, block CRC32 OK and image digest equal to
  SHA-256 of the padded unsigned image (`signature_problems: []`); WAMR 0,
  HID 0, Amusant symbols and the console word present as required for Diag
  (`link_problems: []`). `report check: PASS`.

The device still runs the earlier Diag image (`880a36ee...`). No reflash was
approved or is needed for G0: the code changes affect only the `app.len`
value and the wired-source refusal path. The Upstream and FeatureOff
evidence (`summary.json`) predates the schema-2 checks; they were not
rebuilt in the close-out, so their signature CRC/digest checks are NOT RUN
(the tests skip them with that reason). Their recorded WAMR/HID/Amusant
counts (0/0/0) pass the new link rules.

Images are not bit-reproducible (`CONFIG_APP_REPRODUCIBLE_BUILD=n` upstream:
compile time and the version string are embedded), so image hashes identify
these builds but are not expected to repeat. Sizes did repeat: the cold
pre-warm and the scripted Upstream build both produced 2,297,856 bytes.

Size observations:

- The signed image is padded to a 64 KiB boundary before the 4 KiB
  signature sector (unsigned 2,293,760 = 35 x 64 KiB). Changes smaller than
  the padding do not move the signed size: FeatureOff is 11,220 bytes
  smaller by `idf.py size` but has the same signed size. Use "Total image
  size" and `size-components` for small deltas, the signed `.bin` for the
  slot gate.
- Upstream -> FeatureOff per-component delta
  (`v2_tools.py compare`): `libmain.a` -3,916, `libesp_stdio.a` -3,204,
  `libapp_update.a` -1,962, `libmuse_image_id.a` -834, `libesp_partition.a`
  -770, `libbootloader_support.a` -488, others within +-41 bytes. No
  `libamusant.a` exists in FeatureOff. With no Amusant code linked (0
  symbols) and only the three config keys above differing, the whole delta
  is attributed to `HOMEHUB_OTA_ENABLED=n` (inference from the evidence; a
  separate OTA-on v2 build was not run).
- FeatureOff -> Diag (cost of `CONFIG_AMUSANT_DIAG`): "Total image size"
  +1,696 bytes (2,258,709 -> 2,260,405); `libamusant.a` +1,222 (new),
  `libesp_stdio.a` +448, `libmain.a` +39 (the gated console hook), others
  within +-20. DIRAM and external RAM static use unchanged. Signed image
  size unchanged (padding).
- Largest components (Upstream, total bytes): `liblvgl__lvgl.a` 386,467,
  `libmuse.a` 262,483, `libesp_stdio.a` 208,689 (mostly flash data),
  `libmain.a` 174,207, `libnet80211.a` 152,942, `liblwip.a` 110,927,
  `libbt.a` 106,949, `libtfpsacrypto.a` 106,428.

### Against historical numbers (HISTORICAL context only)

The design's upstream-candidate CI artifact (2026-12-11, same SHA) was
2,297,856 bytes; the local Upstream build matches it exactly. The v1
integrated CI image (2026-11-14, different revision and configuration) was
3,215,360 bytes; it is not comparable and its difference from v2 is not the
cost of the v1 patches. The device currently runs a 3,211,264-byte image of
unknown source ([`device-baseline.md`](device-baseline.md) section 6).

## 5. Feature-off isolation (requirement 1.3, 3.5)

| Check | Result | Evidence |
|---|---|---|
| Overlay compiles no sources when off | PASS | `components/amusant/CMakeLists.txt` registers sources only under `CONFIG_AMUSANT_DIAG`; no `libamusant.a` in FeatureOff `size-components` |
| No Amusant code linked | PASS | FeatureOff ELF: 0 `amusant_*` symbols (`xtensa-esp32s3-elf-nm`); no `amusant.diag` bytes in the image |
| No WAMR / HID linked | PASS | 0 `wasm_*`/`aot_*`/`wamr_*` and 0 HID symbols in every variant; `MUSE_WASM_APPS=n`, `MUSE_GADGET_BLE_HID` unset, `MUSE_APP_VIEW` and `CAPABILITIES_REGISTRY` unset |
| No new tasks, registrations or peripheral init | PASS (static) | The only C change is inside `#if CONFIG_AMUSANT_DIAG`; the seam patch touches neither `noise_control.cpp` (`build_register_json`, `device.health`) nor `app.c` (`on_ws_command`); unit tests `FeatureOffSeamTests` |
| Upstream StickS3 profile retained | PASS with one documented change | OTA off (section 3) |

### Link registration and guide size (requirement 2.7)

- Feature off: the registration and guide code and inputs are unchanged, so
  the registration content equals upstream's for the same runtime state.
  That is a static argument, not a measurement.
- **Actual serialized `link.register` bytes: NOT RUN.** The JSON is built at
  runtime (`build_register_json()`, depends on pairing, features and
  session) and no host compiler is available for upstream's harnesses.
  Measurement method for task 3: the firmware logs
  `link.register: %u bytes` (`main/noise_control.cpp` line 3620) and
  `link.register sent (%u bytes)` (line 4585) on the serial log at
  connect; read it in an owner-approved read-only serial session and compare
  with the 8,192-byte limit and 7,168-byte target.
- Guide: upstream `main/guide.md` is 2,380 UTF-8 bytes (VERIFIED,
  `Get-Item`), under the 4,096-byte limit; the assembled build copy is
  2,081 bytes (`build-amusant-v2/esp-idf/main/muse_device_guide.md`, Diag build), also under the limit; it contains 46 CR bytes, see section 9. No Amusant guide text exists yet.

## 6. Diagnostic snapshot

Design (requirement 2.1, 10.1):

- On demand only: the wired console word `>amusant.diag` collects one
  snapshot and prints one line `@amusant.diag {json}`. No background task,
  no timer, no Link command, `device.health` unchanged (it stays the Link
  health contract; it already reports `heap_free_internal`/`heap_free_psram`
  and includes the Wi-Fi SSID, which the wired snapshot deliberately does not
  carry).
- Wired only: the hook sits in `glue_console_command()` (`main/muse_glue.c`),
  which the USB/UART console reaches. Since the G0 close-out (review
  issue 5) the handler uses a positive wired-source check,
  `amusant_diag_wired_source()`: the line must not be a Nordic UART line
  (`!muse_input_line_wireless()`) **and** the calling task must be
  upstream's wired console task `muse_serial` (`serial_task` in
  `muse_input.c`, the only reader of the physical console). Otherwise it
  prints `@amusant.diag error wired-only`. This also refuses lines that
  upstream's `ble_console()` runs on the NimBLE host with the wireless flag
  false. Upstream's Nordic UART allow-lists (`mg_glue.c` `ble_console`,
  `ble_bench_input`) do not include the word; `BleAllowListTests` parses
  both allow-lists in the pinned SDK and fails if any `AMUSANT_*_WORD`
  matches an exact or prefix entry, pins the set of
  `muse_input_console_line()` callers, and checks the `muse_serial` task
  name against the SDK. In PR 1 these four cases are NOT RUN ([`gate-g0.md`](gate-g0.md) section 13.3). The refusal branch has run only in host tests
  (`test_wired_source`), not on the device.
- Fields: schema `v`, `t_ms` (monotonic uptime), `reset`
  (`esp_reset_reason()` name), `link` (`off`/`disconnected`/`connected`
  from `noise_ctrl_is_running()`/`noise_ctrl_is_connected()`), `flags`
  (compiled Amusant features), `leases` (empty until task 4 adds the lease
  manager), `app` (`len` = signed on-flash length, `slot`, `free`; see
  below), and `int` (internal 8-bit), `dma`, `psram`
  each with `free`, `largest`, `min` (minimum since boot). A heap type with
  no capacity, or an image that cannot be read, prints `null`.
- Bounded: output limit `AMUSANT_DIAG_LINE_MAX` = 448 bytes incl. NUL; the
  true worst case is **435 bytes at the G0 close-out (historical)**; the PR 1 head's C
  test asserts **440 bytes** (G1 task 4 added the `ir` flag name to the shared formatter; still within the cap) (all flag and lease bits, every heap
  field `UINT32_MAX`, `uptime` `UINT64_MAX`, `cpu_lockup`, `disconnected`,
  and all three app fields at 10 digits: `len` 1,000,000,000, `slot`
  `UINT32_MAX`, `free` 3,294,967,295). The G0 close-out C test asserted exactly 435 (the PR 1 head asserts 440) and
  checks that no neighbouring app-field combination is longer. The earlier
  figure of 426 bytes (task 2) was wrong: it used `len` 0 (one digit), as
  the independent review found. Margin: 12 bytes plus the NUL. A too-small buffer
  returns -1 with an empty string, never a partial object. The 448-byte
  buffer is heap-allocated after collection and freed.
- Sanitized by construction: only integers and names from fixed tables reach
  the output; no caller text, IDs, SSIDs, tokens, MACs or NVS data.
- `app.len` is the **signed** on-flash length since the G0 close-out
  (review issue 1). `esp_image_get_metadata()` reports the unsigned length:
  in ESP-IDF v6.0.3 `process_appended_hash_and_sig()` only checks that the
  signature fits, and only the verify path adds it (VERIFIED in source). The
  handler therefore pads the unsigned length to 4 KiB and adds
  `sizeof(ets_secure_boot_signature_t)` (4,096 B) for the RSA and ECDSA-v2
  schemes (`amusant_diag_signed_app_len()`; other schemes fail to compile).
  For the current image: 2,293,760 B -> 2,297,856 B, `free` 1,765,376 B,
  equal to the build-side report (C test `test_signed_app_len`). The device
  still runs the earlier Diag image, whose snapshots print the unsigned
  2,293,760 B and `free` 1,769,472 B ([`serial-baseline-diag.md`](serial-baseline-diag.md)).

### Baseline sample method (for task 3, NOT RUN here)

Owner-approved, read-only serial session on the running v2 Diag image (no
writes): send `>amusant.diag` at boot+10 s, after pairing/reconnect,
steady idle (60 s settling), during and after PTT record/playback, and after
each tool open/close cycle; record the reported values with the phase label
and the serial log's `link.register` size line. Repeat idle three times for
a noise band. The diagnostic itself costs one 448-byte heap allocation and
the console task's stack while printing; it is collected before the buffer
is allocated.

## 7. Tests

| Test | Command | Result |
|---|---|---|
| Python tooling and feature-off checks (incl. real build evidence) | `python -m unittest discover -s tests/v2 -p "test_*.py" -v` | PASS: 29 tests, 0 skipped (after all three builds); re-run in task 3 phase A: PASS, 29 tests |
| C formatter unit tests (exact output, null sections, worst case fits, every short buffer fails closed without overrun, NULL/zero cap, fixed-table names, 200 seeded random snapshots: bounds, character set, balanced braces, no unsigned wrap) | `$env:PATH = "C:\tools\winlibs-mingw64\mingw64\bin;" + $env:PATH; python tests/v2/run_host_c_tests.py` | **PASS** (task 3 phase A, 2026-12-13): host gcc 16.2.0 (WinLibs UCRT, [`toolchain.md`](toolchain.md) section 7a), flags `-std=c11 -Wall -Wextra -Werror -Wformat=2 -O1`, 0 warnings; 1 test program, 7 test functions, 59,226 checks, 0 failures; worst-case snapshot 426 bytes (limit 448 incl. NUL; that test input was not the true worst case, which is 435 bytes, see section 6). Passed on the first run; no source changes were needed. Without a compiler on PATH the runner still prints NOT RUN and exits 2 (VERIFIED) |
| Same C sources, target compiler, `-std=c11 -Wall -Wextra -Werror -Wformat=2` | `python tests/v2/run_host_c_tests.py --cross-check` (after `export.ps1`) | PASS (compiled only, not executed); re-run in task 3 after the test's check counter was added: PASS |
| Diagnostic code in the real firmware build | `Build-AmusantV2.ps1 -Variant Diag` | PASS: `amusant_diag.c` and `amusant_diag_format.c` compiled and linked with the firmware flags; 0 warnings in `components/amusant/` or `main/muse_glue.c` (169 warnings in both FeatureOff and Diag, all upstream, mostly LVGL deprecations); 3 `amusant_*` symbols and the `amusant.diag` word present. G0 close-out rebuild: PASS, 5 `amusant_*` symbols, stricter checks passed (section 4) |
| G0 close-out re-run (after review fixes 1-5), Python | `python -m unittest discover -s tests/v2 -p "test_*.py" -v` | PASS: 52 tests, OK, 2 skipped (Upstream and FeatureOff signature CRC/digest: evidence predates report schema 2, not rebuilt). New: `SignatureAndLinkCheckTests`, `SdkTreeGuardTests` (scratch git repository: foreign hunk in a seam file, edit outside, deletion, untracked files, unapplicable patch, real index untouched), `PinnedSdkTreeTests`, `AmusantConsoleWordTests`, `BleAllowListTests`; build-evidence tests now fail, not skip, without symbol counts and assert HID 0 |
| G0 close-out re-run, C | `python tests/v2/run_host_c_tests.py` (WinLibs gcc 16.2.0 on PATH) | PASS: 10 test functions, 59,305 checks, 0 failures; worst-case snapshot 435 bytes (asserted exactly); new `test_no_longer_app_combination`, `test_signed_app_len`, `test_wired_source` |
| PR 1 head (2026-12-18) | see [`gate-g0.md`](gate-g0.md) section 13.3 | Python 97 discovered (89 pass, 8 skip without a cache; 91 / 6 with a stage-matched cache; 95 / 2 with the earlier summaries); host C: 10 test functions, 59,835 checks, worst case 440 B. `BleAllowListTests` NOT RUN. The rows above are historical G0 close-out results |
| v1 Python regressions in `tests/` | not run | NOT RUN (v1 unchanged; they need a v1-pin SDK checkout) |

## 8. Requirement status for task 2

| Req | Status | Evidence / gap |
|---|---|---|
| 1.2 Pinned upstream, deterministic workflow, attribution | PASS (local) | Sections 2, 4; SDK and IDF commits checked by the script; lock recorded; no upstream file copied into the repo, `NOTICE`/licences untouched |
| 1.3 Feature-off retains upstream profile, no new tasks/registrations/init | PASS (build + static) / NOT RUN (runtime) | Section 5; one documented config change (OTA off) |
| 1.4 Local tooling, signed app bytes and slot, partitions/signing intact | PASS | Section 4; partition CSV unchanged (hash above); `SECURE_BOOT=n`, dev-key app signing as upstream |
| 2.1 Bounded diagnostic interface | PASS (implementation, host unit tests, cross-compile, firmware build) / NOT RUN (on device) | Sections 6, 7 |
| 2.2 Before/after metrics per phase | NOT RUN | Method in section 6; needs hardware (task 3) |
| 2.3 Link reserve preserved; >= 512 KiB slot target | PASS (slot: 1,724 KiB free) / NOT RUN (DMA at idle) | Section 4; Link code untouched |
| 2.7 Registration within 8,192 (target 7,168) | NOT RUN (actual bytes) / PASS (static: unchanged in feature-off) | Section 5 |
| 3.5 Disabled modules not advertised | PASS (static) | No command added; feature-off links no Amusant code |
| 10.1 No secrets | PASS | `GADGET_SDK_TOKEN` empty check; snapshot carries no strings; no NVS, token, MAC or serial data read or recorded |
| 10.4 No external actions | PASS | Only read-only public fetches (SDK commit, component registry downloads by the component manager); no flash, push, CI |

## 9. Open items for the owner

1. OTA off in v2 builds (section 3): confirm, or ask for an OTA-on v2
   variant.
2. Host C compiler: **resolved in task 3 phase A.** The owner approved a
   portable WinLibs GCC under `C:\tools\`; the formatter tests PASS
   (section 7). The on-device check of the snapshot is still NOT RUN (needs
   the Diag image on hardware, task 3 phase B).
3. Measure `link.register` bytes and the diagnostic baselines in an
   owner-approved read-only serial session (task 3); flashing the Diag image
   is a separate approval.
4. `.cache/v2/` holds the SDK checkout (shallow), ccache and build output
   (several GB, not measured). Keep for incremental work or delete.
5. Windows build artifact difference (VERIFIED, cause UNRESOLVED): the
   source `main/guide.md` is pure LF (59 LF, 0 CR), but the assembled
   `muse_device_guide.md` in the Windows build has CRLF line ends (46 CR,
   46 LF, 2,081 bytes), so `device.guide` from a Windows-built image would
   carry CRLF where upstream's Linux CI image would not (about 2,035 bytes
   there, inferred). Still under the 4,096-byte limit. The step that adds
   the CRs (`file(WRITE)`/`configure_file` in `cmake/device_guide.cmake`
   under CMake 4.0.3 on Windows) was not isolated. Decide in task 6 (which
   edits the guide) whether to normalize it in a seam patch.
## 10. Evidence provenance and reproduction (PR 1, review round 1)
The tables in sections 4 and 7 are results of builds and test runs on the pre-publication branch, before PR 1 existed.
Where each came from, and what is true of the PR 1 head, is in [`gate-g0.md`](gate-g0.md) section 13.3. In short: no firmware
was built from the PR 1 head (NOT RUN, commands in that section); the nearest build is the G0 close-out Diag rebuild
(working tree later committed as `b70115d`); the PR 1 Python suite discovers 97 tests (89 pass and 8 skip with no SDK
cache, 95 pass and 2 skip with a cache and the earlier summaries); the C test asserts a 440-byte worst-case snapshot, not
the historical 435. `BleAllowListTests` is NOT RUN in PR 1.
## 11. Changing a pin
`config/v2/sources.json` (`schema: 1`) is the only place the pins live. `Build-AmusantV2.ps1` and `v2_tools.py` refuse a
manifest whose `schema` they do not support. To move a pin, do all of this in one PR and say so in its description:
1. `sdk.commit`: set the new muse-gadget-sdk commit. Fetch it into a clean `.cache/v2/sdk` and run
   `git apply --check` for every seam patch. Rework a patch that no longer applies.
2. `idf.version` and `idf.commit`: take them from the upstream `esp32.yml` at the new SDK commit; update `docs/v2/toolchain.md`.
3. `seam_patches[].sha256_lf`: recompute for every changed patch (`python scripts/v2/v2_tools.py lf <patch> <scratch>`
   prints it). The hash is over the LF bytes, so a CRLF checkout gives the same value.
4. `config/v2/dependencies.lock`: delete it, build once, review and commit the regenerated file.
5. Update the pinned values asserted in `ManifestTests.test_pins` (the test pins them on purpose), rebuild every variant in the manifest and
   refresh the size and hash tables in this document.
6. A change of the manifest structure raises `schema`, and `Build-AmusantV2.ps1`, `v2_tools.py` and the tests change in the same PR.
## 12. Host tools and the build lock
- Host C compiler for `tests/v2/run_host_c_tests.py`: WinLibs GCC 16.2.0 locally (see [`toolchain.md`](toolchain.md) section 7a); CI uses
  the `gcc` of `ubuntu-24.04`. The runner prints the compiler path and version first, so each log records it.
- Firmware toolchain: ESP-IDF v6.0.3 at the pinned commit. Each build's `build-info.txt` records the repository HEAD and tracked changes,
  the `xtensa-esp32s3-elf-gcc`, Python and ccache versions, next to the SDK and IDF pins.
- One build at a time: `Build-AmusantV2.ps1` takes an exclusive lock on `.cache/v2/build.lock` for the whole run (released by the OS if
  the process dies) and writes `.cache/v2/prepare.marker` before it changes the SDK tree; the marker is removed only after the post-preparation
  tree guard passes. A second build is refused. A marker left by a crashed run is reported, and the existing content guard
  decides whether the tree can be reused (it never touches an unknown state).
