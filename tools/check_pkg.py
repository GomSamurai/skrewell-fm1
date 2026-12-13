#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Re-read a built .fwsc and prove it is what we meant to ship (audit W-09: the package was written but
never validated). Checks the identity string, the UFW header CRCs, both file entries with their own CRCs
and the package size. The app image inside flash.bin is NOT inspected here: the flash map is SFC-encrypted
with the chip key, so the image, its entry point, its ROM references and its slot size are validated by
build_fw.py before packing. Exit 0 only when everything matches.

    python tools/check_pkg.py build/skrewell-fm1.fwsc --product FM-1_757140
"""
import argparse
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import fm1pkg_make as pk  # noqa: E402

APP_XIP_MARK = bytes.fromhex("04818000")
APP_OFF_IN_FLASH = 0x4000
UFW_MAX = 0x100000          # 1 MiB part


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("pkg", type=Path)
    ap.add_argument("--product", help="expected identity (e.g. FM-1_757140)")
    a = ap.parse_args()

    errors, notes = [], []
    raw = a.pkg.read_bytes()
    if not raw:
        print("FAIL: empty package")
        return 1
    if len(raw) > UFW_MAX:
        errors.append(f"package {len(raw)} B is larger than the 1 MiB part")

    # ---- the identity: one marker byte after each of the first twenty 0x2F-byte blocks
    ident = ""
    for i in range(20):
        m = raw[i * 0x30 + 0x2F]
        if m == 0x7D:                       # padding marker: the name ends here
            continue
        c = (m - (i + 1)) & 0xFF
        if not (32 <= c < 127):
            errors.append(f"identity marker {i} decodes to a non-printable byte ({c:#04x})")
            c = ord("?")
        ident += chr(c)
    if not ident:
        errors.append("no identity in the package")
    if a.product and ident != a.product:
        errors.append(f"identity is {ident!r}, expected {a.product!r}")
    notes.append(f"identity {ident!r}")

    # ---- strip the markers and read the UFW container
    logical = bytearray()
    for i in range(20):
        logical += raw[i * 0x30:i * 0x30 + 0x2F]
    logical += raw[20 * 0x30:]

    hdr = bytearray(logical[0:0x40])
    pk.enc(hdr, 0, 0x40)
    total, nfiles = struct.unpack_from("<IH", hdr, 4)
    if struct.unpack_from("<H", hdr, 0)[0] != pk.crc16(hdr[2:0x40]):
        errors.append("UFW header CRC mismatch")
    if hdr[16:16 + len(pk.UFW_CHIP)] != pk.UFW_CHIP:
        errors.append(f"chip tag {hdr[16:22]!r} is not {pk.UFW_CHIP!r}")
    if total != len(logical):
        errors.append(f"header total {total} B vs {len(logical)} B of data")
    notes.append(f"{nfiles} file(s), {total} B logical, chip {hdr[16:22].decode('ascii', 'replace')}")

    lst = logical[0x40:0x40 + 0x50 * nfiles]
    if struct.unpack_from("<H", hdr, 2)[0] != pk.crc16(lst):
        errors.append("UFW entry-list CRC mismatch")

    seen = set()
    for i in range(nfiles):
        e = bytearray(lst[i * 0x50:(i + 1) * 0x50])
        pk.enc(e, 0, 0x50)
        typ, idx, crc, _r, off, ln, ln32 = struct.unpack_from("<HHHHIII", e, 0)
        name = e[0x40:0x50].split(b"\x00")[0].decode("ascii", "replace")
        seen.add(typ)
        data = logical[off:off + ln]
        if len(data) != ln:
            errors.append(f"{name}: {len(data)} B of {ln}")
        elif pk.crc16(data) != crc:
            errors.append(f"{name}: CRC mismatch")
        if ln32 < ln:
            errors.append(f"{name}: aligned length smaller than the payload")
        if typ == 0:
            if name != "flash.bin":
                errors.append(f"type 0 is {name!r}, expected flash.bin")
            # the flash image is SFC-encrypted with the chip key, so its contents are not inspected here:
            # build_fw.py has already checked the app image (entry point, ROM refs, slot size) before packing
            if len(data) != pk.FLASH_SIZE:
                errors.append(f"flash.bin is {len(data)} B, expected the {pk.FLASH_SIZE} B flash map")
            notes.append(f"flash.bin {len(data)} B (whole flash map)")
        if typ == 100:
            if name != "ota.bin":
                errors.append(f"type 100 is {name!r}, expected ota.bin")
            if ln > 0x14000:
                errors.append(f"ota.bin {ln} B exceeds the loader window (0x14000)")
            notes.append(f"ota.bin {ln} B (update loader)")
    for need, what in ((0, "flash.bin"), (100, "ota.bin")):
        if need not in seen:
            errors.append(f"missing {what} (type {need})")

    for n in notes:
        print("  ok   ", n)
    for e in errors:
        print("  FAIL ", e)
    print("PACKAGE OK" if not errors else "PACKAGE FAILED")
    return 0 if not errors else 1


if __name__ == "__main__":
    sys.exit(main())
