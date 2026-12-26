#!/usr/bin/env python3
"""The two pictures the MPC shows for the plugin outside its own pages (MPC plugin SDK, docs/plugin-images.md):
  soundsmode.png  270x110, the tile in Sounds mode: a wavetable's waterfall on the skin's orange, with the name. The MPC
                  puts its MPE badge over the top right corner (x 214-264, y 6-36), so that stays free.
  trackedit.png   64x64, the picture on the Main mode's TRACK EDIT button: the same waterfall in a circle, with an arrow.
    python3 tools/browser_art.py <Plugin Skins folder>     # writes browser_images/ in it
The drawing is this project's own; the lettering is Titillium Web (art/fonts, SIL Open Font License)."""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, "..", "art", "fonts", "TitilliumWeb-SemiBold.ttf")
SS = 4                                   # drawn at four times the size
TOP, BOTTOM = (255, 172, 38), (196, 52, 12)


def wave(x, z):
    """one line of the waterfall: x and z from 0 to 1, height about -1 to 1; from a sine at the back to a buzz in front"""
    bell = math.exp(-((x - 0.5) / 0.27) ** 2)
    s = math.sin(2 * math.pi * (2.0 * x + 0.35 * z))
    s += (0.25 + 0.75 * z) * 0.6 * math.sin(2 * math.pi * (5.0 * x - 0.8 * z) + 1.0)
    s += z * 0.45 * math.sin(2 * math.pi * (11.0 * x + 1.7 * z))
    return bell * s


def waterfall(w, h, lines, y0, y1, amp, x0=0.0, x1=1.0):
    """the picture without the name, at SS times w x h"""
    W, H = w * SS, h * SS
    img = Image.new("RGB", (W, H))
    d = ImageDraw.Draw(img)
    for y in range(H):
        t = y / (H - 1.0)
        d.line((0, y, W, y), fill=tuple(int(a + (b - a) * t) for a, b in zip(TOP, BOTTOM)))
    for i in range(lines):
        z = i / (lines - 1.0)
        base = (y0 + (y1 - y0) * z) * H
        pts = [(X, base - amp * H * (0.6 + 0.4 * z) * wave(x0 + (x1 - x0) * X / W, z)) for X in range(0, W + SS, SS)]
        fill = tuple(int((a + (b - a) * min(1, (y0 + (y1 - y0) * z))) * (0.93 - 0.30 * z)) for a, b in zip(TOP, BOTTOM))
        d.polygon(pts + [(W, H), (0, H)], fill=fill)                    # each line hides what is behind it
        light = tuple(int(c + (255 - c) * (0.35 + 0.35 * z)) for c in TOP)
        d.line(pts, fill=light, width=int(SS * 1.5), joint="curve")
    return img


def rounded(img, r):
    m = Image.new("L", img.size, 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, img.width - 1, img.height - 1), r, fill=255)
    out = img.convert("RGBA")
    out.putalpha(m)
    return out


def tile(name="SurgeXXL"):
    w, h = 270, 110
    img = waterfall(w, h, 9, 0.30, 1.05, 0.20).convert("RGBA")
    size = 10
    while ImageFont.truetype(FONT, size + 1).getlength(name) <= 212 * SS:
        size += 1
    font = ImageFont.truetype(FONT, size)
    l, t, r, b = font.getbbox(name)
    x, y = (w * SS - (r - l)) / 2 - l, (h * SS - (b - t)) / 2 - t + 4 * SS     # a little low: clear of the MPE badge
    glow = Image.new("L", img.size, 0)
    ImageDraw.Draw(glow).text((x, y), name, font=font, fill=255, stroke_width=3 * SS, stroke_fill=255)
    glow = glow.filter(ImageFilter.GaussianBlur(4 * SS)).point(lambda v: int(v * 0.72))
    img.paste((30, 8, 0, 255), (0, 0), glow)
    ImageDraw.Draw(img).text((x, y), name, font=font, fill=(255, 255, 255, 255))
    return rounded(img.convert("RGB"), 4 * SS).resize((w, h), Image.LANCZOS)


def icon():
    s = 64
    img = waterfall(s, s, 7, 0.30, 1.0, 0.17, 0.12, 0.88)
    arrow = Image.new("L", img.size, 0)
    d = ImageDraw.Draw(arrow)
    c, a, p, k = s * SS / 2, 12.5 * SS, 9 * SS, 5 * SS                  # centre, half length, head, stroke
    d.line((c - a, c, c + a - k / 2, c), fill=255, width=k)
    d.line((c + a - p, c - p, c + a, c, c + a - p, c + p), fill=255, width=k, joint="curve")
    for X, Y in ((c - a, c), (c + a - p, c - p), (c + a - p, c + p), (c + a, c)):
        d.ellipse((X - k / 2, Y - k / 2, X + k / 2, Y + k / 2), fill=255)
    glow = arrow.filter(ImageFilter.MaxFilter(2 * SS + 1)).filter(ImageFilter.GaussianBlur(2.5 * SS))
    img.paste((30, 8, 0), (0, 0), glow.point(lambda v: int(v * 0.7)))
    img.paste((255, 255, 255), (0, 0), arrow)
    m = Image.new("L", img.size, 0)
    ImageDraw.Draw(m).ellipse((0, 0, img.width - 1, img.height - 1), fill=255)
    out = img.convert("RGBA")
    out.putalpha(m)
    return out.resize((s, s), Image.LANCZOS)


def main():
    out = os.path.join(sys.argv[1], "browser_images")
    os.makedirs(out, exist_ok=True)
    tile().save(os.path.join(out, "soundsmode.png"), optimize=True)
    icon().save(os.path.join(out, "trackedit.png"), optimize=True)
    print("browser_art: Sounds mode tile and Track Edit icon -> " + out)


if __name__ == "__main__":
    main()
