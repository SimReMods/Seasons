#!/usr/bin/env python3
"""Turns the installer PNG artwork into Windows 9x friendly BMPs (installer_9x/art/).

Windows 98 cannot load PNG files and has no reliable alpha blending, so everything with
transparency is composited onto the menu background here, at the exact positions the
modern setup uses (MainWindow.axaml / SimsButton.axaml). The program then only BitBlts
rectangles. Also writes art/art.h (positions + resource ids) and art/art.rc.

Standard library only (no PIL).
"""
import os, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.join(HERE, "..", "installer_assets")
OUT = os.path.join(HERE, "art")


# ---------------------------------------------------------------- PNG / BMP

class Image:
    def __init__(self, w, h, data=None):
        self.w, self.h = w, h
        self.px = data if data is not None else bytearray(w * h * 4)

    def get(self, x, y):
        i = (y * self.w + x) * 4
        return self.px[i], self.px[i + 1], self.px[i + 2], self.px[i + 3]

    def put(self, x, y, r, g, b, a=255):
        i = (y * self.w + x) * 4
        self.px[i:i + 4] = bytes((r, g, b, a))

    def copy(self):
        return Image(self.w, self.h, bytearray(self.px))

    def crop(self, x, y, w, h):
        out = Image(w, h)
        for j in range(h):
            s = ((y + j) * self.w + x) * 4
            out.px[j * w * 4:(j + 1) * w * 4] = self.px[s:s + w * 4]
        return out


def load_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(path + ": not a PNG")
    pos, idat = 8, b""
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        pos += 12 + length
    if depth != 8 or ctype not in (2, 6) or interlace:
        sys.exit(f"{path}: only 8-bit RGB/RGBA non-interlaced PNGs are supported")
    bpp = 4 if ctype == 6 else 3
    raw = zlib.decompress(idat)
    stride = w * bpp
    rows, prev, i = [], bytearray(stride), 0
    for _ in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        if f == 1:
            for x in range(bpp, stride): line[x] = (line[x] + line[x - bpp]) & 255
        elif f == 2:
            for x in range(stride): line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(stride):
                left = line[x - bpp] if x >= bpp else 0
                line[x] = (line[x] + ((left + prev[x]) >> 1)) & 255
        elif f == 4:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    img = Image(w, h)
    for y, line in enumerate(rows):
        for x in range(w):
            s = x * bpp
            img.put(x, y, line[s], line[s + 1], line[s + 2], line[s + 3] if bpp == 4 else 255)
    return img


def load_bmp(path):
    """24-bit uncompressed BMP (what make_wizard_art.py writes)."""
    data = open(path, "rb").read()
    if data[:2] != b"BM":
        sys.exit(path + ": not a BMP")
    offset, = struct.unpack("<I", data[10:14])
    w, h, _, bits, comp = struct.unpack("<iiHHI", data[18:34])
    if bits != 24 or comp != 0:
        sys.exit(f"{path}: only 24-bit uncompressed BMPs are supported")
    row = (w * 3 + 3) & ~3
    img = Image(w, abs(h))
    for j in range(abs(h)):
        y = abs(h) - 1 - j if h > 0 else j
        s = offset + j * row
        for x in range(w):
            b, g, r = data[s + 3 * x:s + 3 * x + 3]
            img.put(x, y, r, g, b)
    return img


def load_any(path):
    return load_bmp(path) if path.lower().endswith(".bmp") else load_png(path)


def save_bmp(img, name):
    row = (img.w * 3 + 3) & ~3
    body = bytearray()
    for y in range(img.h - 1, -1, -1):
        line = bytearray()
        for x in range(img.w):
            r, g, b, _ = img.get(x, y)
            line += bytes((b, g, r))
        body += line + b"\0" * (row - len(line))
    header = struct.pack("<2sIHHI", b"BM", 54 + len(body), 0, 0, 54)
    info = struct.pack("<IiiHHIIiiII", 40, img.w, img.h, 1, 24, 0, len(body), 2835, 2835, 0, 0)
    with open(os.path.join(OUT, name), "wb") as f:
        f.write(header + info + body)


def blend(dst, src, x0, y0, opacity=1.0):
    """Alpha-composites src onto dst at (x0, y0)."""
    for y in range(src.h):
        for x in range(src.w):
            r, g, b, a = src.get(x, y)
            a = a * opacity / 255
            if a <= 0: continue
            dr, dg, db, _ = dst.get(x0 + x, y0 + y)
            dst.put(x0 + x, y0 + y, round(r * a + dr * (1 - a)), round(g * a + dg * (1 - a)), round(b * a + db * (1 - a)))


