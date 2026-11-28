#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
# Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""The FM-1 controls diagram of the README (docs/media/melodee-controls.svg; 1200 px wide, dark rounded cards,
white Inter Tight text, Fukiai line icons): a top view of the FM-1 with every control labelled by its Melodee
function in small cards, leader lines ending in a dot on the control, and cards for the hold actions.

  gen_panel_diagram.py RENDER.png OUT.svg [--pxcm 100] [--png OUT.png] [--jpg OUT.jpg]

RENDER is the Blender top view of the FM-1 (ellic-studio-website art/mpc/device_scene.py, the site's FM-1 model,
M-VAVE's 161.5 x 96.5 mm top view) with the HOME screen (build/ui_new/NIGHT/ref_stage_held.png) on its LCD, rendered
on a transparent shadow catcher at a fixed scale (art/mpc/README.md has the labels texture):

  blender -b -P device_scene.py -- device=fm1 fm1_col=black screen=ref_stage_held.png cutout=1 pxcm=100 \\
      samples=200 out=fm1_top.png

The image centre is the device centre and --pxcm its scale, so the controls below are placed in the model's own
millimetres (from the device's rear-left corner). The text is written as outlines (Inter Tight, assets/fonts,
OFL-1.1; icons from web/fukiai.ttf, MIT), so the SVG needs no font. --png / --jpg render it with rsvg-convert.
Checked: every dot inside its control's box, every text inside its card, no two texts, cards or leader lines
overlapping or crossing, no leader over another control (the keys excepted).
"""
import argparse
import base64
import io
import logging
import subprocess
import sys
from pathlib import Path

from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

logging.getLogger("fontTools").setLevel(logging.ERROR)   # fukiai.ttf: a harmless post-table note
ROOT = Path(__file__).resolve().parents[1]
FONT = ROOT / "assets/fonts/InterTight[wght].ttf"
ICONS = ROOT / "web/fukiai.ttf"

W = 1200
BG, CARD = "#1e1e1e", "#484848"                         # sampled from the feature sheet
R = 17                                                  # card corner radius (feature sheet)
DIM = 0.62                                              # opacity of secondary text
TITLE = "FM-1 controls in Melodee"

# --------------------------------------------------------------------------------------------- text
class Face:
    def __init__(self, font, tag):
        self.font = font
        self.tag = tag
        self.upm = font["head"].unitsPerEm
        self.cmap = font.getBestCmap()
        self.gs = font.getGlyphSet()
        self.hmtx = font["hmtx"]
        self.ids = {}

    def glyph(self, name):
        """the id of the glyph's path in <defs> (None: an empty glyph)"""
        if name not in self.ids:
            pen = SVGPathPen(self.gs)
            self.gs[name].draw(pen)
            d = pen.getCommands()
            self.ids[name] = f"{self.tag}{len(self.ids)}" if d else None
            if d:
                defs.append(f'<path id="{self.ids[name]}" d="{d}"/>')
        return self.ids[name]

    def bounds(self, name):
        pen = BoundsPen(self.gs)
        self.gs[name].draw(pen)
        return pen.bounds                       # font units, y up; None when empty

    def width(self, s, size, track=0.0):
        n = sum(self.hmtx[self.cmap[ord(c)]][0] for c in s)
        return n * size / self.upm + track * size * max(len(s) - 1, 0)


defs = []         # glyph outlines, once each
out = []          # svg elements
boxes = []        # (x0, y0, x1, y1, label, container)
desc = []         # every text, for <desc>


TEXT = {w: Face(instancer.instantiateVariableFont(TTFont(FONT), {"wght": w}), f"t{w}_") for w in (450, 600)}
ICON = Face(TTFont(ICONS), "i")


def ink(face, items, k, ox, oy):
    """the ink box of glyphs (name, pen_x in font units) drawn at (ox, oy) with scale k, y down"""
    xs, ys = [], []
    for name, px in items:
        b = face.bounds(name)
        if b:
            xs += [ox + (px + b[0]) * k, ox + (px + b[2]) * k]
            ys += [oy - b[3] * k, oy - b[1] * k]
    return min(xs), min(ys), max(xs), max(ys)


def text(s, x, y, size, weight=450, anchor="start", op=1.0, track=0.0, inside=None):
    """s at baseline y; anchor start / middle / end. inside = (x0, y0, x1, y1) it must fit in."""
    f = TEXT[weight]
    w = f.width(s, size, track)
    x0 = x - (w / 2 if anchor == "middle" else w if anchor == "end" else 0)
    k = size / f.upm
    parts, items, pen_x = [], [], 0.0
    for c in s:
        g = f.cmap[ord(c)]
        gid = f.glyph(g)
        if gid:
            parts.append(f'<use href="#{gid}" x="{pen_x:.0f}"/>')
            items.append((g, pen_x))
        pen_x += f.hmtx[g][0] + track * f.upm
    o = f' fill-opacity="{op}"' if op < 1 else ""
    out.append(f'<g transform="translate({x0:.2f} {y:.2f}) scale({k:.5f} {-k:.5f})"{o}>{"".join(parts)}</g>')
    ix0, iy0, ix1, iy1 = ink(f, items, k, x0, y)
    # the line box (cap height and descenders) or the ink, whichever is larger
    boxes.append((min(x0, ix0), min(y - size * 0.74, iy0), max(x0 + w, ix1), max(y + size * 0.22, iy1), s, inside))
    desc.append(s)
    return w


def icon(name, x, y, size, op=1.0, inside=None):
    """Fukiai glyph name, its em box with the top-left at (x, y)"""
    k = size / ICON.upm
    asc = ICON.font["hhea"].ascent
    o = f' fill-opacity="{op}"' if op < 1 else ""
    out.append(f'<use href="#{ICON.glyph(name)}" transform="translate({x:.2f} {y + asc * k:.2f}) '
               f'scale({k:.5f} {-k:.5f})"{o}/>')
    ix0, iy0, ix1, iy1 = ink(ICON, [(name, 0)], k, x, y + asc * k)
    boxes.append((min(x, ix0), min(y, iy0), max(x + size, ix1), max(y + size, iy1), name, inside))


def rect(x, y, w, h, r, fill="none", stroke=None, sw=1.5, op=1.0):
    s = f' stroke="#fff" stroke-width="{sw}" stroke-opacity="{op}"' if stroke else ""
    out.append(f'<rect x="{x:.2f}" y="{y:.2f}" width="{w:.2f}" height="{h:.2f}" rx="{r}" fill="{fill}"{s}/>')
    return (x, y, x + w, y + h)


def card(x0, y0, x1, y1, title, ico):
    rect(x0, y0, x1 - x0, y1 - y0, R, fill=CARD)
    box = (x0, y0, x1, y1)
    size = 21
    tw = TEXT[600].width(title, size)
    gap, isz = 9, 22
    left = (x0 + x1) / 2 - (tw + gap + isz) / 2
    icon(ico, left, y0 + 15, isz, inside=box)
    text(title, left + isz + gap, y0 + 34, size, 600, inside=box)
    return box


# --------------------------------------------------------------------------------------------- device
# The render's frame: the FM-1 is 161.5 x 96.5 mm; the picture shows it with MARGIN mm around (its shadow), PW px wide.
DEV_W, DEV_H, MARGIN = 161.5, 96.5, 6.0
PX, PY, PW = 210, 100, 780
K = PW / (DEV_W + 2 * MARGIN)                           # canvas px per mm
PH = (DEV_H + 2 * MARGIN) * K
PHOTO = (PX, PY, PX + PW, PY + PH)

# control: (anchor x, y in mm, the control's box in mm), as device_scene.py builds them
CTRL = {}
for n, x, y in (("MASTER", 13, 15), ("SELECT", 30, 15), ("PRESETS", 13, 32), ("ALGORITHM", 30, 32),
                ("KNOB 1", 91, 15), ("KNOB 2", 109, 15), ("KNOB 3", 127, 15), ("KNOB 4", 145, 15)):
    CTRL[n] = (x, y, (x - 4.2, y - 4.2, x + 4.2, y + 4.2))             # knobs: 3.5 mm radius
# buttons: the dot beside the printed legend, on the side its leader leaves by (OCT- left, OCT+ down,
# the top row up, the bottom row down), so the legend stays readable
CTRL["OCT-"] = (16 - 3.4, 45, (16 - 4.75, 42.25, 16 + 4.75, 47.75))
CTRL["OCT+"] = (28, 45 + 1.9, (28 - 4.75, 42.25, 28 + 4.75, 47.75))
for y, dy, names in ((32.75, -2.9, "FX SCL ENV LFO EDIT GLO"), (42.75, 2.9, "HOME SAVE ARP SEQ PLAY REC")):
    for i, n in enumerate(names.split()):
        x = 93 + i * 10
        CTRL[n] = (x, y + dy, (x - 4.25, y - 4.25, x + 4.25, y + 4.25))
CTRL["KEYS"] = (12 + 4 * 9.1, 80, (6, 55, 156, 90))                    # the fifth white key (C4)


def cx(xm):
    return PX + (xm + MARGIN) * K


def cy(ym):
    return PY + (ym + MARGIN) * K


def at(name):
    """the canvas point of a control's anchor"""
    x, y, _ = CTRL[name]
    return cx(x), cy(y)


def picture(path, pxcm):
    """the render, cropped to the frame, flattened on the background, embedded as a 2x JPEG. The shadow catcher's
    soft shadow reaches past the frame, so it fades out between the device's edge and the frame's: no visible box."""
    from PIL import Image, ImageChops, ImageDraw, ImageFilter
    im = Image.open(path).convert("RGBA")
    s = pxcm / 10                                       # render px per mm
    ox, oy = im.width / 2 - DEV_W / 2 * s, im.height / 2 - DEV_H / 2 * s
    crop = (round(ox - MARGIN * s), round(oy - MARGIN * s),
            round(ox + (DEV_W + MARGIN) * s), round(oy + (DEV_H + MARGIN) * s))
    assert crop[0] >= 0 and crop[1] >= 0 and crop[2] <= im.width and crop[3] <= im.height, (crop, im.size)
    fade = Image.new("L", im.size, 0)
    grow = MARGIN * 0.42 * s
    ImageDraw.Draw(fade).rounded_rectangle((ox - grow, oy - grow, ox + DEV_W * s + grow, oy + DEV_H * s + grow),
                                           radius=6 * s + grow, fill=255)
    fade = fade.filter(ImageFilter.GaussianBlur(MARGIN * 0.2 * s))
    im.putalpha(ImageChops.multiply(im.getchannel("A"), fade))
    flat = Image.new("RGBA", im.size, BG)
    flat.alpha_composite(im)
    flat = flat.convert("RGB").crop(crop).resize((PW * 2, round(PH * 2)), Image.LANCZOS)
    buf = io.BytesIO()
    flat.save(buf, "JPEG", quality=88, optimize=True, progressive=True)
    data = base64.b64encode(buf.getvalue()).decode()
    out.append(f'<image x="{PX}" y="{PY}" width="{PW}" height="{PH:.2f}" '
               f'preserveAspectRatio="none" href="data:image/jpeg;base64,{data}"/>')


# --------------------------------------------------------------------------------------------- labels
solids = []       # cards and the picture: (x0, y0, x1, y1, name), none may overlap
lines = []        # leader segments ((x0, y0), (x1, y1), name), none may cross another leader
dots = []


def label(x0, y0, w, h, printed, func, hold=None):
    """a small card: the printed name (small caps), the function, the hold action (clock icon)"""
    rect(x0, y0, w, h, 10, fill=CARD)
    box = (x0, y0, x0 + w, y0 + h)
    solids.append(box + (printed,))
    text(printed, x0 + 12, y0 + 18, 11, 600, op=DIM, track=0.08, inside=box)
    text(func, x0 + 12, y0 + 37, 14.5, 600, inside=box)
    if hold:
        icon("symbol_stopwatch", x0 + 12, y0 + 43, 12, op=DIM, inside=box)
        text(hold, x0 + 28, y0 + 53.5, 12.5, 450, op=DIM, inside=box)
    return box


def leader(name, *pts):
    """from the control's dot through pts (canvas points); the last one is on a card's edge"""
    p = [at(name)] + list(pts)
    for a, b in zip(p, p[1:]):
        lines.append((a, b, name))
    d = " ".join(f"{x:.1f},{y:.1f}" for x, y in p)
    out.append(f'<polyline points="{d}" fill="none" stroke="{BG}" stroke-opacity="0.75" stroke-width="3.6" '
               f'stroke-linejoin="round" stroke-linecap="round"/>')
    out.append(f'<polyline points="{d}" fill="none" stroke="#fff" stroke-width="1.4" stroke-linejoin="round"/>')
    dots.append((name, p[0]))


def draw_dots():
    for _, (x, y) in dots:
        out.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="4.2" fill="#fff" stroke="{BG}" stroke-width="2"/>')


def build(render, pxcm):
    out.append(f'<rect width="{W}" height="{{H}}" fill="{BG}"/>')
    tw = TEXT[600].width(TITLE, 21)
    left = W / 2 - (tw + 31) / 2
    icon("ui_knob", left, 13, 22)
    text(TITLE, left + 31, 32, 21, 600)
    picture(render, pxcm)
    edge_l, edge_r = cx(-MARGIN / 2), cx(DEV_W + MARGIN / 2)   # where the leaders leave the device

    LW, LH = 160, 62
    # left: MASTER, PRESETS, ALGORITHM, OCT-, OCT+ (ALGORITHM and OCT+ go round their neighbours in a lane)
    left_items = (("MASTER", "Volume", None, None), ("PRESETS", "Sounds", None, None),
                  ("ALGORITHM", "Track 1–8", None, 38.0), ("OCT-", "Octave −, back", None, None),
                  ("OCT+", "Octave +, enter", "page actions", 52.0))
    top0, top1 = cy(0), cy(DEV_H) - LH
    step = (top1 - top0) / (len(left_items) - 1)
    for i, (n, f, hold, lane) in enumerate(left_items):
        b = label(23, top0 + i * step, LW, LH, n.replace("-", "−"), f, hold)
        ax, ay = at(n)
        pts = [(ax, cy(lane)), (edge_l, cy(lane))] if lane else [(edge_l, ay)]
        pts.append((b[2], (b[1] + b[3]) / 2))
        leader(n, *pts)

    # top: SELECT, KNOB 1-4
    b = label(cx(30) - 90, 44, 180, 46, "SELECT", "Pages; on HOME: BPM")
    leader("SELECT", (at("SELECT")[0], b[3]))
    k1, k4 = at("KNOB 1")[0], at("KNOB 4")[0]
    b = rect(k1 - 42, 44, k4 - k1 + 84, 46, 10, fill=CARD)
    solids.append(b + ("KNOB 1-4",))
    text("KNOB 1 – 4", b[0] + 12, 62, 11, 600, op=DIM, track=0.08, inside=b)
    text("The page’s four controls", b[0] + 12, 81, 14.5, 600, inside=b)
    for i in range(4):
        x = at(f"KNOB {i + 1}")[0]
        leader(f"KNOB {i + 1}", (x, b[3]))
    # the hold legend, top right
    icon("symbol_stopwatch", 1012, 20, 14, op=0.8)
    text("held", 1031, 32, 13.5, 450, op=0.8)

    # right: the top row of buttons, lanes between the knobs and the button tray (FX the highest: no crossing)
    top = (("FX", "FX rack", "punch FX"), ("SCL", "Scale, chords", "SCL layer"), ("ENV", "Envelope", None),
           ("LFO", "LFO, modulation", None), ("EDIT", "Synth pages", "undo"), ("GLO", "Mixer, settings", "GLO layer"))
    RX = 1005
    RW = W - 23 - RX
    step = (top1 - top0) / (len(top) - 1)
    for i, (n, f, hold) in enumerate(top):
        b = label(RX, top0 + i * step, RW, LH, n, f, hold)
        ax, ay = at(n)
        lane = cy(20.0 + i * 1.15)
        leader(n, (ax, lane), (edge_r, lane), (b[0], (b[1] + b[3]) / 2))

    # bottom: the keys and the bottom row of buttons, straight down out of the picture, then to their card
    bottom = (("KEYS", "F3 – G5", "play the track"), ("HOME", "Home", "menu"), ("SAVE", "Save, load", "save"),
              ("ARP", "Arpeggiator", None), ("SEQ", "Sequencer", "patterns"), ("PLAY", "Play, stop", None),
              ("REC", "Record", "capture"))
    BW, BY = 106, cy(DEV_H + MARGIN) + 12
    x_first, x_last = 23 + LW + 12, RX - 12
    gap = (x_last - x_first - len(bottom) * BW) / (len(bottom) - 1)
    for i, (n, f, hold) in enumerate(bottom):
        x0 = x_first + i * (BW + gap)
        if n == "KEYS":
            rect(x0, BY, BW, LH, 10, fill=CARD)
            b = (x0, BY, x0 + BW, BY + LH)
            solids.append(b + (n,))
            text("KEYS", x0 + 12, BY + 18, 11, 600, op=DIM, track=0.08, inside=b)
            text(f, x0 + 12, BY + 37, 14.5, 600, inside=b)
            text(hold, x0 + 12, BY + 53.5, 12.5, 450, op=DIM, inside=b)
        else:
            b = label(x0, BY, BW, LH, n, f, hold)
        ax, ay = at(n)
        leader(n, (ax, cy(DEV_H + MARGIN / 2)), ((b[0] + b[2]) / 2, b[1]))
    draw_dots()

    # the summary cards
    def rows_of(box, items, name_w, y0, step=24, size=15):
        y = y0
        for name, lns in items:
            text(name, box[0] + 26, y, size, 600, inside=box)
            for ln in lns:
                text(ln, box[0] + 26 + name_w, y, size, 450, op=0.85, inside=box)
                y += step - 4
            y += 4 + (step - 20)

    CY = BY + LH + 16
    CH = 256
    B = card(23, CY, 445, CY + CH, "Hold for a quick layer", "symbol_modular")
    rows_of(B, (("FX", ("the keys punch effects in",)),
                ("GLO", ("black keys mute, white keys solo,", "F4 taps tempo; KNOB 1–4 track levels")),
                ("SCL", ("a key sets the root;", "KNOB 1–4 root, scale, chord, voicing"))), 58, CY + 73, step=30)
    C = card(459, CY, 823, CY + CH, "Hold a button", "symbol_stopwatch")
    rows_of(C, (("EDIT", ("undo; with OCT− / OCT+: undo, redo",)), ("SAVE", ("save the project",)),
                ("HOME", ("the menu",)), ("SEQ", ("PATTERNS, the song under it",)),
                ("REC", ("capture what you just played",)), ("OCT+", ("the page’s actions",))), 62, CY + 73, step=27)
    D = card(837, CY, W - 23, CY + CH, "OCT+ and OCT−", "control_arrow_up_down")
    y = CY + 73
    for ln, op in (("On Stage: octave down, up", 0.85), ("both together: reset", 0.85),
                   ("Everywhere else:", 0.85), ("OCT+ enters, opens, confirms", 1.0),
                   ("OCT− goes back", 1.0)):
        text(ln, (D[0] + D[2]) / 2, y, 15, 600 if op == 1.0 else 450, "middle", op=op, inside=D)
        y += 30 if ln != "both together: reset" else 40
    solids.extend([B + ("quick layers",), C + ("hold",), D + ("oct",), PHOTO + ("photo",)])
    return round(CY + CH + 23)


def cross(a, b, c, d):
    """segments ab and cd properly cross (touching at an end does not count)"""
    def o(p, q, r):
        v = (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])
        return 0 if abs(v) < 1e-6 else (1 if v > 0 else -1)
    return o(a, b, c) * o(a, b, d) < 0 and o(c, d, a) * o(c, d, b) < 0


