# Jellii Unleashed (Amusant v2): Checkpoint G0 gate report
> **Historical record** (state of 2026-12-13 to 2026-12-14, checkpoint G0, before the G1 work was merged to `main`). Current status: [`gate-g1.md`](gate-g1.md); rules: [`AGENTS.md`](../../AGENTS.md).

Task 3 of `.kiro/specs/jellii-unleashed/tasks.md` (requirements 1.1-1.6,
2.1-2.7, 10.4, 10.5). Written 2026-12-14 12:00 (+08:00, workstation clock)
on the local branch `feat/jellii-unleashed`. Author: Kiro implementation
session; this report is **not** an independent review.

Labels: **VERIFIED** (observed in a Kiro session, source doc cited),
**HISTORICAL** (earlier logs or docs, not re-measured), **INFERRED**,
**ASSUMED**, **OWNER-REPORTED** (from the owner in chat, not otherwise
evidenced), **UNRESOLVED**. Statuses: PASS / FAIL / BLOCKED / NOT RUN.

This report links to the detailed records instead of repeating them:

| Record | Content |
|---|---|
| [`foundation-audit.md`](foundation-audit.md) | Task 1: repo state, pins, seams, patch applicability, ADRs, risks |
| [`toolchain.md`](toolchain.md) | ESP-IDF v6.0.3 and host GCC installs |
| [`device-baseline.md`](device-baseline.md) | Read-only device probe, flash map, eFuse state, first backup |
| [`build-baseline.md`](build-baseline.md) | Task 2: v2 build entry, variants, sizes, hashes, diagnostic snapshot, tests |
| [`serial-baseline-v1.md`](serial-baseline-v1.md) | Phases A and A2: listen-only capture of the v1 image |
| [`serial-baseline-diag.md`](serial-baseline-diag.md) | Phases B1 and B2: Diag flash, boot, pairing, Link, PTT |
| [`restore-test.md`](restore-test.md) | Phases R1-R3: round-trip whole-flash restore |

## 1. Summary and G0 status

**Overall G0 status: G0 accepted by owner for G1 offline work; physical
G1 acceptance pending.** The independent review
([`gate-g0-review.md`](gate-g0-review.md)) approved G1 with conditions;
the owner decisions are in section 12.3 and the conditions in section 13.
G1 hardware steps need a separate owner approval. This report still does
not mark the gate PASS.

Two kinds of acceptance are kept apart:

| Scope | What the evidence supports | Status |
|---|---|---|
| **G0 local-code authorization** (basis for starting G1 offline code work) | Pinned, reproducible local builds of the unmodified candidate and two v2 variants; feature gates default off with no Amusant code linked when off; v1 files unchanged; host tests pass (re-run for this report and after the review fixes, section 3.5) | **Accepted by the owner** for G1 offline code (task 4) only (section 12.3) |
| **G0 physical acceptance** (hardware baseline) | Diag image measured on the device: boot, pairing, Link registration, Link-up heap, five voice turns, round-trip restore. Gaps: no power measurement, no battery cold power-cycle on the candidate, no Link reconnect after a Wi-Fi or server loss, v1 Link and PTT blocked, and the 32 KiB connected-idle DMA target is missed (29,523-29,647 B) | Partial; see matrix (section 11). Physical G1 acceptance pending |

Matrix result (section 11, updated at the close-out): **10 PASS, 1 FAIL
(accepted), 1 BLOCKED (accepted), 3 NOT RUN** of 15 acceptance criteria.
FAIL: 2.3 (DMA target missed at connected idle; the owner accepted the
measured baseline as the G1 reference, status FAIL-accepted). BLOCKED: 2.2
(v1 Link and PTT baseline; gap accepted by the owner). NOT RUN: 2.4, 2.5
and 2.6 (no leases, features or power meter yet). 10.5 is PASS since the
independent review (section 13).

Device state now (OWNER-REPORTED, consistent with the last capture in
[`restore-test.md`](restore-test.md) section 8.2): the StickS3 runs the
Diag image, paired, Link up, default Muse avatar.

## 2. Diff summary (VERIFIED)

Commands: `git log --oneline main..feat/jellii-unleashed`,
`git diff --stat main..feat/jellii-unleashed`, `git diff --quiet main HEAD -- <v1 paths>`.

`main` = `origin/main` = `32256b6d291fe0a75f5f39d29a1cc7cb1cc4632f`
(unchanged). The branch has no upstream and no remote configured
(`git config --get branch.feat/jellii-unleashed.remote` returns nothing).
Nothing was pushed.

| SHA | Date (+08:00) | Subject (shortened) |
|---|---|---|
| `de3ecec` | 2026-12-13 12:57 | G0 foundation audit, device baseline and toolchain record |
| `31bcce3` | 2026-12-13 15:19 | Deterministic v2 build entry, feature gates off, wired diagnostic snapshot |
| `b53202c` | 2026-12-13 21:01 | Phase A host C tests and read-only v1 serial baseline |
| `867fd0a` | 2026-12-13 22:05 | Phase A2 owner-assisted v1 capture (Link blocked: unpaired; PTT blocked: no Muse token) |
| `e600c80` | 2026-12-13 22:27 | Phase B1 fresh backup and Diag flash checks (flash blocked by tool safety layer) |
| `c38a9ae` | 2026-12-13 22:53 | Phase B1 Diag image verified and booted (owner flash) |
| `fb41cce` | 2026-12-14 01:09 | Phase B2 pairing, Link and PTT capture |
| `726b685` | 2026-12-14 01:25 | Phase R1 restore-test preparation |
| `5e9b457` | 2026-12-14 01:35 | Phase R2 restore of the v1 backup |
| `bac17e2` | 2026-12-14 11:54 | Phase R3 restore of the R1 Diag paired backup; round trip PASS |

Before this report: 27 files changed, 5,786 insertions, 0 deletions. All
paths are new and under v2-only prefixes: `.kiro/specs/jellii-unleashed/`,
`components/amusant/`, `config/v2/`, `config/sdkconfig.muse-amusant-v2*`,
`docs/v2/`, `patches/v2/`, `scripts/v2/`, `tests/v2/`. This report adds
`docs/v2/gate-g0.md`.

The firmware-relevant additions:

| Path | Lines | Purpose |
|---|---:|---|
| `components/amusant/` (CMake, Kconfig, `amusant_diag*.c/.h`) | 392 | Overlay component; compiles sources only with `CONFIG_AMUSANT_DIAG` |
| `patches/v2/0001-amusant-diag-console-seam.patch` | 55 | The only SDK seam: `main/CMakeLists.txt` +1 line, gated console word in `main/muse_glue.c` |
| `config/sdkconfig.muse-amusant-v2`, `-v2-diag` | 17 | Base overlay (all Amusant off, OTA off) and Diag overlay |
| `config/v2/sources.json`, `config/v2/dependencies.lock` | 392 | Source manifest and component lock |
| `scripts/v2/Build-AmusantV2.ps1`, `scripts/v2/v2_tools.py` | 551 | v2 build entry and helper |
| `tests/v2/` | 575 | Python tooling tests, C formatter tests and runner |

**v1 unchanged (VERIFIED):** `git diff --quiet main HEAD --` over
`scripts/Build-StickS3.ps1`, `scripts/Backup-Current-Flash.ps1`, the five
`patches/sticks3-*.patch`, the three `config/sdkconfig.muse-amusant-*` v1
overlays, `.github/`, both READMEs, `NOTICE`, `LICENSE`, `licenses/`,
`docs/upstream-differences.md` and `.gitignore` exits 0. No file outside
the v2 prefixes above differs from `main`. The v1 patch blob IDs equal
those in [`foundation-audit.md`](foundation-audit.md) section 3.

> **Historical snapshot (note added 2026-12-18, PR 1 review round 1).** The two paragraphs above describe the
> pre-publication branch `feat/jellii-unleashed` at the G0 close-out (2026-12-14). They are not true of PR 1
> (`pr/v2-1-foundation`, compared with `main` at `32256b6`): that PR also changes five files at the v1 boundary,
> listed in `AGENTS.md` invariant 1: `.github/workflows/build-sticks3.yml` (`paths-ignore` for v2 paths plus the
> invariant and its expiry as a comment), `.github/workflows/docs-check.yml` (the whitespace check excludes `*.patch`),
> `README.md` and `README.zh-TW.md` (a three-line v2 note) and `.gitignore` (one added line, `__pycache__/`; `.cache/` is already ignored on `main`). It adds one new workflow,
> `.github/workflows/v2-host-tests.yml`. The v1 build inputs themselves (`scripts/Build-StickS3.ps1`,
> `patches/sticks3-*.patch`, the v1 `config/sdkconfig.muse-amusant-*` overlays) are unchanged, and no v1 source file
> differs from `main`.

