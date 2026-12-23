# Combined gate G1: independent review scope (record)

Scope that was given to the reviewer before the owner's hardware session. Not a review itself; the review is [`gate-g1-review.md`](gate-g1-review.md) and the gate record is [`gate-g1.md`](gate-g1.md). The original range was a local development branch, which this repository does not carry; the areas below name where the reviewed code lives on `main` now.

**Question:** is it safe for the owner to flash the `Beta` image, and later the `BetaRail` image, on the real StickS3, and will the session scripts do what the runbook says?

| Area | Files on `main` | Look for |
| --- | --- | --- |
| Flash path (highest risk) | `scripts/v2/session/Flash-Image.ps1`, `Backup-Flash.ps1`, `scripts/v2/restore/Restore-Image.ps1` | Only 0x0, 0x10000, 0x1d000, 0x20000 can be written; the app hash, fresh-backup and typed-confirmation gates cannot be bypassed; no erase; behaviour on a failed write; a backup cannot land in the repository |
| Capture and redaction | `scripts/v2/session/capture.py`, `Capture.ps1`, `summarize.py` | Listen-only by default; `--send` limited to read-only words; the redaction misses no MAC, IP, SSID, id or key pattern in the logs the device prints |
| Hardware seam, IR rail and amp | `patches/v2/0002-*.patch`, `components/amusant/amusant_ir_esp.c`, `amusant_ir.c`, `amusant_broker.c`, `amusant_lease.c` | PMIC read-modify-write under the lock; the rail off on every path including failures; topology check before the boost; the rail gate off in Beta; GPIO46 low at boot |
| Schematic claims | [`ir-service.md`](ir-service.md) 2.1 | Claims match the K150 V0.6 schematic and the M5PM1 datasheet; labels honest |
| Muse commands, store, Tools UI | `patches/v2/0004`-`0006`, `components/amusant/amusant_muse.c`, `amusant_store*.c`, `amusant_tools*.c` | No transmit without opt-in, permission and a current session; input validation; owner wipe; NVS writes only from an internal-RAM stack |
| Companion patches | `patches/v2/0007`-`0011` | Behind their own gates; lazy BLE and lifecycle regressions against v1; no secrets (the ElevenLabs key is wired-only and RAM only) |
| Build gates | `scripts/v2/Build-AmusantV2.ps1`, `v2_tools.py`, `config/sdkconfig.muse-amusant-v2-*`, `config/v2/sources.json` | Off-builds link no feature code; BetaRail differs from Beta only by the rail symbol; signature and link checks enforced |
| Tests | `tests/v2/` | Host tests exercise the real code, not mocks of it |

**Not in scope:** v1 files (unchanged), deferred tasks, anything under `.cache/`.

**Images under review (historical, combined tree):** Beta app SHA-256 `278a3058...`, BetaRail `82629120...` ([`gate-g1.md`](gate-g1.md) section 3).

**Expected output:** a verdict (approve, approve with conditions, reject) and findings by severity, before the owner schedules the session.
