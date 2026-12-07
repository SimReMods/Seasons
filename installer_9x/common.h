// Shared declarations for the Windows 9x setup.
#ifndef SETUP9X_COMMON_H
#define SETUP9X_COMMON_H

#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "resource.h"
#include "art/art.h"

#define PRODUCT       "The Sims: Seasons"
#define WEBSITE_URL   "https://simremods.github.io/Seasons/"
#define DISCORD_URL   "https://discord.gg/VNWQECKBNB"
#define STATE_DIR     "SeasonsSetup"
#define STATE_FILE    "SeasonsSetup\\STATE9X.TXT"
#define BACKUP_DIR    "SeasonsSetup\\backup"
#define AUTOUPDATE_FILE "autoupdater.txt"     // opt-in for mods\seasons_autoupdater.dll (SimsModLoader)
#define NEW_STATE     "SeasonsSetup\\state.json"   // written by the modern setup (SeasonsSetup.exe, Windows 10+)
#define SAVE_BACKUP_NAME     "The Sims Seasons Backups"   // in My Documents, like the modern setup
#define SAVE_BACKUP_FALLBACK "SeasonsSetup\\SaveBackups" // in the game folder when there is no My Documents folder

// ------------------------------------------------------------------ string list
struct List
{
    char **v;
    int n, cap;
};
void ListAdd(List *l, const char *s);
int ListFind(const List *l, const char *s);
void ListAddUnique(List *l, const char *s);
void ListRemove(List *l, int i);
void ListFree(List *l);

// ------------------------------------------------------------------ package (DATA folder)
extern HINSTANCE g_inst;
extern char g_data[MAX_PATH];       // <exe folder>\DATA
extern char g_version[64];
extern List g_files;                // relative paths, backslashes
extern DWORD *g_sizes;              // size of each file in g_files
extern List g_sources;              // file in DATA each one is copied from (same index as g_files)
BOOL IsOldWindows();                // Windows 95/98/ME/NT/2000/XP/Vista/7: gimex.dll loader only, no winmm.dll
BOOL CanAutoUpdate();               // Windows 7 or newer: the update check (mods\seasons_autoupdater.dll) works
void SetAutoUpdate(const char *game, BOOL on);   // creates / deletes AUTOUPDATE_FILE in the game folder
BOOL LoadManifest();
char *LoadReadme();                 // malloc'd, CRLF text (or NULL)

// ------------------------------------------------------------------ install state
struct State
{
    char version[64];
    List files, backups, dirs;
    BOOL gimexRenamed;              // we renamed the game's gimex.dll to gimex_orig.dll (gimex loader)
};
BOOL LoadState(const char *game, State *s);
void StateFree(State *s);
BOOL InstalledVersion(const char *game, char *version);   // version of our install, FALSE if none
BOOL HasNewSetupInstall(const char *game);

typedef void (*ProgressFn)(DWORD done, DWORD total, const char *text);
BOOL Install(const char *game, ProgressFn progress, char *error);    // error: 1024 chars
BOOL Uninstall(const char *game, ProgressFn progress, char *error);
extern BOOL g_undoFailed;           // after a failed Install / Uninstall: not every change could be undone yet
double BytesNeeded();
double FreeBytes(const char *dir);

// Saved games backup (like SaveBackup.cs in the modern setup): copies every non-empty UserData* folder into
// <backup root>\<date time> before <reason>\. dest gets that folder, or "" when no saved games were found.
BOOL BackupSaves(const char *game, const char *reason, ProgressFn progress, char *dest, char *error);
BOOL SaveBackupRoot(char *out);     // My Documents\The Sims Seasons Backups (FALSE: no My Documents folder)

// ------------------------------------------------------------------ game / misc helpers
void Join(char *out, const char *a, const char *b);
BOOL FileExists(const char *path);
BOOL DirExists(const char *path);
void DetectGame(char *out);
BOOL FindGameExe(const char *dir, char *exe);
BOOL LooksLikeSimsFolder(const char *dir);
BOOL IsGameRunning();
BOOL LaunchGame(const char *dir);
int CompareVersions(const char *a, const char *b);
const char *ActionLabel(const char *installed);   // Install / Upgrade / Reinstall / Downgrade
BOOL ResetsInterests(const char *installed);      // upgrading from it to this version resets sims' interests
void PlayClick();
void PlayStartup();
void Pump(HWND dialog);

// ------------------------------------------------------------------ windows
BOOL RunWizard(HWND owner, char *game, BOOL *launched);   // game: in/out
void ShowAbout(HWND owner);

#endif
