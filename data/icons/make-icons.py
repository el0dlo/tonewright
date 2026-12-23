#!/usr/bin/env python3
"""Draws all sizes of the app icon and the project file icon. Needs rsvg-convert (librsvg).

Run it after changing the drawing:  python3 data/icons/make-icons.py
Small sizes are drawn separately, with every bar on whole pixels, because a shrunken big icon is blurry.
"""
import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
# size: bars as (width, height), gap between them, corner radius
SIZES = {
    16: ([(2, 6), (2, 10), (2, 6)], 2, 3.5),
    22: ([(2, 6), (2, 10), (2, 16), (2, 8), (2, 4)], 2, 5),
    24: ([(2, 6), (2, 12), (2, 18), (2, 10), (2, 4)], 2, 5),
    32: ([(3, 8), (3, 16), (4, 22), (3, 12), (3, 6)], 2, 7),
    48: ([(4, 12), (4, 24), (4, 34), (4, 18), (4, 10)], 4, 10.5),
}
BIG = ([(12, 32), (12, 66), (12, 92), (12, 50), (12, 26)], 8, 28)  # drawn at 128 and scaled for 64 and up

DEFS = """<defs>
    <linearGradient id="tile" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#3a4052"/><stop offset="1" stop-color="#191c23"/></linearGradient>
    <linearGradient id="bar" gradientUnits="userSpaceOnUse" x1="0" y1="{top}" x2="0" y2="{bottom}"><stop offset="0" stop-color="#ffc861"/><stop offset="1" stop-color="#f28f16"/></linearGradient>
  </defs>"""


def bars(size, spec):
    rects, gap, _ = spec
    x = (size - sum(w for w, _ in rects) - gap * (len(rects) - 1)) / 2
    out = []
    for w, h in rects:
        out.append(f'<rect x="{x:g}" y="{(size - h) / 2:g}" width="{w}" height="{h}" rx="{w / 2:g}"/>')
        x += w + gap
    return "".join(out)


def app(size, spec):
    line = max(1, size / 64)
    r = spec[2]
    tall = max(h for _, h in spec[0])
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {size} {size}">
  {DEFS.format(top=(size - tall) / 2, bottom=(size + tall) / 2)}
  <rect width="{size}" height="{size}" rx="{r}" fill="url(#tile)"/>
  <rect x="{line / 2:g}" y="{line / 2:g}" width="{size - line:g}" height="{size - line:g}" rx="{r - line / 2:g}" fill="none" stroke="#ffffff" stroke-opacity=".16" stroke-width="{line:g}"/>
  <g fill="url(#bar)">{bars(size, spec)}</g>
</svg>
"""


def project():
    """A sheet of paper with a folded corner and the sound bars."""
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128">
  {DEFS.format(top=48, bottom=104)}
  <path d="M30 6h46l30 30v76a10 10 0 0 1-10 10H30a10 10 0 0 1-10-10V16A10 10 0 0 1 30 6z" fill="url(#tile)" stroke="#ffffff" stroke-opacity=".16" stroke-width="2"/>
  <path d="M76 6l30 30H84a8 8 0 0 1-8-8z" fill="#5b647c"/>
  <g transform="translate(24.6 37) scale(.6)" fill="url(#bar)">{bars(128, BIG)}</g>
</svg>
"""


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def png(svg, size, path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size), "-o", path], input=svg.encode(), check=True)


tree = os.path.join(HERE, "hicolor")
write(f"{tree}/scalable/apps/tonewright.svg", app(128, BIG))
write(f"{tree}/scalable/mimetypes/application-x-tonewright-project.svg", project())
for s in (16, 22, 24, 32, 48, 64, 128, 256, 512):
    png(app(s, SIZES[s]) if s in SIZES else app(128, BIG), s, f"{tree}/{s}x{s}/apps/tonewright.png")
for s in (32, 48, 64, 128, 256):
    png(project(), s, f"{tree}/{s}x{s}/mimetypes/application-x-tonewright-project.png")