def check(H):
    bad = []
    for name, (x, y) in dots:                       # the dot is on its control
        mx, my, (x0, y0, x1, y1) = CTRL[name]
        if not (x0 <= mx <= x1 and y0 <= my <= y1):
            bad.append(f"anchor of {name} off its control box")
        if not (PHOTO[0] + 4 <= x <= PHOTO[2] - 4 and PHOTO[1] + 4 <= y <= PHOTO[3] - 4):
            bad.append(f"dot of {name} off the picture: {x:.0f},{y:.0f}")
        if abs(x - cx(mx)) > 0.01 or abs(y - cy(my)) > 0.01:
            bad.append(f"dot of {name} not at its anchor")
        for other, (ox, oy, ob) in CTRL.items():   # and on no other control
            if other != name and other != "KEYS" and name != "KEYS" and ob[0] <= mx <= ob[2] and ob[1] <= my <= ob[3]:
                bad.append(f"anchor of {name} inside {other}")
    for b in boxes:
        x0, y0, x1, y1, s, c = b
        if not (0 <= x0 and x1 <= W and 0 <= y0 and y1 <= H):
            bad.append(f"off the canvas: {s!r}")
        if c and not (c[0] + 6 <= x0 and x1 <= c[2] - 6 and c[1] + 4 <= y0 and y1 <= c[3] - 4):
            bad.append(f"outside its box: {s!r} {tuple(round(v) for v in b[:4])} in {tuple(round(v) for v in c)}")
    for i, a in enumerate(boxes):
        for b in boxes[i + 1:]:
            if a[0] < b[2] - 0.5 and b[0] < a[2] - 0.5 and a[1] < b[3] - 0.5 and b[1] < a[3] - 0.5:
                bad.append(f"overlap: {a[4]!r} / {b[4]!r}")
    for i, a in enumerate(solids):
        if not (0 <= a[0] and a[2] <= W and 0 <= a[1] and a[3] <= H):
            bad.append(f"card off the canvas: {a[4]}")
        for b in solids[i + 1:]:
            if a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]:
                bad.append(f"cards overlap: {a[4]} / {b[4]}")
    for i, (a0, a1, an) in enumerate(lines):
        for b0, b1, bn in lines[i + 1:]:
            if an != bn and cross(a0, a1, b0, b1):
                bad.append(f"leaders cross: {an} / {bn}")
        for t in boxes:                               # no leader through a text
            if seg_hits_box(a0, a1, t[:4]):
                bad.append(f"leader of {an} through {t[4]!r}")
        for other, (_, _, ob) in CTRL.items():       # nor over another control (the keys excepted)
            if other not in (an, "KEYS") and seg_hits_box(a0, a1, (cx(ob[0]), cy(ob[1]), cx(ob[2]), cy(ob[3]))):
                bad.append(f"leader of {an} over {other}")
    return bad


