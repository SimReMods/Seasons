#!/usr/bin/env python3
"""Bakes the wizard side pictures: installer_assets/wizard/wizard<N>.bmp (committed; run again only to change them).

    python make_wizard_art.py picture1.png picture2.jpg ... [--out installer_assets/wizard]

Each picture is scaled to cover 180 x 334 (if it is not that size already), centre-cropped, gets a raised bevel like
the pictures of the original Maxis setups (a smooth 6 px edge lightened on the top/left and darkened on the
bottom/right, mitred corners) and is saved as a plain 24-bit BMP without any metadata, which both setups read (the
Windows 9x one through make_art.py). The pictures are numbered in the order given; the wizard shows one per page.

Needs Pillow (pip install pillow).
"""
import argparse, math, os

from PIL import Image

W, H = 180, 334
HERE = os.path.dirname(os.path.abspath(__file__))


def cover(img):
    scale = max(W / img.width, H / img.height)
    sw, sh = max(W, round(img.width * scale)), max(H, round(img.height * scale))
    img = img.resize((sw, sh), Image.LANCZOS) if (sw, sh) != img.size else img
    x, y = (sw - W) // 2, (sh - H) // 2
    return img.crop((x, y, x + W, y + H))


def bevel(img, width, light, dark):
    """Raised bevel: blend towards white near the top/left edges and towards black near the bottom/right ones,
    strongest at the edge and fading out smoothly over `width` pixels; the nearest edge wins (mitred corners)."""
    px = img.load()
    for y in range(H):
        for x in range(W):
            d, lit = min((x, True), (y, True), (W - 1 - x, False), (H - 1 - y, False))
            if d >= width:
                continue
            f = 0.5 + 0.5 * math.cos(math.pi * d / width)   # 1 at the edge, 0 at `width`
            r, g, b = px[x, y]
            if lit:
                s = light * f
                px[x, y] = tuple(round(c + (255 - c) * s) for c in (r, g, b))
            else:
                s = dark * f
                px[x, y] = tuple(round(c * (1 - s)) for c in (r, g, b))
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("pictures", nargs="+")
    ap.add_argument("--out", default=os.path.join(HERE, "..", "..", "installer_assets", "wizard"))
    ap.add_argument("--bevel", type=int, default=6, help="bevel width in pixels (0: none)")
    ap.add_argument("--light", type=float, default=0.65, help="top/left lightening at the edge")
    ap.add_argument("--dark", type=float, default=0.72, help="bottom/right darkening at the edge")
    a = ap.parse_args()

    os.makedirs(a.out, exist_ok=True)
    for n, path in enumerate(a.pictures, 1):
        with Image.open(path) as src:
            img = src.convert("RGBA")
        flat = Image.new("RGB", img.size, (0, 0, 0))
        flat.paste(img, mask=img.getchannel("A"))
        out = cover(flat)
        if a.bevel > 0:
            out = bevel(out, a.bevel, a.light, a.dark)
        dest = os.path.join(a.out, f"wizard{n}.bmp")
        Image.frombytes("RGB", out.size, out.tobytes()).save(dest, "BMP")   # fresh image: no metadata at all
        print(f"{path} -> {dest}")


if __name__ == "__main__":
    main()