def resize(img, nw, nh):
    """Area-average resize (for downscaling)."""
    out = Image(nw, nh)
    for y in range(nh):
        y0 = y * img.h // nh
        y1 = max(y0 + 1, (y + 1) * img.h // nh)
        for x in range(nw):
            x0 = x * img.w // nw
            x1 = max(x0 + 1, (x + 1) * img.w // nw)
            acc = [0, 0, 0]
            for sy in range(y0, y1):
                for sx in range(x0, x1):
                    p = img.get(sx, sy)
                    acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2]
            n = (y1 - y0) * (x1 - x0)
            out.put(x, y, *(round(c / n) for c in acc))
    return out


def fill_crop(img, w, h):
    """Like Avalonia Stretch=UniformToFill: scale to cover w x h, centre crop."""
    scale = max(w / img.w, h / img.h)
    sw, sh = round(img.w * scale), round(img.h * scale)
    big = resize(img, sw, sh)
    return big.crop((sw - w) // 2, (sh - h) // 2, w, h)


# ---------------------------------------------------------------- layout (same as MainWindow.axaml.cs)

ARC_SLOTS = [(224.5, 209.5), (299.5, 252.5), (362, 307), (404.5, 369), (427.5, 431)]
LABEL_COLUMN = 170 + 2
BUTTONS = [  # name, disc centre x, y, radius
    ("install", 37.5, 48, 28.5),
    ("play", 37.5, 48, 28.5),
    ("website", 26.5, 27.5, 25.5),
    ("info", 32, 46, 21),
    ("exit", 21.5, 20, 18.5),
]
MAXIS_X, MAXIS_Y = 9, 346

PANEL_X, PANEL_Y, PANEL_W, PANEL_H, PANEL_R, PANEL_BORDER, PANEL_PAD = 60, 40, 520, 400, 12, 2, 18
PILL_W, PILL_H = 209, 49

IDB_BG, IDB_OVERLAY, IDB_LOGO, IDB_ABOUT, IDB_MAXIS_HOVER, IDB_MAXIS_GLOW = 200, 201, 203, 204, 205, 206
IDB_TITLE, IDB_TITLE_MASK = 207, 208
IDB_BUTTON0 = 210   # + 3 * index + (0 hover, 1 pressed, 2 disabled)
IDB_PILL0 = 240     # + (0 normal, 1 hover, 2 pressed)
IDB_SIDE0 = 260     # + index of the wizard picture
MAX_SIDES = 20
IDB_SLIDE0 = 280    # + index of the picture shown while copying (installer_assets/install/<N>.bmp)
MAX_SLIDES = 20
SIDE_W, SIDE_H, LOGO = 180, 334, 58


def rounded_coverage(px, py, x, y, w, h, r):
    """Fraction of pixel (px, py) inside the rounded rectangle (4x4 supersampling near corners)."""
    def inside(sx, sy):
        if sx < x or sy < y or sx >= x + w or sy >= y + h: return False
        cx = x + r if sx < x + r else x + w - r if sx > x + w - r else sx
        cy = y + r if sy < y + r else y + h - r if sy > y + h - r else sy
        return (sx - cx) ** 2 + (sy - cy) ** 2 <= r * r
    near = (px < x + r or px >= x + w - r - 1) and (py < y + r or py >= y + h - r - 1)
    if not near:
        return 1.0 if inside(px + 0.5, py + 0.5) else 0.0
    return sum(inside(px + (i + 0.5) / 4, py + (j + 0.5) / 4) for i in range(4) for j in range(4)) / 16


def main():
    os.makedirs(OUT, exist_ok=True)
    rc, h = [], []

    def out(img, name, rid):
        save_bmp(img, name)
        rc.append(f'{rid} BITMAP "art\\\\{name}"')

    bg = load_png(os.path.join(ASSETS, "background.png"))
    plain = bg.copy()
    menu = bg.copy()
    blend(menu, load_png(os.path.join(ASSETS, "maxis_normal.png")), MAXIS_X, MAXIS_Y)

    h.append("/* generated by make_art.py - do not edit */")
    h.append("struct ArtButton { int x, y, w, h, cx, cy, r, labelRight, labelBottom; };")
    h.append(f"#define ART_BUTTONS {len(BUTTONS)}")
    rows = []
    states = []
    for i, (name, dx, dy, r) in enumerate(BUTTONS):
        normal = load_png(os.path.join(ASSETS, "Buttons", name + "_normal.png"))
        cx, cy = ARC_SLOTS[i]
        x = round(cx - LABEL_COLUMN - dx) + LABEL_COLUMN
        y = round(cy - dy)
        blend(menu, normal, x, y)
        states.append((name, x, y, normal))
        rows.append(f"    {{ {x}, {y}, {normal.w}, {normal.h}, {round(x + dx)}, {round(y + dy)}, {round(r)}, "
                    f"{round(x + dx - r - 6)}, {round(y + dy + r - 4)} }},")
    h.append("static const ArtButton g_artButtons[ART_BUTTONS] = {")
    h += rows
    h.append("};")
    out(menu, "menu.bmp", IDB_BG)

    for i, (name, x, y, normal) in enumerate(states):
        # the button's rectangle overlaps its neighbours, so start from the menu with every OTHER button drawn
        base = plain.copy()
        blend(base, load_png(os.path.join(ASSETS, "maxis_normal.png")), MAXIS_X, MAXIS_Y)
        for j, (_, ox, oy, other) in enumerate(states):
            if j != i: blend(base, other, ox, oy)
        for k, state in enumerate(("hover", "pressed", "disabled")):
            img = base.crop(x, y, normal.w, normal.h)
            if state == "disabled":
                blend(img, normal, 0, 0, 0.5)
            else:
                blend(img, load_png(os.path.join(ASSETS, "Buttons", f"{name}_{state}.png")), 0, 0)
            out(img, f"{name}_{state}.bmp", IDB_BUTTON0 + 3 * i + k)

    out(load_png(os.path.join(ASSETS, "maxis_hover.png")), "maxis_hover.bmp", IDB_MAXIS_HOVER)
    out(load_png(os.path.join(ASSETS, "maxis_glow.png")), "maxis_glow.bmp", IDB_MAXIS_GLOW)

    # "More Information" overlay: menu dimmed by #99000814, rounded gradient panel with a white border
    overlay = menu.copy()
    for y in range(overlay.h):
        for x in range(overlay.w):
            r, g, b, _ = overlay.get(x, y)
            overlay.put(x, y, round(r * 0.4), round(g * 0.4 + 8 * 0.6), round(b * 0.4 + 20 * 0.6))
    top, bottom = (0xF4, 0xF8, 0xFF), (0xC9, 0xDB, 0xF5)
    for y in range(PANEL_Y, PANEL_Y + PANEL_H):
        t = (y - PANEL_Y) / (PANEL_H - 1)
        fill = tuple(round(a + (b - a) * t) for a, b in zip(top, bottom))
        for x in range(PANEL_X, PANEL_X + PANEL_W):
            outer = rounded_coverage(x, y, PANEL_X, PANEL_Y, PANEL_W, PANEL_H, PANEL_R)
            if outer <= 0: continue
            inner = rounded_coverage(x, y, PANEL_X + PANEL_BORDER, PANEL_Y + PANEL_BORDER, PANEL_W - 2 * PANEL_BORDER,
                                     PANEL_H - 2 * PANEL_BORDER, PANEL_R - PANEL_BORDER)
            col = tuple(f * inner + 255 * (1 - inner) for f in fill)
            dr, dg, db, _ = overlay.get(x, y)
            overlay.put(x, y, *(round(c * outer + d * (1 - outer)) for c, d in zip(col, (dr, dg, db))))
    pill_x = PANEL_X + (PANEL_W - PILL_W) // 2
    pill_y = PANEL_Y + PANEL_H - PANEL_BORDER - PANEL_PAD - PILL_H
    for k, state in enumerate(("normal", "hover", "pressed")):
        img = overlay.crop(pill_x, pill_y, PILL_W, PILL_H)
        blend(img, load_png(os.path.join(ASSETS, "Buttons", f"pill_{state}.png")), 0, 0)
        out(img, f"pill_{state}.bmp", IDB_PILL0 + k)
    out(overlay, "overlay.bmp", IDB_OVERLAY)

    # wizard: side pictures (installer_assets/wizard, like the modern setup; else the menu art), UniformToFill into
    # the 180 px column, and the header logo (Seasons artwork)
    wizard_dir = os.path.join(ASSETS, "wizard")
    pictures = sorted((n for n in (os.listdir(wizard_dir) if os.path.isdir(wizard_dir) else [])
                       if n.lower().endswith((".bmp", ".png"))), key=str.lower)[:MAX_SIDES]
    sides = [load_any(os.path.join(wizard_dir, n)) for n in pictures] or [plain]
    for k, pic in enumerate(sides):
        side = pic if (pic.w, pic.h) == (SIDE_W, SIDE_H) else fill_crop(pic, SIDE_W, SIDE_H)
        out(side, f"side{k}.bmp", IDB_SIDE0 + k)

    # pictures shown in the middle of the backdrop while copying (installer_assets/install/1.bmp, 2.bmp, ...),
    # each for 10 seconds in a loop like the modern setup
    install_dir = os.path.join(ASSETS, "install")
    slides = sorted((n for n in (os.listdir(install_dir) if os.path.isdir(install_dir) else [])
                     if n.lower().endswith((".bmp", ".png"))),
                    key=lambda n: (int(os.path.splitext(n)[0]) if os.path.splitext(n)[0].isdigit() else 1 << 30, n.lower()))
    for k, name in enumerate(slides[:MAX_SLIDES]):
        out(load_any(os.path.join(install_dir, name)), f"slide{k}.bmp", IDB_SLIDE0 + k)

    # backdrop title (installer_assets/title.png, opaque or transparent pixels only): picture with black where it is
    # transparent + mask (white = transparent), drawn with SRCAND / SRCPAINT
    title = load_png(os.path.join(ASSETS, "title.png"))
    mask = Image(title.w, title.h)
    for y in range(title.h):
        for x in range(title.w):
            r, g, b, a = title.get(x, y)
            if a >= 128:
                mask.put(x, y, 0, 0, 0)
            else:
                title.put(x, y, 0, 0, 0, 0)
                mask.put(x, y, 255, 255, 255)
    out(title, "title.bmp", IDB_TITLE)
    out(mask, "title_mask.bmp", IDB_TITLE_MASK)
    out(fill_crop(plain.crop(30, 2, 200, 150), LOGO, LOGO), "logo.bmp", IDB_LOGO)
    out(load_png(os.path.join(ASSETS, "about.png")), "about.bmp", IDB_ABOUT)

    inner_x = PANEL_X + PANEL_BORDER + PANEL_PAD
    inner_y = PANEL_Y + PANEL_BORDER + PANEL_PAD
    defines = dict(
        IDB_BG=IDB_BG, IDB_OVERLAY=IDB_OVERLAY, IDB_SIDE0=IDB_SIDE0, ART_SIDES=len(sides), IDB_LOGO=IDB_LOGO,
        IDB_ABOUT=IDB_ABOUT, IDB_SLIDE0=IDB_SLIDE0, ART_SLIDES=min(len(slides), MAX_SLIDES), IDB_TITLE=IDB_TITLE, IDB_TITLE_MASK=IDB_TITLE_MASK, TITLE_W=title.w, TITLE_H=title.h,
        IDB_MAXIS_HOVER=IDB_MAXIS_HOVER, IDB_MAXIS_GLOW=IDB_MAXIS_GLOW, IDB_BUTTON0=IDB_BUTTON0, IDB_PILL0=IDB_PILL0,
        MAXIS_X=MAXIS_X, MAXIS_Y=MAXIS_Y, MAXIS_W=162, MAXIS_H=117,
        PANEL_X=PANEL_X, PANEL_Y=PANEL_Y, PANEL_W=PANEL_W, PANEL_H=PANEL_H,
        PANEL_INNER_X=inner_x, PANEL_INNER_Y=inner_y, PANEL_INNER_W=PANEL_W - 2 * (PANEL_BORDER + PANEL_PAD),
        PILL_X=pill_x, PILL_Y=pill_y, PILL_W=PILL_W, PILL_H=PILL_H,
        SIDE_W=SIDE_W, SIDE_H=SIDE_H, LOGO_SIZE=LOGO,
    )
    h += [f"#define {k} {v}" for k, v in defines.items()]
    with open(os.path.join(OUT, "art.h"), "w") as f:
        f.write("\n".join(h) + "\n")
    with open(os.path.join(OUT, "art.rc"), "w") as f:
        f.write("\n".join(rc) + "\n")
    print(f"art: {len(rc)} bitmaps in {OUT}")


if __name__ == "__main__":
    main()