def seg_hits_box(a, b, box):
    x0, y0, x1, y1 = box
    for i in range(41):
        t = i / 40
        x, y = a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t
        if x0 < x < x1 and y0 < y < y1:
            return True
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("render")
    ap.add_argument("svg")
    ap.add_argument("--pxcm", type=float, default=100.0, help="the render's px per cm (device_scene.py pxcm=)")
    ap.add_argument("--png")
    ap.add_argument("--jpg")
    a = ap.parse_args()
    H = build(a.render, a.pxcm)
    out[0] = out[0].replace("{H}", str(H))
    bad = check(H)
    if bad:
        print("\n".join(bad), file=sys.stderr)
        sys.exit(1)
    d = " / ".join(desc).replace("&", "&amp;").replace("<", "&lt;")
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" fill="#fff">'
           f'<title>{TITLE}</title><desc>{d}</desc>\n'
           f'<defs>{"".join(defs)}</defs>\n' + "\n".join(out) + "\n</svg>\n")
    Path(a.svg).write_text(svg, encoding="utf-8")
    print(f"{a.svg}: {W} x {H}, {len(dots)} dots, {len(boxes)} texts, {len(solids)} cards, "
          f"{len(lines)} leader segments checked, {len(svg)} bytes")
    for out_path in (a.png, a.jpg):
        if not out_path:
            continue
        png = out_path if out_path == a.png else out_path + ".tmp.png"
        subprocess.run(["rsvg-convert", "-w", str(W), "-h", str(H), "-o", png, a.svg], check=True)
        if out_path == a.jpg:
            from PIL import Image
            Image.open(png).convert("RGB").save(out_path, "JPEG", quality=90, optimize=True, progressive=True,
                                                 subsampling=0)
            Path(png).unlink()
        print(f"{out_path}: {Path(out_path).stat().st_size} bytes")


if __name__ == "__main__":
    main()
