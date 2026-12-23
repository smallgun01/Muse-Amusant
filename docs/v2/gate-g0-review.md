# G0 independent review: pinned v2 build entry, wired diagnostic snapshot and baseline evidence
> **Historical record** (state of 2026-12-13 to 2026-12-14, checkpoint G0, before the G1 work was merged to `main`). Current status: [`gate-g1.md`](gate-g1.md); rules: [`AGENTS.md`](../../AGENTS.md).

Independent review of the local diff `main..feat/jellii-unleashed` (11 commits,
28 files, +6,393 / -0) for checkpoint G0 of the Jellii Unleashed (Amusant v2)
spec. The branch adds three things. First, a v2-only build entry that fetches
the pinned SDK into an ignored cache, applies one hash-checked seam patch plus an
overlay component, and checks the generated `sdkconfig`. Second, a feature-gated
wired console word that prints one bounded JSON heap/app snapshot, with host
tests for both. Third, the G0 evidence set: read-only captures, an owner-run Diag
flash, pairing, PTT and a round-trip restore. v1 is untouched and both test
suites pass when re-run. No finding blocks G1 offline code work. Several
evidence statements overclaim, and two build-script guards are weaker than the
docs say.

Watch for:

- **Unsigned app length (confirmed).** The snapshot's `app.len`/`app.free` report the unsigned image, but requirement 2.1 asks for signed bytes.
- **Worst case is 435 B (confirmed).** The documented 426 B is wrong. 435 B still fits under the 448 B cap.
- **Weak SDK dirty-tree guard (confirmed).** It misses foreign edits inside seam-touched files and all untracked files.
- **Link-level checks don't fail the build (confirmed).** WAMR/HID symbol counts and the signature sector are recorded only.
- **Restore script in the cleanup target (confirmed).** The only tested restore script is in `.cache/v2/`, which the gate lists for cleanup.

**Verdict**: APPROVED (no blocking concerns; gate verdict **APPROVE FOR G1 WITH CONDITIONS**, see the final section)

## High-level view

The v2 build entry pins ESP-IDF v6.0.3 at `76f5dedd` and the SDK at `66497341`.
It LF-normalizes the seam patch only inside the v2 flow, checks the patch's
SHA-256, and wipes the build directory when the variant or a defaults file
changes. Config-level checks fail the build: secure boot, flash encryption,
WASM, BLE HID, SDK token and Amusant symbols. Link-level checks are only
recorded. The SDK tree guard compares changed file names with the patch's file
list, so extra hunks in a patched file pass, and so does any untracked file.

The diagnostic snapshot meets the stated limits. All output strings come from
fixed tables, and a short buffer gets no partial output. The word runs only on
demand, with no task, no Link command and no `device.health` change. With the
gate off, nothing is compiled: there is no `libamusant.a` and the FeatureOff ELF
has 0 `amusant_*` symbols. The seam patch is minimal: one CMake line and two
`#if CONFIG_AMUSANT_DIAG` blocks. Two parts need attention. The app-size fields
leave out the 4 KiB signature sector. The "wired only" check relies on a
negative flag that upstream sets on only one of its two Nordic UART paths.
`amusant.diag` is unreachable over BLE today only because neither BLE allow-list
contains it.

The C tests cover fail-closed behaviour well. They miss the actual maximum
length and the console handler. The Python tests cover pins, hashes, CRLF,
seam gating and config rules. They do not exercise the PowerShell behaviours the
gate relies on: dirty refusal, stale wipe and the Upstream reverse.

The 2.3 FAIL arithmetic is right (3,121 B and 3,245 B short of 32,768 B). The
upstream attribution is labelled INFERRED in one place and stated as fact in
another. The 2.2 BLOCKED is justified. The 2.1 PASS overstates the app-size
field. The privacy scan found no device identifiers, and v1 paths are
byte-identical to `main`.

Nothing here prevents task 4 code work. G1 hardware work depends on items the
audit already lists as open:

- the EXT_5V topology;
- GPIO46 strapping;
- the ADR-6 PMIC lock, needed before anything writes register 0x06.

