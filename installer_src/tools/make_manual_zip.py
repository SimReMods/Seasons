#!/usr/bin/env python3
"""Builds the manual-install zip (no setup program) from the setup payload.

    make_manual_zip.py <payload.zip> <out.zip> [--old-loader modloader_98_xp.zip]

Layout:
    README.txt
    Game Files/                                    common files, copied into the The Sims folder
    Mods - Legacy Collection (Steam)/              winmm.dll + mods/ for that game version
    Mods - Legacy Collection (EA app)/
    Mods - Complete Collection or CD/
    Mod Readmes/<game version>/README*.txt
    Mod loader for Complete Collection (gimex)/    gimex_loader.dll + its README (with --old-loader)
"""
import argparse, json, os, zipfile

EDITIONS = [
    ("steam", "Legacy Collection (Steam)"),
    ("ea", "Legacy Collection (EA app)"),
    ("cc", "Complete Collection or CD"),
]

README = """The Sims: Seasons {version} - manual installation
==================================================

Use this only if you cannot use the setup program. The setup (TheSimsSeasons-Win10-Win11 for Windows 10/11,
TheSimsSeasons-Win98-WinXP-Win7 for Windows 98/XP/7) backs up every original game file it replaces, picks the right
mod files for your game and can remove Seasons again. Copying by hand does none of that.

1. Close The Sims.

2. Open your The Sims folder (the one that contains Sims.exe and GameData), for example:
     Steam:                C:\\Program Files (x86)\\Steam\\steamapps\\common\\The Sims Legacy Collection
     EA app:               C:\\Program Files\\EA Games\\The Sims Legacy Collection
     Complete Collection:  C:\\Program Files (x86)\\Maxis\\The Sims

3. Make a backup copy of that folder (or at least of the files listed in "Game Files\\INSTALL.txt").

4. Copy everything inside "Game Files" into your The Sims folder. Let Windows merge the folders and
   replace the files.

5. Copy everything inside the "Mods - ..." folder for YOUR version of the game into your The Sims folder
   as well (only one of them):
{editions}
   If your game already has a winmm.dll that is not from SimsModLoader, keep a copy of it first.
{old_loader}
6. Start The Sims.

To remove Seasons again, follow "Uninstall" in "Game Files\\INSTALL.txt" and delete winmm.dll and the
mods folder you copied in step 5 (with the gimex loader: delete gimex.dll and rename gimex_orig.dll
back to gimex.dll), or restore your backup from step 3.

The readmes of the included mods are in "Mod Readmes".
"""

OLD_LOADER_DIR = "Mod loader for Complete Collection (gimex)/"
OLD_LOADER_NOTE = """
   Complete Collection / CD: also set up the loader in "Mod loader for Complete Collection (gimex)" (winmm.dll
   alone does not work for everyone): rename the game's own gimex.dll to gimex_orig.dll and copy gimex_loader.dll
   in as gimex.dll, as its README explains. On Windows 98, ME, 2000, XP, Vista or 7 do not copy winmm.dll at all:
   it keeps the game from starting there. (The Legacy Collection does not work with this loader.)
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("payload")
    ap.add_argument("out")
    ap.add_argument("--old-loader", help="modloader_98_xp.zip from SimsModLoader")
    a = ap.parse_args()

    with zipfile.ZipFile(a.payload) as src:
        manifest = json.loads(src.read("manifest.json"))
        names = src.namelist()
        present = [(ed, title) for ed, title in EDITIONS if any(f.get("variant") == ed for f in manifest["files"])]
        if os.path.exists(a.out):
            os.remove(a.out)
        with zipfile.ZipFile(a.out, "w", zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as out:
            lines = "\n".join(f'     - "Mods - {title}"' for _, title in present) or "     (no mod files in this build)"
            readme = README.format(version=manifest["version"], editions=lines,
                                   old_loader=OLD_LOADER_NOTE if a.old_loader else "")
            out.writestr("README.txt", readme.replace("\n", "\r\n"))
            for f in manifest["files"]:
                ed = f.get("variant")
                if ed == "cc" and f["path"].lower() == "gimex.dll":
                    continue   # the gimex loader: copied over the game's own gimex.dll it breaks the game (see README)
                if ed is None:
                    arc, dest = "files/" + f["path"], "Game Files/" + f["path"]
                else:
                    title = dict(EDITIONS)[ed]
                    arc, dest = f"variants/{ed}/" + f["path"], f"Mods - {title}/" + f["path"]
                info = zipfile.ZipInfo(dest, (1980, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                with src.open(arc) as r, out.open(info, "w", force_zip64=True) as w:
                    while chunk := r.read(1 << 20):
                        w.write(chunk)
            for ed, title in present:
                for name in sorted(n for n in names if n.startswith(f"docs/{ed}/") and not n.endswith("/")):
                    out.writestr(f"Mod Readmes/{title}/" + name.rsplit("/", 1)[1], src.read(name))
            if a.old_loader:
                with zipfile.ZipFile(a.old_loader) as loader:
                    for name in loader.namelist():
                        if not name.endswith("/"):
                            out.writestr(OLD_LOADER_DIR + name.rsplit("/", 1)[-1], loader.read(name))

    print(f"{a.out}: {os.path.getsize(a.out) / 1e6:.1f} MB, version {manifest['version']}, "
          f"mods for: {', '.join(t for _, t in present) or 'none'}")


if __name__ == "__main__":
    main()
