#!/usr/bin/env python3
"""verify_far.py - independent check of a FAR v1a built by FarPack.

    python tools/FarPack/verify_far.py <folder> <archive.far> [--manifest install_files/MANIFEST.txt]

- the entry count equals the number of files in <folder> (hidden files / Thumbs.db / desktop.ini excepted);
- every entry has a file of the same name in <folder> and is byte-identical to it (round trip);
- entries are in ordinal name order, the data starts at 16 and nothing follows the manifest;
- no member is a text .cmx / .skn (the game reads those only as loose files; inside a .far they must be the binary
  .cmx.bcf / .bmf);
- with --manifest: every member's MD5 matches its "ExpansionPack8/<name>" line in MANIFEST.txt.
"""
import argparse, hashlib, os, struct, sys

IGNORED = {"thumbs.db", "desktop.ini"}

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("folder"); ap.add_argument("far"); ap.add_argument("--manifest")
    ap.add_argument("--prefix", default="ExpansionPack8/", help="MANIFEST.txt path prefix of the members")
    a = ap.parse_args()
    files = sorted(n for n in os.listdir(a.folder)
                   if os.path.isfile(os.path.join(a.folder, n)) and not n.startswith(".") and n.lower() not in IGNORED)
    raw = open(a.far, "rb").read()
    if raw[:8] != b"FAR!byAZ": sys.exit("not a FAR archive")
    ver, man = struct.unpack_from("<II", raw, 8)
    if ver != 1: sys.exit(f"version {ver}, expected 1")
    count = struct.unpack_from("<I", raw, man)[0]; p = man + 4
    names, expect_off = [], 16
    for _ in range(count):
        size, size2, off, ln = struct.unpack_from("<IIII", raw, p); p += 16
        name = raw[p:p + ln].decode("latin1"); p += ln
        if size != size2: sys.exit(f"{name}: size fields differ")
        if off != expect_off: sys.exit(f"{name}: data at {off}, expected {expect_off}")
        expect_off += size
        src = os.path.join(a.folder, name)
        if not os.path.isfile(src): sys.exit(f"{name}: in the archive but not in {a.folder}")
        if raw[off:off + size] != open(src, "rb").read(): sys.exit(f"{name}: not byte-identical to {src}")
        names.append(name)
    if expect_off != man: sys.exit("gap between the data and the manifest")
    if p != len(raw): sys.exit("trailing bytes after the manifest")
    if count != len(files): sys.exit(f"{count} entries for {len(files)} files")
    if names != files: sys.exit("entries are not the folder's files in ordinal name order")
    text = [n for n in names if n.lower().endswith((".cmx", ".skn"))]
    if text: sys.exit(f"text character files cannot be read from a .far, ship them as .cmx.bcf / .bmf: {text[:5]}")
    if a.manifest:
        md5s = {}
        for line in open(a.manifest, encoding="utf-8"):
            if "  " in line:
                h, rel = line.rstrip("\r\n").split("  ", 1); md5s[rel] = h
        for n in names:
            want = md5s.get(a.prefix + n)
            if want is None: sys.exit(f"{a.prefix}{n} is not in {a.manifest}")
            if hashlib.md5(open(os.path.join(a.folder, n), "rb").read()).hexdigest() != want:
                sys.exit(f"{n}: MD5 differs from {a.manifest}")
    print(f"{a.far}: {count} entries = {len(files)} files, all byte-identical"
          + (f", MD5s match {a.manifest}" if a.manifest else "")
          + f"; sha256 {hashlib.sha256(raw).hexdigest()}")

if __name__ == "__main__":
    main()
