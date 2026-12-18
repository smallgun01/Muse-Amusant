# AGENTS.md

Rules for any agent or reviewer working on this repository. They apply to the
v2 work ("Jellii Unleashed", experimental, in progress). Details and evidence:
[`docs/v2/`](docs/v2/).

## Invariants

1. **v1 is unchanged.** Do not edit v1 files: `scripts/Build-StickS3.ps1`, `patches/*.patch`,
   `config/sdkconfig.muse-amusant-poc`, `tests/` (outside `tests/v2/`), the v1 docs and workflows.
2. **v2 lives only here:** `components/amusant/`, `patches/v2/`, `config/v2/`,
   `config/sdkconfig.muse-amusant-v2*`, `scripts/v2/`, `tests/v2/`, `tools/v2/`, `docs/v2/`,
   `.kiro/specs/jellii-unleashed/`, and this file.
3. **Every feature gate defaults off** (`CONFIG_AMUSANT_*`). A build with the gates off links no feature code;
   `scripts/v2/v2_tools.py report` checks this after each build.
4. **ADR-6:** every PMIC read-modify-write runs under the board lock. The EXT_5V rail is off by default
   (`CONFIG_AMUSANT_IR_RAIL_ALLOWED` stays `n`) and is released on every path (success, error, timeout, cancel).
5. **IR safety:** no raw IR timings accepted from a remote party, and no address sweep or brute force.
   Muse may only send signals the user allowed on the device.
6. **No secrets or private identifiers** in the repo: Wi-Fi names or BSSIDs, device or account identifiers,
   keys, tokens, local usernames. Run `python scripts/v2/scan_secrets.py` (staged files) before each commit
   and `--all` for the whole tree.
7. **Hardware:** never flash, erase or change partition geometry on a device without the owner's explicit
   approval of that operation. Take and verify a fresh backup first. The owner runs flash commands.
8. **No new toolchains or installs.** Use only the tools approved in `docs/v2/toolchain.md`. If another is needed, stop and report.
9. **Any new console word** needs a wired-only check and a `BleAllowListTests` case.
10. **Review flow:** findings from a review go back to the maintainer (Kiro) for fixes. Do not auto-fix
    other people's findings or push to someone else's branch.

## Build and test

```powershell
# Python tests
python -m unittest discover -s tests/v2 -p "test_*.py"
# Host C tests (portable GCC on PATH)
$env:PATH = "C:\tools\winlibs-mingw64\mingw64\bin;$env:PATH"; python tests\v2\run_host_c_tests.py
# Secret scan: staged files, or the whole tree
python scripts\v2\scan_secrets.py
python scripts\v2\scan_secrets.py --all
# Firmware (needs ESP-IDF v6.0.3, never flashes); variants are listed in config/v2/sources.json
.\scripts\v2\Build-AmusantV2.ps1 -Variant FeatureOff -PrepareOnly
.\scripts\v2\Invoke-AmusantBuildAwake.ps1 -Variant Diag
```

## Where things are

- Pins (SDK commit, ESP-IDF, patch hashes): `config/v2/sources.json`.
- Seam patches against the upstream SDK: `patches/v2/` (applied to the git-ignored `.cache/v2/sdk` by the build script).
- Build and gate evidence: `docs/v2/` (summaries) and `.cache/v2/evidence/` (raw logs, git-ignored, local only).
- Spec: `.kiro/specs/jellii-unleashed/` (requirements, design, tasks).
