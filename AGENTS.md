# AGENTS.md
Rules for any agent or reviewer working on this repository. They apply to the
v2 work ("Jellii Unleashed", experimental; frozen v2 scope complete). Details and evidence:
[`docs/v2/`](docs/v2/).

PR numbers in this file are GitHub numbers. Older documents under `docs/v2/` that say "PR 1" to "PR 5" use the internal plan numbers: plan PR 1 = #2, PR 2 = #3, PR 3 = #5, PR 4 = #6, session toolkit and G1 = #8 ("PR 5" in those documents). Also: presets = #7, docs alignment = #9, external IR TX = #12, external IR RX = #13, post-PR#12 docs alignment = #14, learned long IR frames = #15.
## Invariants
1. **v1 behavior is unchanged.** Do not edit v1 files: `scripts/Build-StickS3.ps1`, `patches/*.patch`,
   `config/sdkconfig.muse-amusant-poc`, `tests/` (outside `tests/v2/`), the v1 docs and workflows.
   The only v1-boundary edits allowed are the ones the foundation PR (#2) makes, and nothing else may be added
   to this list without the owner's approval and a matching edit here:
   - `.github/workflows/build-sticks3.yml`: `paths-ignore` for the v2 paths on `pull_request` and `push`, so a
     v2-only change does not start the 90-minute v1 firmware build. A run is skipped only when every changed file
     matches; any v1 path, or a mix, triggers the workflow as before. This is safe only while the v1 build does not
     consume a v2 path (today it reads none: v1 SDK pin, `patches/*.patch`, `config/sdkconfig.muse-amusant-poc`,
     `scripts/Build-StickS3.ps1`). **Expiry:** the change that makes the v1 build read, copy, patch or test against any
     ignored path must remove or narrow that `paths-ignore` entry in the same PR. The same rule is written as a comment in
     the workflow file.
   - `.github/workflows/docs-check.yml`: the whitespace check excludes `*.patch` (a blank context line of a unified diff
     is one space by format; the v1 patches have them).
   - `README.md`, `README.zh-TW.md`: a three-line note that v2 exists and does not change the v1 build. `README.md` also
     carries a `v2: Jellii Unleashed (experimental)` section (owner-approved, docs alignment PR #9) that links to `docs/v2/`,
     and `README.zh-TW.md` carries a matching Traditional Chinese `v2: Jellii Unleashed（實驗性）` section (owner-approved,
     2026-12-27, post-PR#15 docs alignment).
   - `.gitignore`: one added line, `__pycache__/` (Python bytecode from the v2 tests and scripts). The `.cache/` entry
     for the local SDK checkout, builds and evidence already exists on `main`.
   - `.github/workflows/v2-host-tests.yml` is new and v2-owned (it is not a change to a v1 workflow).
2. **v2 lives only here:** `components/amusant/`, `patches/v2/`, `config/v2/`,
   `config/sdkconfig.muse-amusant-v2*`, `scripts/v2/`, `tests/v2/`, `tools/v2/`, `docs/v2/`,
   `.kiro/specs/jellii-unleashed/`, `.github/workflows/v2-host-tests.yml`, this file, plus the v1-boundary edits listed in invariant 1.
3. **Every feature gate defaults off** (`CONFIG_AMUSANT_*`). A build with the gates off links no feature code;
   `scripts/v2/v2_tools.py report` checks this after each build.
4. **ADR-6:** every PMIC read-modify-write runs under the board lock. The EXT_5V rail is off by default
   (`CONFIG_AMUSANT_IR_RAIL_ALLOWED` stays `n`) and is released on every path (success, error, timeout, cancel).
   A release that fails keeps the claim (the rail may still be on), latches the rail fault (no new claim until reboot) and
   is retried; the claim is dropped only after the boost is confirmed off (`tests/v2/board_rail_test.c`).
   (The board lock and the rail code are in `amusant_ir_esp.c` and seam 0002 (PR #3). Only the `BetaRail` variant (PR #6)
   sets the switch, as the second gate-session image; no other variant allows the rail, `Beta` included.
   `v2_tools.py check_config` rejects `CONFIG_AMUSANT_IR_RAIL_ALLOWED=y` in every declared variant whose overlay set does not
   itself turn it on: in a variant whose overlay turns `CONFIG_AMUSANT_IR` on, also through the must-stay-off list it derives
   from that overlay (the rail and the IRAM RMT options); in every other variant through its exact Amusant symbol set.
   `test_rail_allowed_is_rejected_in_every_variant`.)
5. **IR safety:** no raw IR timings accepted from a remote party, and no address sweep or brute force.
   Muse may only send signals the user allowed on the device. Besides NEC and built-in fixed long frames (a protocol id
   plus a fixed byte payload compiled into the `BetaRail` image), long frames learned on the device from the owner's
   remote through the device's own receiver may be stored and sent (owner-approved 2026-12-23, task 24; implemented in
   `BetaRail`, `docs/v2/ir-learn-long.md`),
   from the device menu or by an authorized Muse `ir.send` of a stored record; never remote-supplied waveforms or bytes,
   no sweeps (owner-approved changes, `docs/v2/ir-tx-presets.md`).
6. **No secrets or private identifiers** in the repo: Wi-Fi names or BSSIDs, device or account identifiers,
   keys, tokens, local usernames. Run `python scripts/v2/scan_secrets.py` (staged files) before each commit
   and `--all` for the whole tree. The scan needs the git-ignored private list
   (`.cache/v2/private-identifiers.txt`) and exits 2 without it. `--generic-only` runs the generic checks alone, says
   "private list NOT RUN" and is what CI uses. `scan-secrets: allow <reason>` waives one line and needs a reason.
7. **Hardware:** never flash, erase or change partition geometry on a device without the owner's explicit
   approval of that operation. Take and verify a fresh backup first, and keep its device-identity record
   (`scripts/v2/restore/Get-DeviceIdentity.ps1`); `Restore-Image.ps1` refuses to write to a chip that does not match it.
   The owner runs flash commands.
8. **No new toolchains or installs.** Use only the tools approved in `docs/v2/toolchain.md`. If another is needed, stop and report.
   One narrow exception (owner, 2026-12-19; `docs/v2/toolchain.md` section 10.2): the pinned Node.js, lv_font_conv,
   fonttools and Noto OTF of `scripts/v2/Prepare-NotoTcFont.ps1`, for Noto TC font generation only, installed only in
   the git-ignored `.cache/v2` and removed after the run. Each run still needs the owner's explicit approval.
9. **Any new console word** needs a wired-only check and a `BleAllowListTests` case. The `amusant.diag` word (PR #2) and the
   `amusant.ir` bench word (PR #3) have the wired-only check, host tests and a `BleAllowListTests` case
   (`tests/v2/test_v2_tooling.py`); so do the `tts.set=` and `tts.clear` words of the optional ElevenLabs path (PR #6: handled in the wired
   serial task only, checked in `tests/v2/test_companion.py`; `BleAllowListTests.test_tts_words_are_not_on_a_ble_allow_list`). `BleAllowListTests` reads the pinned SDK, so it is skipped with a reason when `.cache/v2/sdk`
   is absent (fresh clone, CI). The other IR tests (`IrRxPullUpAndSummaryTests`) read repo files only and always run.
   The `learn ext` argument of `amusant.ir` (task 23, `BetaRail` only, the external receiver on G10) sits behind the same
   wired-only check and is in `BleAllowListTests.test_no_amusant_word_is_on_a_ble_allow_list`.
10. **Review flow:** Muse assigns and aggregates reviews; Council members are read-only. Findings from a review go back
    to the maintainer (`agy-cli`) for fixes on its own branch. Do not auto-fix other people's findings or push to someone
    else's branch.
11. **One variant contract.** `config/v2/sources.json` declares the build variants and the seam patches (the `seam` group,
    0001-0006, and the `companion` group, 0007-0011), and is the only place the variant set is written.
    `Build-AmusantV2.ps1` and `Invoke-AmusantBuildAwake.ps1` read the set from it at run
    time (the build script's help text does not list variants; a refused name is answered with the manifest's variants and
    descriptions), and `scripts/v2/v2_tools.py` derives each variant's feature symbols, the pristine variant (no overlay
    component), the IR must-stay-off list (`IR_ON_MUST_BE_OFF`) and the sdkconfig values the companion variants need
    (`COMPANION_REQUIRED`) from the manifest and its overlay files. The tests derive
    the variant and patch sets the same way (every patch file is declared, every overlay file is used, every `-Variant` argument shown
    example in scripts and docs is declared); they never list them. Two places still write a variant name, and neither of them
    decides the set: the build script's default and example `-Variant FeatureOff` (checked against the manifest at run time),
    and tests that exercise one named variant (they fail with a KeyError if the manifest drops it). The companion symbol
    patterns and provisioning words in `v2_tools.py` (`SYMBOL_PATTERNS`, `COMPANION_WORDS`) name code of 0007-0011, not
    variants. A later PR adds its variants, patches, overlays, symbol rules and tests together, never earlier
    (`tests/v2/test_v2_tooling.py`, `VariantContractTests`).
12. **One build at a time.** `.cache/v2/sdk` is a single checkout that every variant patches, reverses and rebuilds.
    `Build-AmusantV2.ps1` holds an exclusive lock (`.cache/v2/build.lock`) for the whole run and keeps a
    `.cache/v2/prepare.marker` while it changes the tree; do not run two builds at once.
## Build and test
```powershell
# Python tests
python -m unittest discover -s tests/v2 -p "test_*.py"
# Host C tests (portable GCC on PATH)
$env:PATH = "C:\tools\winlibs-mingw64\mingw64\bin;$env:PATH"; python tests\v2\run_host_c_tests.py
# Secret scan: staged files, or the whole tree (needs the private list), or the generic checks only (CI)
python scripts\v2\scan_secrets.py
python scripts\v2\scan_secrets.py --all
python scripts\v2\scan_secrets.py --all --generic-only --list-allows
# Firmware (needs ESP-IDF v6.0.3, never flashes); variants are listed in config/v2/sources.json
.\scripts\v2\Build-AmusantV2.ps1 -Variant FeatureOff -PrepareOnly
.\scripts\v2\Invoke-AmusantBuildAwake.ps1 -Variant Diag
```
CI: `.github/workflows/v2-host-tests.yml` runs the Python suite, the host C tests and the generic secret scan on every PR
or push to `main` that touches a v2 path. It does not build firmware.
## Where things are
- Pins (SDK commit, ESP-IDF, patch hashes): `config/v2/sources.json`. To change a pin, update the SDK commit, the ESP-IDF
  commit and version, every affected patch's `sha256_lf` and `config/v2/dependencies.lock` in one PR, and say so in its
  description. The manifest has `schema: 1`; a schema change updates `Build-AmusantV2.ps1`, `v2_tools.py` and the
  manifest tests in that same PR (procedure: `docs/v2/build-baseline.md`, section "Changing a pin").
- Seam patches against the upstream SDK: `patches/v2/` (applied to the git-ignored `.cache/v2/sdk` by the build script).
- Build and gate evidence: `docs/v2/` (summaries) and `.cache/v2/evidence/` (raw logs, git-ignored, local only).
- Owner bench-session tools (backup, guarded flash, listen-only capture, redacted summary): `scripts/v2/session/`,
  usage in `docs/v2/session-toolkit.md`. The G1 gate record and verdict: `docs/v2/gate-g1.md`.
- Spec: `.kiro/specs/jellii-unleashed/` (requirements, design, tasks).
