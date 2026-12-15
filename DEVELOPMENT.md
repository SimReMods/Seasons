# The Sims: Seasons installer - development notes

```
install_files/     the mod, laid out exactly like the game folder (ExpansionPack8/, GameData/, ...)
installer_assets/  art shared by both setups: background, buttons, Maxis tiles, sounds, icon, about picture,
                   title.png (backdrop title), wizard/wizard<N>.bmp (wizard side pictures)
installer_src/     Avalonia 12 / .NET 10 Native AOT installer (autorun-style menu); embeds installer_assets as Assets/
  docs/INSTALL.txt readme shown by "More Information" (shipped inside the package)
  tools/           make_payload.py, append_payload.py, test_installer.py, extract_buttons.py, make_iso.py,
                   make_manual_zip.py, make_title.py + make_wizard_art.py (bake title.png / wizard BMPs, need Pillow)
installer_9x/      Windows 95/98/ME/XP/7 setup (C++ / Win32, Open Watcom), see below
tools/FarPack/     .NET console tool that packs install_files/ExpansionPack8/far/ into ExpansionPack8.far (+ verify_far.py)
VERSION            base version for development builds
```

The game files in `install_files/` and the installer art in `installer_assets/` are stored with **Git LFS**. Run `git lfs install` once on a new machine before cloning.

`ExpansionPack8/ExpansionPack8.far` is **not committed** (it is git-ignored): `install_files/ExpansionPack8/far/` holds
its members as separate .iff files, so a release only adds the objects that changed. The .far holds only the Seasons
objects. Animations and skins (text `.cmx` / `.skn`, `.cmx.bcf`, `.cfp`, `.bmp`), `SeasonsCareers.iff` and the two
career pictures are loose files in `install_files/ExpansionPack8/` next to `far/`, and they are installed loose next to
the .far. They must stay loose: the game reads text `.cmx` / `.skn` files only when they are loose, and the Complete
Collection game does not load the Seasons animations and skins from inside ExpansionPack8.far even in their binary
forms; the careers file and its pictures are opened by their direct path. CI packs the `far/` members with
`tools/FarPack` (FAR v1a, members in ordinal name order), checks the result with `tools/FarPack/verify_far.py` (entry count, byte-for-byte round
trip, MD5s from `MANIFEST.txt`) and deletes `far/` before testing and packaging, so only the .far ships.

## Releasing

1. Update `install_files/` (the ExpansionPack8.far members go unpacked into `ExpansionPack8/far/`) and
   `installer_src/docs/INSTALL.txt`, commit.
2. `git tag v1.2.0 && git push origin main v1.2.0`

The workflow (`.github/workflows/build.yml`, Windows runner) then:

1. publishes `SeasonsSetup.exe` (Native AOT, win-x64) with version `1.2.0`;
2. runs `tools/test_installer.py` against it: install, upgrade, failed downgrade with rollback, hard crash with
   journal recovery, repair, uninstall on a fake game folder, plus a real-package install/uninstall;
3. builds the payload (mod files + `manifest.json` with every file's size and SHA-256 + readme + Avalonia's
   native DLLs) and appends it to the exe, so **one exe** is all that ships;
4. packages the release files and attaches them to a GitHub Release:
   - `TheSimsSeasons-Win10-Win11.zip`: `SeasonsSetup.exe` + `version.txt`
   - `TheSimsSeasons-Win98-WinXP-Win7.zip`: the Windows 9x setup (see below) + `version.txt`
   - `TheSimsSeasons-Win10-Win11.iso` / `-Win98-WinXP-Win7.iso`: CD images of those folders with an `AUTORUN.INF` (opens the setup,
     uses its icon, sets the drive label), ISO 9660 + Joliet, made by `installer_src/tools/make_iso.py` (pycdlib)
   - `TheSimsSeasons-Manual.zip`: `Game Files/`, one `Mods - <game version>/` folder per edition, the gimex
     mod loader for the Complete Collection and a README for copying by hand, made by `installer_src/tools/make_manual_zip.py`

   The names carry no version, so `releases/latest/download/<file>` links are stable. Tags make a full
   release, so "latest" includes beta tags. Only a tag containing "prerelease" (e.g. `v1.3-prerelease1`) makes a
   GitHub pre-release, which `releases/latest` skips.

