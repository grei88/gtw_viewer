"""Erzeugt das Programmsymbol: resources/gtw_viewer.ico und PNG-Dateien je Größe.

Dunkles Quadrat mit Objektivring, darin ein Bayer-Muster (R G / G B) in den Kanalfarben der Diagramme.
Aufruf: python tools/make_icon.py, braucht Pillow. SPDX-License-Identifier: MIT
"""
import os
from PIL import Image, ImageDraw

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "resources")
RED, GREEN, BLUE = (230, 103, 103), (0, 160, 0), (57, 135, 229)
BACK, RING = (30, 37, 48), (216, 221, 230)


def draw(size):
    """Zeichnet vierfach vergrößert und verkleinert dann, das glättet die Kanten."""
    s = size * 4
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, s - 1, s - 1), radius=s * 0.18, fill=BACK)
    c = s / 2
    outer = s * 0.40
    ring = s * (0.09 if size > 24 else 0.12)
    d.ellipse((c - outer, c - outer, c + outer, c + outer), fill=RING)
    inner = outer - ring
    # Bayer-Muster im Inneren, bei kleinen Größen 2 x 2, sonst 4 x 4 Felder
    n = 2 if size <= 32 else 4
    mosaic = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    m = ImageDraw.Draw(mosaic)
    x0, cell = c - inner, 2 * inner / n
    for y in range(n):
        for x in range(n):
            color = (RED if x % 2 == 0 else GREEN) if y % 2 == 0 else (GREEN if x % 2 == 0 else BLUE)
            m.rectangle((x0 + x * cell, x0 + y * cell, x0 + (x + 1) * cell, x0 + (y + 1) * cell), fill=color)
    mask = Image.new("L", (s, s), 0)
    ImageDraw.Draw(mask).ellipse((c - inner, c - inner, c + inner, c + inner), fill=255)
    img.paste(mosaic, (0, 0), mask)
    if size >= 48:  # Lichtreflex auf der Linse
        r = inner * 0.22
        hx, hy = c - inner * 0.42, c - inner * 0.42
        glare = Image.new("RGBA", (s, s), (0, 0, 0, 0))
        ImageDraw.Draw(glare).ellipse((hx - r, hy - r, hx + r, hy + r), fill=(255, 255, 255, 150))
        img = Image.alpha_composite(img, glare)
    return img.resize((size, size), Image.LANCZOS)


sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
images = {n: draw(n) for n in sizes}
for n in (16, 24, 32, 48, 64, 256):
    images[n].save(os.path.join(ROOT, f"icon_{n}.png"))
images[256].save(os.path.join(ROOT, "gtw_viewer.ico"), sizes=[(n, n) for n in sizes], append_images=[images[n] for n in sizes[:-1]])
