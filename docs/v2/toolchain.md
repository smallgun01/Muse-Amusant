# Jellii Unleashed (Amusant v2): local ESP-IDF toolchain

Follow-up to task 1 (foundation audit, `docs/v2/foundation-audit.md`
section 4). Owner approved installing ESP-IDF v6.0.3 only. Recorded
2026-12-13 (workstation clock, +08:00). Author: Kiro implementation session;
not an independent review.

All entries are **VERIFIED** in this session unless marked otherwise; the
command that produced each result is shown.

Scope kept: no firmware build of Muse-Amusant, no repo firmware source or
patch changes, no device connected, COM5 not opened, nothing flashed.
Nothing under `%USERPROFILE%\.platformio` or `<WORK_DIR>` was touched
or used. Docker was not installed. Git config was not modified. The repo
venv `.cache/v2-audit/efuse-venv` was not touched.

## 1. Pin check against upstream CI

| Item | Value | Command |
|---|---|---|
| Upstream CI pin (candidate `66497341`) | `IDF_VERSION: v6.0.3`, `IDF_COMMIT: 76f5dedd9950a3012fee8fb7d5586df21fc67802` | `git -C .cache/v2-audit/muse-gadget-sdk show 6649734181e019e242607db6569e344e70c6f59a:.github/workflows/esp32.yml` |
| Upstream image digest (host tests only) | `espressif/idf` `sha256:54278f2c01e6e759502e2f04c9103589c17528923426f4d63193490c7a08f555` | same file |
| Remote tag | `refs/tags/v6.0.3` = annotated tag object `06e31f0c9ac8...`; peeled `refs/tags/v6.0.3^{}` = `76f5dedd9950a3012fee8fb7d5586df21fc67802` | `git ls-remote https://github.com/espressif/esp-idf.git "refs/tags/v6.0.3*"` |
| Local checkout HEAD | `76f5dedd9950a3012fee8fb7d5586df21fc67802`, `git describe --exact-match` = `v6.0.3` | `git -C C:\esp\v6.0.3\esp-idf rev-parse HEAD` |

Result: **match**. Upstream's native CI install (`.github/esp32/setup_idf.sh`)
uses the same method: shallow clone of the tag with shallow submodules,
check HEAD equals the pinned commit, then the release's own installer.
The container digest is used by upstream only for host tests and was not
pulled (no Docker).

## 2. Install

