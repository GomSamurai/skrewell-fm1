#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Native Windows x64 builder for Skrewell-FM1 / Dinghy on JieLi AC791N (pi32v2).

Uses JieLi Windows Toolchain 2.5.3 (clang.exe, pi32v2-ld.exe, llvm-objcopy.exe,
llvm-objdump.exe, llvm-nm.exe) + the 3 verified AC79NN_SDK_V1.2.1_2023-12-13 files.
Preserves all anti-brick checks from Dinghy's build.py.
"""
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FW = ROOT / "firmware"
OUT = ROOT / "build" / "fw"
LDR = OUT / "loader"

DEFAULT_TC_BIN = ROOT / "build" / "jl_toolchain" / "C$" / "JL" / "pi32" / "bin"
DEFAULT_SDK = ROOT / "build" / "ac79_sdk"

sys.path.insert(0, str(ROOT / "tools"))
import fm1pkg_make  # noqa: E402
import lz4blk  # noqa: E402

APP_XIP = 0x02000120
APP_SLOT = 0x8DFBC
LOADER_LOAD = 0x01C0A800
LOADER_NAME = b"usb_hid_ota.bin"

# Keep -Os (never -O2, per Dinghy USB-MIDI stability note)
CFLAGS = ["-Os", "-ffunction-sections", "-fno-builtin", "-Wall", "-Wno-unused-function"]

SDK_SHA256 = {
    "uboot.boot": "4e3b4c220dc96641cb5a723f41e68ce41d5261ae9434bb33fbd7f2c59976ded4",
    "cfg_tool.bin": "276579954f076886a6a7694f65dc71c034a63a2c204b76749065c0ac7b010d1b",
    "cfg/eq_cfg_hw.bin": "41167491bffed4651750719c973d2758adeb9021a5670d02d6a53c85ed80ea7d",
}

DIS_LINE = re.compile(r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s*(.*)$", re.I)

MMIO_LIT = re.compile(
    r"\b0x0*(1[0-3][0-9a-f]{3}|4[0-3][0-9a-f]{3}|5[01][0-9a-f]{3}|1ee[0-9a-f]{4}|"
    r"1c7f[0-9a-f]{3}|20[0-9a-f]{5})u?l?\b", re.I
)
MMIO_CAST = re.compile(r"\(\s*(?:const\s+)?volatile\b[^()]*\*\s*\)(?!\s*&)")
MMIO_ASM = re.compile(r"\b(?:__asm__|asm)\b(?!\s+volatile\s*\(\s*\"\"\s*:::\s*\"memory\"\s*\))")


def find_tc_bin() -> Path:
    env_tc = os.environ.get("FM1_PI32_TOOLCHAIN") or os.environ.get("JIELI_TOOLCHAIN")
    candidates = []
    if env_tc:
        p = Path(env_tc)
        candidates.extend([p / "bin", p])
    candidates.extend([DEFAULT_TC_BIN, Path(r"C:\JL\pi32\bin")])
    for c in candidates:
        if (c / "clang.exe").exists() and (c / "pi32v2-ld.exe").exists():
            return c.resolve()
    raise SystemExit("JieLi Windows 2.5.3 toolchain not found (expected clang.exe & pi32v2-ld.exe).")


TC_BIN = find_tc_bin()


def run_tool(exe_name: str, *args) -> str:
    cmd = [str(TC_BIN / exe_name), *[str(a) for a in args]]
    r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stdout + r.stderr)
        raise SystemExit(f"build: {exe_name} failed (exit {r.returncode})")
    if r.stderr.strip():
        sys.stderr.write(r.stderr)
    return r.stdout


def run_all(*cmds):
    with ThreadPoolExecutor(len(cmds)) as ex:
        return list(ex.map(lambda c: run_tool(*c), cmds))


def crc16(d, c=0):
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else c << 1
        c &= 0xFFFF
    return c


def ldr_head(dcrc, a, b, attr, name):
    body = struct.pack("<HIIBBH16s", dcrc, a, b, attr, 0, 0, name)
    return struct.pack("<H", crc16(body)) + body


def ldr_wrap(image: bytes) -> bytes:
    blocks = bytearray()
    for i in range(0, len(image), 4096):
        raw = image[i:i + 4096]
        c = lz4blk.compress(raw)
        if len(c) > 4096 or lz4blk.decompress(c) != raw:
            raise SystemExit(f"loader: block {i // 4096} does not compress below 4096 B")
        blocks += struct.pack("<II", len(c), len(raw)) + c
    inner = ldr_head(crc16(image), len(image), LOADER_LOAD, 0, LOADER_NAME)
    body = inner + bytes(blocks)
    return ldr_head(crc16(body), 0x20, len(body), 0x41, LOADER_NAME) + body


def build_loader(screen_name: str, screen_colour: int) -> bytes:
    LDR.mkdir(parents=True, exist_ok=True)
    src = FW / "loader"
    flags = [
        "-target", "pi32v2", *CFLAGS,
        "-Ifirmware/hal", "-Ifirmware/src",
        f'-DLDR_NAME="{screen_name}"',
        f"-DLDR_COLOUR={screen_colour:#x}u",
    ]
    run_all(
        ("clang.exe", "-target", "pi32v2", "-c", src / "crt0_ldr.S", "-o", LDR / "crt0_ldr.o"),
        ("clang.exe", *flags, "-c", src / "loader.c", "-o", LDR / "loader.o"),
    )
    elf = LDR / "loader.elf"
    run_tool("pi32v2-ld.exe", "--gc-sections", "-e", "_start", "-T", src / "loader.ld",
             LDR / "crt0_ldr.o", LDR / "loader.o", "-o", elf)
    _, dis, hdr, syms = run_all(
        ("llvm-objcopy.exe", "-O", "binary", "-j", ".text", elf, LDR / "loader.bin"),
        ("llvm-objdump.exe", "-d", elf),
        ("llvm-objdump.exe", "-h", elf),
        ("llvm-nm.exe", elf),
    )
    (LDR / "loader.dis").write_text(dis, encoding="utf-8")
    for ln in hdr.splitlines():
        p = ln.split()
        # llvm-objdump -h columns: Idx Name Size VMA Type
        if len(p) >= 4 and p[1].startswith("."):
            try:
                sz = int(p[2], 16)
                vma = int(p[3], 16)
                if sz and vma >= 0x02000000:
                    raise SystemExit(f"loader: section {p[1]} at {p[3]} is outside RAM")
            except ValueError:
                pass
    image = (LDR / "loader.bin").read_bytes()
    if not image or len(image) > 0x14000:
        raise SystemExit("loader: image empty or too big")
    ota = ldr_wrap(image)
    (LDR / "ota.bin").write_bytes(ota)
    print(f"loader: image {len(image)} B at {LOADER_LOAD:#x}, ota.bin {len(ota)} B")
    return ota


def build_app(app_name: str, app_c: Path, product: str, version: str):
    OUT.mkdir(parents=True, exist_ok=True)
    flags = [
        "-target", "pi32v2", *CFLAGS,
        "-Ifirmware/hal", "-Ifirmware/src", "-Ifirmware/gen", "-Isrc",
        f'-DFELUCCA_ID="{product}"',
        f'-DAPP_VER="{version}"',
    ]
    run_all(
        ("clang.exe", "-target", "pi32v2", "-c", FW / "crt0.S", "-o", OUT / "crt0.o"),
        ("clang.exe", "-target", "pi32v2", "-c", FW / "hal" / "fm1_vec.S", "-o", OUT / "fm1_vec.o"),
        ("clang.exe", "-target", "pi32v2", "-c", FW / "hal" / "fm1_isr.S", "-o", OUT / "fm1_isr.o"),
        ("clang.exe", *flags, "-c", app_c, "-o", OUT / f"{app_name}.o"),
    )
    elf = OUT / f"{app_name}.elf"
    run_tool("pi32v2-ld.exe", "--gc-sections", "-e", "_start", "-T", FW / "app.ld",
             OUT / "crt0.o", OUT / "fm1_vec.o", OUT / "fm1_isr.o", OUT / f"{app_name}.o", "-o", elf)
    for sect in ("text.bin", "data.bin", "ramtext.bin"):
        (OUT / sect).unlink(missing_ok=True)
    *_, syms, dis, rt = run_all(
        ("llvm-objcopy.exe", "-O", "binary", "-j", ".text", elf, OUT / "text.bin"),
        ("llvm-objcopy.exe", "-O", "binary", "-j", ".data", elf, OUT / "data.bin"),
        ("llvm-objcopy.exe", "-O", "binary", "-j", ".ram_text", elf, OUT / "ramtext.bin"),
        ("llvm-nm.exe", elf),
        ("llvm-objdump.exe", "-d", elf),
        ("llvm-objdump.exe", "-d", "-j", ".ram_text", elf),
    )
    (OUT / f"{app_name}.dis").write_text(dis, encoding="utf-8")

    def symv(name):
        m = re.search(r"^([0-9a-f]+)\s+\S+\s+" + re.escape(name) + r"$", syms, re.M)
        if not m:
            raise SystemExit(f"Missing linker symbol: {name}")
        return int(m.group(1), 16)

    img = bytearray((OUT / "text.bin").read_bytes())
    for sect, lname in (("ramtext.bin", "_rt_load"), ("data.bin", "_data_load")):
        load = symv(lname)
        if load % 4:
            raise SystemExit(f"{lname} {load:#x} is not word aligned")
        blob = (OUT / sect).read_bytes() if (OUT / sect).exists() else b""
        if blob:
            if load - APP_XIP < len(img):
                raise SystemExit(f"{lname} overlaps the image")
            img += b"\xff" * (load - APP_XIP - len(img))
            img += blob
    img += b"\xff" * (-len(img) % 4)
    (OUT / f"{app_name}.bin").write_bytes(img)
    return bytes(img), syms, dis, rt


def check_image(img: bytes, syms: str, dis: str, rt: str):
    errors, notes = [], []

    def sym(name):
        m = re.search(r"^([0-9a-f]+)\s+\S+\s+" + re.escape(name) + r"$", syms, re.M)
        return int(m.group(1), 16) if m else 0

    if sym("_start") != APP_XIP:
        errors.append(f"_start is {sym('_start'):#x}, expected {APP_XIP:#x}")
    if img[:4] != bytes.fromhex("04818000"):
        errors.append(f"image starts with {img[:4].hex()}, not 04818000")

    rt_calls = [ln for ln in rt.splitlines() if re.search(r"\bcall\b", ln)]
    if rt_calls:
        errors.append(f".ram_text contains calls: {rt_calls[:3]}")
    else:
        notes.append(f".ram_text: {len([ln for ln in rt.splitlines() if DIS_LINE.match(ln)])} insns, no calls")

    for ln in dis.splitlines():
        mm = DIS_LINE.match(ln)
        if not mm:
            continue
        for v in re.findall(r"= (-?\d+) <|call -?\d+ <[^:>]*: ([0-9a-f]+) >", mm.group(3)):
            val = (int(v[0]) & 0xFFFFFFFF) if v[0] else int(v[1], 16) & 0xFFFFFFFF
            if 0xFFC00000 <= val < 0xFFD00000:
                errors.append(f"reference to ROM address {val:#010x}")

    if len(img) > APP_SLOT:
        errors.append(f"image {len(img)} B exceeds APP_SLOT ({APP_SLOT} B)")

    ram = sym("_bss_end") - 0x01C08000
    pool = sym("_pool_end") - 0x01C20000
    notes.append(f"image {len(img)} B / {APP_SLOT} B; RAM .data+.bss {ram} B / 98304 B; .pool {pool} B / 344064 B")
    if ram > 96 * 1024:
        errors.append(f"RAM .data+.bss {ram} B > 96 KiB")
    if pool > 336 * 1024:
        errors.append(f"POOL {pool} B > 336 KiB")
    return errors, notes


def mmio_check():
    def strip(s):
        s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
        return re.sub(r"//[^\n]*", "", s)

    defs = {}
    for h in sorted((FW / "hal").glob("*.h")):
        for m in re.finditer(r"^#define\s+(\w+)(?:\([^)]*\))?\s+(.*)$", strip(h.read_text(encoding="utf-8")), re.M):
            defs[m.group(1)] = m.group(2)
    regs = {n for n, b in defs.items() if re.search(r"\bvolatile\b", b)}
    while True:
        more = {n for n, b in defs.items() if n not in regs and set(re.findall(r"\w+", b)) & regs}
        if not more:
            break
        regs |= more

    errors = []
    scan_files = [
        *(FW / "src").glob("*.[ch]"),
        *(FW / "loader").glob("*.c"),
        *(ROOT / "src").glob("*.[ch]"),
    ]
    for f in sorted(scan_files):
        for no, ln in enumerate(strip(f.read_text(encoding="utf-8")).splitlines(), 1):
            where = f"{f.relative_to(ROOT)}:{no}"
            for rx, what in ((MMIO_LIT, "register/window address"),
                             (MMIO_CAST, "volatile pointer cast"),
                             (MMIO_ASM, "inline asm")):
                m = rx.search(ln)
                if m:
                    errors.append(f"{where}: {what} outside hal/ ({m.group(0).strip()})")
            used = set(re.findall(r"\b[A-Z_][A-Z0-9_]*\b", ln)) & regs
            if used:
                errors.append(f"{where}: HAL register macro {sorted(used)[0]} outside hal/")
    return errors


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--app", choices=["skrewell", "dinghy"], default="skrewell")
    ap.add_argument("--release", metavar="X.Y.Z", help="release version X.Y or X.Y.Z -> identity FM-1_757XYZ")
    args = ap.parse_args()

    fm1pkg_make.SDK = DEFAULT_SDK
    fm1pkg_make.set_board("fm1")
    for rel, sha in SDK_SHA256.items():
        got = hashlib.sha256(fm1pkg_make.sdk_file(rel)).hexdigest()
        if got != sha:
            raise SystemExit(f"SDK {rel} SHA-256 mismatch: {got} != {sha}")

    if args.app == "dinghy":
        app_c = FW / "src" / "dinghy.c"
        app_name = "dinghy"
        screen_name = "DINGHY"
        screen_colour = 0xB47F
        product = "FM-1_990"
        version = "0.0"
        out_fwsc = OUT / "dinghy.fwsc"
    else:
        app_c = FW / "src" / "skrewell_fm1.c"
        app_name = "skrewell_fm1"
        screen_name = "SKREWELL"
        screen_colour = 0x4F18
        product = "FM-1_757100"
        version = "1.0.0"
        if args.release:
            m = re.fullmatch(r"(\d)\.(\d)(?:\.(\d))?", args.release)
            if not m:
                raise SystemExit("--release must be X.Y or X.Y.Z")
            patch = m[3] if m[3] is not None else "0"
            product = f"FM-1_757{m[1]}{m[2]}{patch}"
            version = args.release
        out_fwsc = ROOT / "build" / "skrewell-fm1.fwsc"

    print(f"Toolchain: {TC_BIN}")
    ota = build_loader(screen_name, screen_colour)
    img, syms, dis, rt = build_app(app_name, app_c, product, version)
    errors, notes = check_image(img, syms, dis, rt)
    hal_err = mmio_check()
    errors += hal_err
    if not hal_err:
        notes.append("register access: hal/ only (clean)")
    for n in notes:
        print("  ok   ", n)
    for e in errors:
        print("  FAIL ", e)
    if errors:
        raise SystemExit("build: checks failed")

    pkg = fm1pkg_make.ufw(fm1pkg_make.flash_image(img, fm1pkg_make.KEY), ota, product)
    out_fwsc.write_bytes(pkg)
    pkg_sha = hashlib.sha256(pkg).hexdigest()
    print(f"package  {out_fwsc}  {len(pkg)} B, identity {product}, sha256={pkg_sha}")


if __name__ == "__main__":
    main()

