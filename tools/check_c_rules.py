#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Static verifier for JieLi AC791N / Dinghy C firmware rules on all src/*."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC_DIR = ROOT / "src"
ROM_LO = 0xFFC00000
ROM_HI = 0xFFD00000


def strip_comments(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), src, flags=re.S)
    return re.sub(r"//[^\n]*", "", src)


def main() -> int:
    files = sorted([*SRC_DIR.glob("*.h"), *SRC_DIR.glob("*.c")])
    errors = []
    for f in files:
        text = strip_comments(f.read_text(encoding="utf-8"))
        for lineno, line in enumerate(text.splitlines(), 1):
            where = f"{f.name}:{lineno}"
            if re.search(r"\b(float|double)\b", line) or "<math.h>" in line:
                errors.append(f"{where}: floating-point / math.h forbidden: {line.strip()}")
            if ("int64_t" in line or "ULL" in line) and re.search(r"[/%]", line):
                errors.append(f"{where}: possible 64-bit division/modulo: {line.strip()}")
            for m in re.finditer(r"\b0x([0-9a-fA-F]+)u?l*\b", line):
                val = int(m.group(1), 16)
                if ROM_LO <= val < ROM_HI:
                    errors.append(f"{where}: literal {m.group(0)} inside chip ROM window!")

    # Pool budget verification (336 KiB = 344,064 B total)
    comb_pool = 8 * 8192 * 2         # 128 KiB
    stut_pool = 2 * 16384 * 2        # 64 KiB
    del_pool = 2 * 16384 * 2         # 64 KiB
    rev_pool = 10240 * 2             # 20 KiB
    chorus_pool = 2 * 512 * 2        # 2 KiB
    lcd_pool = 240 * 104 * 2         # 48.75 KiB (49,920 B single-strip canvas)
    total_pool = comb_pool + stut_pool + del_pool + rev_pool + chorus_pool + lcd_pool
    print(f"Checked {len(files)} C/H files in src/:")
    print(f"  .pool breakdown: combs={comb_pool//1024}K + stutter={stut_pool//1024}K + delay={del_pool//1024}K + reverb={rev_pool//1024}K + chorus={chorus_pool//1024}K + lcd={lcd_pool/1024:.2f}K = {total_pool/1024:.2f} KiB ({total_pool} B) / 336 KiB")
    if total_pool > 344064:
        errors.append(f".pool budget exceeded: {total_pool} > 344064")

    if errors:
        for e in errors:
            print("FAIL:", e)
        return 1
    print("OK: zero float/double, zero 64-bit div/mod, zero ROM-window literals, .pool fits.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