The workflow also downloads the latest [SimsModLoader](https://github.com/SimReMods/SimsModLoader/releases) assets,
one zip per mod and game edition (or one zip for all editions, which is split: each edition gets its own
`mods/<mod>_<edition>.dll` plus the shared winmm.dll and readme), and merges them into the package as
edition-specific files:

| mod | zips |
|---|---|
| Seasons | `seasons-DO-NOT-DOWNLOAD.zip` (all editions) |
| Type attribute table fix | `util_tatt_outofbounds-DO-NOT-DOWNLOAD.zip` (all editions) |
| Visit Lots | `visit_lots_steam.zip`, `visit_lots_ea.zip`, `visit_lots_cc.zip` |
| Eyedropper | `eyedropper_steam.zip`, `eyedropper_ea.zip`, `eyedropper_cc.zip` |
| Catalog Badges | `catalog_badges_steam.zip`, `catalog_badges_ea.zip`, `catalog_badges_cc.zip` |
| Mod Options | `mod_options_steam.zip`, `mod_options_ea.zip`, `mod_options_cc.zip` |
| Trees Anywhere | `trees_anywhere_steam.zip`, `trees_anywhere_ea.zip`, `trees_anywhere_cc.zip` |

Setup detects the game edition (Steam Legacy Collection / EA app Legacy / Complete Collection, overridable with
"Game version..." in the install dialog) and installs only that edition's files; the install dialog lists the mods.
Each zip's `README*.txt` is shown in "More Information" for the user's edition instead of being copied to the game.
`winmm.dll` (the loader) comes from the Seasons zip of that edition. If a game already has a `winmm.dll`, it is
backed up and restored on uninstall. The Complete Collection also gets SimsModLoader's gimex loader
(`gimex_loader.dll` from `modloader_98_xp.zip`, `make_payload.py --gimex-loader`) as its `gimex.dll`, next to
`winmm.dll`, because `winmm.dll` alone does not work for everyone (even on Windows 11); the gimex loader only works
with the Complete Collection. Setup renames the game's own `gimex.dll` to `gimex_orig.dll` (which the loader passes
everything on to; `gimexRenamed` in `state.json`) and renames it back on uninstall or when switching to another
edition. If `gimex_orig.dll` is already there (a loader set up by hand), the existing `gimex.dll` is backed up like
any other file. Missing zips fail a tag build and only warn on other builds. `version.txt` in
the release zip lists the exact release URLs that were bundled.

The Seasons zip also carries `mods/seasons_autoupdater.dll` (one DLL for every edition, so it is kept for each). It
checks GitHub for a newer Seasons release at game start, but only while `autoupdater.txt` is in the game folder. Both
setups ask on the Ready page ("Check for Seasons updates when The Sims starts"; on for a first install, the previous
choice on a reinstall) and create or delete the file after a successful install; uninstall deletes it. The Windows 9x
setup shows the box greyed out and off on Windows older than 7 ("Not available: this needs Windows 7 or newer."). The DLL reads the installed version from
`SeasonsSetup\version.txt` or the `version` line of `SeasonsSetup\STATE9X.TXT`.

Pushes without a tag build `VERSION-dev.<run number>` (e.g. `1.0.0-dev.57`) and upload the zip as a workflow
artifact only. A release (`1.0.0`) counts as newer than its dev builds.

## What the installer does in the game folder

Everything it knows lives in `<game>/SeasonsSetup/`:

| file | purpose |
|---|---|
| `state.json` | installed version + commit, every file we own (path, size, SHA-256), backed-up originals, folders we created |
| `version.txt` | installed version, for humans |
| `backup/<path>` | original game files we replaced (restored on uninstall or when a new version stops shipping that file) |
| `txn/` | journal of an operation in progress (only exists while installing / after a crash) |

- **Install**: copies the files; any existing game file is moved to `backup/` first.
- **Upgrade / Reinstall / Downgrade** (button label compares the package version with `state.json`):
  files the old version had but the new one doesn't are removed (or their original restored), unchanged files
  are skipped (hash-checked, so a reinstall also repairs deleted or modified files), changed files are replaced.
- **Uninstall**: removes every file listed in `state.json`, restores all backups, removes the folders it created,
  deletes `SeasonsSetup/`.
- **Crash safety**: every step is written to `txn/journal.log` before it happens; the previous files are kept in
  `txn/old/` until the new `state.json` is atomically published. A failure rolls back immediately; after a crash
  or power loss the next run (any button, or `--cli recover`) undoes the half-done operation.
- **Saved games backup**: before every install / upgrade / uninstall, all `UserData*` folders are copied to
  `Documents\The Sims Seasons Backups\<date time> before <action>\` (with a `BACKUP-INFO.txt` listing where each came
  from). Scanned: `<game>\UserData*` (Complete Collection / CD), `%LOCALAPPDATA%\VirtualStore\<game path>\UserData*`
  (UAC redirection under Program Files) and `Saved Games\Electronic Arts\*\UserData*`, `Documents\Electronic Arts\*`,
  `Documents\EA Games\*` (Legacy Collection). Never deletes; if the copy fails the user can cancel.
- Refuses to run while `Sims.exe` is running; checks free disk space for the bytes that actually change.

Support / scripting: `SeasonsSetup.exe --cli status|install|uninstall|recover "<game folder>"` and `--cli version`.

UI: Install on the autorun menu opens the setup wizard (`SetupWindow`, maximized). `--wizard` opens the wizard directly
and `--screenshot <file.png>` saves a screenshot of the first window and exits (needs a payload). Images in
`installer_assets/wizard/` (180x334 BMPs, one per wizard page, also used by the Windows 9x setup) appear on the
wizard's left side; without any, the menu art is used. To change them, run
`installer_src/tools/make_wizard_art.py <pictures...>`: it crops them to 180x334, adds the raised bevel of the original
Maxis setup pictures and writes metadata-free 24-bit BMPs.
The backdrop title is `installer_assets/title.png` from `installer_src/tools/make_title.py`.

## Local development (macOS)

```
# real-package tests need the .far: pack a copy of install_files and drop far/ there
cp -R install_files /tmp/files && dotnet run --project tools/FarPack -- /tmp/files/ExpansionPack8/far \
  /tmp/files/ExpansionPack8/ExpansionPack8.far && rm -rf /tmp/files/ExpansionPack8/far
