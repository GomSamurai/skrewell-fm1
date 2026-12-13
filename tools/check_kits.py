#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Verify the 12-kit drum table in src/skrewell_drums.c: every kit must be a real, distinct design, and the
kick fundamental must be in a sane range. Catches a duplicated or broken row (which would make two kits
sound identical) before it ships. Prints the table so a human can compare it with the firmware's KIT banner.

    python tools/check_kits.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src" / "skrewell_drums.c"

# fields, in struct order (drm_kit_spec_t)
FIELDS = ["bd_mode", "bd_base_inc", "bd_sweep_inc", "bd_sweep_rate", "bd_rate", "bd_sat",
          "sd_mode", "sd_base_inc", "sd_body_rate", "sd_noise_rate", "sd_hp_g",
          "hat_mode", "hat_pitch_q12", "hat_hp_g", "ch_rate", "oh_rate",
          "cp_mode", "cp_rate", "cp_bp_g", "cp_slap_gap",
          "pc_mode", "pc_car_inc", "pc_mod_inc", "pc_rate", "def_drive"]
N = len(FIELDS)


def main() -> int:
    text = SRC.read_text(encoding="utf-8")
    start = text.index("static const drm_kit_spec_t DRM_KITS")
    body = text[start:text.index("};", start)]
    # every initializer is a brace group of N unsigned numbers, possibly split across lines
    rows = []
    for m in re.finditer(r"\{([^{}]*)\}", body):
        nums = [int(x) for x in re.findall(r"(\d+)u", m.group(1))]
        if len(nums) == N:
            rows.append(nums)
    errors = []
    if len(rows) != 12:
        errors.append(f"expected 12 kits, found {len(rows)}")
    sigs = [tuple(r) for r in rows]
    if len(set(sigs)) != len(sigs):
        errors.append("two kit rows are identical (they would sound the same)")
    for i, r in enumerate(rows):
        hz = (r[1] * 44100) >> 32
        if not (24 <= hz <= 100):
            errors.append(f"kit {i}: kick fundamental {hz} Hz is outside 24..100 Hz")
        if r[0] > 5 or r[6] > 5 or r[11] > 3 or r[16] > 3 or r[20] > 5:
            errors.append(f"kit {i}: a mode field is out of range")
    print("  kit  name?   kick   drive  modes (bd/sd/hat/cp/pc)")
    for i, r in enumerate(rows):
        hz = (r[1] * 44100) >> 32
        print(f"  {i:3d}  {hz:4d}Hz {r[24]:5d}   {r[0]}/{r[6]}/{r[11]}/{r[16]}/{r[20]}")
    if errors:
        for e in errors:
            print("  FAIL ", e)
        print("KIT TABLE FAILED")
        return 1
    print(f"KIT TABLE OK: {len(rows)} distinct kits")
    return 0


if __name__ == "__main__":
    sys.exit(main())
