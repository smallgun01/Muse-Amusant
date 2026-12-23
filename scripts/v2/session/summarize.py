#!/usr/bin/env python3
"""Redacted summary of a capture.py raw log (docs/v2/gate-g1.md, evidence phase).

Reads one or more raw logs and prints the key lines only: boot, heap heartbeats
(first/last and minimum free), link.register size/ack, PTT, TTS, IR bench and
diag words, errors. MAC and IP addresses, Wi-Fi names, ids, tokens and keys are
replaced before anything is printed. The output is meant to be pasted into
docs/v2/gate-g1.md; the raw log is not.

    python scripts/v2/session/summarize.py .cache/v2/evidence/session/beta-boot-*.raw.log
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

_MAC = re.compile(r"\b[0-9A-Fa-f]{2}(?:[:-][0-9A-Fa-f]{2}){5}\b")
_IPV4 = re.compile(r"\b\d{1,3}(?:\.\d{1,3}){3}\b")
_UUID = re.compile(r"\b[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\b")
_NODE = re.compile(r"\b(homelink|node|Muse)-[0-9A-Za-z]{4,}\b")
_LONG = re.compile(r"\b[A-Za-z0-9_\-+/=]{28,}\b")
_HEX = re.compile(r"\b[0-9a-fA-F]{16,}\b")
# Wi-Fi names appear after fixed phrases in the upstream log lines or as ssid=...
_SSID = [
    re.compile(r"(?i)(first:\s*)[^)\r\n]+"),
    re.compile(r"(?i)(saved network\s+)\S.*$"),
    re.compile(r"(?i)(connected with\s+)[^,]+"),
    re.compile(r"(?i)(\bssid[s]?\s*[=:]\s*)[^,;\r\n]+"),
    re.compile(r"(?i)(\bnetwork\s*[=:]\s*)[^,;\r\n]+"),
]
# Credentials. Applied in this order, before the identifier patterns below.
# 1. "Authorization: <scheme> <credential>" (header, kv or JSON form): the whole value goes, scheme included.
_AUTH = re.compile(
    r"""(?i)(\bauthorization\b["']?\s*[=:]\s*)(?:"[^"]*"|'[^']*'|(?:(?:bearer|basic|digest|token)\s+)?[^\s,;&)}\]]+)""")
# 2. A bare "Bearer <credential>" anywhere; "Basic <base64>" only when the word after it looks like base64
#    (so that ordinary prose such as "Basic settings" is kept).
_BEARER = re.compile(r"(?i)\b(bearer)\s+[^\s,;&)}\]\"']+")
_BASIC = re.compile(r"\b([Bb]asic)\s+(?=[A-Za-z0-9+/][a-z]*[A-Z0-9+/])[A-Za-z0-9+/]{8,}={0,2}")
# 3. key=value, key: value and JSON "key": "value" (quoted or not) for the names below, with optional
#    prefixes such as device_token, x-api-key, client_secret.
_SECRET = re.compile(
    r"""(?i)(?<![A-Za-z0-9])["']?((?:[A-Za-z0-9]+[_.-])*(?:api[-_ ]?key|access[-_]?token|refresh[-_]?token|id[-_]?token"""
    r"""|token|secret|password|passwd|pwd|psk|key))(?![A-Za-z0-9])["']?\s*[=:]\s*"""
    r"""(?:"[^"]*"|'[^']*'|[^\s,;&)}\]]+)""")


def redact(text: str) -> str:
    out = _AUTH.sub(lambda m: m.group(1) + "<redacted>", text)
    out = _BEARER.sub(lambda m: m.group(1) + " <redacted>", out)
    out = _BASIC.sub(lambda m: m.group(1) + " <redacted>", out)
    out = _SECRET.sub(lambda m: f"{m.group(1)}=<redacted>", out)
    for rx in _SSID:
        out = rx.sub(lambda m: m.group(1) + "<ssid>", out)
    out = _MAC.sub("<mac>", out)
    out = _UUID.sub("<id>", out)
    out = _IPV4.sub("<ip>", out)
    out = _NODE.sub(lambda m: m.group(1) + "-<id>", out)
    out = _HEX.sub("<hex>", out)
    out = _LONG.sub("<id>", out)
    return out


_STAMP = re.compile(r"^\[\s*(\d+\.\d+)\s+[0-9:]+\]\s?")
_HB = re.compile(r"link\.heartbeat: hb t=(\d+)s setup=(\S+) wifi=(\S+) ws=(\S+) raw=(\S+) ble=(\S+) "
                 r"int=(\d+)K/(\d+)K min=(\d+)K dma=(\d+)K/(\d+)K psram=(\d+)K")
_REG = re.compile(r"sent link\.register \((\d+) bytes\)")
_BOOT = re.compile(r"boot: |rst:0x|Firmware version|muse: ready|OTA image validated|running image not validated|ESP-IDF v")
_ERR = re.compile(r"(?:^|\s)E \(\d+\)|panic|abort\(|Guru Meditation|brownout|Brownout|Rebooting|watchdog|assert failed", re.I)
_KEEP = [
    ("boot", _BOOT),
    ("link", re.compile(r"link\.register acked|sent link\.register|link\.heartbeat: sent|ws connected|control WS")),
    ("ptt", re.compile(r"PTT (?:down|up)")),
    ("tts", re.compile(r"@tts|tts\.")),
    ("ir", re.compile(r"@amusant\.ir|amusant_ir|\bir\.(?:list|send)\b|IR (?:learn|send)")),
    ("heap", re.compile(r"HEAP after")),
]


def _split(line: str) -> tuple[float | None, str]:
    m = _STAMP.match(line)
    if not m:
        return None, line.rstrip("\n")
    return float(m.group(1)), line[m.end():].rstrip("\n")


def _diag(text: str) -> str | None:
    i = text.find("@amusant.diag ")
    if i < 0:
        return None
    try:
        d = json.loads(text[i + len("@amusant.diag "):])
    except ValueError:
        return "@amusant.diag (unparsed)"
    keep = {k: d.get(k) for k in ("t_ms", "reset", "link", "flags", "leases", "int", "dma") if k in d}
    return "@amusant.diag " + json.dumps(keep, separators=(",", ":"))


def summarize(lines: list[str], max_per_kind: int = 40) -> str:
    kept: dict[str, list[str]] = {k: [] for k, _ in _KEEP}
    kept["diag"], kept["error"] = [], []
    hbs: list[tuple[float | None, tuple]] = []
    total = 0
    for raw in lines:
        total += 1
        ts, text = _split(raw)
        stamp = f"{ts:9.3f}" if ts is not None else "        ?"
        m = _HB.search(text)
        if m:
            hbs.append((ts, m.groups()))
            continue
        d = _diag(text)
        if d:
            kept["diag"].append(f"{stamp} {redact(d)}")
            continue
        if _ERR.search(text):
            kept["error"].append(f"{stamp} {redact(text)[:200]}")
        for kind, rx in _KEEP:
            if rx.search(text):
                kept[kind].append(f"{stamp} {redact(text)[:200]}")
                break
    out = [f"lines: {total}"]
    if hbs:
        t0, f = hbs[0]
        t1, last = hbs[-1]
        dma_free = [int(h[1][9]) for h in hbs]
        dma_largest = [int(h[1][10]) for h in hbs]
        int_min = [int(h[1][8]) for h in hbs]
        out.append(f"heartbeats: {len(hbs)}; first t={f[0]}s setup={f[1]} wifi={f[2]} ws={f[3]} ble={f[5]}; "
                   f"last t={last[0]}s setup={last[1]} wifi={last[2]} ws={last[3]} ble={last[5]}")
        out.append(f"heap over heartbeats: dma free min {min(dma_free)}K, dma largest min {min(dma_largest)}K, "
                   f"int min-ever min {min(int_min)}K (Link-up G0 reference: dma 28K/20K, int min 28K)")
        out.append(f"ws=up heartbeats: {sum(1 for h in hbs if h[1][3] == 'up')} of {len(hbs)}")
    else:
        out.append("heartbeats: none")
    for kind in ("boot", "link", "ptt", "tts", "ir", "heap", "diag", "error"):
        items = kept[kind]
        out.append(f"-- {kind}: {len(items)} line(s)")
        out.extend("  " + s for s in items[:max_per_kind])
        if len(items) > max_per_kind:
            out.append(f"  ... {len(items) - max_per_kind} more in the raw log")
    reg = [m.group(1) for m in (_REG.search(_split(l)[1]) for l in lines) if m]
    out.append("link.register sizes: " + (", ".join(reg) if reg else "none seen"))
    return "\n".join(out)


def main(argv: list[str] | None = None) -> int:
    paths = (argv if argv is not None else sys.argv[1:])
    if not paths:
        print(__doc__)
        return 2
    for p in paths:
        path = Path(p)
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        print(f"=== {path.name} ===")
        print(summarize(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main())