Uncommitted when this report was written: `.kiro/specs/jellii-unleashed/tasks.md`
and `tasks.meta.json` (task status marks), and untracked
`scripts/v2/__pycache__/`, `tests/v2/__pycache__/` from test runs.

**G0 close-out (2026-12-14, after the independent review).** Four further
local commits: (1) review fixes 1-5 with tests, and `__pycache__/` added to
`.gitignore` (owner-approved; this is the only change to a file that
existed on `main`); (2) the restore tools moved to `scripts/v2/restore/`;
(3) these docs and [`gate-g0-review.md`](gate-g0-review.md); (4) the task
status marks in `tasks.md` and `tasks.meta.json` (owner decision 6). The
v1 build files listed above are still unchanged.

## 3. Exact commands and configuration

### 3.1 Source pins (VERIFIED, [`build-baseline.md`](build-baseline.md) sections 2 and 4)

| Input | Pin |
|---|---|
| Muse Gadget SDK candidate | `6649734181e019e242607db6569e344e70c6f59a` (direct descendant of the v1 pin `55cbf482`, 257 commits ahead; [`foundation-audit.md`](foundation-audit.md) section 3) |
| ESP-IDF | v6.0.3, commit `76f5dedd9950a3012fee8fb7d5586df21fc67802` (equals the upstream CI pin at the candidate) |
| Target / board defaults | `esp32s3`; `sdkconfig.defaults;devices/sdkconfig.muse;devices/sdkconfig.muse-m5stack-sticks3` (same as the upstream CI matrix entry) |
| Manifest | `config/v2/sources.json` (SDK URL and commit, IDF version and commit, build dir, variants, overlay, seam patches) |
| Seam patch | `patches/v2/0001-amusant-diag-console-seam.patch`, LF SHA-256 `1acc5772be7fc7b54c0b317a626090e70a8b0b31080e952f0b7577b9dec2f5e8` (checked by the script before use) |
| Component lock | `config/v2/dependencies.lock`, LF SHA-256 `88b8e37b76d042bc22aa3c9c4895357bdc2c8e06bb38a19374d13def87747655` (all three variants resolved to it) |
| Partition CSV | `partitions_muse_8mb.csv`, SHA-256 `2a9dc804c86705fe01bfef4f56b51ae7221ddc6b53622df853a94ede1fcb8009` (unchanged from upstream) |

### 3.2 Variants and configuration hashes (VERIFIED, [`build-baseline.md`](build-baseline.md) section 4)

| Variant | Extra overlays | Normalized `sdkconfig` SHA-256 | Raw `sdkconfig` SHA-256 |
|---|---|---|---|
| `Upstream` | none (unmodified candidate) | `ba087ba746591ad196896defd115069048c55d79bb441100840a0e9b80da1724` | `ecde9a9054a60597194929d1ba97139d910d9b1afb5642640292630f71218a3b` |
| `FeatureOff` | `config/sdkconfig.muse-amusant-v2` | `b18257c7c433bdd25c4da8d12f27edc28da7f29ab62717f08850939b451aff23` | `734b89e701bf6b222358b9b138ea7f33a0baff814da82065ee1be97bdfdc69be` |
| `Diag` | `config/sdkconfig.muse-amusant-v2` + `config/sdkconfig.muse-amusant-v2-diag` | `0ff536b5aeda119b27dae346875546ac47183671e8b01f8db2b5eb5753eab514` | `9626a1ebeb99487e889a0763b2e301fb753233bab45b7c325e7691648c7e7bd3` |

The only settings that differ Upstream -> FeatureOff are
`CONFIG_AMUSANT` (absent -> `n`), `CONFIG_HOMEHUB_OTA_ENABLED` (`y` -> `n`,
owner-approved: OTA stays off in v2) and `CONFIG_HOMEHUB_OTA_BOOT` (absent,
depends on OTA). Diag adds `CONFIG_AMUSANT=y`, `CONFIG_AMUSANT_DIAG=y`.

### 3.3 Activation and build (VERIFIED, [`toolchain.md`](toolchain.md) section 3, [`build-baseline.md`](build-baseline.md) section 4)

In a fresh `powershell.exe -NoProfile` (per session; nothing persistent):

```powershell
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
. C:\esp\v6.0.3\esp-idf\export.ps1
.\scripts\v2\Build-AmusantV2.ps1 -Variant Upstream    # or FeatureOff (default), Diag
# optional switches: -PrepareOnly (prepare the SDK tree only), -NoCcache
```

The script prepares `.cache/v2/sdk` (shallow fetch of the exact commit,
`core.autocrlf=false` per invocation), LF-normalizes and hash-checks the seam
patch, applies it idempotently, materializes `components/amusant/`, copies
the lock, wipes `esp32/build-amusant-v2` when the configuration fingerprint
changes, then runs
`idf.py -B build-amusant-v2 -DIDF_TARGET=esp32s3 -DSDKCONFIG=build-amusant-v2/sdkconfig -DSDKCONFIG_DEFAULTS=<defaults> --ccache build`,
`idf.py size` and `size-components`, and `v2_tools.py check-config`. It
never flashes. Since the G0 close-out it also fails on: an SDK tree that is
not byte-identical to HEAD plus the applied seam patches (or holds
untracked files outside the overlay), a dirty ESP-IDF checkout, a missing
`xtensa-esp32s3-elf-nm`, a rewritten lock, a missing or invalid signature
sector, WAMR or BLE HID symbols, and Amusant code in the wrong variant
([`build-baseline.md`](build-baseline.md) sections 2 and 4). Evidence goes to the ignored `.cache/v2/evidence/<variant>/`.

### 3.4 Device commands

All device commands and their exact arguments are in the phase records:
read-only probe and first backup ([`device-baseline.md`](device-baseline.md)
section 2), Diag flash and verify ([`serial-baseline-diag.md`](serial-baseline-diag.md)
sections 1, 4.1 and 4.3), R1 backup and the owner restore script
([`restore-test.md`](restore-test.md) sections 1, 5 and 6). Since phase B1,
esptool runs with `--after watchdog-reset` (owner-approved), because the
default RTS reset left the chip in ROM download mode
([`serial-baseline-v1.md`](serial-baseline-v1.md) section 2).

### 3.5 Tests re-run for this report (VERIFIED, 2026-12-14 about 11:58)

| Test | Command | Result |
|---|---|---|
| Python tooling and feature-off checks | `python -m unittest discover -s tests/v2 -p "test_*.py"` | PASS: 29 tests, OK, exit 0 |
| C formatter tests | `$env:PATH = "C:\tools\winlibs-mingw64\mingw64\bin;" + $env:PATH; python tests/v2/run_host_c_tests.py` | PASS: gcc 16.2.0, `-std=c11 -Wall -Wextra -Werror -Wformat=2 -O1`, 7 test functions, 59,226 checks, 0 failures; printed "worst case" 426 B of 448, but that input was not the true worst case (435 B, see the close-out rows); exit 0 |
| Close-out: Python (after review fixes 1-5) | same command, `-v` | PASS: 52 tests, OK, 2 skipped with reason (Upstream and FeatureOff signature CRC/digest: their evidence predates report schema 2 and was not rebuilt) |
| Close-out: C | same command | PASS: 10 test functions, 59,305 checks, 0 failures; true worst-case snapshot **435 B** of 448, asserted exactly |
| Close-out: Diag rebuild | `Build-AmusantV2.ps1 -Variant Diag` | PASS with the stricter checks; signed 2,297,856 B, SHA-256 `0e003e94...a87c61` ([`build-baseline.md`](build-baseline.md) section 4, close-out rebuild). Not flashed; the device runs the earlier Diag image `880a36ee...` |
| Firmware builds | not re-run (doc-only task) | Results from [`build-baseline.md`](build-baseline.md) section 4: all three PASS |
| v1 Python regressions in `tests/` | not run | NOT RUN (v1 unchanged; need a v1-pin SDK checkout) |

The rows above are historical G0 close-out results (29 and 52 tests, 435 B); the figures for the PR 1 head are in section 13.3.