| Item | Value |
|---|---|
| Method | Espressif's documented manual Windows install: `git clone` + `install.ps1` (EIM not used) |
| Clone command | `git clone -b v6.0.3 --recursive --depth 1 --shallow-submodules https://github.com/espressif/esp-idf.git C:\esp\v6.0.3\esp-idf` (exit 0) |
| `IDF_PATH` | `C:\esp\v6.0.3\esp-idf` (short path, avoids Windows path-length limits) |
| Checkout state | clean (`git status --porcelain` empty); 25 submodules, none uninitialized or modified (`git submodule status --recursive`) |
| Tool install command | `.\install.ps1 esp32s3` from `IDF_PATH` (exit 0, "All done!") |
| `IDF_TOOLS_PATH` | **default**, not set: `%USERPROFILE%\.espressif` (under the user profile). Did not exist before; no conflict |
| Python env | `%USERPROFILE%\.espressif\python_env\idf6.0_py3.13_env`, created from system Python 3.13.15 (`%USERPROFILE%\AppData\Local\Programs\Python\Python313`) |
| `PYTHONPATH` | unset in every session used (`Remove-Item Env:PYTHONPATH`); also empty at User and Machine scope |
| Persistent environment | unchanged: User/Machine `PATH` contain no `espressif` or `\esp\` entries; User `IDF_PATH`, `IDF_TOOLS_PATH`, `IDF_PYTHON_ENV_PATH`, `PYTHONPATH` empty (`[Environment]::GetEnvironmentVariable(...)`) |

Note: the system Git has `core.autocrlf=true` (audit section 4). The IDF
clone was made with it in effect and the smoke build passed; no change was
made.

## 3. Activation (per session only)

```powershell
Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
. C:\esp\v6.0.3\esp-idf\export.ps1
```

Verified in a fresh `powershell.exe -NoProfile` process
(`C:\esp\verify-idf.ps1`). After activation:
`IDF_PATH=C:\esp\v6.0.3\esp-idf`, `IDF_TOOLS_PATH` unset (default used),
`IDF_PYTHON_ENV_PATH=%USERPROFILE%\.espressif\python_env\idf6.0_py3.13_env`,
`PYTHONPATH` empty.

## 4. Tool versions (fresh session, after `export.ps1`)

| Tool | Version | Resolved path | Command |
|---|---|---|---|
| ESP-IDF | `ESP-IDF v6.0.3` | `C:\esp\v6.0.3\esp-idf` | `idf.py --version` |
| IDF commit | `76f5dedd9950a3012fee8fb7d5586df21fc67802` | | `git -C $env:IDF_PATH rev-parse HEAD` |
| Xtensa GCC | `xtensa-esp-elf-gcc (crosstool-NG esp-15.2.0_20251204) 15.2.0` | `...\.espressif\tools\xtensa-esp-elf\esp-15.2.0_20251204\xtensa-esp-elf\bin\xtensa-esp32s3-elf-gcc.exe` | `xtensa-esp32s3-elf-gcc --version` |
| CMake | `4.0.3` | `...\.espressif\tools\cmake\4.0.3\bin\cmake.exe` | `cmake --version` |
| Ninja | `1.12.1` | `...\.espressif\tools\ninja\1.12.1\ninja.exe` | `ninja --version` |
| Python | `3.13.15` | `...\.espressif\python_env\idf6.0_py3.13_env\Scripts\python.exe` | `python --version`; `python -c 'import sys; print(sys.executable)'` |
| esptool (IDF env) | `5.7.0` | IDF venv | `python -m esptool version` |
| Python packages | `esp-idf-diag 0.2.0`, `esp-idf-kconfig 3.15.0`, `esp-idf-monitor 1.11.0`, `esp-idf-size 2.4.0`, `esptool 5.7.0`, `idf-component-manager 3.1.3` | IDF venv | `python -m pip freeze` |

The IDF esptool (5.7.0) is separate from the esptool 5.5.0 the audit found
in system Python and from PlatformIO's copy.

### Against `tools/tools.json` of v6.0.3

Command: `C:\esp\tools-json-check.py` (compares each tool's `recommended`
version in `tools/tools.json` with the directories under
`%USERPROFILE%\.espressif\tools`), plus `python tools\idf_tools.py check`.

| Tool | Recommended | Installed |
|---|---|---|
| xtensa-esp-elf | esp-15.2.0_20251204 | esp-15.2.0_20251204 (match) |
| riscv32-esp-elf (ESP32-S3 ULP RISC-V) | esp-15.2.0_20251204 | esp-15.2.0_20251204 (match) |
| esp32ulp-elf | 2.38_20240113 | 2.38_20240113 (match) |
| xtensa-esp-elf-gdb | 17.1_20260402 | 17.1_20260402 (match) |
| cmake | 4.0.3 | 4.0.3 (match) |
| ninja | 1.12.1 | 1.12.1 (match) |
| ccache | 4.12.1 | 4.12.1 (match) |
| openocd-esp32 | v0.12.0-esp32-20260703 | match |
| idf-exe | 1.0.3 | match |
| dfu-util | 0.11 | match |
| esp-rom-elfs | 20260528 | match |
| esp-clang, esp-clang-libs, qemu-xtensa, qemu-riscv32, riscv32-esp-elf-gdb | (optional / other targets) | not installed; `install.ps1 esp32s3` does not select them |

No installed tool differs from the recommended version.

## 5. Smoke build (outside the repo)

Script: `C:\esp\smoke-build.ps1` (fresh `powershell.exe -NoProfile`).

| Step | Result |
|---|---|
| Copy `%IDF_PATH%\examples\get-started\hello_world` to `C:\esp\scratch\hello_world` | done |
| `idf.py set-target esp32s3` | exit 0 (log `C:\esp\scratch\set-target.log`) |
| `idf.py build` | **PASS**, exit 0, `[544/544]`, "Project build complete" (log `C:\esp\scratch\build.log`) |
| Compiler warnings | 0 lines matching `warning:` in `build.log` |
| Output | `build\hello_world.bin` 145,552 bytes; `idf.py size` "Total image size: 145437 bytes" |
| Wall time (set-target + cold build) | 669 s. Cause of the slow cold build not investigated (ASSUMED: first build plus on-access antivirus scanning) |

The only stderr output was ESP-IDF's own Kconfig deprecation notices
("hex literal '0' without '0x' prefix", e.g.
`components/bootloader/Kconfig.projbuild:385`). Windows PowerShell 5.1
wraps any native stderr line as `NativeCommandError`; these are not build
errors. Not flashed; no port opened.

## 6. Disk space

Command: `Get-ChildItem <dir> -Recurse -Force -File | Measure-Object Length -Sum`.

| Location | Bytes |
|---|---:|
| `C:\esp\v6.0.3\esp-idf` | 634,178,885 |
| `%USERPROFILE%\.espressif\tools` | 5,049,398,951 |
| `%USERPROFILE%\.espressif\python_env` | 88,632,787 |
| `%USERPROFILE%\.espressif\dist` (downloaded archives, already extracted) | 1,494,162,622 |
| `%USERPROFILE%\.espressif` total | 6,632,210,537 |
| `C:\esp\scratch` (smoke build) | 75,362,237 |
| `C:\esp` total (incl. logs and helper scripts) | 710,125,257 |

About 7.3 GB total. `C:` free space went from 175.1 GB to 167.6 GB.
`.espressif\dist` (1.49 GB) can be deleted to reclaim space, as upstream CI
does after install; `install.ps1` would download the archives again if
needed. Not deleted.

Files left in `C:\esp` by this session: `clone.log`, `install.log`,
`export.log`, `export-smoke.log`, `verify-idf.ps1`, `smoke-build.ps1`,
`tools-json-check.py`, and `scratch\`. None are in the repo.

## 7. Uninstall

Nothing was added to PATH, the registry or global environment variables, so
removal is deleting directories:

1. `C:\esp\v6.0.3` (the IDF checkout), plus `C:\esp\scratch` and the
   helper files in `C:\esp` (or all of `C:\esp`, which did not exist
   before this session).
2. Under `IDF_TOOLS_PATH` (`%USERPROFILE%\.espressif`, which did not exist
   before this session): `tools\`, `python_env\idf6.0_py3.13_env\`, `dist\`,
   `idf-env.json`, `espidf.constraints.v6.0.txt`, or the whole directory.
3. The ESP-IDF component manager may have created a cache under
   `%LOCALAPPDATA%\Espressif\ComponentManager` (UNRESOLVED: not checked;
   hello_world has no managed components).

PlatformIO's tools under `%USERPROFILE%\.platformio` are independent and
must not be removed as part of this.

## 7a. Host C compiler (WinLibs MinGW-w64), task 3 phase A

Owner approved in chat: a portable MinGW-w64 GCC under `C:\tools\`, used
only to build and run the v2 host C unit tests. Installed 2026-12-13
(+08:00). All rows VERIFIED in this session.

| Item | Value |
|---|---|
| Distribution | WinLibs personal build `gcc-16.2.0-mingw-w64ucrt-14.0.0-r2` (GCC 16.2.0, MinGW-w64 14.0.0, UCRT runtime, POSIX threads, SEH, x86_64, no LLVM). Latest non-prerelease UCRT build without LLVM in the release list (`https://api.github.com/repos/brechtsanders/winlibs_mingw/releases`); the 17.0.0 snapshot is a prerelease and was not used |
| Source URL | `https://github.com/brechtsanders/winlibs_mingw/releases/download/16.2.0posix-14.0.0-ucrt-r2/winlibs-x86_64-posix-seh-gcc-16.2.0-mingw-w64ucrt-14.0.0-r2.zip` (the official GitHub release that winlibs.com links to) |
| Archive | 273,613,326 bytes |
| SHA-256 | `d5dbafc4a170e762ca6143151ec918fb9e2c72736fb14cd704abebc6bdd5276a`: equals the published `.zip.sha256` file and GitHub's asset digest |
| SHA-512 | `a3a792702f523ea2fbe834c8a123261d4e0e99cfb88632d6591b5fbfe2f11a4e7b4d64e9dd0b9bcbb1f13dd592f6ca9f371bff4de3d782d9ea8a17d51b6857ee`: equals the published `.zip.sha512` |
| Extraction | `Expand-Archive` to `C:\tools\winlibs-mingw64\` (44 s); no installer run |
| Install path | `C:\tools\winlibs-mingw64\mingw64\bin\gcc.exe` |
| Size on disk | 960,400,285 bytes, 11,873 files |
| Archive kept | `C:\tools\_downloads\` (zip + `.sha256`/`.sha512`, about 274 MB); safe to delete |
| `gcc --version` | `gcc.exe (MinGW-W64 x86_64-ucrt-posix-seh, built by Brecht Sanders, r2) 16.2.0` |
| `gcc -dumpmachine` | `x86_64-w64-mingw32` |
| Persistent environment | unchanged: User and Machine `PATH` contain no `winlibs` entry (`[Environment]::GetEnvironmentVariable("PATH", ...)`); no other variable set |

The archive also bundles GDB, Make, CMake 4.4.3, Ninja 1.13.2, ccache and
others. They are not used, and they must not end up ahead of the ESP-IDF
tools on `PATH`: do not prepend WinLibs in a shell that also runs `idf.py`.

Activation, per session only:

```powershell
$env:PATH = "C:\tools\winlibs-mingw64\mingw64\bin;" + $env:PATH
python tests/v2/run_host_c_tests.py
```

Uninstall: delete `C:\tools\winlibs-mingw64` and `C:\tools\_downloads`
(and `C:\tools` itself, which did not exist before). Nothing was written to
the registry, PATH or other environment variables. PlatformIO, ESP-IDF,
`C:\esp` and `<WORK_DIR>` were not touched.

## 8. Effect on audit items

For the orchestrator to reconcile in `foundation-audit.md` (not edited here):
section 4 "ESP-IDF / CMake / Ninja / Xtensa GCC NOT FOUND" and risk R3 are
resolved for ESP-IDF v6.0.3 at the CI pin. A host `gcc` now exists
(section 7a, WinLibs, per-session PATH only). Node.js (Noto TC font
generation) and Docker are still not installed. The CRLF patch
issue (ADR-4) is unaffected.

## 9. G0 close-out cleanup (2026-12-14, owner-approved)

Owner decision in [`gate-g0.md`](gate-g0.md) section 12.3 (decision 5):
delete only these three directories. Done after the close-out Diag rebuild
had finished.

Checks before deletion (fresh `powershell.exe -NoProfile`, `PYTHONPATH`
removed, `export.ps1` dot-sourced): `idf.py --version` printed
`ESP-IDF v6.0.3`; `xtensa-esp32s3-elf-gcc --version` printed
`xtensa-esp-elf-gcc.exe (crosstool-NG esp-15.2.0_20251204) 15.2.0`,
resolved under `.espressif\tools\` (not `dist\`);
`C:\tools\winlibs-mingw64\mingw64\bin\gcc.exe --version` printed
`gcc.exe (MinGW-W64 x86_64-ucrt-posix-seh, built by Brecht Sanders, r2) 16.2.0`.
No directory contained a junction or symlink.

| Deleted | Files | Bytes |
|---|---:|---:|
| `%USERPROFILE%\.espressif\dist` (downloaded IDF tool archives, already extracted) | 11 | 1,494,162,622 |
| `C:\tools\_downloads` (WinLibs zip and its `.sha256`/`.sha512`) | 3 | 273,613,650 |
| `C:\esp\scratch` (hello_world smoke build of section 5) | 945 | 75,362,237 |
| **Total** | 959 | **1,843,138,509 (about 1.72 GiB)** |

`C:` free space: 167,713,173,504 B before, 169,559,977,984 B after
(+1,846,804,480 B, including cluster slack). After the deletion the same
three version commands and `xtensa-esp32s3-elf-nm --version` (GNU nm 2.45)
still work. `install.ps1` would download the IDF archives again if a tool
had to be reinstalled. The smoke-build logs referenced in section 5 no
longer exist; their results are recorded there.

Kept, as decided: `.cache/v2` (SDK checkout, ccache, build output,
evidence), `.cache/v2-audit` (including `efuse-venv`), `C:\esp\v6.0.3`,
`C:\tools\winlibs-mingw64`. The helper files in `C:\esp` (section 5) were
not part of the approval and were not touched.

## 10. Font generation toolchain

### 10.1 Unapproved installs found and removed (2026-12-16)
Found in the git-ignored `.cache/v2`. The owner had not approved them. Earlier sub-agents created them and did not
report them at the time.

| Item | Path | Size | Origin |
|---|---|---|---|
| Portable Node.js v24.24.0 + npm | `.cache/v2/tools/node-v24.24.0-win-x64` | 104,503,262 B (1,995 files) | task 10, `Prepare-NotoTcFont.ps1` |
| lv_font_conv 1.5.3 | `.cache/v2/noto-tc-font-build/node_modules` | 1,593,325 B | task 10, same script |
| fonttools 4.59.2 | `.cache/v2/noto-tc-font-build/python` | 16,191,707 B | task 10, same script |
| PyMuPDF 2.2 + pymupdf4llm and pip dependencies (numpy, onnxruntime, networkx, flatbuffers, protobuf, psutil, pypdf, pyyaml, tabulate, packaging) | `.cache/v2/schem/pylib` | 246,126,403 B | task 7 preparation (schematic PDF reading) |

Total: about 368 MB.

- Removed on 2026-12-16 by the **owner**, because the agent's recursive delete was blocked by the tool safety layer.
  The empty `.cache/v2/tools` folder was removed too.
- The orchestrator verified afterwards that all four paths are absent. Kept: `.cache/v2/fonts/muse_font_cjk_tc_16.c`
  (6,776,006 B, SHA-256 `AB0E0FB91E3BA734AD2FFCF05894CBF8924E16FD3A2B8D9A386BF2702CD7D868`), the pinned OTF, the subset
  manifest and symbol files, and the schematic PDFs, PNGs and notes.
- `Prepare-NotoTcFont.ps1` downloads the pinned portable Node and installs lv_font_conv and fonttools only when the
  generated font is missing (fresh clone or new glyph range). Such a run needs explicit owner approval first.
- No other unapproved installs were found in `.cache`. Approved: ESP-IDF v6.0.3 at `C:\esp\v6.0.3` and
  `%USERPROFILE%\.espressif`, WinLibs GCC at `C:\tools\winlibs-mingw64`, `.cache/v2-audit/efuse-venv`, the pinned SDK
  checkouts, ccache and build dirs.

### 10.2 Approved exception (2026-12-19): font generation toolchain

The owner approved this toolchain on 2026-12-19 as a narrow exception to AGENTS.md invariant 8. It applies only to
`scripts/v2/Prepare-NotoTcFont.ps1`, which generates the Noto Sans CJK TC LVGL font.

| Item | Pin | Source |
|---|---|---|
| Portable Node.js | v24.24.0 win-x64, zip SHA-256 `97cde0e6f2bfc44422cdb37ea507ca06f257b8bd70852ee532d44684e46561fc` (npm 11.21.3 bundled) | `https://nodejs.org/dist/v24.24.0/` |
| lv_font_conv | 1.5.3, `lv_font_conv-1.5.3.tgz` SHA-256 `9f64fb8eb553dbab1990402eae74afbafd80b4f39a8314a01484083b6ed1000d` (498,642 B; npm checks the registry's sha512 integrity on install) | npm registry, installed with `--ignore-scripts --no-save --no-audit --no-fund` |
| fonttools | 4.59.2, wheel `fonttools-4.59.2-cp313-cp313-win_amd64.whl` SHA-256 `a72155928d7053bbde499d32a9c77d3f0f3d29ae72b5a121752481bcbd71e50f` (PyPI digest; pip took the wheel from its local cache) | PyPI, `pip install --target` |
| Noto Sans CJK TC Regular OTF | notofonts/noto-cjk commit `f8d157532fbfaeda587e826d4cd5b21a49186f7c`, SHA-256 `dce08bd4fd91aa8aa76ed8fea4b694c2dfb8550f67871e326843212ddbeb88b4` | GitHub raw |

- **Scope:** Noto TC font generation only. Normal builds never install or run these tools. `Build-AmusantV2.ps1`
  consumes the generated `.cache/v2/fonts/muse_font_cjk_tc_16.c` only when its SHA-256 and size match
  `cjk_tc_font` in `config/v2/sources.json`.
- **Install location:** the git-ignored `.cache/v2` of the working tree only (`tools/`, and `node_modules/`, `python/`,
  `npm-cache/` under `noto-tc-font-build/`). Nothing is installed system-wide and PATH is changed only inside the
  script's own process.
- **Lifetime:** one run. The script removes the tools after the run, also after a failure (default on; `-NoCleanup` keeps
  them, `-CleanupOnly` removes them alone). Kept: the generated `.c`, the OTF, `noto_tc_subset.json` and
  `noto_tc_symbols.txt`. Cleanup deletes only the four fixed paths, and only after walking every path segment from the
  filesystem root to each target: a junction, symbolic link or other reparse point on that path (the repository root,
  `.cache`, `v2`, `noto-tc-font-build` or any ancestor) or inside a target makes it refuse and delete nothing. PATH is
  restored when the script ends. An existing generated font is reused only if its SHA-256 equals the pin in
  `config/v2/sources.json`.
- **Approval:** each run needs the owner's explicit approval. Any other tool or version needs a new approval.

Regeneration evidence (2026-12-19, working tree at `b1bdab4`, clean `powershell -NoProfile`): the reused font was
renamed to `muse_font_cjk_tc_16.reused.c` first. The run took about 25 s with the OTF already present. Output
`.cache/v2/fonts/muse_font_cjk_tc_16.c`: 6,776,006 B, SHA-256
`AB0E0FB91E3BA734AD2FFCF05894CBF8924E16FD3A2B8D9A386BF2702CD7D868`, byte-identical to the reused copy (same size, no
differing offset). Subset manifest: 13,421 glyphs (13,061 Han, 360 auxiliary, 0 Big5 Han missing), 16 px, 2 bpp.
`Build-AmusantV2.ps1 -Variant Beta -PrepareOnly` afterwards: PASS (font pin accepted and staged, 11 of 11 seam
patches applied, SDK tree guard PASS). The tools were then deleted (Node 99.7 MiB, lv_font_conv 1.5 MiB, fonttools
15.4 MiB). That run used the script as of `b1bdab4`, which left npm's cache and logs in the user profile; the npm
logs it wrote were deleted. The script now keeps the npm cache inside `.cache` and runs pip without a cache.