<details>
<summary>Issues (14)</summary>

Blockers: none.

Should-fix:

1. **`app.len` excludes the signature sector.** `esp_image_get_metadata()` returns the unsigned length, so `app.free` is 4,096 B too high and requirement 2.1's "signed app bytes" is not met. Report the on-flash signed length, or rename the field and record the deviation in the 2.1 row (`components/amusant/amusant_diag.c:41-58`, `gate-g0.md:510`).
2. **Worst-case test misses the real maximum.** The real maximum is 435 B, not 426 B, because `worst_case()` sets `image_len = 0`. Add a case with 10-digit `len`/`slot`/`free` that asserts the exact length, and correct `build-baseline.md:258` and `gate-g0.md:163` (`tests/v2/amusant_diag_test.c:48-63`).
3. **SDK tree guard is name-based.** Foreign hunks in seam-touched files pass, and untracked files are never checked. Compare the per-file diff content against the LF patch (empty for Upstream), and check untracked files except the marker-owned overlay (`scripts/v2/Build-AmusantV2.ps1:111-124`, `:153`).
4. **Link-level checks not enforced.** WAMR/HID counts and the signature sector never fail the build. `nm` is optional, and the tests skip silently without it. HID is never asserted. Make `report` fail on these, require `nm`, and assert `hid == 0` (`scripts/v2/v2_tools.py:252`, `Build-AmusantV2.ps1:209-212`, `tests/v2/test_v2_tooling.py:240-262`).
5. **Wired-only rests on a negative flag.** Upstream's `ble_console()` path reaches the console hook with `muse_input_line_wireless()` false, so a BLE line counts as wired. Before task 4 adds any Amusant console word, add a static test that no such word matches an `mg_glue.c` BLE allow-list entry, or use a positive wired-source signal (patch line 49, `mg_glue.c:392-412`).
6. **Rollback script inside the cleanup target.** `Restore-Image.ps1` and `check_image.py` are git-ignored under `.cache/v2/evidence/restore/`, and the gate proposes deleting `.cache/v2/`. Move or preserve them before any cleanup or G1 flash, and update gate §8.3 (`gate-g0.md:382`, `:566`).
7. **Build-entry guards undemonstrated.** The dirty refusal, fingerprint wipe, Upstream reverse and marker guard have no test or recorded negative run. Add a `-PrepareOnly` smoke run on a scratch clone, or record a manual run (`build-baseline.md:43-63`).
8. **Evidence wording.** In `gate-g0.md:544`, label "inherited from the upstream baseline" as INFERRED. Mark 1.3 PASS as build/static only and 10.4 PASS as resting on OWNER-REPORTED approvals. Note that only the 473 s sample counts as stable idle, and that the three-repeat idle method was not run.

Nits:

9. **`__pycache__` not ignored.** Both directories are untracked but not ignored. Set `sys.dont_write_bytecode`, or add an owner-approved `.gitignore` entry.
10. **Fingerprint and lock drift.** The fingerprint leaves out the overlay Kconfig, seam patch and lock hashes. A rewritten lock is never compared with `config/v2/dependencies.lock`. Add the hashes and a post-build lock comparison (`Build-AmusantV2.ps1:163-168`, `:183`).
11. **IDF tree cleanliness.** The IDF pin checks `HEAD` only. Add a `git status --porcelain` check on `IDF_PATH` (`Build-AmusantV2.ps1:76-79`).
12. **Partial reset-table asserts.** Only 6 of 16 reset names are asserted. Assert all 16 (`amusant_diag.c:20-25`).
13. **Kiro metadata committed.** `tasks.meta.json` holds Kiro chat session and execution IDs, and the docs hold the local profile path. Decide before any push whether they belong in the repo.
14. **Sanitizing scan not reproducible.** The scan depends on git-ignored scripts. Commit a generic-pattern scanner and keep the value lists private (`gate-g0.md:597-607`).

</details>

## Scope and method