## 4. Signed binary and partition budget (VERIFIED)

Sources: [`build-baseline.md`](build-baseline.md) section 4,
[`serial-baseline-diag.md`](serial-baseline-diag.md) section 7,
[`device-baseline.md`](device-baseline.md) section 5.

| Item | Upstream | FeatureOff | Diag |
|---|---:|---:|---:|
| Signed `muse-gadget.bin` | 2,297,856 B (`0x231000`) | 2,297,856 B | 2,297,856 B |
| Unsigned image | 2,293,760 B | 2,293,760 B | 2,293,760 B |
| `idf.py size` total image size | 2,269,929 B | 2,258,709 B | 2,260,405 B |
| `ota_0` slot | 4,063,232 B (`0x3E0000`, 3,968 KiB) | same | same |
| Free in slot (signed) | 1,765,376 B = 1,724.0 KiB (43.4%) | same | same |
| Headroom over the 512 KiB target | 1,241,088 B (1,212 KiB) | same | same |
| DIRAM static use | 174,365 B | 174,349 B | 174,349 B |
| `muse-gadget.bin` SHA-256 | `b59ea776...ee0c74` | `fb96765b...a5637e` | `880a36ee...edfe9` |

- Largest signed image that still meets the 512 KiB free target:
  3,538,944 B (3,456 KiB). The design's initial G1-G2 planning envelope
  (288 KiB) fits inside the current headroom.
- The signed size does not move for small changes: the image is padded to
  a 64 KiB boundary before the 4 KiB signature sector. Diag costs +1,696 B
  of total image size over FeatureOff and no signed bytes.
- On the device the Diag snapshot reports `app.len` 2,293,760 B and
  `app.free` 1,769,472 B: the length excludes the signature sector.
  VERIFIED in ESP-IDF v6.0.3 source (`esp_image_get_metadata()` reports the
  unsigned length; only the verify path adds the signature), so the
  flashed image's `app.free` is 4,096 B too high. Fixed in the G0
  close-out: the snapshot now reports the signed length (2,297,856 B,
  `free` 1,765,376 B, equal to the build report); host-tested, built, not
  yet run on the device ([`build-baseline.md`](build-baseline.md) section 6).
- HISTORICAL context only: the v1 integrated CI image was 3,215,360 B and
  the image found on the device 3,211,264 B; different revision and
  configuration, so not a cost of the v1 patches.
- Partition table: the device's table at `0x10000` is byte-identical to the
  build's `partition-table.bin` (SHA-256 `67b8fece...5340b2`) and unchanged
  by every write in G0 ([`restore-test.md`](restore-test.md) section 2).
  Dual OTA layout kept; no repartitioning.

**Signing:** upstream `sdkconfig.defaults` enables
`SECURE_SIGNED_APPS_NO_SECURE_BOOT` with the RSA scheme and signs with the
SDK repository's shared development key (`dev_signing_key.pem`). Secure
Boot is off in the build (`CONFIG_SECURE_BOOT=n`) and on the device (eFuse,
[`device-baseline.md`](device-baseline.md) section 4); flash encryption is
off. The bootloader does **not** verify the app signature at boot
(`SECURE_SIGNED_ON_BOOT_NO_SECURE_BOOT` requires the ECDSA scheme); only
the firmware's OTA path checks it, and OTA is off in v2
([`serial-baseline-diag.md`](serial-baseline-diag.md) section 3). No eFuse
change was made or is needed.

## 5. Toolchain (VERIFIED, [`toolchain.md`](toolchain.md))

| Tool | Version | Note |
|---|---|---|
| ESP-IDF | v6.0.3, commit `76f5dedd` | `C:\esp\v6.0.3\esp-idf`; tools in `%USERPROFILE%\.espressif`; owner-approved install |
| Xtensa GCC | 15.2.0 (`esp-15.2.0_20251204`) | matches IDF `tools.json` |
| CMake / Ninja | 4.0.3 / 1.12.1 | IDF-managed |
| Python | 3.13.15 | IDF venv `idf6.0_py3.13_env` |
| esptool | 5.7.0 (IDF venv) for phases B1-R3; 5.4.0 (PlatformIO) for the first read-only probe | |
| espefuse | 5.4.0 in the ignored `.cache/v2-audit/efuse-venv` (read-only `summary` only) | system installs broken by `bitstring 5.0.0` |
| Host GCC | WinLibs 16.2.0 (MinGW-w64 14.0.0, UCRT) at `C:\tools\winlibs-mingw64`, archive SHA-256 checked | owner-approved; per-session `PATH` only, never in an `idf.py` shell |
| Git | 2.55.0.windows.5, system `core.autocrlf=true` | v2 script handles CRLF itself (ADR-4); git config unchanged |
| Not installed | Node.js (Noto TC font generation), Docker (upstream host tests) | |

## 6. Baseline evidence

Images: **v1** = the image found on the device (`muse-gadget` `999.0.0`,
IDF v6.0.3, compiled 2026-11-13; source revision UNRESOLVED,
[`device-baseline.md`](device-baseline.md) section 6). **Diag** = the v2
Diag build (`1.0.0+g66497341.dirty`). All values VERIFIED from serial
captures unless marked; KiB values come from heartbeats, byte values from
`>amusant.diag` snapshots.

### 6.1 Boot timings (device ms since reset)

| Milestone | v1 phase A (power-on, after the abort restart) | v1 phase A2 (power-on) | Diag B1 (watchdog reset, reported power-on) | Diag B2 (software reset after pairing) | Diag R1 alive (watchdog reset) |
|---|---:|---:|---:|---:|---:|
| `app_main()` | 989 | 992 | not captured (first 824 ms lost) | 799 | not captured |
| `muse: ready` | 2,823 | 2,872-2,878 | 1,405 | 1,302 | 1,347 |
| Got IP | never (no network in range) | 9,602 / 13,522 | 9,655 | 1,586 (cached channel) | not logged |
| `link.register` sent / acked | never | never (unpaired) | never (unpaired) | 3,890 / 4,055 | 4,252 / 4,454 |
| First `ws=up` heartbeat | never | never | never | 7,394 | t=7 s (2nd heartbeat) |

Sources: [`serial-baseline-v1.md`](serial-baseline-v1.md) sections 3 and
9.3; [`serial-baseline-diag.md`](serial-baseline-diag.md) sections 5 and
11.4; [`restore-test.md`](restore-test.md) section 4. Boot-to-IP on a
power-on is dominated by two or three failed joins of the owner's phone
hotspot (reasons 2 and 202), about 3 s each. Battery cold power-on to Link
ready on the candidate: NOT RUN.

### 6.2 Heap

| Image and state | Internal free / largest | Internal min | DMA free / largest | DMA min | PSRAM free | Source |
|---|---|---:|---|---:|---:|---|
| v1, Wi-Fi down, BLE off (A) | 71 / 52-54 K | 7 K | 64 / 52-54 K | n/a | 3,266 K | v1 §5 |
| v1, Wi-Fi up, BLE advertising, Link down (A2, R2) | 33-34 / 16 K | 7 K | 26 / 16 K | n/a | 3,237 K | v1 §9.6; restore §7.2 |
| Diag, Wi-Fi up, BLE advertising, Link down (B1) | 40,031 / 23,552 B | 32,063 B | 32,415 / 23,552 B | 24,495 B | 4,938,188 B | diag §7 |
| Diag, Link up, idle 8.5 s (B2 snapshot a) | 37,239 / 20,480 B | 28,815 B | 29,647 / 20,480 B | 21,271 B | 3,903,836 B | diag §11.7 |
| Diag, during 5 voice turns (B2) | 36 / 20 K | 28 K | 28 / 20 K | unchanged | 3,340 K (PSRAM min 3,406,544 B) | diag §11.8 |
| Diag, Link up, idle 473 s, after PTT (B2 snapshot b) | 37,115 / 20,480 B | 28,815 B | 29,523 / 20,480 B | 21,271 B | 3,903,468 B | diag §11.7 |
| Diag, Link up after R1 reads and after R3 restore | 36 / 20 K | 28 K | 28 / 20 K | n/a | 3,813 K | restore §4, §8.2 |

- **Link DMA reserve** (16 KiB total free DMA plus 2 KiB largest DMA block,
  `noise_tunnel_internal.h:90`, `noise_tunnel.cpp:48-74`): the lowest total
  free DMA since boot with Link up is 21,271 B, 4,887 B above the reserve;
  the largest DMA block was 20,480 B in every sample. PASS. The smallest
  largest-block value over time has no counter: NOT RUN.
