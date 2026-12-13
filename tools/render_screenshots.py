#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Generate pixel-sharp 240x240 hardware TFT screen captures and hero banner for Skrewell-FM1."""
import math
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
CARD_PATH = ROOT / "docs" / "card.png"
MEDIA_DIR = ROOT / "docs" / "media"

# Signature Crimson Theme (from firmware/src/skrewell_fm1.c apply_theme(0))
C_BG = (6, 7, 10)
C_HDR = (14, 15, 22)
C_PANEL = (11, 13, 19)
C_CARD = (18, 20, 29)
C_BDR = (42, 46, 62)
C_CYA = (236, 36, 56)     # Signature Crimson Red
C_ACC = (96, 225, 210)    # Mint-Cyan
C_AMB = (255, 186, 82)    # Amber
C_PNK = (185, 130, 255)   # Violet
C_TXT = (244, 246, 252)
C_DIM = (116, 122, 144)
C_RED = (255, 68, 84)
C_WHITE = (255, 255, 255)
C_CRIM_DIM = (92, 12, 22)

VCOL = [C_CYA, C_ACC, C_AMB, C_PNK]
VCOL_DIM = [
    tuple((c * 112) // 255 for c in col) for col in VCOL
]

# Crisp 5x7 bitmap pixel font (pixel-exact retro hardware clarity at 240x240)
FONT_5X7 = {
    " ": [0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00],
    "_": [0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F],
    "|": [0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04],
    "!": [0x04, 0x04, 0x04, 0x04, 0x00, 0x00, 0x04],
    "%": [0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03],
    "+": [0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00],
    "-": [0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00],
    ".": [0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C],
    "/": [0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10],
    ":": [0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00],
    "=": [0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00],
    ">": [0x10, 0x08, 0x04, 0x02, 0x04, 0x08, 0x10],
    "0": [0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E],
    "1": [0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E],
    "2": [0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F],
    "3": [0x1F, 0x02, 0x04, 0x06, 0x01, 0x11, 0x0E],
    "4": [0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02],
    "5": [0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E],
    "6": [0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E],
    "7": [0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08],
    "8": [0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E],
    "9": [0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C],
    "A": [0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11],
    "B": [0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E],
    "C": [0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E],
    "D": [0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C],
    "E": [0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F],
    "F": [0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10],
    "G": [0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F],
    "H": [0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11],
    "I": [0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E],
    "K": [0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11],
    "L": [0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F],
    "M": [0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11],
    "N": [0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11],
    "O": [0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E],
    "P": [0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10],
    "Q": [0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D],
    "R": [0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11],
    "S": [0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E],
    "T": [0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04],
    "U": [0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E],
    "V": [0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04],
    "W": [0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11],
    "X": [0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11],
    "Y": [0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04],
    "Z": [0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F],
    "o": [0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E],
    "x": [0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11],
}


def draw_text(img, x, y, text, color, scale=1):
    px = img.load()
    w, h = img.size
    cx = x
    for ch in text:
        glyph = FONT_5X7.get(ch, FONT_5X7.get(ch.upper(), FONT_5X7[" "]))
        for row in range(7):
            bits = glyph[row]
            for col in range(5):
                if (bits >> (4 - col)) & 1:
                    for dy in range(scale):
                        for dx in range(scale):
                            tx = cx + col * scale + dx
                            ty = y + row * scale + dy
                            if 0 <= tx < w and 0 <= ty < h:
                                px[tx, ty] = color
        cx += 6 * scale


def draw_text_cx(img, cx, y, text, color, scale=1):
    tw = max(0, len(text) * 6 * scale - scale)
    draw_text(img, int(cx - tw // 2), y, text, color, scale=scale)


def pill(d, x, y, w, h, fill, border):
    d.rectangle([x, y, x + w - 1, y + h - 1], fill=fill, outline=border)


def draw_hex(d, cx, cy, r, rot_deg, color, width=1, dots=False, dot_c=C_WHITE):
    pts = []
    for i in range(6):
        a = math.radians(i * 60.0 + rot_deg)
        pts.append((int(round(cx + math.cos(a) * r)), int(round(cy - math.sin(a) * r))))
    for i in range(6):
        j = (i + 1) % 6
        d.line([pts[i], pts[j]], fill=color, width=width)
    if dots:
        for px, py in pts:
            d.rectangle([px - 1, py - 1, px + 1, py + 1], fill=dot_c)


def draw_header(img, d, topo="LOOP", preset="STAGNUM", bpm=124, step=5):
    d.rectangle([0, 0, 239, 30], fill=C_HDR)
    pill(d, 4, 3, 28, 13, C_CYA, C_CYA)
    draw_text_cx(img, 18, 6, "GoM", C_BG, 1)
    pill(d, 35, 3, 34, 13, C_CARD, C_ACC)
    draw_text_cx(img, 52, 6, topo, C_ACC, 1)
    pill(d, 72, 3, 72, 13, C_CARD, C_BDR)
    draw_text_cx(img, 108, 6, preset, C_TXT, 1)
    pill(d, 147, 3, 52, 13, C_CARD, C_BDR)
    draw_text_cx(img, 173, 6, f">{bpm}", C_ACC, 1)
    pill(d, 202, 3, 34, 13, C_CARD, C_CYA)
    draw_text_cx(img, 219, 6, "36%", C_DIM, 1)

    # Track strip + 16-step bar
    trk = ["SK", "DR", "BS", "LD"]
    for i in range(4):
        x = 4 + i * 24
        pill(d, x, 19, 21, 9, VCOL_DIM[i], VCOL[i])
        draw_text_cx(img, x + 10, 20, trk[i], C_TXT, 1)
    draw_text(img, 104, 20, "A", C_AMB, 1)
    for i in range(16):
        sx = 114 + i * 7
        col = C_WHITE if i == step else (C_ACC if i % 4 == 0 else C_CARD)
        d.rectangle([sx, 20, sx + 4, 26], fill=col)
    d.line([(0, 31), (239, 31)], fill=C_BDR)


def draw_dock(img, d, status, cards):
    d.line([(0, 136), (239, 136)], fill=C_BDR)
    d.rectangle([0, 137, 239, 152], fill=C_HDR)
    draw_text(img, 6, 141, status, C_TXT, 1)
    d.rectangle([0, 153, 239, 239], fill=C_PANEL)
    for i, (lbl, val, lo, hi, vtxt, hi_flag) in enumerate(cards):
        x = 5 + i * 58
        pill(d, x, 158, 54, 75, C_CARD, C_CYA if hi_flag else C_BDR)
        draw_text_cx(img, x + 27, 166, lbl, C_CYA if hi_flag else C_ACC, 1)
        txt = vtxt if vtxt else str(val)
        draw_text_cx(img, x + 27, 192, txt, C_TXT, 1 if len(txt) > 3 else 2)
        bw = max(0, min(42, int((val - lo) * 42 / max(1, hi - lo))))
        d.rectangle([x + 6, 219, x + 47, 224], fill=C_BG)
        if bw > 0:
            d.rectangle([x + 6, 219, x + 6 + bw - 1, 224], fill=C_CYA if hi_flag else VCOL[i])


def synth_xy_points():
    # Generate 3 live stereo voice SHP/XY orbits matching SKR_LIVE_VOICES = 3 (v1.8.5)
    voices = []
    # Voice 0 (Crimson): 6-lobe HEXAGON star attractor
    pts0 = []
    for i in range(49):
        a = (i / 48.0) * 2.0 * math.pi
        r = 0.78 + 0.20 * math.cos(6.0 * a)
        pts0.append((r * math.cos(a), r * math.sin(a)))
    voices.append(pts0)

    # Voice 1 (Mint-Cyan): 3:2 harmonic Lissajous figure
    pts1 = []
    for i in range(49):
        a = (i / 48.0) * 2.0 * math.pi
        pts1.append((0.76 * math.sin(3.0 * a + 0.25), 0.74 * math.sin(2.0 * a)))
    voices.append(pts1)

    # Voice 2 (Amber): 3-lobe inner TRIANG harmonic orbit
    pts2 = []
    for i in range(49):
        a = (i / 48.0) * 2.0 * math.pi
        r = 0.44 + 0.14 * math.cos(3.0 * a - 0.5)
        pts2.append((r * math.cos(a + 0.35), r * math.sin(a + 0.35)))
    voices.append(pts2)
    return voices


def render_card():
    img = Image.new("RGB", (240, 240), C_BG)
    d = ImageDraw.Draw(img)
    draw_header(img, d, topo="SHP", preset="HEXAGON", bpm=132, step=6)

    # Reticle box + 3-voice SHP/XY visualizer + 3 voice bars (mirrors draw_visualizer_stage SKR_LIVE_VOICES=3)
    pill(d, 6, 36, 168, 96, C_PANEL, C_BDR)
    for gx in range(12, 170, 8):
        img.putpixel((gx, 84), C_CARD)
    for gy in range(42, 128, 8):
        img.putpixel((90, gy), C_CARD)
    draw_hex(d, 90, 84, 34, 0, C_CRIM_DIM, width=1)
    draw_hex(d, 90, 84, 20, 30, C_BDR, width=1)

    voices = synth_xy_points()
    for v, pts in enumerate(voices):
        mapped = [(int(90 + x * 66), int(84 - y * 37)) for x, y in pts]
        for i in range(1, len(mapped)):
            col = VCOL[v] if i > 18 else VCOL_DIM[v]
            d.line([mapped[i - 1], mapped[i]], fill=col, width=2 if i > 30 else 1)
        ex, ey = mapped[-1]
        d.rectangle([ex - 1, ey - 1, ex + 1, ey + 1], fill=C_WHITE)

    # 3 live voice bars spanning 60px strip cleanly (pitch=20, bw=17 -> no empty 4th slot)
    lvls = [19, 16, 21]
    for v in range(3):
        bx = 178 + v * 20
        pill(d, bx - 1, 36, 17, 96, C_PANEL, C_BDR)
        for s in range(22):
            sy = 126 - s * 4
            sc = C_WHITE if s == lvls[v] - 1 else (VCOL[v] if s < lvls[v] else C_CARD)
            d.rectangle([bx + 1, sy, bx + 13, sy + 2], fill=sc)

    draw_dock(img, d, "HOME 1/5  SHP  3-VOICE", [
        ("PTCH", 560, 0, 1023, None, False),
        ("CUT",  742, 0, 1023, None, False),
        ("DEL",  618, 0, 1023, None, False),
        ("FLOW", 848, 0, 1023, None, True),
    ])
    img.save(CARD_PATH, optimize=True)
    return img


def render_intro():
    img = Image.new("RGB", (240, 240), C_BG)
    d = ImageDraw.Draw(img)
    cx, cy = 120, 106
    for gx in range(20, 224, 16):
        for gy in range(20, 224, 16):
            img.putpixel((gx, gy), C_CARD)
    draw_hex(d, cx, cy, 86, 12, C_BDR, width=1)
    draw_hex(d, cx, cy, 66, 22, C_CRIM_DIM, width=2, dots=True, dot_c=C_ACC)
    draw_hex(d, cx, cy, 48, 30, C_CYA, width=2, dots=True, dot_c=C_WHITE)

    # Crisp stylized GoM hero centerpiece inside crimson hex
    pill(d, cx - 54, cy - 22, 108, 44, C_PANEL, C_CYA)
    draw_text_cx(img, cx, cy - 12, "GoM", C_TXT, 3)

    draw_text_cx(img, 120, 24, "T-BROTHERS x", C_ACC, 2)
    draw_text_cx(img, 120, 198, "SKREWELL-FM1", C_CYA, 2)
    draw_text_cx(img, 120, 220, "V1.8.5  4-TRACK CHAOS", C_DIM, 1)
    out = MEDIA_DIR / "screen-intro.png"
    img.save(out, optimize=True)
    return img


def render_fullviz():
    img = Image.new("RGB", (240, 240), C_BG)
    d = ImageDraw.Draw(img)
    # Slim Top Header
    d.rectangle([0, 0, 239, 17], fill=C_HDR)
    pill(d, 3, 2, 26, 13, C_CYA, C_CYA)
    draw_text_cx(img, 16, 5, "GoM", C_BG, 1)
    draw_text(img, 34, 5, "HEXAGON", C_TXT, 1)
    pill(d, 116, 2, 34, 13, C_CARD, C_ACC)
    draw_text_cx(img, 133, 5, "SHP", C_ACC, 1)
    pill(d, 153, 2, 30, 13, C_CARD, C_CYA)
    draw_text_cx(img, 168, 5, "XY", C_CYA, 1)
    for i in range(3):
        d.rectangle([192 + i * 14, 6, 202 + i * 14, 10], fill=VCOL[i])
    d.line([(0, 17), (239, 17)], fill=C_BDR)

    cx, cy = 120, 124
    for gx in range(16, 224, 8):
        img.putpixel((gx, cy), C_CARD)
    for gy in range(26, 226, 8):
        img.putpixel((cx, gy), C_CARD)
    draw_hex(d, cx, cy, 52, 25, C_BDR, width=1)
    draw_hex(d, cx, cy, 88, -14, C_CRIM_DIM, width=1)

    voices = synth_xy_points()
    for v, pts in enumerate(voices):
        mapped = [(int(cx + x * 98), int(cy - y * 86)) for x, y in pts]
        for i in range(1, len(mapped)):
            col = VCOL[v] if i > 18 else VCOL_DIM[v]
            d.line([mapped[i - 1], mapped[i]], fill=col, width=2 if i > 26 else 1)
        ex, ey = mapped[-1]
        d.rectangle([ex - 2, ey - 2, ex + 2, ey + 2], fill=C_WHITE)

    # Bottom Floating HUD
    pill(d, 4, 204, 232, 32, C_PANEL, C_BDR)
    vals = [("PTC", 610), ("CUT", 815), ("DEL", 490), ("FLW", 920)]
    for i, (lbl, val) in enumerate(vals):
        x = 12 + i * 56
        draw_text(img, x, 210, lbl, VCOL[i], 1)
        d.rectangle([x, 223, x + 46, 228], fill=C_CARD)
        bw = int(val * 46 / 1023)
        d.rectangle([x, 223, x + bw, 228], fill=VCOL[i])

    out = MEDIA_DIR / "screen-fullviz.png"
    img.save(out, optimize=True)
    return img


def render_drums():
    img = Image.new("RGB", (240, 240), C_BG)
    d = ImageDraw.Draw(img)
    draw_header(img, d, topo="LOOP", preset="KINETIC", bpm=132, step=4)

    # 6x16 Drum Piano Roll inside y=32..135
    lanes = ["BD", "SD", "CH", "OH", "CP", "PC"]
    patterns = [
        [1,0,0,0, 1,0,0,0, 1,0,0,1, 1,0,0,0],
        [0,0,0,0, 1,0,0,0, 0,0,0,0, 1,0,0,1],
        [1,0,1,0, 1,0,1,0, 1,1,1,0, 1,0,1,1],
        [0,0,0,1, 0,0,0,0, 0,0,0,1, 0,0,0,0],
        [0,0,0,0, 1,0,0,0, 0,0,0,0, 1,0,1,0],
        [0,1,0,0, 0,0,1,0, 0,1,0,0, 0,0,0,1],
    ]
    pill(d, 4, 34, 232, 100, C_PANEL, C_BDR)
    for r, name in enumerate(lanes):
        y = 38 + r * 14
        sel = (r == 0)
        pill(d, 8, y, 22, 11, C_AMB if sel else C_CARD, C_AMB if sel else C_BDR)
        draw_text(img, 11, y + 2, name, C_BG if sel else C_TXT, 1)
        for c in range(16):
            x = 34 + c * 12
            on = patterns[r][c]
            play_col = (c == 4)
            fill = (C_AMB if sel else C_ACC) if on else (C_HDR if (c // 4) % 2 else C_CARD)
            bdr = C_WHITE if play_col else (C_WHITE if (c == 4 and sel) else C_BDR)
            d.rectangle([x, y, x + 10, y + 10], fill=fill, outline=bdr)
    draw_text_cx(img, 120, 124, "W1-16:STEP  B1-6:LN  B7-11:FX", C_DIM, 1)

    draw_dock(img, d, "SEQ 2/6 DRUM BD L16  B:A", [
        ("LANE", 0, 0, 5, "BD", False),
        ("HIT",  1, 0, 1, "ON", True),
        ("ACC",  1, 0, 1, "ON", True),
        ("LEN",  16, 1, 64, "16", False),
    ])
    out = MEDIA_DIR / "screen-drums.png"
    img.save(out, optimize=True)
    return img


def render_mixer():
    img = Image.new("RGB", (240, 240), C_BG)
    d = ImageDraw.Draw(img)
    draw_header(img, d, topo="PRE", preset="PULSAR", bpm=126, step=10)

    d.rectangle([0, 32, 239, 135], fill=C_BG)
    draw_text(img, 6, 35, "4-TRACK MIXER", C_CYA, 1)
    draw_text(img, 132, 35, "HOME+W1-4:QM", C_DIM, 1)
    tracks = [
        ("SKRW", 780, 26000, False, False),
        ("DRUM", 910, 30500, False, True),
        ("BASS", 840, 23500, False, False),
        ("LEAD", 680, 18200, False, False),
    ]
    for i, (nm, lvl, env, muted, solo) in enumerate(tracks):
        x = 6 + i * 58
        pill(d, x, 51, 54, 70, C_PANEL, C_AMB if solo else VCOL[i])
        draw_text_cx(img, x + 27, 54, nm, C_AMB if solo else VCOL[i], 1)
        h = int(lvl * 42 / 1023)
        mh = int(env * 42 / 32767)
        d.rectangle([x + 8, 115 - h, x + 27, 115], fill=VCOL_DIM[i])
        d.rectangle([x + 6, 114 - h, x + 29, 115 - h], fill=C_WHITE)
        d.rectangle([x + 34, 115 - mh, x + 45, 115], fill=C_AMB if solo else VCOL[i])
        if solo:
            d.rectangle([x + 4, 53, x + 8, 57], fill=C_AMB)
    draw_text_cx(img, 120, 124, "W1-4:MUT  B1-4:SOL  W5:ALL  W6:FL", C_DIM, 1)

    draw_dock(img, d, "HOME 2/4 MIX (W1-4=M B1-4=S)", [
        ("SKRW", 780, 0, 1023, None, False),
        ("DRUM", 910, 0, 1023, None, True),
        ("BASS", 840, 0, 1023, None, False),
        ("LEAD", 680, 0, 1023, None, False),
    ])
    out = MEDIA_DIR / "screen-mixer.png"
    img.save(out, optimize=True)
    return img


def render_banner(screens):
    W, H = 1200, 420
    banner = Image.new("RGB", (W, H), (7, 8, 13))
    d = ImageDraw.Draw(banner)

    # Subtle crimson studio grid + accent glow lines
    for x in range(0, W, 30):
        d.line([(x, 0), (x, H)], fill=(14, 16, 24))
    for y in range(0, H, 30):
        d.line([(0, y), (W, y)], fill=(14, 16, 24))
    d.rectangle([0, 0, W - 1, H - 1], outline=C_BDR, width=2)
    d.line([(0, 0), (W - 1, 0)], fill=C_CYA, width=4)
    d.line([(0, H - 2), (W - 1, H - 2)], fill=C_ACC, width=3)

    # Left Hero Title + Hexagon Badge
    draw_hex(d, 72, 74, 34, 18, C_CYA, width=2, dots=True, dot_c=C_WHITE)
    draw_text_cx(banner, 72, 64, "GoM", C_TXT, 3)

    draw_text(banner, 128, 36, "SKREWELL-FM1", C_TXT, 5)
    draw_text(banner, 130, 82, "GoM x T-BROTHERS EDITION   |   V1.8.5   |   FM-1_757185", C_ACC, 2)
    draw_text(banner, 130, 106, "4-TRACK 64-STEP CHAOTIC GROOVEBOX FOR M-VAVE FM-1", C_AMB, 2)

    # 4 Hardware TFT screens framed below
    labels = ["BOOT INTRO", "3-VOICE SHP XY", "6x16 DRUM ROLL", "FULLSCREEN VIZ"]
    for idx, (sc, lbl) in enumerate(zip(screens, labels)):
        sx = 48 + idx * 284
        sy = 148
        d.rectangle([sx - 8, sy - 8, sx + 247, sy + 247], fill=(15, 17, 25), outline=C_CYA if idx == 1 else C_BDR, width=2)
        banner.paste(sc, (sx, sy))
        draw_text_cx(banner, sx + 120, sy + 252, lbl, C_ACC if idx in (1, 3) else C_DIM, 2)

    out = MEDIA_DIR / "banner.png"
    banner.save(out, optimize=True)


def main():
    MEDIA_DIR.mkdir(parents=True, exist_ok=True)
    s_card = render_card()
    s_intro = render_intro()
    s_full = render_fullviz()
    s_drums = render_drums()
    s_mixer = render_mixer()
    render_banner([s_intro, s_card, s_drums, s_full])

    for p in [CARD_PATH, *sorted(MEDIA_DIR.glob("*.png"))]:
        with Image.open(p) as im:
            print(f"{p.relative_to(ROOT)}  {im.size[0]}x{im.size[1]}  {p.stat().st_size} B")


if __name__ == "__main__":
    main()