The review covered `git diff main..feat/jellii-unleashed` on the local branch.
Nothing was fetched or pushed, and no serial port was opened. `main` and
`origin/main` are both `32256b6d`. I read every code file in the diff in full,
the spec (requirements, tasks G0/G1, design on leases, IR and the diagnostic)
and the evidence docs where the gate cites them. I checked behaviour against the
pinned SDK in `.cache/v2/sdk` (`muse_input.c`, `mg_glue.c`, `muse_glue.c`,
`Kconfig.projbuild`) and against ESP-IDF v6.0.3
(`bootloader_support/src/esp_image_format.c`, `bootloader/Kconfig.projbuild`).

Commands run:

- `python -m unittest discover -s tests/v2 -p "test_*.py" -v`: 29 tests, OK. The three build-evidence tests ran rather than skipped.
- `python tests/v2/run_host_c_tests.py`, with `C:\tools\winlibs-mingw64\mingw64\bin` prepended for that session only: PASS. gcc 16.2.0, 59,226 checks, 0 failures, printed worst case 426 B.
- A throwaway driver compiled in `%TEMP%` (outside the repo) against `amusant_diag_format.c`, to measure the real maximum: 435 B.
- `git diff --quiet main..feat/jellii-unleashed -- . ":(exclude)<each v2 prefix>"`: exit 0. `git diff --stat` over every v1 script, patch, overlay and test, plus `.github`, `.gitignore`, the READMEs, `NOTICE`, `LICENSE` and `licenses/`: empty.
- Regex scans of every file in the diff for MAC, IPv4, UUID, `mgst_`/`sdk_token=` values, node IDs, SSID values, serials, 12-hex identifiers and non-public URLs, plus `git diff --numstat` to look for binaries.

Not done: firmware build, esptool, serial access, and the v1 regression tests (they need a v1-pin SDK checkout).

<details>
<summary>Details</summary>

## Should-fix findings

### Snapshot `app.len` and `app.free` exclude the signature sector (confirmed)

`app_stat()` (`components/amusant/amusant_diag.c:41-58`) fills `app.len` from
`esp_image_get_metadata()`. In ESP-IDF v6.0.3, that function's
`process_appended_hash_and_sig()` (`esp_image_format.c:1020-1060`) computes the
RSA signature length only for a "fits in partition" check. It never adds that
length to `image_len`. Only the verify path adjusts the length
(`esp_image_format.c:1140`). On the device every snapshot printed `len`
2,293,760 and `free` 1,769,472 (`serial-baseline-diag.md:348`, `:659`). The
signed `muse-gadget.bin` is 2,297,856 B, so the snapshot overstates free slot
space by 4,096 B against the build-side slot gate.

Requirement 2.1 (`requirements.md:58`) asks for "signed app bytes/slot/free
bytes". The gate marks 2.1 PASS (`gate-g0.md:510`) and labels the exclusion
INFERRED (`gate-g0.md:192`, §10.4). The source shows it directly, so VERIFIED is
the right label. There are two fixes. One is to report the on-flash signed
length: for the RSA scheme with `CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT`,
round up to 4 KiB and add one 4 KiB sector. The other is to rename the field and
record the deviation. `esp_image_verify()` would give the adjusted length, but it
hashes about 2.3 MB on the console path, which is too slow for a diagnostic word.

### True worst-case snapshot is 435 B; the test does not exercise it (confirmed)

`worst_case()` (`tests/v2/amusant_diag_test.c:48-63`) sets `image_len = 0`, so
`"len"` prints one digit. I set `image_len = 1,000,000,000` and `slot =
UINT32_MAX`, so all three app fields print 10 digits. With that input the real
formatter produced 435 B. That is 9 bytes more than the 426 B documented as "all
bits, all maxima" (`build-baseline.md:258`) and quoted in `gate-g0.md:163`.

The 448 B cap holds with 12 bytes to spare, and the formatter fails closed at
every cap from 1 to n. The randomized test can produce 10-digit app fields, but
never together with all flag and lease bits set. No test pins the real maximum.
Any field G1 adds (IR state, lease detail) spends the 12-byte margin. The current
test would keep passing until a real worst case on the device prints
`error format` instead of a snapshot.

