# Combined gate G1: independent pre-flash review (record)

Condensed record of the independent review made on 2026-12-15, before the owner's hardware session, of the then-local development tree (18 commits, about 86 files; scope in [`gate-g1-review-scope.md`](gate-g1-review-scope.md)). The review text itself is not reproduced; this file keeps the verdicts, the findings and what became of them, so that [`gate-g1.md`](gate-g1.md) and the other docs that cite S1 to S11 and N1 to N9 keep a target. The tree it reviewed was later split into the stacked PRs, so file and line references of the original no longer apply. Firmware items are marked "not re-verified": this PR changes no firmware.

**Question reviewed:** can flashing `Beta` and later `BetaRail` hurt the device or the owner's data, and will the session scripts do what the runbook says. **Result:** no blocker. The IR path was fail-closed everywhere the reviewer traced it (rail off by default and at boot, a reference-counted claim with a latched fault, a refusal when PMIC `PWR_SRC` shows an external 5 V, every RMT resource closed before the rail is released, Beta refusing the rail before any hardware call).

**Verdict (a), flash Beta: APPROVE WITH CONDITIONS. Verdict (b), flash BetaRail after the Beta checks pass: APPROVE WITH CONDITIONS.** Both sets of conditions were met or turned into bench rules before the sessions (table below). Both flashes then ran and passed ([`gate-g1.md`](gate-g1.md) sections 4.2 and 4.5).

Method, as recorded by the reviewer: host-only. Python suite 141 tests OK, 3 skipped; host C tests PASS; a secret scan over every changed file; regex scans of the diff for MAC, IPv4, UUID, token, SSID and profile-path patterns. No device, no esptool, no firmware build.

## Findings and their status

| ID | Finding (severity as rated by the reviewer) | Status |
| --- | --- | --- |
| S1 | Runbook commands did not run (a variable holding a command line cannot be invoked) | Fixed in the runbook of the development tree; the commands of [`session-toolkit.md`](session-toolkit.md) use `powershell -File` directly |
| S2 | `Flash-Image.ps1` checked offsets and the app hash but not the sizes or hashes of the other three files, so an oversized small file could reach NVS | Fixed: size caps 0x10000, 0x1000, 0x2000, 0x3E0000 and required SHA-256 for bootloader, partition table and otadata; negative tests in `tests/v2/test_session_tools.py` |
| S3 | Abort criterion used the IR `state` field instead of `rail_claims` and `rail_fault` | Fixed in [`gate-g1.md`](gate-g1.md) section 2 |
| S4 | Restore wording was stronger than the evidence (G0 R13 open: a restore after a re-pair may need pairing again) | Fixed in the gate text |
| S5 | `-Send` with two words was refused (PowerShell `-File` joins a comma list into one string) | Fixed: `capture.py` splits on `;` and `,`, still allowing only the three read-only words; unit test |
| S6 | `power_off()` neither releases the rail nor cancels IR | Tracked (a seam change would alter every image). Bench rule in `gate-g1.md` section 2; analysis in [`ir-service.md`](ir-service.md) 7.1. Not re-verified on the current tree |
| S7 | Reset, panic and brown-out behaviour of the rail was not analysed | Fixed (documentation): `ir-service.md` 7.1 |
| S8 | A real Wi-Fi BSSID in a test fixture of the development branch | Not carried over: the toolkit test on this branch uses synthetic values only, marked for the scanner. The development branch must not be pushed |
| S9 | The Muse command core could stall the WS task up to about 3.5 s under lock contention | Tracked. Not re-verified |
| S10 | Codec amp state could be lost under PMIC lock contention (`amp_from_codec()` returns before storing the wanted state) | Tracked. Not re-verified |
| S11 | ElevenLabs TLS memory during Link not measured | Runbook step added on the development branch; ElevenLabs on hardware is NOT RUN ([`gate-g1.md`](gate-g1.md) 4.4) |
| N1 | `Backup-Flash.ps1 -Name` with `..\` or 8.3 names escapes the repository check | Fixed in PR #8 council round 1 (R1-1): `-Name`, the capture tag and the `-LogDir` / `--out-dir` folders are checked against an allowlist and a resolved-path containment test, and fail closed. Symbolic links and junctions are not resolved ([`session-toolkit.md`](session-toolkit.md) known limits) |
| N2 | The NVS-offset check of the flash script is a string test, with no negative dry run recorded | Partly closed in round 1: a static test lists every hex offset in the script (only the four allowed ones and the size caps may appear), and dry-run tests refuse an NVS entry, a repeated offset and a path outside the build folder. Those dry-run tests run on Windows PowerShell only ([`session-toolkit.md`](session-toolkit.md) "What the tests cover") |
| N3, N8 | Wording in a Muse source comment; `ir.send` in Beta answers `denied` with a text that blames the user rather than the build gate | Open, source strings |
| N4 | `ir-service.md` wording on `read_power()`; an unsourced Grove 1 A rating | Fixed in `ir-service.md` (rating marked UNSOURCED) |
| N5 | FeatureOff and Upstream variants not rebuilt after the G1 seams | Open: needed before a final release claim |
| N6, N7 | Store read-back after a successful write; worker and store stack high-water not measured | Open |
| N9 | Task UUIDs in `.kiro/specs/**/tasks.meta.json` | Open: check before any push; the scanner allows them for those paths |

## Conditions of the two verdicts

- **(a) Beta:** runbook call form (S1), per-file caps and hashes (S2), a restore dry run against the fresh backup and the earlier known-good image, restore wording (S4), the bench topology (bare device, USB only). Done; the dry run on the fresh backup was a session step.
- **(b) BetaRail:** Session A passes in full; a fresh backup and the typed app hash at the flash; rail criterion (S3) and capture form (S5) fixed; S6 closed or the bench rule applied (the rule was applied); the reset and panic analysis recorded (S7); the owner confirms nothing is on Grove or the Hat; watch for heat, smell or flicker at the first learn.

## After the review

The review predates the TX presets, the raw dump and the RX isolation probe. The receive limit ([`gate-g1.md`](gate-g1.md) 4.6) and the TX hardware run (4.7) were not part of it. The TX presets have their own review trail in [`ir-tx-presets.md`](ir-tx-presets.md).