- **Connected-idle DMA target (32 KiB = 32,768 B):** 29,647 B and 29,523 B
  in the two Link-up snapshots, 28 K in every Link-up heartbeat. **Missed by
  3,121-3,245 B.** Only the 473 s sample (29,523 B) counts as stable
  connected idle; the 8.5 s sample was taken just after Link came up. The
  three-repeat idle method of [`build-baseline.md`](build-baseline.md)
  section 6 was not run, so there is no noise band. Both samples are below
  32,768 B, so the FAIL stands either way. The Diag image is the unmodified
  candidate plus OTA off and an on-demand console word, so the shortfall
  comes from the upstream baseline, not from Amusant code (INFERRED: neither
  the Upstream nor the FeatureOff image ran on hardware; the inference rests
  on equal static DIRAM and the on-demand design). The owner accepted the
  measured baseline as the G1 reference (section 12.3); the 32 KiB target is
  unchanged.
- The v1 internal minimum of 7 K does not occur on the candidate (28-32 K).
  No v1 figure with Link up exists, because v1 never reached Link.
- PSRAM installed 8 MB (eFuse); runtime free about 4.8 MB with Link down
  and 3.8 MB with Link up on Diag, 3.2 MB on v1.
- Idle drift with Link up over 464 s: internal and DMA -124 B, PSRAM
  -368 B, minima unchanged. Two samples; not a leak test.

### 6.3 Registration, Link and PTT

| Item | v1 | Diag |
|---|---|---|
| `link.register` size | NOT RUN, BLOCKED: device unpaired, no device credentials | **2,821 B** (`strlen` of the serialized JSON), acked 165 ms after sending; 34% of the 8,192 B limit, 4,347 B under the 7,168 B target (B2 §11.5; also 2,821 B in R1) |
| Credentials to Link up | BLOCKED | 8.1 s including the pairing restart |
| Reset to register ack | BLOCKED | 4,055 ms (software reset), 4,454 ms (watchdog reset) |
| Link stability | BLOCKED | 106 `ws=up` heartbeats over 525 s (B2), 24 over 115 s (R3); no drop |
| Link reconnect after reboot without re-pairing | BLOCKED | PASS after R1 and after the R3 restore (`setup=done`, `ws=up`) |
| Link reconnect after Wi-Fi or server loss | BLOCKED | NOT RUN |
| PTT voice | BLOCKED: `muse no token`; talk key logs only `PTT down/up` | **5 turns** without errors; `PTT up` to reply audio 2,956-7,319 ms (first turn slowest); request ack 360-702 ms after send; 2 replies played to the end, 3 interrupted on purpose by the next press |
| Tunnel traffic | n/a | 0 bytes in every capture (not exercised) |
| `device.guide` | not measured | source `main/guide.md` 2,380 B; Windows-built copy 2,081 B with CRLF line ends (both under 4,096 B; [`build-baseline.md`](build-baseline.md) section 9 item 5) |

### 6.4 Errors and board-init abort

| Observation | v1 | Diag |
|---|---|---|
| Board-init abort (`pmic read 13`, `ESP_ERR_INVALID_RESPONSE` at `board->init()`, automatic restart) | 3 of 5 observed power-ons (3/3 phase A, 0/2 phase A2) | 0 in 3 boots with evidence (B1 watchdog reset, B2 software reset, R1 watchdog reset). None was a battery power cycle, so cold-boot behaviour is NOT RUN |
| `E` lines during idle | 0; one `sleep: Incorrect wakeup source (4)` at a power-off | 0 in B1, B2, R1, R3 |
| Panics, watchdog, brownout, unplanned restarts | 0 | 0; one intentional restart after pairing (`restarting (setup)`) |
| OTA verify | `running image not validated` at about 300 s (Link never up); no rollback | `OTA image validated (control WS up)` 72 ms after the register ack |
| Warnings of note | none new | `device token maintenance blocked; another setup operation is active` at boot; whether it reruns is UNRESOLVED |

## 7. Patch disposition and risk register

### 7.1 Proposed disposition of the five v1 patches on the candidate

All five fail `git apply --check` on `66497341` (VERIFIED,
[`foundation-audit.md`](foundation-audit.md) section 5); none can be carried
mechanically. Proposals for task 10, for owner acceptance; nothing is
ported in G0.