### SDK dirty-tree guard checks file names, not content, and ignores untracked files (confirmed)

The guard (`scripts/v2/Build-AmusantV2.ps1:111-124`) treats a patch as applied
when `git apply --reverse --check` succeeds. It then allows any tracked change
to a file that patch touches.

A foreign hunk in `esp32/main/muse_glue.c` or `esp32/main/CMakeLists.txt` that
does not overlap the seam passes both checks. FeatureOff and Diag builds then
include it. An Upstream build reverses only the seam hunks, so the "pristine"
candidate still carries the foreign edit. Both status calls use
`--untracked-files=no` (`:122`, `:153`). An untracked directory under
`esp32/components/` would therefore be built without warning.

The cache is script-owned, so this is unlikely today. G1 adds seam patches to
board files (`board_m5stack_sticks3.c`, the PMIC lock), which get edited during
bench debugging, so the gap becomes more likely to matter. The gate's "refusal
on dirty SDK checkout" holds only for files outside the seam set.

### Link-level post-build checks are recorded, not enforced (confirmed)

`check-config` fails the build on these Kconfig values (`v2_tools.py:105-140`,
`Build-AmusantV2.ps1:207`):

- secure boot and flash encryption;
- `MUSE_WASM_APPS` and `MUSE_GADGET_BLE_HID`;
- the SDK token;
- the Amusant symbols.

`report` fails only on `fits` or config problems (`v2_tools.py:252`). Symbol
counts and signature presence go into `summary.json` and never fail anything.
`nm` is optional (`Build-AmusantV2.ps1:209-212`). Without it, `symbol_counts` is
omitted and every evidence test skips its symbol assertions
(`tests/v2/test_v2_tooling.py:240`, `:254`, `:262`). The HID count is never
asserted. Current evidence shows 0/0/0, so no defect exists today. Risk R7 is
that `MUSE_APP_VIEW`/`CAPABILITIES_REGISTRY` may pull WAMR or HID code in by
dependency in G1/G2. When that happens, this guard is the one that would catch
it.

### Wired-only check relies on a negative flag (confirmed mechanism; not reachable today)

The seam passes `!muse_input_line_wireless()` as `wired`
(`patches/v2/0001-amusant-diag-console-seam.patch:49`). Upstream sets
`s_line_wireless` only while the input task drains the Nordic UART post queue
(`.cache/v2/sdk/esp32/components/muse/muse_input.c:1737-1739`).

The other BLE path behaves differently. `ble_console()` (`main/mg_glue.c:392-412`)
calls `muse_input_console_line()` directly from the NimBLE host for lines
starting `ui.md5=`, `ui.lat=` and `video.itvl=`. Those lines reach the console
hook with the flag false, so the seam treats them as wired. `amusant.diag`
matches neither BLE allow-list (`mg_glue.c:402`, `:442`), and that is what keeps
it off BLE today. The refusal branch (`amusant_diag.c:82-86`) has never run on
host or device.

The design requires G1 IR bench words to be wired-only, with no unauthenticated
serial-over-BLE access. Those words can switch the 5 V rail and transmit, so the
protection has to come from something the project controls, not from upstream's
allow-lists staying as they are.

### The rollback tool lives in the proposed cleanup target (confirmed)

The tested restore path (`gate-g0.md:382`, `restore-test.md` §5) runs
`.cache/v2/evidence/restore/Restore-Image.ps1` together with `check_image.py`.
Both are git-ignored (`.gitignore:2`, checked with `git check-ignore`). The
gate's cleanup list (`gate-g0.md:566`) offers `.cache/v2/` for deletion, noting
only that `evidence/` holds private logs. Deleting it keeps the backups but
loses the only demonstrated restore procedure, and G1 ends with a flash. Check
that the scripts hold no identifiers before moving them into `scripts/v2/`.

### Build-entry behaviours the gate relies on have no test or recorded negative run (confirmed)

`build-baseline.md:43-63` describes four mechanisms without a VERIFIED
observation of any refusal or wipe:

