#!/usr/bin/env python3
"""Builds a CD image (ISO 9660 + Joliet) of a folder, with an AUTORUN.INF in its root.

    make_iso.py <folder> <out.iso> --open SeasonsSetup.exe [--label "The Sims: Seasons"] [--volume-id SIMS_SEASONS]

ISO 9660 level 1 (8.3 names) for DOS-era readers plus Joliet long names, which Windows 95 and newer
(including Windows 98, XP, 7, 10 and 11) use. The autorun icon is the setup program's own icon.

Needs pycdlib (pip install pycdlib).
"""
import argparse, io, os, re, sys

import pycdlib


def short_name(name, used, is_dir):
    """Unique uppercase 8.3 name (directories: 8 chars, no extension)."""
    base, ext = (name, "") if is_dir else os.path.splitext(name)
    clean = lambda s: re.sub(r"[^A-Z0-9_]", "_", s.upper())
    base, ext = clean(base)[:8] or "_", clean(ext.lstrip("."))[:3]
    candidate, n = base + ("." + ext if ext else ""), 1
    while candidate in used:
        tail = f"_{n}"   # ISO 9660 allows only A-Z, 0-9 and _ (no ~)
        candidate = base[:8 - len(tail)] + tail + ("." + ext if ext else "")
        n += 1
    used.add(candidate)
    return candidate


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("folder")
    ap.add_argument("out")
    ap.add_argument("--open", required=True, help="program in the folder's root that autorun starts")
    ap.add_argument("--label", default="The Sims: Seasons")
    ap.add_argument("--volume-id", default="SIMS_SEASONS")
    a = ap.parse_args()

    if not os.path.isfile(os.path.join(a.folder, a.open)):
        sys.exit(f"{a.open} not found in {a.folder}")
    for name in os.listdir(a.folder):
        if name.lower() == "autorun.inf":
            sys.exit("the folder already has an autorun.inf; it is generated here")

    iso = pycdlib.PyCdlib()
    iso.new(interchange_level=1, joliet=3, vol_ident=a.volume_id, app_ident_str="The Sims: Seasons")
    keep_open = []

    def add_tree(src, iso_dir, joliet_dir):
        used = set()
        if iso_dir == "/":
            used.add("AUTORUN.INF")
        for name in sorted(os.listdir(src), key=str.lower):
            full = os.path.join(src, name)
            if len(name) > 64:
                sys.exit(f"{full}: Joliet names are limited to 64 characters")
            is_dir = os.path.isdir(full)
            short = short_name(name, used, is_dir)
            iso_path = iso_dir.rstrip("/") + "/" + short
            joliet_path = joliet_dir.rstrip("/") + "/" + name
            if is_dir:
                iso.add_directory(iso_path, joliet_path=joliet_path)
                add_tree(full, iso_path, joliet_path)
            else:
                f = open(full, "rb")
                keep_open.append(f)
                iso.add_fp(f, os.path.getsize(full), iso_path + ";1", joliet_path=joliet_path)

    add_tree(a.folder, "/", "/")

    autorun = (f"[autorun]\r\nopen={a.open}\r\nicon={a.open},0\r\nlabel={a.label}\r\n"
               f"action=Install or play {a.label}\r\n").encode("ascii")
    iso.add_fp(io.BytesIO(autorun), len(autorun), "/AUTORUN.INF;1", joliet_path="/AUTORUN.INF")

    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    iso.write(a.out)
    iso.close()
    for f in keep_open:
        f.close()
    print(f"{a.out}: {os.path.getsize(a.out) / 1e6:.1f} MB, autorun opens {a.open}")


if __name__ == "__main__":
    main()