cd installer_src
dotnet run                                   # UI without a payload (Install shows "installer damaged")
SDKROOT=$(xcrun --sdk macosx --show-sdk-path) dotnet publish -c Release -r osx-arm64 -o /tmp/pub
python3 tools/test_installer.py --exe /tmp/pub/SeasonsSetup --real /tmp/files --docs docs
```

A `payload.zip` (from `make_payload.py`) next to the executable is also picked up, for UI testing.


## Windows 9x setup (`installer_9x/`)

A separate setup for Windows 95/98/ME/XP/7, i.e. everything the .NET 10 setup can't run on (C++ / plain ANSI
Win32, also runs on newer Windows), with the same autorun menu and InstallShield-style wizard as the modern setup.
Built with Open Watcom 2.0 and Python 3 (CI installs Open Watcom with `open-watcom/setup-watcom`):

    installer_9x\build.bat                       (uses C:\WATCOM, or set WATCOM=...)
    python installer_9x\make_package.py build\payload.zip installer_9x\SETUP9X.EXE dist\win9x --zip dist\TheSimsSeasons-Win98-WinXP-Win7.zip

- `make_art.py` (run by build.bat) converts the `installer_assets` art into BMPs under `installer_9x/art/` (the
  wizard pictures, and the title as picture + mask)
  (generated, not committed): button states and the "More Information" panel are composited onto the menu background
  at the modern setup's positions, because Windows 98 has no PNG support or dependable alpha blending. It also writes
  `art/art.h` with the positions.
- `setup9x.cpp` is the menu, `wizard.cpp` the backdrop + wizard + About box, `install.cpp` the install logic.
- The package is `SETUP9X.EXE` plus `DATA\` holding the common files and the Complete Collection (`cc`) files from
  the normal payload, `DATA\MANIFEST.TXT` (`version=<v>`, then `<size><TAB><path>` per file) and `DATA\README.TXT`
  (More Information). Paths must be ASCII.
- Setup finds the game via `HKLM\SOFTWARE\Maxis\The Sims\InstallPath` (or Browse), moves every original file it
  replaces to `<game>\SeasonsSetup\backup` and lists what it did in `<game>\SeasonsSetup\STATE9X.TXT`; Uninstall
  deletes the installed files, puts the originals back and removes the folders it created. Like the modern setup,
  every change is first written to `SeasonsSetup\JOURNAL9X.TXT` and replaced / deleted files are moved to
  `SeasonsSetup\txn`: a failed install or uninstall is undone right away, one interrupted by a crash or power cut is
  undone the next time Setup installs or uninstalls. A file already in `SeasonsSetup\backup` is never overwritten
  (it is the original). It refuses folders where the
  modern setup installed Seasons (`SeasonsSetup\state.json`).
- Saved games backup (`BackupSaves` in `install.cpp`, same as `SaveBackup.cs`): before every install / upgrade /
  repair / uninstall, every non-empty `UserData*` folder is copied to
  `My Documents\The Sims Seasons Backups\<date time> before <action>\<label>\` with a `BACKUP-INFO.txt` (same folder
  names, labels and scanned locations as the modern setup, incl. the Vista / 7 VirtualStore). My Documents comes from
  `SHGetSpecialFolderLocation(CSIDL_PERSONAL)`; without it the backups go to `<game>\SeasonsSetup\SaveBackups`
  (Uninstall leaves that folder). It checks the free space, never overwrites or deletes anything, and reports paths
  over `MAX_PATH` as an error instead of cutting them off. If the backup fails, a message box asks whether to continue
  WITHOUT a backup (No = "Setup was cancelled", nothing changed). The finish page and "More Information" show where
  the backups go. `SEASONS_BACKUP_ROOT` overrides the root for testing.
- Mod loader: the gimex loader (`gimex.dll` from the payload's Complete Collection files) is installed on every
  Windows: setup renames the game's own `gimex.dll` to `gimex_orig.dll` (state line `G`), which the loader passes
  everything on to. `winmm.dll` (from the mod zips) needs Windows 7+ and keeps the game from starting on XP, so it is
  marked `new` in `MANIFEST.TXT` and installed only on Windows 8 and newer; on older Windows an existing `winmm.dll`
  is moved into the backup. Uninstall deletes the loaders and renames `gimex_orig.dll` back. (`old` lines, with a
  source file in DATA, are still read but no longer made.)
- While copying, the wizard is hidden and a small status box in the bottom right corner of the backdrop shows the
  file and percentage (same in the modern setup).