- the tree guard;
- the fingerprint wipe;
- the Upstream reverse;
- the overlay marker guard.

`test_v2_tooling.py` covers the Python helpers only. Three runs against a scratch
clone would cover these:

- introduce a foreign edit and expect a throw;
- change a defaults file and expect a wipe;
- run Upstream and expect an empty tree.

## Nits

The build fingerprint (`Build-AmusantV2.ps1:163-168`) leaves out
`components/amusant/Kconfig`, the seam patch and the lock. The generated
`sdkconfig` marks default-derived values with `# default:`, which suggests IDF
v6 re-derives them when defaults change (possible, not traced). `check-config`
also catches Amusant symbol mismatches, so the exposure is small. Separately,
the lock is copied in (`:183`) and its hash recorded. If the component manager
rewrites it, nothing compares the result with `config/v2/dependencies.lock`.

`tasks.meta.json` and `.config.kiro` hold Kiro `chatSessionId`, `executionId` and
`specId` values. These are tool metadata, not device identifiers, and gate §14's
"no session ID" statement covers only the report. The docs also include the
local profile paths (replaced by placeholders in this tree) and `COM5`.

## Evidence integrity

I re-derived these figures, and they match the gate:

- the diff size (5,786 lines before the report, plus 607);
- the matrix counts (9/1/1/4);
- the on-device snapshot JSON lengths (287, 288, 287 and 289 B);
- the Link-reserve margin (21,271 − 16,384 = 4,887 B);
- the flashed Diag hash, which equals the build record (`serial-baseline-diag.md:108`);
- the `summary.json` symbol counts (0/0/0, 0/0/0, 3/0/0);
- the claim that the bootloader does not verify RSA app signatures. `SECURE_SIGNED_ON_BOOT_NO_SECURE_BOOT` depends on the ECDSA scheme (`bootloader/Kconfig.projbuild:619-622`).

The 2.3 FAIL is correctly derived. The criterion is free DMA heap at stable
connected idle (`requirements.md:60`), and the snapshot field is
`heap_caps_get_free_size(MALLOC_CAP_DMA)`, which measures exactly that. Only the
473 s sample (29,523 B) counts as stable idle; the 8.5 s sample was taken just
after Link came up. The build-baseline method's three idle repeats for a noise
band were not run. Both samples are below 32,768 B, so the FAIL stands either
way.

The attribution is weaker than the gate states. §6.2 (`gate-g0.md:272`) labels
"comes from the upstream baseline" as INFERRED. §12.2 item 3 (`gate-g0.md:544`)
states "inherited from the upstream baseline" without a label. Neither the
Upstream nor the FeatureOff image ran on hardware. The inference therefore rests
on equal static DIRAM (174,349 B vs 174,365 B) and the on-demand design. That is
reasonable, but it stays an inference.

The 2.2 BLOCKED is justified. v1 Link and PTT figures need v1 paired with a Muse
token. Pairing v1 was not authorized, and it would likely invalidate the R1
paired backup's server credentials (R13). Under the matrix's worst-of rule,
BLOCKED correctly outranks the NOT RUN parts. The owner row in §12.3 should
record whether the Diag figures are accepted as the baseline.

Three other rows overstate their evidence:

- **2.1 PASS** overstates the app-size field (see the `app.len` finding).
- **1.3 PASS** rests on build and static evidence only. `build-baseline.md` §8 says "PASS (build + static) / NOT RUN (runtime)", and the matrix should keep that wording.
- **10.4 PASS** rests on owner approvals given in chat. The repository cannot reproduce those, so the row should say OWNER-REPORTED.

The §3.5 worst-case figure is accurate as the test's output, but the "all maxima"
claim behind it is false. The other labels hold up. The R2/R3 writes are
OWNER-RUN and their script logs were read. Boot identity after restore is
INFERRED where the version string was not seen (`restore-test.md:313`, `:406`).
The only under-claim is `app.len`.