| Patch | G0 evidence | Proposed disposition |
|---|---|---|
| `sticks3-lazy-ble.patch` | Candidate (#447) without it: internal min 28,815 B (v1: 7 K), DMA min 21,271 B with Link up; but connected-idle DMA misses the 32 KiB target | Do not retire yet. Same-revision A/B in task 10 (candidate vs minimal lazy-BLE init) with pairing, reconnect, Link, PTT and DMA figures; a minimal port is one way to recover the DMA shortfall |
| `sticks3-noto-tc.patch` | Fails at `fonts/README.md:39`, `muse_ui.c:566`; Node.js needed to generate the font is not installed | Rework (port the selectable font, keep pinned source and OFL licence); needed for requirement 5.5 in G2 |
| `sticks3-elevenlabs.patch` | Candidate voice works keyless through the device account and plays replies (B2) | Re-evaluate; keep optional or obtain owner acceptance of the built-in reply path as the equivalent (requirement 8.5) |
| `sticks3-hedgehog-animation.patch` | Diag shows the default Muse avatar (OWNER-REPORTED), as expected without it | Rework onto the candidate avatar lifecycle (identity requirement 8.1); G2 |
| `sticks3-integration-lifecycle.patch` | Candidate handled reply interruption and turn cancel without errors (B2 §11.8) | Re-evaluate against the candidate state machine; port only the transitions still missing |

### 7.2 Risk register status

Risks R1-R12 from [`foundation-audit.md`](foundation-audit.md) section 11,
updated with G0 evidence, plus new risks R13-R17.

| ID | Risk | Status | Evidence |
|---|---|---|---|
| R1 | v1 patches fail on the candidate | OPEN | Section 7.1; task 10 |
| R2 | A v1-paired device unpairs and wipes owner data when it boots the candidate (#575 path) | OPEN, not tested | The device was already unpaired before the Diag flash, so this path was never exercised. Mitigated by backups and a demonstrated restore (section 8) |
| R3 | No local toolchain | CLOSED | ESP-IDF and host GCC installed and used. Residual: Node.js and Docker absent |
| R4 | CRLF patch copies break `git apply` | CLOSED for v2 (ADR-4) | v1 Windows builder unchanged and still affected, by owner decision |
| R5 | Unlocked PMIC read-modify-write; board-init abort when the PMIC does not answer yet | OPEN | v1 abort on 3 of 5 power-ons; candidate 0 of 3 non-cold boots. ADR-6 lock and tolerant PMIC access in task 4 |
| R6 | IR power path (EXT_5V for TX/RX, backfeed) unclear | OPEN | Task 4; K150 schematic check needed |
| R7 | Native app view pulls in WAMR-only symbols | OPEN | Task 5 feature-on link test |
| R8 | Managed components drift | CLOSED | Lock committed and reused (ADR-3) |
| R9 | Internal/DMA headroom too low for new features | OPEN, now measured | Connected-idle DMA 29,523-29,647 B, below the 32 KiB target; 4,887 B above the Link reserve at the minimum. Every G1 feature must report its DMA cost |
| R10 | Changed `model_id` on an existing registered device | REDUCED | A fresh pairing with the candidate registered and was acked (model ID from `sdkconfig`, INFERRED); migration of an already registered device untested |
| R11 | Shared I2C contention with BMI270 | OPEN | Task 8 |
| R12 | Push or PR triggers CI | CONTROLLED | No push, no remote configured for the branch |
| R13 | Restoring a paired backup fails if the server rotated or revoked the device token | OPEN | R3 reconnected 10.5 h after the backup; longer gaps untested. Do not pair while another image runs (restore §6) |
| R14 | esptool's RTS reset leaves the chip in ROM download mode | CLOSED (procedure) | `--after watchdog-reset` used since B1; app boot confirmed after each session |
| R15 | Kiro's tool safety layer refuses `write-flash` | ACCEPTED | Owner runs every write with documented commands or `Restore-Image.ps1`; Kiro verifies read-only afterwards |
| R16 | Windows-built `device.guide` has CRLF line ends | OPEN | [`build-baseline.md`](build-baseline.md) section 9 item 5; decide in task 6 |
| R17 | Boot banner prints identifiers over USB | OPEN for v1 only | v1 prints the SDK token line in clear; the candidate prints only length and a hash prefix ([`serial-baseline-diag.md`](serial-baseline-diag.md) section 5) |

## 8. Rollback prerequisites and status

### 8.1 Backups (VERIFIED; all outside the repository, local only)

Every backup was taken as two full 8 MiB reads with identical SHA-256; the
second read was deleted after comparison. Every file contains private NVS
data (Wi-Fi credentials, SDK token, device or pairing credentials, owner
data): never commit, upload or attach.

| File (in `<BACKUP_DIR>\`) | State | SHA-256 | Record |
|---|---|---|---|
| `sticks3_g0_baseline_20261213_8MB.bin` | v1, 2026-12-13 morning (paired state then UNRESOLVED) | `869497b7dddf9ca3de71d400f171837b9a9529e5658d00fc89e46639183a8a25` | device-baseline §7 |
| `sticks3_g0_unpaired_20261213-2221_8MB.bin` | v1, unpaired, before the Diag flash | `491e25fac06bf128c2fc7544d4eeeb6d2b0d61ea54ceb105faacab694c5e4842` | diag §1 |
| `sticks3_g0_diag_paired_20261214-0117_8MB.bin` | Diag, paired, Link up (R1) | `43d564ef01b13d528766d28049e3bd1df684330a120cc820c8201062b1cbccb0` | restore §1 |

The owner skipped a backup immediately before pairing the Diag image
(OWNER-REPORTED decision); the R1 backup was taken after pairing.

### 8.2 Restore status: round trip PASS

| Phase | Who | Result |
|---|---|---|
| R1 | Kiro (read-only) | Backup, image sanity checks of both images, restore-script dry runs (including a negative SHA-256 test): PASS |
| R2 | Owner write | v1 backup of 2026-12-13 22:21 written over the whole 8 MiB; `verify-flash` of the whole flash: digest matched; v1 booted (v1 heap fingerprint, unpaired, Wi-Fi up, no restart). Hedgehog avatar OWNER-REPORTED. PASS |
| R3 | Owner write | R1 backup written and fully verified; Diag booted, `setup=done`, Link `ws=up` without re-pairing, Diag Link-up heap fingerprint, 0 errors. Default avatar OWNER-REPORTED. PASS |

Details: [`restore-test.md`](restore-test.md) sections 7, 8 and 10.

### 8.3 Procedure

Owner command (close every serial listener first; the script asks for a
typed `WRITE`):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\v2\restore\Restore-Image.ps1 -Image <backup.bin> -ExpectedSha256 <sha256> -IdentityFile <BACKUP_DIR>\device-identity.json
```

The script and its `check_image.py` are committed under
`scripts/v2/restore/` since the G0 close-out (review issue 6). R1-R3 ran
the same logic from the git-ignored `.cache/v2/evidence/restore/`, where
the logs stay ([`restore-test.md`](restore-test.md) section 5.1). The
script checks size, SHA-256 and image structure, refuses
if a port holder is running, writes `0x0` with `--flash-mode keep
--flash-freq keep --flash-size keep --after no-reset`, verifies the whole
8 MiB while the chip is still in the ROM loader, then boots the image with
a watchdog reset ([`restore-test.md`](restore-test.md) section 5).

### 8.4 Caveats

- The firmware writes NVS at every boot (PHY calibration, boot records), so
  the device stops matching a backup byte for byte right after it boots.
  This is expected and not a failed restore.
- Writing a backup overwrites NVS. Anything stored after that backup was
  taken (pairing, settings) is lost.
- A paired backup depends on server-side credentials staying valid (R13).
  Pairing the device while a different image runs probably invalidates the
  other backup's credentials (INFERRED).
- An app-only write to `ota_0` does not undo NVS changes; only the
  whole-flash write does.
- The flash was always restored over USB-Serial/JTAG with serial download
  mode enabled (eFuse); a future eFuse change would invalidate this
  procedure. None is planned.
- Source rollback: `main` at `32256b6d` is unchanged; deleting the local
  branch reverts the Git side (owner decision).

## 9. Re-pair migration

What happened (VERIFIED from logs unless marked):

1. Phase A (20:49-20:57): v1 booted as paired (`setup=done`, BLE off),
   but Wi-Fi never found its saved network.
2. Between 20:57 and 21:24 the device became unpaired (`no device
   credentials in NVS`). Nothing was listening; the cause is UNRESOLVED.
   Kiro wrote nothing to the device in that window.
3. Diag flash (B1): NVS kept, no owner-data wipe, settings, Wi-Fi
   credentials and SDK token kept; still unpaired. The node ID prefix
   changed from `homelink-` to `gadget-` because no stored node ID existed
   (candidate `main/identity.c`, #575). BLE name format unchanged.
4. Pairing in the Muse App (B2, OWNER-RUN): confirm with the front key,
   credentials over BLE, then the owner-change cleanup reset the Muse
   server, VM, device token and Developer mode to defaults and erased
   non-kept NVS keys, which reset the settings to source defaults (mic
   30 dB, brightness 100, sleep 120 s; before: 18 dB, 75, 60 s). One
   intentional restart, then Link up.
5. The registration with the candidate model ID was acked by the server.

Expected behaviour for future users of a v2 image (INFERRED from the
candidate source and the above; the v1-paired path was not tested):

- A device that is unpaired, or that has no stored node ID or proof key
  (pre-#575 setups), must be paired again in the Muse App after the first
  candidate boot.
- Pairing runs the owner-change cleanup: device settings return to
  defaults, and the hedgehog avatar and the other v1 patch features are
  absent until task 10 ports them.
- Restoring a v1 backup afterwards brings back v1 and its NVS, but the
  server-side pairing of the v1 state may no longer be valid (R13).

## 10. Power, missing hardware, server-side voice limits, capability checks

### 10.1 Power method and measurement

Power: battery with USB connected to the workstation throughout
(OWNER-REPORTED). A power cycle on this device is the menu `Power off`
(confirmed with the talk key) followed by the power button; unplugging USB
does not power it off. No current meter or bench supply was available, so
no current or power figure exists. Display brightness and sleep settings
are recorded per capture (75/60 s before pairing, 100/120 s after).
Requirement 2.6 power acceptance: NOT RUN.

### 10.2 Missing hardware and measurements

| Item | Status |
|---|---|
| Current/power meter | not available; NOT RUN |
| Battery cold power-cycle on the candidate (board-init abort R5, power-on to Link ready) | NOT RUN |
| Link reconnect after Wi-Fi or server loss | NOT RUN |
| v1 Link registration, Link-up heap and PTT | BLOCKED (unpaired, no Muse token); pairing v1 would risk the R1 backup (R13) |
| Smallest largest DMA block over time | NOT RUN (no counter) |
| Heap during the 4.6 s from credentials to the pairing restart | NOT RUN |
| Tunnel traffic | not exercised (0 bytes) |
| STT and reply quality as heard by the owner | not reported, NOT RUN |
| IR remote, test receiver, K150 schematic for EXT_5V | not needed for G0; required before G1 hardware tests |

### 10.3 Server-side voice limits

- v1 image: the talk key did nothing beyond `PTT down/up` because the Muse
  voice token was not provisioned (`muse no token`); the screen asked to
  set up Muse first (OWNER-REPORTED). Link was also down.
- Diag image: the settings line still says `muse no token`, but the chat
  session connects `via device account, keyless`, and five voice turns
  worked, the longest a 13.3 s recording (566,856 B request). No
  server-side rejection, length limit or rate limit was observed in those
  five turns; none was probed.
- Realtime voice admission (upstream #310) is server-dependent and was not
  tested in G0. G0-G3 keep the voice-note path and do not change server
  admission or identity.

### 10.4 Observed against assumed capability and allocator checks

| Check | Status |
|---|---|
| Link reserve uses total free DMA (`heap_caps_get_free_size(MALLOC_CAP_DMA)`) >= 16 KiB plus a 2 KiB largest-block floor | VERIFIED in source; runtime minimum 21,271 B VERIFIED |
| Diagnostic caps: internal = `MALLOC_CAP_INTERNAL \| MALLOC_CAP_8BIT`, DMA = `MALLOC_CAP_DMA`, PSRAM = `MALLOC_CAP_SPIRAM`; min = `heap_caps_get_minimum_free_size` since boot | VERIFIED in `components/amusant/amusant_diag.c` lines 30-74; snapshot values agree with heartbeats on the device |
| Heartbeat field meanings (`int=free/largest min=`, `dma=`, `psram=`) | VERIFIED in candidate source; ASSUMED the same on v1 |
| Registration measurement = `strlen` of the serialized `link.register` JSON | VERIFIED in source and log (`sent link.register (N bytes)`); the `link.register: N bytes` line exists only with `MUSE_WASM_APPS` |
| `SPIRAM_MALLOC_ALWAYSINTERNAL=1024` and PSRAM setup-task stacks (#447) | VERIFIED in the board overlay; their share of the candidate's headroom is INFERRED, not isolated |
| `app.len` excludes the signature sector (flashed Diag image) | VERIFIED in ESP-IDF v6.0.3 `esp_image_format.c` and by the 4,096 B difference; fixed in the close-out build (signed length), not yet on the device |
| Voice audio streamed while recording rather than buffered whole | INFERRED from PSRAM dip vs request size |
| Model ID sent in the registration | INFERRED from `sdkconfig`; not observed on the wire |
| Installed PSRAM 8 MB, flash 8 MB | VERIFIED (eFuse and flash ID) |

## 11. PASS / FAIL / BLOCKED / NOT RUN matrix

Each criterion gets one status: the worst status among the parts the G0
gate depends on (FAIL > BLOCKED > NOT RUN > PASS). Parts that passed are
listed alongside.

| Req | Criterion (short) | Status | Evidence | Not covered |
|---|---|---|---|---|
| 1.1 | Audit record; preserve uncommitted work and v1 | **PASS** | [`foundation-audit.md`](foundation-audit.md) §1-4; section 2 here (v1 diff empty) | Source revision of the v1 image on the device UNRESOLVED |
| 1.2 | Pinned upstream, deterministic overlay/patch workflow, attribution | **PASS** | Section 3.1; [`build-baseline.md`](build-baseline.md) §2, §4; `NOTICE`/licences unchanged | Images not bit-reproducible (upstream `APP_REPRODUCIBLE_BUILD=n`); sizes repeat |
| 1.3 | Feature-off keeps upstream StickS3 profile; no new tasks, registrations, init | **PASS (build + static only)** | [`build-baseline.md`](build-baseline.md) §3, §5, §8 ("PASS (build + static) / NOT RUN (runtime)"): 0 Amusant symbols, no `libamusant.a`, one documented change (OTA off) | FeatureOff image never run on hardware (Diag was); not required to show unlinked code |
| 1.4 | Local tooling; signed bin and slot reported; dual-OTA and signing intact | **PASS** | Section 4; [`build-baseline.md`](build-baseline.md) §4 | none |
| 1.5 | Flash map, image/config, backups, signing constraints, restore procedure; restore claimed only when shown | **PASS** | [`device-baseline.md`](device-baseline.md) §4-8; section 8 here; [`restore-test.md`](restore-test.md) §10 (round trip PASS) | none |
| 1.6 | Unavailable items marked BLOCKED/NOT RUN; no workaround | **PASS** | Tool-layer block of `write-flash` not retried or bypassed ([`serial-baseline-diag.md`](serial-baseline-diag.md) §4.1); the owner ran approved writes himself; no push, CI, erase or repartition | none |
| 2.1 | Bounded diagnostic interface with all listed fields | **PASS** | [`build-baseline.md`](build-baseline.md) §6-7; on device: 4 snapshots (B1 and B2), 287-289 B of 448, no identifiers ([`serial-baseline-diag.md`](serial-baseline-diag.md) §7, §11.7). True worst case 435 B of 448 (C test, close-out) | `leases` always empty until task 4. Deviation on the flashed image: `app.len`/`app.free` are the unsigned length (VERIFIED from IDF source; `free` 4,096 B too high), not the "signed app bytes" of 2.1. Fixed in the close-out build (signed length, host-tested); on-device check of the fix NOT RUN (no reflash approved) |
| 2.2 | Before/after/peak metrics for boot, pairing/reconnect, idle, PTT | **BLOCKED (gap accepted by the owner)** | PASS parts: Diag boot, pairing, reboot reconnect, Link-up idle, PTT (section 6) | BLOCKED: v1 Link and PTT. NOT RUN: cold power-on to Link, reconnect after loss, heap in the pre-restart gap, FeatureOff vs Diag on hardware |
| 2.3 | Link reserve preserved and verified; >= 512 KiB slot free; >= 32 KiB DMA at connected idle; flag misses | **FAIL-accepted** | PASS parts: reserve verified in source and at runtime (min 21,271 B); slot 1,724 KiB free | DMA at stable connected idle 29,523 B < 32,768 B (29,647 B just after Link up); owner accepted it as the G1 reference, target unchanged (section 12.3) |
| 2.4 | Failed lease/admission returns stable error, releases, keeps Muse | **NOT RUN** | No lease or admission code exists yet (task 4) | all |
| 2.5 | Release on exit/cancel; 30-cycle soak | **NOT RUN** | No feature with transient resources yet (tasks 4-5) | all |
| 2.6 | Power comparison with method and uncertainty; unused modules off | **NOT RUN** | Power method recorded (section 10.1); unused modules off by default (static, Kconfig) | No meter: no current figure |
| 2.7 | Measured registration within 8,192 B, target <= 7,168 B | **PASS** | 2,821 B, acked ([`serial-baseline-diag.md`](serial-baseline-diag.md) §11.5; [`restore-test.md`](restore-test.md) §4) | No feature extends `link.register` yet |
| 10.4 | No unauthorized external writes, permissions, upgrades, actuation or release; ask before flash/push/CI | **PASS (approvals OWNER-REPORTED)** | Owner approved each install, flash, restore and pairing in chat (list in section 12.1; the repository cannot reproduce those approvals); only local commits; dependencies from the pinned lock | none |
| 10.5 | Checkpoint provides diff, commands, redacted output, traceability, risks, rollback, statuses; independent review | **PASS** | This report (sections 2-11); independent review [`gate-g0-review.md`](gate-g0-review.md), APPROVE FOR G1 WITH CONDITIONS (section 13) | Conditions tracked in section 13 |

**Counts (close-out):** PASS 10 (1.1, 1.2, 1.3, 1.4, 1.5, 1.6, 2.1, 2.7,
10.4, 10.5); FAIL 1 (2.3, FAIL-accepted); BLOCKED 1 (2.2, accepted); NOT
RUN 3 (2.4, 2.5, 2.6). Before the review: 9 PASS, 1 FAIL, 1 BLOCKED,
4 NOT RUN (10.5 was NOT RUN).

Requirement 10.1 (no secrets) is not in this gate's list but was checked
for this report: section 14.

## 12. Owner decisions and open items before G1

### 12.1 Owner decisions already given (OWNER-REPORTED, in chat)

Read-only device operations; ESP-IDF v6.0.3 install; portable MinGW-w64
install; the v2 CRLF fix only inside the v2 build script, no
`.gitattributes`; OTA off in v2; local commits only, never push; flashing
the Diag image; esptool `--after watchdog-reset`; pairing the Diag image
with the Muse App without a backup immediately before it; the round-trip
restore test. The owner ran every flash write himself (Diag flash, R2, R3).

### 12.2 Needed before G1

1. **Independent review** of G0 (section 13). Not replaceable by this
   self-review (requirement 10.5).
2. **Owner approval for G1**, with any limitations recorded, for example
   "offline code work only; no flash without a separate approval".
Status at the close-out: items 1-4 and 9 decided (sections 12.3 and 13);
item 8 done for the three owner-approved paths outside the repository
(section 12.4).

3. **2.3 DMA shortfall:** connected-idle DMA is 29,523-29,647 B against the
   32 KiB target, inherited from the upstream baseline (INFERRED, section
   6.2). Options: accept
   the measured baseline as the G1 reference and require each G1 feature
   to report its DMA delta and keep the Link reserve; or require recovery
   first (for example the lazy-BLE A/B of task 10). The target is not
   relaxed without this decision.
4. **2.2 v1 Link/PTT baseline (BLOCKED):** accept the Diag figures as the
   baseline, or pair v1 for a measurement (risk R13 to the R1 backup;
   fresh backup first).
5. **Accept the ADRs** in [`foundation-audit.md`](foundation-audit.md)
   section 10 (ADR-1 candidate pin through ADR-8 worktree), in particular
   ADR-2 (overlay plus seam patches, cache `.cache/v2/sdk`).
6. **Remaining items from foundation-audit section 14:** Node.js and
   Docker (not installed; Node.js needed for Noto TC in task 10); keep or
   delete the `.cache/v2-audit/` loose copies; source revision of the v1
   image (UNRESOLVED); whether to hash `backups\kai-h0.2-known-good\`; IR
   power topology from the K150 schematic and a bare-device first bench
   (needed for task 4); acceptance of re-pairing on future candidate
   flashes (section 9).
7. **Cause of the unpairing** between 20:57 and 21:24 on 2026-12-13
   (question to the owner, [`serial-baseline-v1.md`](serial-baseline-v1.md)
   section 9.2).
8. **Cleanup** (none done): `.cache/v2-audit/` including `efuse-venv`;
   `.cache/v2/` (SDK checkout, ccache, build output, several GB; its
   `evidence/` holds raw serial logs with identifiers and must stay
   private); `%USERPROFILE%\.espressif\dist` (1.49 GB of extracted
   archives); `C:\tools\_downloads` (about 274 MB); `C:\esp\scratch`;
   untracked `__pycache__/` directories.
9. **Commit the task status marks** in `tasks.md` and `tasks.meta.json`,
   or leave them uncommitted.
10. **Fresh backup policy:** the device's NVS has changed since R3 (normal
    boot writes). Any later flash needs a fresh double-read backup first.
11. Optional: restore the owner's preferred settings (mic gain,
    brightness, sleep) changed by the pairing cleanup.

### 12.3 Owner decision record (OWNER DECISION)

Given in chat on 2026-12-14 as "照建議" (accept the recommendations) after
the independent review; recorded here by Kiro (OWNER-REPORTED channel).

| # | Decision | Value |
|---|---|---|
| 1 | 2.3 DMA shortfall | Accepted as the inherited upstream baseline (attribution INFERRED, section 6.2). Reference: Link-up stable idle DMA free **29,523 B** (473 s sample, B2 snapshot b). Every G1+ feature reports its DMA free, largest-block and minimum delta against this reference. DMA free must never go below the 16 KiB Link reserve (plus the 2 KiB largest-block floor). The 32 KiB target is unchanged; status **FAIL-accepted** |
| 2 | 2.2 v1 Link/PTT gap | Accepted; the Diag figures (section 6) are the baseline. v1 is not paired for a measurement |
| 3 | Review should-fix items 1-5 | Fix now (done in the close-out, section 13) |
| 4 | Restore tooling | Move into the repository (done: `scripts/v2/restore/`) |
| 5 | Cleanup | Approved for `%USERPROFILE%\.espressif\dist`, `C:\tools\_downloads`, `C:\esp\scratch` only (section 12.4). Keep `.cache/v2`, `.cache/v2-audit` (incl. `efuse-venv`), `C:\esp\v6.0.3`, `C:\tools\winlibs-mingw64` |
| 6 | Task status marks | Commit `tasks.md` and `tasks.meta.json` together with the review (they hold Kiro session and execution IDs, tool metadata, not device identifiers) |
| 7 | G1 scope | **G1 approved for OFFLINE code (task 4) only.** G1 hardware steps need a separate owner approval, and first: the EXT_5V topology resolved (R6, K150 schematic); GPIO46 strapping verified; the ADR-6 PMIC lock landed before any code writes PMIC register 0x06. Before task 4 adds any Amusant console word, the BLE allow-list static test must exist (done: `BleAllowListTests`, review item 5) |

| Summary | Value |
|---|---|
| G0 local-code authorization for G1 | Accepted for G1 offline code (task 4) |
| G0 physical acceptance (with the gaps in section 11) | Pending; physical G1 acceptance pending |
| Limitations for G1 | Offline code only; no flash, PMIC write, 5 V rail or IR transmit without a separate approval and the three hardware prerequisites above |
| Date and channel | 2026-12-14, Kiro chat (OWNER-REPORTED) |

### 12.4 Cleanup done (owner decision 5)

Deleted: `%USERPROFILE%\.espressif\dist`, `C:\tools\_downloads` and
`C:\esp\scratch`, 1,843,138,509 B (about 1.72 GiB) in 959 files, after
checking that ESP-IDF, the Xtensa GCC and the WinLibs GCC still run. See
[`toolchain.md`](toolchain.md) section 9 for the details. Nothing inside the
repository, `.cache/v2` or `.cache/v2-audit` was deleted, except the two
restore tools moved into `scripts/v2/restore/`.

## 13. Independent review

**Done.** Reviewer: a separate review session started by the orchestrator,
not this report's author, reviewing `git diff main..feat/jellii-unleashed` at
`c9aa41a` (11 commits, 28 files) read-only, without device or network
access. Full report: [`gate-g0-review.md`](gate-g0-review.md).

Verdict: **APPROVED** (no blocking concerns); gate verdict **APPROVE FOR
G1 WITH CONDITIONS**. Blockers: none. The reviewer re-ran both test suites
(PASS), re-derived the evidence figures, and found no identifiers in the
diff.

### 13.1 Verdict conditions and how each is addressed

| # | Condition (review "Final verdict") | Status |
|---|---|---|
| 1 | Owner records the 2.3 and 2.2 decisions; G1 features report DMA deltas against 29,523 B and keep the Link reserve | DONE: section 12.3 decisions 1 and 2 |
| 2 | Correct the evidence: 2.1 row (`app.len` unsigned, VERIFIED from IDF source, or fix the field); worst case 435 B; INFERRED label on the DMA attribution in §12.2 item 3; evidence basis on the 1.3 and 10.4 rows | DONE: field fixed in code and the deviation recorded in the 2.1 row; 435 B in sections 3.5, 11 and [`build-baseline.md`](build-baseline.md) §6; INFERRED in §6.2 and §12.2 item 3; 1.3 "build + static only", 10.4 "approvals OWNER-REPORTED" |
| 3 | Move or preserve `Restore-Image.ps1` and `check_image.py` outside the `.cache/v2/` cleanup target before cleanup and before the G1 pre-flash review | DONE: moved to `scripts/v2/restore/` before the cleanup ([`restore-test.md`](restore-test.md) §5.1) |
| 4 | Before task 4 adds any Amusant console word: static BLE allow-list test, or a positive wired-source signal | DONE at the G0 close-out on the pre-publication tree, both: `BleAllowListTests` (**NOT RUN in PR 1**, section 13.3) and `amusant_diag_wired_source()` (calling task must be `muse_serial`) |
| 5 | Before any G1 hardware step: EXT_5V topology, GPIO46 strapping, ADR-6 PMIC lock before any write to 0x06 | OPEN: entry criteria for the G1 pre-flash review (section 12.3 decision 7) |

### 13.2 Review issues

| Issue | Resolution |
|---|---|
| 1 `app.len` excludes the signature sector | FIXED: `amusant_diag_signed_app_len()` pads to 4 KiB and adds the 4,096 B sector (RSA and ECDSA-v2 schemes; others fail to compile); C test `test_signed_app_len` (2,293,760 -> 2,297,856, `free` 1,765,376, overflow -> `null`) |
| 2 Worst-case test misses the real maximum | FIXED: worst case uses 10-digit `len`/`slot`/`free`, asserts exactly 435 B; `test_no_longer_app_combination`; docs corrected |
| 3 SDK tree guard is name-based | FIXED: `v2_tools.py check-sdk-tree` compares content against a throw-away index of HEAD plus the LF seam patches and refuses untracked files outside the overlay; runs before and after preparation; `SdkTreeGuardTests` on a scratch repository |
| 4 Link-level checks not enforced | FIXED: `report` fails on a missing/invalid signature sector (magic, version, CRC32, image digest), any WAMR or HID symbol, and Amusant code or the console word in the wrong variant; `--nm` required and checked at start; evidence tests fail without symbol counts and assert HID 0 |
| 5 Wired-only rests on a negative flag | FIXED: positive task check plus `BleAllowListTests` (NOT RUN in PR 1, section 13.3; both allow-lists parsed from the pinned SDK, console-line callers pinned, `muse_serial` name checked). Refusal path host-tested only |
| 6 Rollback script in the cleanup target | FIXED: condition 3 |
| 7 Build-entry guards undemonstrated | PARTLY: the tree-guard logic is unit-tested on a real scratch repository, and the close-out Diag rebuild exercised the fingerprint wipe (new inputs) and both guard passes. A PowerShell-level `-PrepareOnly` negative run on a scratch clone (dirty refusal, Upstream reverse, marker guard) NOT RUN at G0; partly run in PR 1 review round 2, section 13.3 |
| 8 Evidence wording | FIXED: condition 2; stable-idle note and missing three-repeat method in section 6.2 |
| 9 `__pycache__` not ignored | FIXED: `__pycache__/` in `.gitignore` (owner-approved) |
| 10 Fingerprint and lock drift | FIXED: fingerprint adds the overlay `Kconfig`, seam patch hashes and the lock; post-build lock comparison fails the build if the lock was rewritten |
| 11 IDF tree cleanliness | FIXED: `git status --porcelain --untracked-files=no` on `IDF_PATH` must be empty |
| 12 Partial reset-table asserts | FIXED: all 16 reset values asserted |
| 13 Kiro metadata committed | DECIDED: owner decision 6 (commit). The docs still contain the local profile path and `COM5`; accepted as non-identifying for a local-only branch, revisit before any push |
| 14 Sanitizing scan not reproducible | NOT DONE: the scanners stay git-ignored because they embed the private value lists; a committed generic-pattern scanner is deferred |

### 13.3 PR 1 evidence map (added 2026-12-18, review round 1; items R1-6 and the Should Fix list)
The figures in sections 3.5, 4, 11 and 13.1 are historical results of the G0 close-out on the pre-publication tree
(29 and 52 Python tests; worst-case snapshot 435 B). This section states what is true of the PR 1 head itself.
Author-local runs on Windows, clean `powershell -NoProfile`, host compiler WinLibs GCC 16.2.0
(`python tests/v2/run_host_c_tests.py` prints the compiler path and version on its first line), 2026-12-18.
| Check | Result for the PR 1 head |
|---|---|
| `python -m unittest discover -s tests/v2 -p "test_*.py" -v` | **97 tests discovered.** Without any SDK cache: 89 pass, 8 skip (the skips say "pinned SDK not fetched" or "build NOT RUN"). With a stage-matched SDK cache (pristine pinned SDK, seam 0001 and overlay applied by `Build-AmusantV2.ps1 -PrepareOnly`): 91 pass, 6 skip (the six build-evidence tests, "build NOT RUN"). With the cache and the `summary.json` files of the earlier Upstream, FeatureOff and Diag builds copied in: 95 pass, 2 skip (Upstream and FeatureOff signature CRC/digest: those summaries predate report schema 2) |
| `BleAllowListTests` (4 cases) | **NOT RUN in PR 1.** The cases are not part of this PR's tests (they check the upstream BLE allow-lists in the pinned SDK against the Amusant console words; they ran in the G0 close-out on the pre-publication tree: [`build-baseline.md`](build-baseline.md) section 7). They return with the stacked PRs. What PR 1 does run for the `amusant.diag` word: the wired-only handler check (`AmusantConsoleWordTests`), the seam-gating checks and the host C tests of `amusant_diag_wired_source()` |
| `python tests/v2/run_host_c_tests.py` | 1 test program, 10 test functions, 59,835 checks, 0 failures; **worst-case snapshot 440 B of 448** (the `ir` flag name of G1 task 4 is part of the shared formatter). The 435 B figure is the G0 close-out value and no longer what this head asserts |
| `python scripts/v2/scan_secrets.py --all` | needs the private list; exits 2 without it (R1-1). With the list: PASS. `--all --generic-only`: PASS (generic only; private list NOT RUN) |
| Firmware builds of the PR 1 head | **NOT RUN (independent PR 1 builds).** See the table and commands below |
| `compile_check.py`, `Restore-Image.ps1` on a device, `Get-DeviceIdentity.ps1` on a device | NOT RUN (need a build tree or a device; no device access in this round) |
| `Build-AmusantV2.ps1 -PrepareOnly` (Diag, FeatureOff, Upstream, Diag) with the new lock and marker | PASS on a scratch copy of the pinned SDK in a separate worktree: tree guard PASS before and after each step; a second build while the lock is held is refused; a leftover `prepare.marker` is reported and cleared after a successful preparation; a stale `build.lock` file does not block; a foreign edit in the SDK tree is refused. No firmware was built |
Firmware builds that exist (all on the pre-publication branch `feat/jellii-unleashed`; none is a build of the PR 1 head):
| Build | When (+08:00) | Source tree at build time | Seams in the tree | What it shows |
|---|---|---|---|---|
| Upstream | 2026-12-13 14:11 | working tree of task 2, committed 15:19 as `31bcce3` | none | the unmodified candidate: 2,297,856 B signed, 1,724.0 KiB free. `summary.json` is report schema 1 |
| FeatureOff | 2026-12-13 14:46 | same | 0001 | 0 `amusant_*`, 0 WAMR, 0 HID symbols; no `amusant.diag` bytes. Report schema 1 |
| Diag (task 2) | 2026-12-13 | same, flashed in phase B1 (`880a36ee...`) | 0001 | 3 `amusant_*` symbols and the word present |
| Diag (G0 close-out) | 2026-12-14 15:29:53 | `c9aa41a` plus the review fixes, committed 16:38 as `b70115d` and `acd1707` | 0001 only | the strictest check set (report schema 2): 5 `amusant_*` symbols, signature CRC and digest OK, 2,297,856 B signed, SHA-256 `0e003e94...a87c61`. The nearest build to PR 1 |
| Diag (later, G1) | 2026-12-15 00:56 | tree of the G1 IR commits (`8916d59` era) | 0001 and 0002 | not a PR 1 tree; its `summary.json` (report schema 3) is what an unrefreshed `.cache/v2/evidence/Diag` holds |
Relation to PR 1: the PR 1 Diag sources differ from the close-out tree (`b70115d`) only by one flag-name table entry (`ir`),
preprocessor-guarded `CONFIG_AMUSANT_IR` code that compiles out because PR 1 has no such symbol, and comments; patch
0001 and its hash are identical. The R1-4 changes touch build tooling (`Build-AmusantV2.ps1`, `v2_tools.py`,
`compile_check.py`), not the Diag firmware sources (`components/amusant`, patch 0001), so these builds still describe
PR 1 firmware, but the modified build scripts have been exercised only by host tests and `-PrepareOnly`, not by a full
build, until the commands below are run.
Reproduce on the PR 1 head (clean checkout, nothing is flashed):
```powershell
git rev-parse HEAD                       # record the source SHA with the results
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
. C:\esp\v6.0.3\esp-idf\export.ps1
.\scripts\v2\Build-AmusantV2.ps1 -Variant Upstream
.\scripts\v2\Build-AmusantV2.ps1 -Variant FeatureOff
.\scripts\v2\Build-AmusantV2.ps1 -Variant Diag
python -m unittest discover -s tests/v2 -p "test_*.py" -v    # the evidence tests then run instead of skipping
```
Expected: signed image fits `ota_0` with at least 512 KiB free; Upstream and FeatureOff link 0 `amusant_*`, WAMR and HID symbols
and contain no `amusant.diag` bytes; Diag links `amusant_*` symbols and contains the word. `build-info.txt` of each
build now records the repository HEAD, the Xtensa GCC, Python and ccache versions next to the SDK and IDF pins.
## 14. Sanitizing

Close-out re-check: the same two scanners and the generic regex check were
re-run over this file, [`gate-g0-review.md`](gate-g0-review.md),
[`build-baseline.md`](build-baseline.md), [`restore-test.md`](restore-test.md),
[`toolchain.md`](toolchain.md) and `scripts/v2/restore/`: 0 hits.

This report contains no MAC, node ID, BLE name suffix, SDK token or token
hash, network name, BSSID, IP address, server host name, VM, message or
session ID. Backups appear only as local paths and SHA-256 values. Checked
with `.cache/v2/evidence/serial-v1-link/redact_scan.py` and
`.cache/v2/evidence/serial-diag/scan_extra.py` (git-ignored; they print
counts only). VERIFIED: `redact_scan.py` (31 identifier values) and
`scan_extra.py` (32 values) found 0 hits in this file, and a regex check
found 0 generic MAC, IPv4, UUID, token (`mgst_`, `sdk_token=`) or node-ID
patterns.
