"""Task 3 phase R1: sanity checks of an 8 MiB whole-flash image before a
full-image write. Read-only; never decodes or prints NVS contents.

Checks: size 8,388,608; bootloader image at 0x0 (magic 0xE9, chip id
ESP32-S3, header checksum, appended SHA-256); partition table at 0x10000
(entries + MD5 entry) equal to the expected 7-entry geometry; app image in
ota_0 (checksum, appended SHA-256, app descriptor); otadata entries (CRC).

Moved unchanged from .cache/v2/evidence/restore/ (G0 close-out); used by
Restore-Image.ps1 in this directory.

usage: python check_image.py IMAGE [--expect-version V]
exit code 0 = all checks PASS, 1 = any FAIL
"""
import argparse
import hashlib
import struct
import sys
import zlib

SIZE = 0x800000
PT_OFF = 0x10000
EXPECTED_PT_SHA256 = "67b8fece16bf24b7ce2acacbfeeb6fbbfb643437f039931c0a153dbc155340b2"
EXPECTED_PARTS = [  # name, type, subtype, offset, size
    ("nvs", 1, 0x02, 0x11000, 0xC000),
    ("otadata", 1, 0x00, 0x1D000, 0x2000),
    ("phy_init", 1, 0x01, 0x1F000, 0x1000),
    ("ota_0", 0, 0x10, 0x20000, 0x3E0000),
    ("ota_1", 0, 0x11, 0x400000, 0x3E0000),
    ("prod_data", 1, 0x40, 0x7E0000, 0x1000),
    ("prod_bak", 1, 0x41, 0x7E1000, 0x1000),
]
CHIP_ID_ESP32S3 = 9
OTA_STATES = {0: "NEW", 1: "PENDING_VERIFY", 2: "VALID", 3: "INVALID",
              4: "ABORTED", 0xFFFFFFFF: "UNDEFINED"}

ap = argparse.ArgumentParser()
ap.add_argument("image")
ap.add_argument("--expect-version", default=None)
a = ap.parse_args()

data = open(a.image, "rb").read()
fails = 0


def check(name, ok, detail=""):
    global fails
    if not ok:
        fails += 1
    print(f"{'PASS' if ok else 'FAIL'}  {name}{('  ' + detail) if detail else ''}")


def cstr(b):
    return b.split(b"\0", 1)[0].decode("utf-8", "replace")


def validate_image(off, limit):
    """Return (ok, info) for an ESP image at off: magic, chip id,
    checksum and appended SHA-256 (as the 2nd-stage loader checks)."""
    if data[off] != 0xE9:
        return False, f"magic {data[off]:#04x}"
    nseg = data[off + 1]
    chip_id = struct.unpack_from("<H", data, off + 12)[0]
    hash_appended = data[off + 23]
    pos = off + 24
    csum = 0xEF
    for _ in range(nseg):
        _load, ln = struct.unpack_from("<II", data, pos)
        if pos + 8 + ln > off + limit:
            return False, "segment runs past the region"
        seg = data[pos + 8: pos + 8 + ln]
        for b in seg:
            csum ^= b
        pos += 8 + ln
    pos = ((pos + 1 + 15) & ~15)  # checksum byte is the last byte of 16-byte padding
    stored = data[pos - 1]
    end = pos + (32 if hash_appended == 1 else 0)
    sha_ok = True
    if hash_appended == 1:
        sha_ok = hashlib.sha256(data[off:pos]).digest() == data[pos:end]
    info = (f"segments={nseg} chip_id={chip_id} len={end - off} checksum={'ok' if stored == csum else 'BAD'} "
            f"sha256_appended={'ok' if sha_ok else 'BAD'}")
    ok = chip_id == CHIP_ID_ESP32S3 and stored == csum and sha_ok and hash_appended == 1
    return ok, info


check("size is 8,388,608 bytes", len(data) == SIZE, f"size={len(data)}")
if len(data) != SIZE:
    sys.exit(1)
print(f"      image sha256={hashlib.sha256(data).hexdigest()}")

# Bootloader
ok, info = validate_image(0x0, PT_OFF)
d = 24 + 8
bdesc = ""
if data[d] == 0x50:
    bdesc = f" idf={cstr(data[d + 8:d + 40])} built={cstr(data[d + 40:d + 64])}"
check("bootloader @0x0 image (magic 0xE9, ESP32-S3, checksum, SHA-256)", ok, info + bdesc)
print(f"      bootloader header: flash_mode={data[2]} speed_size={data[3]:#04x}")

# Partition table
pt = data[PT_OFF:PT_OFF + 0xC00]
parts, md5_ok, i = [], False, 0
for i in range(0, 0xC00, 32):
    e = pt[i:i + 32]
    magic = struct.unpack_from("<H", e)[0]
    if magic == 0xEBEB:
        md5_ok = hashlib.md5(pt[:i]).digest() == e[16:32]
        break
    if magic != 0x50AA:
        break
    t, s, o, z = struct.unpack_from("<BBII", e, 2)
    parts.append((cstr(e[12:28]), t, s, o, z))
check("partition table MD5 entry", md5_ok, f"entries={len(parts)}")
check("partition table geometry = expected 7 entries", parts == EXPECTED_PARTS)
check("partition table bytes = recorded table (67b8fece...)",
      hashlib.sha256(pt).hexdigest() == EXPECTED_PT_SHA256)

# App in ota_0
ok, info = validate_image(0x20000, 0x3E0000)
check("ota_0 app image (checksum, SHA-256)", ok, info)
d = 0x20000 + 24 + 8
if struct.unpack_from("<I", data, d)[0] == 0xABCD5432:
    ver, proj = cstr(data[d + 16:d + 48]), cstr(data[d + 48:d + 80])
    t, dt, idf = cstr(data[d + 80:d + 96]), cstr(data[d + 96:d + 112]), cstr(data[d + 112:d + 144])
    check("ota_0 app descriptor readable", True,
          f"project={proj} version={ver} idf={idf} built={dt} {t} secure_version={struct.unpack_from('<I', data, d + 4)[0]}")
    if a.expect_version is not None:
        check(f"ota_0 version = {a.expect_version}", ver == a.expect_version and proj == "muse-gadget")
else:
    check("ota_0 app descriptor readable", False, "no 0xABCD5432 magic")

# otadata
for k in range(2):
    e = data[0x1D000 + k * 0x1000: 0x1D000 + k * 0x1000 + 32]
    seq, = struct.unpack_from("<I", e, 0)
    st, crc = struct.unpack_from("<II", e, 24)
    if seq == 0xFFFFFFFF:
        print(f"      otadata[{k}] erased")
    else:
        crc_ok = crc == zlib.crc32(e[0:4], 0xFFFFFFFF)
        check(f"otadata[{k}] CRC", crc_ok, f"seq={seq} state={OTA_STATES.get(st, hex(st))}")

# NVS: page-state counts only
counts = {}
names = {0xFFFFFFFF: "EMPTY", 0xFFFFFFFE: "ACTIVE", 0xFFFFFFFC: "FULL",
         0xFFFFFFF8: "FREEING", 0xFFFFFFF0: "CORRUPT"}
for pg in range(0x11000, 0x11000 + 0xC000, 0x1000):
    k = names.get(struct.unpack_from("<I", data, pg)[0], "OTHER")
    counts[k] = counts.get(k, 0) + 1
print(f"      nvs page states (counts only): {counts}")
check("nvs has no CORRUPT/OTHER page state", "CORRUPT" not in counts and "OTHER" not in counts)

print("RESULT:", "PASS" if fails == 0 else f"FAIL ({fails})")
sys.exit(0 if fails == 0 else 1)
