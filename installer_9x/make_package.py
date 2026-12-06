#!/usr/bin/env python3
"""Builds the Windows 9x package from the normal setup payload.

    python make_package.py <payload.zip> <SETUP9X.EXE> <out dir> [--zip <out.zip>]

The package is SETUP9X.EXE plus DATA\\ (the common files and the Complete Collection
edition files from the payload) and DATA\\MANIFEST.TXT.

When the payload has the gimex mod loader (gimex.dll, from make_payload.py --gimex-loader), setup installs it on
every Windows (the game's gimex.dll becomes gimex_orig.dll), and winmm.dll, which keeps the game from starting on
XP, only on Windows 8 and newer.
"""
import argparse, json, os, shutil, sys, zipfile

EDITION = "cc"   # Windows 9x can only run the Complete Collection / CD version
WINMM = "winmm.dll"
GIMEX = "gimex.dll"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("payload")
    ap.add_argument("setup")
    ap.add_argument("out")
    ap.add_argument("--zip")
    a = ap.parse_args()

    if os.path.exists(a.out):
        shutil.rmtree(a.out)
    data = os.path.join(a.out, "DATA")
    os.makedirs(data)
    shutil.copy2(a.setup, os.path.join(a.out, "SETUP9X.EXE"))

    with zipfile.ZipFile(a.payload) as z:
        manifest = json.loads(z.read("manifest.json"))
        files = [f for f in manifest["files"] if f.get("variant") in (None, EDITION)]

        # "More Information": INSTALL.txt plus the Complete Collection mod readmes (like Payload.DocsFor)
        names = set(z.namelist())
        docs = []
        if "docs/INSTALL.txt" in names:
            docs.append(z.read("docs/INSTALL.txt").decode("utf-8"))
        for name in sorted((n for n in names if n.startswith(f"docs/{EDITION}/") and not n.endswith("/")), key=str.lower):
            docs.append(f"=== {name.rsplit('/', 1)[1]} ===\n\n" + z.read(name).decode("utf-8"))
        readme = ("\n\n" + "-" * 40 + "\n\n").join(d.strip() for d in docs) or "The package readme is not available."
        with open(os.path.join(data, "README.TXT"), "w", encoding="cp1252", errors="replace", newline="\r\n") as r:
            r.write(readme.replace("\r\n", "\n") + "\n")

        rels = []
        for f in files:
            rel = f["path"]
            arc = (f"variants/{EDITION}/" if f.get("variant") else "files/") + rel
            dest = os.path.join(data, *rel.split("/"))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            with z.open(arc) as src, open(dest, "wb") as dst:
                shutil.copyfileobj(src, dst, 1 << 20)
            if os.path.getsize(dest) != f["size"]:
                sys.exit(f"size mismatch for {rel}")
            rels.append((f["size"], rel.replace("/", "\\")))

    # the gimex loader goes on every Windows, winmm.dll only on Windows 8 and newer
    gimex = any(r.lower() == GIMEX for _, r in rels)
    if gimex:
        rels = [(s, r + "\tnew" if r.lower() == WINMM else r) for s, r in rels]

    # Windows 9x setup uses ANSI file APIs, so paths must be plain ASCII
    with open(os.path.join(data, "MANIFEST.TXT"), "w", encoding="ascii", newline="\r\n") as m:
        m.write(f"version={manifest['version']}\n")
        m.writelines(f"{size}\t{rel}\n" for size, rel in rels)

    print(f"{a.out}: version {manifest['version']}, {len(rels)} files "
          f"({sum(f['size'] for f in files) / 1e6:.1f} MB), "
          + ("gimex loader on every Windows, winmm.dll on Windows 8+" if gimex else "no gimex loader"))

    if a.zip:
        if os.path.exists(a.zip):
            os.remove(a.zip)
        with zipfile.ZipFile(a.zip, "w", zipfile.ZIP_DEFLATED) as z:
            for root, _, names in os.walk(a.out):
                for name in sorted(names):
                    full = os.path.join(root, name)
                    z.write(full, os.path.relpath(full, a.out))
        print("zip:", a.zip)


if __name__ == "__main__":
    main()
