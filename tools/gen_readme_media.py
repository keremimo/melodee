#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""The README's screen strip (docs/media/melodee-screens.svg) from the real host UI renders, without mock screen art.

Usage: python tools/gen_readme_media.py build/ui_new
The host renderer and tests/ui_render.py must have produced NIGHT/*.png first (UI=renders tests/run_tests.sh).
The screens are embedded at twice their size, nearest neighbour, so they stay sharp on high-density displays.
The controls diagram (docs/media/melodee-controls.svg) comes from tools/gen_panel_diagram.py.
"""
import argparse
import base64
import io
from html import escape
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def image(path, x, y, width, height):
    from PIL import Image
    im = Image.open(path).convert("RGB")
    buf = io.BytesIO()
    im.resize((im.width * 2, im.height * 2), Image.NEAREST).save(buf, "PNG", optimize=True)
    data = base64.b64encode(buf.getvalue()).decode()
    return f'<image x="{x}" y="{y}" width="{width}" height="{height}" href="data:image/png;base64,{data}"/>'


def text(x, y, value, size=16, color="#ddd", anchor="start"):
    return f'<text x="{x}" y="{y}" font-size="{size}" fill="{color}" text-anchor="{anchor}">{escape(value)}</text>'


def rect(x, y, width, height, fill="#24262b", radius=12):
    return f'<rect x="{x}" y="{y}" width="{width}" height="{height}" rx="{radius}" fill="{fill}"/>'


def svg(width, height, title, content):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}" '
            f'role="img" aria-labelledby="title"><title id="title">{escape(title)}</title>'
            f'<g font-family="Arial, sans-serif">{rect(0,0,width,height,"#121419",16)}{"".join(content)}</g></svg>\n')


def generate(renders):
    shots = Path(renders) / "NIGHT"
    media = ROOT / "docs/media"
    hero = [text(28, 48, "MELODEE", 30, "#fff"), text(28, 80, "Synthesizer · sequencer · effects", 17, "#a8b2c0")]
    for i, (name, label) in enumerate((("ref_stage_held", "HOME / selected track"), ("ref_song", "SONG / arrangement"),
                                     ("ref_motion", "MOTION / automation"), ("fx_chorus", "FX / chorus"))):
        x = 28 + 258 * i
        hero += [rect(x - 5, 101, 250, 250, "#050607", 10),   # the LCD's black border
                 image(shots / f"{name}.png", x, 106, 240, 240), text(x, 378, label, 15)]
    hero.append(text(28, 412, "Screens rendered from the current firmware drawing code", 13, "#a8b2c0"))
    (media / "melodee-screens.svg").write_text(svg(1070, 440, "Current Melodee firmware screens", hero))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("renders")
    generate(parser.parse_args().renders)
