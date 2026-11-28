#!/usr/bin/env python3
"""Renders the setup backdrop title, installer_assets/title.png (committed; run again only to change it).

    python make_title.py [--text "The Sims: Seasons"] [--font C:/Windows/Fonts/timesbi.ttf]

Like the original Maxis setups: white Times New Roman bold italic 46 px, not anti-aliased, with a black drop shadow
(+4,+4). Pixels are either opaque or fully transparent (the Windows 9x setup draws it with a 1-bit mask). The image's
top left corner is the text origin; both setups draw it at (28, 18).

Needs Pillow (pip install pillow).
"""
import argparse, os

from PIL import Image, ImageDraw, ImageFont

ASSETS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "installer_assets")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--text", default="The Sims: Seasons")
    ap.add_argument("--font", default=os.path.join(os.environ.get("WINDIR", r"C:\Windows"), "Fonts", "timesbi.ttf"))
    ap.add_argument("--size", type=int, default=46)
    ap.add_argument("--out", default=os.path.join(ASSETS, "title.png"))
    a = ap.parse_args()

    font = ImageFont.truetype(a.font, a.size)
    ascent, descent = font.getmetrics()
    left, top, right, bottom = font.getbbox(a.text, anchor="la")
    w, h = max(right, 0) + 6, max(bottom, ascent + descent) + 6

    def mask(dx, dy):
        m = Image.new("1", (w, h), 0)
        d = ImageDraw.Draw(m)
        d.fontmode = "1"   # no anti-aliasing
        d.text((dx, dy), a.text, font=font, fill=1, anchor="la")
        return m

    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    out.paste((0, 0, 0, 255), (0, 0), mask(4, 4))
    out.paste((255, 255, 255, 255), (0, 0), mask(0, 0))

    out.save(a.out, optimize=True)
    print(f"{a.out}: {w}x{h}")


if __name__ == "__main__":
    main()