Privacy: the scans found 0 MACs, 0 IPv4 addresses, 0 token values or hash
prefixes, and 0 node IDs (the `homelink-`/`gadget-` prefixes appear only as
prose). They also found 0 SSID or BSSID values and 0 serials. UUIDs appear only
in the Kiro metadata. There are no binaries in the diff. Backups appear only as
local paths and SHA-256 values outside the repo. v1 is unchanged. CRLF→LF
handling exists only in `scripts/v2/`.

## G1 readiness

Nothing found blocks task 4 code work. Three hardware prerequisites are already
open in the audit. They should be explicit entry criteria for the G1 pre-flash
review, not just task text:

- **EXT_5V topology.** Whether IR TX/RX need EXT_5V, from the K150 schematic (R6, UNRESOLVED).
- **GPIO46 strapping.** Recorded as ASSUMED (`foundation-audit.md:346`). The plan is to keep TX idle-low and acquire RMT only after boot.
- **ADR-6 PMIC lock.** It must land before any code writes register 0x06. That register holds both the 5 V output and LED bits behind an unlocked read-modify-write (`foundation-audit.md:319`).

Given the DMA shortfall, every G1 feature must report its DMA delta against the
29,523 B Link-up reference and keep the 16 KiB + 2 KiB reserve. An RMT DMA
backend on RX would need measuring before use.

</details>

## Final verdict

**APPROVE FOR G1 WITH CONDITIONS.**

1. The owner records the 2.3 and 2.2 decisions in `gate-g0.md` §12.3. G1 features report DMA deltas against the measured 29,523 B Link-up idle reference and keep the Link reserve.
2. Correct the evidence before G1 starts (doc-only):
   - the 2.1 row: `app.len` is the unsigned length, VERIFIED from IDF source (or fix the field);
   - the worst case: 435 B, not 426 B;
   - the INFERRED label on the DMA attribution in §12.2 item 3;
   - the evidence basis on the 1.3 and 10.4 rows.
3. Move or explicitly preserve `Restore-Image.ps1` and `check_image.py` outside the `.cache/v2/` cleanup target before any cleanup and before the G1 pre-flash review.
4. Before task 4 adds any Amusant console word, add a static test against the `mg_glue.c` BLE allow-lists, or use a positive wired-source signal.
5. Before any G1 hardware step:
   - resolve the EXT_5V topology;
   - verify GPIO46 strapping;
   - land the ADR-6 PMIC lock before any code path that writes 0x06.

Fix these by the time the second seam patch lands in task 4:

- the content-level SDK tree guard with the untracked-file check (issue 3);
- the enforced link-level checks (issue 4);
- the worst-case test (issue 2);
- the `-PrepareOnly` negative run (issue 7);
- the nits (issues 9-14).

<details>
<summary>File map</summary>

- `scripts/v2/Build-AmusantV2.ps1`: new v2 build entry (pins, cache fetch, patch hash/apply/reverse, overlay, fingerprint wipe, build, checks, evidence).
- `scripts/v2/v2_tools.py`: LF normalization, `sdkconfig` checks, size/slot/signature report, symbol scan, component compare.
- `config/v2/sources.json`, `config/v2/dependencies.lock`: source manifest and component lock.
- `config/sdkconfig.muse-amusant-v2`, `config/sdkconfig.muse-amusant-v2-diag`: base overlay (OTA off, Amusant off) and Diag overlay.
- `components/amusant/` (`CMakeLists.txt`, `Kconfig`, `amusant_diag.c`, `amusant_diag_format.c`, `include/amusant_diag.h`): overlay component and diagnostic snapshot.
- `patches/v2/0001-amusant-diag-console-seam.patch`: `main` REQUIRES line and gated console hook.
- `tests/v2/test_v2_tooling.py`, `tests/v2/amusant_diag_test.c`, `tests/v2/run_host_c_tests.py`: Python tooling tests, C formatter tests, runner.
- `docs/v2/*.md`: audit, toolchain, device/build/serial baselines, restore test, gate report.
- `.kiro/specs/jellii-unleashed/*`: spec, tasks, Kiro metadata.

Full diff: `git diff main..feat/jellii-unleashed`.

</details>
