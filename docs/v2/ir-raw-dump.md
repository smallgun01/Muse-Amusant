# IR raw timing dump (bench diagnostic)

Status: BetaRail only, wired console only, developer bench. Not a feature for users. Nothing is decoded on the device.

## Why

The built-in receiver path on the StickS3 delivers each mark as a short (~80 us) low pulse, but the intervals between
pulse starts are accurate. A learn decodes NEC from a 64-symbol capture and prints only the first 12 symbols of a rejected
capture, so air-conditioner frames (Hitachi family, 100+ pulses) and merged marks cannot be analysed. The dump captures
whole frames so an offline script can decode them by intervals and combine several captures.

## Word

```
>amusant.ir dump <seconds>      seconds = 5..60 (digits only)
>amusant.ir cancel              ends a running dump
```

Output (wired console, one line each, every line at most about 400 characters):

```
@amusant.ir dump pending seconds=45 (...)
@amusant.ir.raw seq=<n> part=<k>/<m> t_ms=<rel> n=<symbols> [l:d,l:d,...]
@amusant.ir.raw end captures=<n> dropped=<n> reason=<time|max|cancelled|preempted|io_error>
```

- `seq`: 1.. per session. `t_ms`: milliseconds since the session started, taken when the capture was read.
- `n`: RMT symbols in the capture. The list has `l:d` entries (level and microseconds), two per symbol, in order, up to the
  first zero-duration half symbol. At most 36 entries per `part`, so `m = ceil(entries / 36)`.
- The receiver is active low: level 0 is a mark. The offline decoder works from the start times of the low pulses.
- Bounds: 5..60 s, at most 80 captures per session (then `reason=max`), receive buffer 512 symbols (internal RAM, no DMA,
  learn keeps its 64). `dropped` counts captures that filled the 512-symbol buffer or could not be stashed.
- The receiver is re-armed right after each capture is copied; the copy is printed afterwards. Captures arriving while the
  copy is still being printed are not lost to the printing, but a second remote press within the print time of the first
  can still merge into one capture when the gap is below the 20 ms idle limit.

## Safety

Same as a learn: leases IR_RX + RAIL_5V + AUDIO_EXCL, the board's EXT_5V claim and speaker-amp exclusion, one cleanup path,
the same retry of a failed release. Refused with `denied` when `CONFIG_AMUSANT_IR_RAIL_ALLOWED` is off, `busy` when another
transaction, a pending release or audio holds the resources. A bare StickS3 on USB only (nothing on Grove or the Hat bus).

Reachability: the word passes the same positive wired check as every `amusant.ir` word; the broker admits the `IR_DUMP`
action for `AMUSANT_SRC_BENCH` only (Tools UI, rules and Muse get `denied`); no Muse command, Link message or BLE allow-list
entry exists for it.

## Gate

`CONFIG_AMUSANT_IR_RAW_DUMP` (default n, depends on `AMUSANT_IR_BENCH && AMUSANT_IR_RAIL_ALLOWED`), set only in
`config/sdkconfig.muse-amusant-v2-rail` (BetaRail). Off: `amusant_ir_dump.c` is not compiled, the service and broker
code is excluded, no buffer, no word. `scripts/v2/v2_tools.py` (report schema 8) fails a build that links an
`amusant_ir_dump_*` / `amusant_ir_set_dump_port` symbol without the gate, or lacks one with it.

## Tests

`tests/v2/amusant_ir_dump_test.c` (host, built with the gate on): chunking and bounds, re-arm before print, the 80-capture
and time ends, dropped counts, refusals (rail not allowed, bad range, busy, audio, missing hooks), start and mid-session
failure injection with exact release, a failed rail release and its retry, broker source and range rules.
`RawDumpGateTests` in `tests/v2/test_v2_tooling.py`: gate placement, Kconfig, CMake, link rules, off-build objects, wired-only
and bench-only static checks, timing-only output. The BLE allow-list test includes the dump word.
## Build evidence (BetaRail, repo head 217b5a3ab21f0c11bca3d99213b4b061c0e0b21e)
Report schema 8: config_problems and link_problems empty, no tracked changes in the repo. `CONFIG_AMUSANT_IR_RAW_DUMP=y`,
`CONFIG_AMUSANT_IR_PRESETS=y`, `CONFIG_AMUSANT_IR_RAIL_ALLOWED=y`; `amusant_ir_dump` symbols linked (4).
Signed app 3411968 bytes in a 4063232-byte slot, free 651264 bytes (636.0 KiB, 16.0 %).
SHA-256: app `ec4ea13368cac33d3d55e4bae3e5cf2186db76e223759f0eb1b8c70b06dcae27`, bootloader
`e12abaa56f6debe2f3daafb7d7f8f40526a36d6938ba7e17ea209e59b75f8c7f`, partition table
`67b8fece16bf24b7ce2acacbfeeb6fbbfb643437f039931c0a153dbc155340b2`, otadata
`7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f`.
