// Package, install state and install / uninstall for the Windows 9x setup.
//
// Package (made by make_package.py), next to SETUP9X.EXE:
//   DATA\MANIFEST.TXT   "version=<v>", then "<size><TAB><relative path>" per file, optionally followed by
//                       "<TAB>new" (only on Windows 8 and newer: the winmm.dll mod loader) or
//                       "<TAB>old<TAB><file in DATA>" (only on Windows 7 and older; no longer made by make_package.py)
//                       gimex.dll, if there, is the gimex mod loader: installed on every Windows
//   DATA\README.TXT     text shown by "More Information"
//   DATA\<files>        the files to install (Complete Collection edition)
//
// State in the game folder:
//   SeasonsSetup\STATE9X.TXT   "version <v>", "F <file we installed>", "B <original we backed up>",
//                              "D <folder we created>", "G" (we renamed gimex.dll to gimex_orig.dll)
//   SeasonsSetup\backup\...    original game files replaced by Seasons (restored on uninstall)

#include "common.h"
#include <tlhelp32.h>

HINSTANCE g_inst;
char g_data[MAX_PATH];
char g_version[64];
List g_files;
DWORD *g_sizes;
List g_sources;

// ------------------------------------------------------------------ string list

void ListAdd(List *l, const char *s)
{
    if (l->n == l->cap)
    {
        l->cap = l->cap ? l->cap * 2 : 64;
        l->v = (char **)realloc(l->v, l->cap * sizeof(char *));
    }
    l->v[l->n] = (char *)malloc(strlen(s) + 1);
    strcpy(l->v[l->n], s);
    l->n++;
}

int ListFind(const List *l, const char *s)
{
    for (int i = 0; i < l->n; i++)
        if (lstrcmpiA(l->v[i], s) == 0) return i;
    return -1;
}

void ListAddUnique(List *l, const char *s)
{
    if (ListFind(l, s) < 0) ListAdd(l, s);
}

void ListRemove(List *l, int i)
{
    free(l->v[i]);
    l->v[i] = l->v[--l->n];
}

void ListFree(List *l)
{
    for (int i = 0; i < l->n; i++) free(l->v[i]);
    free(l->v);
    l->v = 0;
    l->n = l->cap = 0;
}

// ------------------------------------------------------------------ file helpers

void Join(char *out, const char *a, const char *b)
{
    lstrcpynA(out, a, MAX_PATH);
    int len = lstrlenA(out);
    if (len > 0 && out[len - 1] != '\\' && len < MAX_PATH - 1) lstrcatA(out, "\\");
    if (lstrlenA(out) + lstrlenA(b) < MAX_PATH) lstrcatA(out, b);
}

// Join, but reports a result longer than MAX_PATH instead of cutting it off.
static BOOL JoinChecked(char *out, const char *a, const char *b)
{
    if (lstrlenA(a) + 1 + lstrlenA(b) >= MAX_PATH)
    {
        out[0] = 0;
        return FALSE;
    }
    Join(out, a, b);
    return TRUE;
}

BOOL FileExists(const char *path)
{
    DWORD a = GetFileAttributesA(path);
    return a != 0xFFFFFFFF && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

BOOL DirExists(const char *path)
{
    DWORD a = GetFileAttributesA(path);
    return a != 0xFFFFFFFF && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static void DeleteAny(const char *path)
{
    SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(path);
}

// Windows 9x has no MoveFileEx, so delete the target first.
static BOOL MoveReplace(const char *from, const char *to)
{
    if (FileExists(to)) DeleteAny(to);
    return MoveFileA(from, to);
}

// Creates every missing folder of root\rel\..., adding the ones it made to created (relative to root).
static void MakeDirs(const char *root, const char *rel, List *created)
{
    char part[MAX_PATH], full[MAX_PATH];
    for (int i = 0; rel[i]; i++)
    {
        if (rel[i] != '\\' || i == 0) continue;
        lstrcpynA(part, rel, i + 1);
        Join(full, root, part);
        if (!DirExists(full) && CreateDirectoryA(full, NULL) && created) ListAddUnique(created, part);
    }
}

static void MakeParentDirs(const char *file)
{
    char dir[MAX_PATH];
    lstrcpynA(dir, file, MAX_PATH);
    for (int i = 3; dir[i]; i++)
    {
        if (dir[i] != '\\') continue;
        dir[i] = 0;
        if (!DirExists(dir)) CreateDirectoryA(dir, NULL);
        dir[i] = '\\';
    }
}

static void RemoveEmptyDirs(const char *dir)
{
    char pattern[MAX_PATH], sub[MAX_PATH];
    WIN32_FIND_DATAA fd;
    Join(pattern, dir, "*");
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                strcmp(fd.cFileName, ".") != 0 && strcmp(fd.cFileName, "..") != 0)
            {
                Join(sub, dir, fd.cFileName);
                RemoveEmptyDirs(sub);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
}

static void TrimLine(char *s)
{
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) s[--n] = 0;
    for (char *p = s; *p; p++)
        if (*p == '/') *p = '\\';
}

// ------------------------------------------------------------------ package

BOOL LoadManifest()
{
    char path[MAX_PATH], line[1024];
    Join(path, g_data, "MANIFEST.TXT");
    FILE *f = fopen(path, "rt");
    if (!f) return FALSE;
    int cap = 0;
    while (fgets(line, sizeof line, f))
    {
        TrimLine(line);
        if (!line[0]) continue;
        if (strncmp(line, "version=", 8) == 0)
        {
            lstrcpynA(g_version, line + 8, sizeof g_version);
            continue;
        }
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        char *rel = tab + 1, *source = rel, *when = strchr(rel, '\t');
        if (when)
        {
            *when++ = 0;
            char *from = strchr(when, '\t');
            if (from)
            {
                *from++ = 0;
                source = from;
            }
            if (lstrcmpiA(when, IsOldWindows() ? "new" : "old") == 0) continue;   // for the other loader
        }
        if (g_files.n == cap)
        {
            cap = cap ? cap * 2 : 256;
            g_sizes = (DWORD *)realloc(g_sizes, cap * sizeof(DWORD));
        }
        g_sizes[g_files.n] = strtoul(line, NULL, 10);
        ListAdd(&g_files, rel);
        ListAdd(&g_sources, source);
    }
    fclose(f);
    return g_files.n > 0;
}

// The winmm.dll mod loader needs Windows 7 or newer and keeps the game from starting on XP, so Windows 7 and older
// only get the gimex loader (which newer Windows get next to winmm.dll, as winmm.dll does not work for everyone).
BOOL IsOldWindows()
{
    OSVERSIONINFOA v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    if (!GetVersionExA(&v)) return TRUE;
    if (v.dwPlatformId != VER_PLATFORM_WIN32_NT) return TRUE;   // 95 / 98 / ME
    return v.dwMajorVersion < 6 || (v.dwMajorVersion == 6 && v.dwMinorVersion <= 1);   // NT 4 ... 7
}

// seasons_autoupdater.dll checks for updates only on Windows 7 or newer (HTTPS with TLS 1.2), and only while
// autoupdater.txt is in the game folder.
BOOL CanAutoUpdate()
{
    OSVERSIONINFOA v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    if (!GetVersionExA(&v) || v.dwPlatformId != VER_PLATFORM_WIN32_NT) return FALSE;
    return v.dwMajorVersion > 6 || (v.dwMajorVersion == 6 && v.dwMinorVersion >= 1);
}

void SetAutoUpdate(const char *game, BOOL on)
{
    char path[MAX_PATH];
    Join(path, game, AUTOUPDATE_FILE);
    if (!on)
    {
        DeleteFileA(path);
        return;
    }
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    static const char note[] = "While this file is here, The Sims: Seasons checks for a newer version when the game starts.\r\n"
                               "Delete it (or run Setup again) to turn that off.\r\n";
    DWORD written;
    WriteFile(h, note, sizeof note - 1, &written, NULL);
    CloseHandle(h);
}

char *LoadReadme()
{
    char path[MAX_PATH];
    Join(path, g_data, "README.TXT");
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = (char *)malloc(size + 1);
    size = (long)fread(text, 1, size, f);
    text[size] = 0;
    fclose(f);
    return text;
}

double BytesNeeded()
{
    double total = 0;
    for (int i = 0; i < g_files.n; i++) total += g_sizes[i];
    return total;
}

typedef BOOL (WINAPI *GetDiskFreeSpaceExFn)(LPCSTR, PULARGE_INTEGER, PULARGE_INTEGER, PULARGE_INTEGER);

double FreeBytes(const char *dir)
{
    char root[4] = { dir[0], ':', '\\', 0 };
    GetDiskFreeSpaceExFn ex = (GetDiskFreeSpaceExFn)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetDiskFreeSpaceExA");
    ULARGE_INTEGER avail, total, free;
    if (ex && ex(root, &avail, &total, &free))
        return (double)avail.HighPart * 4294967296.0 + avail.LowPart;
    DWORD spc, bps, freeClusters, clusters;
    if (GetDiskFreeSpaceA(root, &spc, &bps, &freeClusters, &clusters))
        return (double)spc * bps * freeClusters;
    return -1;
}

// ------------------------------------------------------------------ state

void StateFree(State *s)
{
    ListFree(&s->files);
    ListFree(&s->backups);
    ListFree(&s->dirs);
}

BOOL LoadState(const char *game, State *s)
{
    char path[MAX_PATH], line[1024];
    memset(s, 0, sizeof *s);
    Join(path, game, STATE_FILE);
    FILE *f = fopen(path, "rt");
    if (!f) return FALSE;
    while (fgets(line, sizeof line, f))
    {
        TrimLine(line);
        if (strncmp(line, "version ", 8) == 0) lstrcpynA(s->version, line + 8, sizeof s->version);
        else if (line[0] == 'F' && line[1] == ' ') ListAdd(&s->files, line + 2);
        else if (line[0] == 'B' && line[1] == ' ') ListAdd(&s->backups, line + 2);
        else if (line[0] == 'D' && line[1] == ' ') ListAdd(&s->dirs, line + 2);
        else if (line[0] == 'G' && line[1] == 0) s->gimexRenamed = TRUE;
    }
    fclose(f);
    return TRUE;
}

static BOOL SaveState(const char *game, const State *s)
{
    char path[MAX_PATH], tmp[MAX_PATH];
    Join(path, game, STATE_FILE);
    lstrcpyA(tmp, path);
    lstrcatA(tmp, ".tmp");
    MakeParentDirs(path);
    FILE *f = fopen(tmp, "wt");
    if (!f) return FALSE;
    fprintf(f, "version %s\n", s->version);
    for (int i = 0; i < s->files.n; i++) fprintf(f, "F %s\n", s->files.v[i]);
    for (int i = 0; i < s->backups.n; i++) fprintf(f, "B %s\n", s->backups.v[i]);
    for (int i = 0; i < s->dirs.n; i++) fprintf(f, "D %s\n", s->dirs.v[i]);
    if (s->gimexRenamed) fprintf(f, "G\n");
    BOOL ok = fflush(f) == 0;
    fclose(f);
    return ok && MoveReplace(tmp, path);
}

BOOL InstalledVersion(const char *game, char *version)
{
    State s;
    if (!game[0] || !LoadState(game, &s)) return FALSE;
    lstrcpyA(version, s.version);
    StateFree(&s);
    return TRUE;
}

BOOL HasNewSetupInstall(const char *game)
{
    char path[MAX_PATH];
    Join(path, game, NEW_STATE);
    return game[0] && FileExists(path);
}

// ------------------------------------------------------------------ errors

static void SetError(char *error, const char *what, const char *path)
{
    char err[256] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, GetLastError(), 0, err, sizeof err, NULL);
    wsprintfA(error, "%s\n%s\n\n%s", what, path, err);
}

// ------------------------------------------------------------------ transaction
//
// Like the journal of the modern setup: every change Install / Uninstall makes to the game folder is first written
// to SeasonsSetup\JOURNAL9X.TXT (flushed to disk), so it can be undone - right away when something fails, or the next
// time Install / Uninstall runs after a crash or power cut. A file that is replaced or deleted is moved to
// SeasonsSetup\txn first and only thrown away once everything worked.
//   S <rel>        game\rel was moved to txn\rel      undo: put it back
//   C <rel>        game\rel was copied to txn\rel     undo: put the copy back
//   N <rel>        game\rel did not exist             undo: delete it
//   M <a>\t<b>     game\a was moved to game\b         undo: move it back
//   D <rel>        the folder game\rel was created    undo: remove it when empty

#define JOURNAL_FILE "SeasonsSetup\\JOURNAL9X.TXT"
#define TXN_DIR      "SeasonsSetup\\txn"

BOOL g_undoFailed;                       // the last failed Install / Uninstall could not put every file back
static HANDLE g_journal = INVALID_HANDLE_VALUE;
static const char *g_txnGame;
static List g_touched;                   // files already set aside (or noted as new) in this run

static void RemoveTree(const char *dir)
{
    char pattern[MAX_PATH], sub[MAX_PATH];
    WIN32_FIND_DATAA fd;
    Join(pattern, dir, "*");
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            Join(sub, dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveTree(sub);
            else DeleteAny(sub);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
}

static BOOL TooLong(char *error, const char *a, const char *b)
{
    wsprintfA(error, "This path is too long for Windows:\n%.400s\\%.400s", a, b);
    return FALSE;
}

static BOOL GamePath(char *out, const char *rel, char *error)
{
    return JoinChecked(out, g_txnGame, rel) || TooLong(error, g_txnGame, rel);
}

static BOOL JournalWrite(char op, const char *a, const char *b, char *error)
{
    char line[2 * MAX_PATH + 8];
    if (b) wsprintfA(line, "%c %s\t%s\r\n", op, a, b);
    else wsprintfA(line, "%c %s\r\n", op, a);
    DWORD written, len = lstrlenA(line);
    if (WriteFile(g_journal, line, len, &written, NULL) && written == len && FlushFileBuffers(g_journal)) return TRUE;
    char path[MAX_PATH];
    Join(path, g_txnGame, JOURNAL_FILE);
    SetError(error, "Could not write the setup journal:", path);
    return FALSE;
}

static BOOL TxnBegin(const char *game, char *error)
{
    char path[MAX_PATH];
    g_txnGame = game;
    ListFree(&g_touched);
    Join(path, game, TXN_DIR);
    RemoveTree(path);                    // left over when an earlier run could not clean up
    Join(path, game, JOURNAL_FILE);
    MakeParentDirs(path);
    g_journal = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_journal != INVALID_HANDLE_VALUE) return TRUE;
    SetError(error, "Could not create the setup journal:", path);
    return FALSE;
}

// Before game\rel is replaced or deleted: keeps what is there now (once per run). Afterwards game\rel is gone,
// unless copy is set (for the state file, so Setup still sees the install after a crash).
static BOOL TxnSave(const char *rel, BOOL copy, char *error)
{
    char path[MAX_PATH], saved[MAX_PATH], tmp[MAX_PATH], relSaved[MAX_PATH];
    if (ListFind(&g_touched, rel) >= 0) return TRUE;
    if (!GamePath(path, rel, error)) return FALSE;
    if (!FileExists(path))
    {
        if (!JournalWrite('N', rel, NULL, error)) return FALSE;
    }
    else
    {
        if (!JoinChecked(relSaved, TXN_DIR, rel)) return TooLong(error, TXN_DIR, rel);
        if (!GamePath(saved, relSaved, error)) return FALSE;
        if (!JournalWrite(copy ? 'C' : 'S', rel, NULL, error)) return FALSE;
        MakeParentDirs(saved);
        lstrcpyA(tmp, saved);
        lstrcatA(tmp, ".tmp");           // a half-written copy is never taken for the saved file
        if (!(copy ? CopyFileA(path, tmp, FALSE) && MoveFileA(tmp, saved) : MoveFileA(path, saved)))
        {
            SetError(error, copy ? "Could not make a safety copy of the file:" : "Could not move the file:", path);
            return FALSE;
        }
    }
    ListAdd(&g_touched, rel);
    return TRUE;
}

// Moves game\from to game\to (whatever is at game\to is set aside first).
static BOOL TxnMove(const char *from, const char *to, const char *what, char *error)
{
    char a[MAX_PATH], b[MAX_PATH];
    if (!GamePath(a, from, error) || !GamePath(b, to, error) || !TxnSave(to, FALSE, error)) return FALSE;
    if (!JournalWrite('M', from, to, error)) return FALSE;
    MakeParentDirs(b);
    if (MoveFileA(a, b)) return TRUE;
    SetError(error, what, a);
    return FALSE;
}

// MakeDirs, noting each folder it creates.
static BOOL TxnMakeDirs(const char *rel, List *created, char *error)
{
    char part[MAX_PATH], full[MAX_PATH];
    for (int i = 0; rel[i]; i++)
    {
        if (rel[i] != '\\' || i == 0) continue;
        lstrcpynA(part, rel, i + 1);
        if (!GamePath(full, part, error)) return FALSE;
        if (DirExists(full)) continue;
        if (!JournalWrite('D', part, NULL, error)) return FALSE;
        if (!CreateDirectoryA(full, NULL))
        {
            SetError(error, "Could not create the folder:", full);
            return FALSE;
        }
        ListAddUnique(created, part);
    }
    return TRUE;
}

// Undoes the journal, newest change first. Stops at the first change it cannot undo and keeps the journal, so the
// next run tries again (every step can safely be repeated). TRUE = the game folder is back as it was.
static BOOL Rollback(const char *game)
{
    char path[MAX_PATH], line[2 * MAX_PATH + 8], a[MAX_PATH], b[MAX_PATH], relSaved[MAX_PATH];
    List lines = { 0 };
    BOOL ok = TRUE;
    if (g_journal != INVALID_HANDLE_VALUE)
    {
        CloseHandle(g_journal);
        g_journal = INVALID_HANDLE_VALUE;
    }
    Join(path, game, JOURNAL_FILE);
    FILE *f = fopen(path, "rt");
    if (f)
    {
        while (fgets(line, sizeof line, f))
        {
            TrimLine(line);
            if (line[0] && line[1] == ' ') ListAdd(&lines, line);
        }
        fclose(f);
    }
    for (int i = lines.n - 1; i >= 0 && ok; i--)
    {
        char *rel = lines.v[i] + 2, *to = strchr(rel, '\t');
        if (to) *to++ = 0;
        if (!JoinChecked(a, game, rel)) continue;
        switch (lines.v[i][0])
        {
        case 'S':
        case 'C':
            Join(relSaved, TXN_DIR, rel);
            if (!JoinChecked(b, game, relSaved) || !FileExists(b)) break;
            DeleteAny(a);
            MakeParentDirs(a);
            ok = MoveFileA(b, a);
            break;
        case 'N':
            DeleteAny(a);
            ok = !FileExists(a);
            break;
        case 'M':
            if (!to || !JoinChecked(b, game, to) || !FileExists(b) || FileExists(a)) break;
            MakeParentDirs(a);
            ok = MoveFileA(b, a);
            break;
        case 'D':
            RemoveDirectoryA(a);         // only when empty
            break;
        }
    }
    ListFree(&lines);
    if (ok)
    {
        DeleteAny(path);
        ok = !FileExists(path);
    }
    if (ok)
    {
        Join(path, game, TXN_DIR);
        RemoveTree(path);
        Join(path, game, STATE_DIR);
        RemoveEmptyDirs(path);           // a first install that failed leaves nothing behind
    }
    return ok;
}

// Everything worked: drop the journal (from here on nothing is undone) and what was set aside.
static BOOL TxnCommit(char *error)
{
    char path[MAX_PATH];
    CloseHandle(g_journal);
    g_journal = INVALID_HANDLE_VALUE;
    Join(path, g_txnGame, JOURNAL_FILE);
    DeleteAny(path);
    if (FileExists(path))
    {
        SetError(error, "Could not finish the setup journal:", path);
        return FALSE;
    }
    Join(path, g_txnGame, TXN_DIR);
    RemoveTree(path);
    ListFree(&g_touched);
    return TRUE;
}

// After a failed step: puts the game folder back as it was before this run.
static void TxnAbort()
{
    g_undoFailed = !Rollback(g_txnGame);
    ListFree(&g_touched);
}

// An earlier run stopped half way (crash, power cut): undo it before anything else.
static BOOL Recover(const char *game, char *error)
{
    char path[MAX_PATH];
    Join(path, game, JOURNAL_FILE);
    if (!FileExists(path) || Rollback(game)) return TRUE;
    g_undoFailed = TRUE;
    wsprintfA(error, "An earlier run of Setup was interrupted, and the game files it changed could not all be put "
                     "back yet:\n%s", game);
    return FALSE;
}

// ------------------------------------------------------------------ install / uninstall

#define GIMEX       "gimex.dll"
#define GIMEX_ORIG  "gimex_orig.dll"
#define WINMM       "winmm.dll"

// Puts the original of rel back from SeasonsSetup\backup (rel itself must be gone already).
static BOOL RestoreBackup(const char *rel, char *error)
{
    char relBak[MAX_PATH], bak[MAX_PATH], dest[MAX_PATH];
    if (!JoinChecked(relBak, BACKUP_DIR, rel)) return TooLong(error, BACKUP_DIR, rel);
    if (!GamePath(bak, relBak, error) || !GamePath(dest, rel, error)) return FALSE;
    if (!FileExists(bak) || FileExists(dest)) return TRUE;
    return TxnMove(relBak, rel, "Could not restore the original file:", error);
}

// Puts the game's gimex.dll back once the gimex loader is gone (uninstall, or the loader left the package).
static BOOL UndoGimexRename(const char *game, State *s, char *error)
{
    char orig[MAX_PATH], gimex[MAX_PATH];
    if (!s->gimexRenamed) return TRUE;
    Join(orig, game, GIMEX_ORIG);
    Join(gimex, game, GIMEX);
    if (FileExists(orig) && !FileExists(gimex) &&
        !TxnMove(GIMEX_ORIG, GIMEX, "Could not rename " GIMEX_ORIG " back to " GIMEX ":", error))
        return FALSE;
    s->gimexRenamed = FALSE;
    return TRUE;
}

static BOOL InstallSteps(const char *game, State *s, ProgressFn progress, char *error)
{
    char src[MAX_PATH], dest[MAX_PATH], bak[MAX_PATH], relBak[MAX_PATH];

    // files of the installed version that this version no longer has
    for (int i = s->files.n - 1; i >= 0; i--)
    {
        if (ListFind(&g_files, s->files.v[i]) >= 0) continue;
        if (!TxnSave(s->files.v[i], FALSE, error)) return FALSE;
        int b = ListFind(&s->backups, s->files.v[i]);
        if (b >= 0)
        {
            if (!RestoreBackup(s->files.v[i], error)) return FALSE;
            ListRemove(&s->backups, b);
        }
        ListRemove(&s->files, i);
    }
    if (ListFind(&g_files, GIMEX) < 0 && !UndoGimexRename(game, s, error)) return FALSE;

    // gimex.dll mod loader: the game's own gimex.dll is renamed to gimex_orig.dll, which the loader passes everything
    // on to. Where the package leaves out winmm.dll (Windows 7 and older), a winmm.dll already in the game (another
    // loader, which keeps the game from starting on XP) is put aside.
    if (ListFind(&g_files, GIMEX) >= 0 && ListFind(&s->files, GIMEX) < 0)
    {
        char gimex[MAX_PATH], orig[MAX_PATH];
        Join(gimex, game, GIMEX);
        Join(orig, game, GIMEX_ORIG);
        if (!FileExists(orig))   // else a loader was set up by hand: its gimex.dll is backed up like any other file
        {
            if (!FileExists(gimex))
            {
                wsprintfA(error, "The game folder has no " GIMEX ", which the mod loader for this version of Windows "
                                 "needs:\n%s\n\nPlease check that this is a complete The Sims folder.", gimex);
                return FALSE;
            }
            if (!TxnMove(GIMEX, GIMEX_ORIG, "Could not rename the game's " GIMEX " to " GIMEX_ORIG ":", error))
                return FALSE;
            s->gimexRenamed = TRUE;
        }
    }
    if (ListFind(&g_files, GIMEX) >= 0 && ListFind(&g_files, WINMM) < 0 &&
        ListFind(&s->files, WINMM) < 0 && ListFind(&s->backups, WINMM) < 0)
    {
        Join(dest, game, WINMM);
        if (FileExists(dest))
        {
            Join(relBak, BACKUP_DIR, WINMM);
            Join(bak, game, relBak);
            if (FileExists(bak) ? !TxnSave(WINMM, FALSE, error)   // an older backup is the original: keep it
                                : !TxnMove(WINMM, relBak, "Could not move " WINMM " aside (the game does not start "
                                                          "with it on this Windows):", error))
                return FALSE;
            ListAdd(&s->backups, WINMM);
        }
    }

    DWORD total = (DWORD)(BytesNeeded() / 1024) + 1, done = 0;
    for (int i = 0; i < g_files.n; i++)
    {
        const char *rel = g_files.v[i];
        Join(src, g_data, g_sources.v[i]);
        if (!GamePath(dest, rel, error)) return FALSE;
        progress(done, total, dest);

        // keep the original game file the first time we replace it (a backup that is already there is never
        // overwritten: it is the original)
        if (FileExists(dest) && ListFind(&s->files, rel) < 0 && ListFind(&s->backups, rel) < 0)
        {
            if (!JoinChecked(relBak, BACKUP_DIR, rel)) return TooLong(error, BACKUP_DIR, rel);
            if (!GamePath(bak, relBak, error)) return FALSE;
            if (FileExists(bak) ? !TxnSave(rel, FALSE, error)
                                : !TxnMove(rel, relBak, "Could not back up the original file:", error))
                return FALSE;
            ListAdd(&s->backups, rel);
        }

        if (!TxnMakeDirs(rel, &s->dirs, error) || !TxnSave(rel, FALSE, error)) return FALSE;
        if (!CopyFileA(src, dest, FALSE))
        {
            SetError(error, "Could not copy the file:", dest);
            return FALSE;
        }
        ListAddUnique(&s->files, rel);
        done += g_sizes[i] / 1024;
    }
    progress(total, total, "Saving...");
    if (!SaveState(game, s))
    {
        Join(dest, game, STATE_FILE);
        SetError(error, "Could not save the setup state:", dest);
        return FALSE;
    }
    return TRUE;
}

// Installs or updates. On any error every change is undone (g_undoFailed if that did not fully work).
BOOL Install(const char *game, ProgressFn progress, char *error)
{
    State s;
    error[0] = 0;
    g_undoFailed = FALSE;
    if (!Recover(game, error)) return FALSE;
    if (!LoadState(game, &s)) memset(&s, 0, sizeof s);
    lstrcpynA(s.version, g_version, sizeof s.version);

    BOOL ok = TxnBegin(game, error);
    if (ok)
    {
        ok = TxnSave(STATE_FILE, TRUE, error) && InstallSteps(game, &s, progress, error) && TxnCommit(error);
        if (!ok) TxnAbort();
    }
    StateFree(&s);
    if (ok) progress(1, 1, "Done.");
    return ok;
}

static int CompareLengthDesc(const void *a, const void *b)
{
    return lstrlenA(*(char *const *)b) - lstrlenA(*(char *const *)a);
}

static BOOL UninstallSteps(const char *game, State *s, ProgressFn progress, char *error)
{
    char path[MAX_PATH];
    for (int i = 0; i < s->files.n; i++)
    {
        Join(path, game, s->files.v[i]);
        progress(i, s->files.n, path);
        if (!TxnSave(s->files.v[i], FALSE, error)) return FALSE;   // moved aside = deleted once this works
    }
    if (!UndoGimexRename(game, s, error)) return FALSE;
    for (int i = 0; i < s->backups.n; i++)
        if (!RestoreBackup(s->backups.v[i], error)) return FALSE;
    return TxnSave(STATE_FILE, FALSE, error);
}

// Removes Seasons and restores the original files. On any error every change is undone.
BOOL Uninstall(const char *game, ProgressFn progress, char *error)
{
    State s;
    char path[MAX_PATH];
    error[0] = 0;
    g_undoFailed = FALSE;
    if (!Recover(game, error)) return FALSE;
    if (!LoadState(game, &s))
    {
        lstrcpyA(error, "Seasons is not installed in this folder.");
        return FALSE;
    }

    BOOL ok = TxnBegin(game, error);
    if (ok)
    {
        ok = UninstallSteps(game, &s, progress, error) && TxnCommit(error);
        if (!ok) TxnAbort();
    }
    if (ok)
    {
        qsort(s.dirs.v, s.dirs.n, sizeof(char *), CompareLengthDesc);
        for (int i = 0; i < s.dirs.n; i++)
        {
            Join(path, game, s.dirs.v[i]);
            RemoveDirectoryA(path);   // only succeeds when empty
        }
        Join(path, game, STATE_DIR);
        RemoveEmptyDirs(path);
        progress(1, 1, "Done.");
    }
    StateFree(&s);
    return ok;
}

// ------------------------------------------------------------------ saved games backup
//
// Same as SaveBackup.cs in the modern setup: before every install, update or removal, every non-empty UserData*
// folder is copied to My Documents\The Sims Seasons Backups\<yyyy-mm-dd hh-mm-ss> before <reason>\<label>\, with
// BACKUP-INFO.txt saying where each folder came from. Nothing is ever deleted or restored automatically.
// Without a My Documents folder the backups go to <game>\SeasonsSetup\SaveBackups (Uninstall leaves it there).
// Searched: <game>\UserData* (Complete Collection / CD), the Vista / 7 UAC VirtualStore copy of the game folder,
// and Saved Games\Electronic Arts\*, Documents\Electronic Arts\*, Documents\EA Games\* (Legacy Collection).

#ifndef CSIDL_PERSONAL
#define CSIDL_PERSONAL 0x0005
#endif
#ifndef CSIDL_LOCAL_APPDATA
#define CSIDL_LOCAL_APPDATA 0x001C
#endif

#define MAX_SAVE_FOLDERS 64

struct SaveFolder
{
    char source[MAX_PATH];
    char label[MAX_PATH];           // relative path inside the backup, e.g. "Game folder\UserData"
};
static SaveFolder g_saves[MAX_SAVE_FOLDERS];
static int g_saveCount;
static double g_saveTotal, g_saveDone, g_saveFiles;
static ProgressFn g_saveProgress;

static BOOL GetEnv(const char *name, char *out)
{
    DWORD n = GetEnvironmentVariableA(name, out, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return TRUE;
    out[0] = 0;
    return FALSE;
}

// Shell folder path; SHGetSpecialFolderLocation works on every Windows (SHGetSpecialFolderPath needs IE4 on 95).
static BOOL SpecialFolder(int csidl, char *out)
{
    LPITEMIDLIST pidl;
    out[0] = 0;
    if (FAILED(SHGetSpecialFolderLocation(NULL, csidl, &pidl)) || !pidl) return FALSE;
    BOOL ok = SHGetPathFromIDListA(pidl, out) && out[0];
    LPMALLOC m;
    if (SUCCEEDED(SHGetMalloc(&m)))
    {
        m->Free(pidl);
        m->Release();
    }
    return ok && DirExists(out);
}

// Creates dir and every missing folder above it.
static BOOL EnsureDir(const char *dir)
{
    char probe[MAX_PATH];
    if (DirExists(dir)) return TRUE;
    if (!JoinChecked(probe, dir, "x")) return FALSE;
    MakeParentDirs(probe);
    return DirExists(dir);
}

static double FindSize(const WIN32_FIND_DATAA *fd)
{
    return (double)fd->nFileSizeHigh * 4294967296.0 + fd->nFileSizeLow;
}

static BOOL HasEntries(const char *dir)
{
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA fd;
    if (!JoinChecked(pattern, dir, "*")) return FALSE;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    BOOL any = FALSE;
    do any = strcmp(fd.cFileName, ".") != 0 && strcmp(fd.cFileName, "..") != 0;
    while (!any && FindNextFileA(h, &fd));
    FindClose(h);
    return any;
}

static int CompareNoCase(const void *a, const void *b)
{
    return lstrcmpiA(*(char *const *)a, *(char *const *)b);
}

// Adds every non-empty parent\UserData* folder (sorted by name, each folder once) as label\<folder name>.
static void AddUserData(const char *parent, const char *label)
{
    char pattern[MAX_PATH], path[MAX_PATH], full[MAX_PATH], *namePart;
    WIN32_FIND_DATAA fd;
    List names;
    memset(&names, 0, sizeof names);
    if (!parent[0] || !DirExists(parent) || !JoinChecked(pattern, parent, "UserData*")) return;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ListAdd(&names, fd.cFileName);
    while (FindNextFileA(h, &fd));
    FindClose(h);
    if (names.n > 1) qsort(names.v, names.n, sizeof(char *), CompareNoCase);

    for (int i = 0; i < names.n && g_saveCount < MAX_SAVE_FOLDERS; i++)
    {
        if (!JoinChecked(path, parent, names.v[i])) continue;
        DWORD n = GetFullPathNameA(path, MAX_PATH, full, &namePart);
        if (n == 0 || n >= MAX_PATH) lstrcpyA(full, path);
        BOOL seen = FALSE;
        for (int j = 0; j < g_saveCount && !seen; j++) seen = lstrcmpiA(g_saves[j].source, full) == 0;
        if (seen || !HasEntries(full)) continue;
        SaveFolder *f = &g_saves[g_saveCount];
        if (!JoinChecked(f->label, label, names.v[i])) continue;
        lstrcpyA(f->source, full);
        g_saveCount++;
    }
    ListFree(&names);
}

// AddUserData for every game folder inside base (base\<game>\UserData*), labelled label\<game>.
static void AddGameFolders(const char *base, const char *label)
{
    char pattern[MAX_PATH], sub[MAX_PATH], subLabel[MAX_PATH];
    WIN32_FIND_DATAA fd;
    if (!base[0] || !DirExists(base) || !JoinChecked(pattern, base, "*")) return;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        if (JoinChecked(sub, base, fd.cFileName) && JoinChecked(subLabel, label, fd.cFileName))
            AddUserData(sub, subLabel);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static void FindSaves(const char *game)
{
    char full[MAX_PATH], dir[MAX_PATH], path[MAX_PATH], *namePart;
    g_saveCount = 0;
    DWORD n = GetFullPathNameA(game, MAX_PATH, full, &namePart);
    if (n == 0 || n >= MAX_PATH) lstrcpynA(full, game, MAX_PATH);
    AddUserData(full, "Game folder");

    // Vista / 7: a game under Program Files writes its saves to the user's VirtualStore copy of the folder
    if ((GetEnv("LOCALAPPDATA", dir) || SpecialFolder(CSIDL_LOCAL_APPDATA, dir)) && full[1] == ':' && full[2] == '\\' &&
        JoinChecked(path, dir, "VirtualStore") && JoinChecked(dir, path, full + 3))
        AddUserData(dir, "VirtualStore");

    // Legacy Collection locations (not used by the Complete Collection, but cheap to check)
    if (GetEnv("USERPROFILE", dir))
    {
        if (JoinChecked(path, dir, "Saved Games\\Electronic Arts")) AddGameFolders(path, "Saved Games");
        if (JoinChecked(path, dir, "Documents\\Electronic Arts")) AddGameFolders(path, "Documents");
        if (JoinChecked(path, dir, "Documents\\EA Games")) AddGameFolders(path, "Documents EA Games");
    }
    if (SpecialFolder(CSIDL_PERSONAL, dir))   // "My Documents" on XP and older
    {
        if (JoinChecked(path, dir, "Electronic Arts")) AddGameFolders(path, "Documents");
        if (JoinChecked(path, dir, "EA Games")) AddGameFolders(path, "Documents EA Games");
    }
}

BOOL SaveBackupRoot(char *out)
{
    char docs[MAX_PATH];
    if (GetEnv("SEASONS_BACKUP_ROOT", out)) return TRUE;   // testing override, as in the modern setup
    return SpecialFolder(CSIDL_PERSONAL, docs) && JoinChecked(out, docs, SAVE_BACKUP_NAME);
}

static void PathTooLong(char *error, const char *a, const char *b)
{
    wsprintfA(error, "This path is too long to back up (more than %d characters):\n%.400s\\%.400s", MAX_PATH - 1, a, b);
}

// Sums the files under src (copy FALSE), or copies them to dst (copy TRUE). shown: label path for the status line.
static BOOL CopySaves(const char *src, const char *dst, const char *shown, BOOL copy, char *error)
{
    char pattern[MAX_PATH], from[MAX_PATH], to[MAX_PATH], name[MAX_PATH], status[MAX_PATH + 16];
    WIN32_FIND_DATAA fd;
    to[0] = 0;
    if (copy && !DirExists(dst) && !CreateDirectoryA(dst, NULL))
    {
        SetError(error, "Could not create the backup folder:", dst);
        return FALSE;
    }
    if (!JoinChecked(pattern, src, "*"))
    {
        PathTooLong(error, src, "*");
        return FALSE;
    }
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
    {
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_NO_MORE_FILES) return TRUE;
        SetError(error, "Could not read the saved games folder:", src);
        return FALSE;
    }
    BOOL ok = TRUE;
    do
    {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        if (!JoinChecked(from, src, fd.cFileName) || !JoinChecked(name, shown, fd.cFileName))
        {
            PathTooLong(error, src, fd.cFileName);
            ok = FALSE;
        }
        else if (copy && !JoinChecked(to, dst, fd.cFileName))
        {
            PathTooLong(error, dst, fd.cFileName);
            ok = FALSE;
        }
        else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            ok = CopySaves(from, to, name, copy, error);
        else if (!copy)
        {
            g_saveTotal += FindSize(&fd);
            g_saveFiles++;
        }
        else
        {
            wsprintfA(status, "Backing up %s", name);
            g_saveProgress((DWORD)(g_saveDone / 1024), (DWORD)(g_saveTotal / 1024) + 1, status);
            WIN32_FIND_DATAA copied;
            HANDLE c;
            if (!CopyFileA(from, to, TRUE))   // keeps the date; never overwrites
            {
                SetError(error, "Could not back up the saved game file:", from);
                ok = FALSE;
            }
            else if ((c = FindFirstFileA(to, &copied)) == INVALID_HANDLE_VALUE ||
                     (FindClose(c), FindSize(&copied) != FindSize(&fd)))
            {
                wsprintfA(error, "The backup copy is incomplete:\n%s", to);
                ok = FALSE;
            }
            g_saveDone += FindSize(&fd);
        }
    } while (ok && FindNextFileA(h, &fd));
    FindClose(h);
    return ok;
}

static BOOL CopyAllSaves(const char *game, const char *reason, ProgressFn progress, char *dest, char *error)
{
    char root[MAX_PATH], name[MAX_PATH], path[MAX_PATH];
    dest[0] = error[0] = 0;
    progress(0, 1, "Looking for saved games...");
    FindSaves(game);
    if (g_saveCount == 0) return TRUE;

    g_saveProgress = progress;
    g_saveTotal = g_saveDone = g_saveFiles = 0;
    for (int i = 0; i < g_saveCount; i++)
        if (!CopySaves(g_saves[i].source, "", g_saves[i].label, FALSE, error)) return FALSE;

    // My Documents\The Sims Seasons Backups, else <game>\SeasonsSetup\SaveBackups
    if (!SaveBackupRoot(root) || !EnsureDir(root))
    {
        Join(root, game, SAVE_BACKUP_FALLBACK);
        if (!EnsureDir(root))
        {
            SetError(error, "Could not create the backup folder:", root);
            return FALSE;
        }
    }

    // room for the copies, with some slack for the last cluster of each file
    double needed = g_saveTotal + g_saveFiles * 32768.0 + 1048576.0, free = FreeBytes(root);
    if (free >= 0 && free < needed)
    {
        wsprintfA(error, "Not enough disk space for the backup in:\n%s\n\nAbout %lu MB is needed, only %lu MB is free.",
                  root, (unsigned long)(needed / 1048576) + 1, (unsigned long)(free / 1048576));
        return FALSE;
    }

    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[32];
    wsprintfA(stamp, "%04u-%02u-%02u %02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    wsprintfA(name, "%s before %.100s", stamp, reason);
    for (int n = 2; ; n++)
    {
        if (!JoinChecked(path, root, name))
        {
            PathTooLong(error, root, name);
            return FALSE;
        }
        if (GetFileAttributesA(path) == 0xFFFFFFFF) break;
        wsprintfA(name, "%s before %.100s (%d)", stamp, reason, n);
    }
    if (!CreateDirectoryA(path, NULL))
    {
        SetError(error, "Could not create the backup folder:", path);
        return FALSE;
    }
    lstrcpyA(dest, path);

    for (int i = 0; i < g_saveCount; i++)
    {
        if (!JoinChecked(path, dest, g_saves[i].label))
        {
            PathTooLong(error, dest, g_saves[i].label);
            return FALSE;
        }
        MakeParentDirs(path);
        if (!CopySaves(g_saves[i].source, path, g_saves[i].label, TRUE, error)) return FALSE;
    }

    Join(path, dest, "BACKUP-INFO.txt");
    FILE *f = fopen(path, "wt");
    if (!f)
    {
        SetError(error, "Could not write the backup notes:", path);
        return FALSE;
    }
    fprintf(f, "The Sims saved games, backed up by The Sims: Seasons setup on %04u-%02u-%02u %02u:%02u before %s.\n",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, reason);
    fprintf(f, "Game folder: %s\n\n", game);
    fprintf(f, "To restore, copy a folder back over the original location (with The Sims closed):\n");
    for (int i = 0; i < g_saveCount; i++) fprintf(f, "  %s  <-  %s\n", g_saves[i].label, g_saves[i].source);
    BOOL ok = fflush(f) == 0;
    fclose(f);
    if (!ok)
    {
        wsprintfA(error, "Could not write the backup notes:\n%s", path);
        return FALSE;
    }
    progress(1, 1, "Saved games backed up.");
    return TRUE;
}

BOOL BackupSaves(const char *game, const char *reason, ProgressFn progress, char *dest, char *error)
{
    if (CopyAllSaves(game, reason, progress, dest, error)) return TRUE;
    if (dest[0]) RemoveTree(dest);   // a half-made backup must not look like a good one
    dest[0] = 0;
    return FALSE;
}

// ------------------------------------------------------------------ game folder

static BOOL ReadInstallPath(HKEY root, char *out)
{
    HKEY key;
    DWORD type, size = MAX_PATH;
    if (RegOpenKeyExA(root, "SOFTWARE\\Maxis\\The Sims", 0, KEY_READ, &key) != ERROR_SUCCESS) return FALSE;
    LONG r = RegQueryValueExA(key, "InstallPath", NULL, &type, (BYTE *)out, &size);
    RegCloseKey(key);
    return r == ERROR_SUCCESS && type == REG_SZ && out[0];
}

void DetectGame(char *out)
{
    char path[MAX_PATH];
    out[0] = 0;
    if (ReadInstallPath(HKEY_LOCAL_MACHINE, out) || ReadInstallPath(HKEY_CURRENT_USER, out))
    {
        int n = lstrlenA(out);
        if (n > 3 && out[n - 1] == '\\') out[n - 1] = 0;
        return;
    }
    GetWindowsDirectoryA(path, MAX_PATH);
    lstrcpyA(path + 3, "Program Files\\Maxis\\The Sims");   // <drive>:\Program Files\Maxis\The Sims
    if (DirExists(path)) lstrcpyA(out, path);
}

BOOL FindGameExe(const char *dir, char *exe)
{
    if (!dir[0]) return FALSE;
    Join(exe, dir, "Sims.exe");
    return FileExists(exe);
}

BOOL LooksLikeSimsFolder(const char *dir)
{
    char path[MAX_PATH];
    if (!FindGameExe(dir, path)) return FALSE;
    Join(path, dir, "GameData");
    return DirExists(path);
}

typedef HANDLE (WINAPI *SnapshotFn)(DWORD, DWORD);
typedef BOOL (WINAPI *ProcessFn)(HANDLE, PROCESSENTRY32 *);

BOOL IsGameRunning()
{
    HMODULE k = GetModuleHandleA("kernel32.dll");
    SnapshotFn snapshot = (SnapshotFn)GetProcAddress(k, "CreateToolhelp32Snapshot");
    ProcessFn first = (ProcessFn)GetProcAddress(k, "Process32First");
    ProcessFn next = (ProcessFn)GetProcAddress(k, "Process32Next");
    if (!snapshot || !first || !next) return FALSE;
    HANDLE h = snapshot(TH32CS_SNAPPROCESS, 0);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    PROCESSENTRY32 pe;
    pe.dwSize = sizeof pe;
    BOOL running = FALSE;
    for (BOOL more = first(h, &pe); more && !running; more = next(h, &pe))
    {
        const char *name = strrchr(pe.szExeFile, '\\');
        running = lstrcmpiA(name ? name + 1 : pe.szExeFile, "Sims.exe") == 0;
    }
    CloseHandle(h);
    return running;
}

BOOL LaunchGame(const char *dir)
{
    char exe[MAX_PATH];
    if (!FindGameExe(dir, exe)) return FALSE;
    return (int)ShellExecuteA(NULL, "open", exe, NULL, dir, SW_SHOWNORMAL) > 32;
}

// ------------------------------------------------------------------ versions

// Like the modern setup: up to 4 numeric parts, then a release beats a pre-release (1.0 > 1.0-beta1),
// pre-release tags compared with numbers as numbers.
int CompareVersions(const char *a, const char *b)
{
    if (*a == 'v' || *a == 'V') a++;
    if (*b == 'v' || *b == 'V') b++;
    for (int i = 0; i < 4; i++)
    {
        long na = strtol(a, (char **)&a, 10), nb = strtol(b, (char **)&b, 10);
        if (na != nb) return na < nb ? -1 : 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    const char *pa = strchr(a, '-') ? strchr(a, '-') + 1 : "";
    const char *pb = strchr(b, '-') ? strchr(b, '-') + 1 : "";
    if (!*pa || !*pb) return *pa ? -1 : *pb ? 1 : 0;
    while (*pa && *pb && *pa != '+' && *pb != '+')
    {
        if (*pa >= '0' && *pa <= '9' && *pb >= '0' && *pb <= '9')
        {
            long na = strtol(pa, (char **)&pa, 10), nb = strtol(pb, (char **)&pb, 10);
            if (na != nb) return na < nb ? -1 : 1;
            continue;
        }
        int ca = (unsigned char)CharLowerA((LPSTR)(DWORD)(unsigned char)*pa);
        int cb = (unsigned char)CharLowerA((LPSTR)(DWORD)(unsigned char)*pb);
        if (ca != cb) return ca < cb ? -1 : 1;
        pa++, pb++;
    }
    return (*pa && *pa != '+') ? 1 : (*pb && *pb != '+') ? -1 : 0;
}

// 1.0.0-prerelease8 or older (core version below 1.0.0, or 1.0.0-prereleaseN with N <= 8)
static BOOL IsPrerelease8OrOlder(const char *v)
{
    char core[64], tag[11];
    lstrcpynA(core, v, sizeof core);
    for (char *p = core; *p; p++)
        if (*p == '-' || *p == '+') { *p = 0; break; }
    int c = CompareVersions(core, "1.0.0");
    if (c != 0) return c < 0;
    const char *pre = strchr(v, '-');
    if (!pre) return FALSE;
    lstrcpynA(tag, pre + 1, sizeof tag);
    if (lstrcmpiA(tag, "prerelease") != 0 || pre[11] < '0' || pre[11] > '9') return FALSE;
    return strtol(pre + 11, NULL, 10) <= 8;
}

// Known issue: upgrading from 1.0.0-prerelease8 or older resets every sim's interests (to random). Not decided by
// CompareVersions: it orders 1.0.0-beta before 1.0.0-prerelease8.
BOOL ResetsInterests(const char *installed)
{
    return installed && installed[0] && IsPrerelease8OrOlder(installed) && !IsPrerelease8OrOlder(g_version);
}

const char *ActionLabel(const char *installed)
{
    if (!installed || !installed[0]) return "Install";
    int c = CompareVersions(g_version, installed);
    return c > 0 ? "Upgrade" : c < 0 ? "Downgrade" : "Reinstall";
}

// ------------------------------------------------------------------ misc

void PlayClick()
{
    PlaySoundA(MAKEINTRESOURCEA(IDW_CLICK), g_inst, SND_RESOURCE | SND_ASYNC | SND_NODEFAULT);
}

void PlayStartup()
{
    PlaySoundA(MAKEINTRESOURCEA(IDW_STARTUP), g_inst, SND_RESOURCE | SND_ASYNC | SND_NODEFAULT);
}

void Pump(HWND dialog)
{
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
        if (!dialog || !IsDialogMessageA(dialog, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
}
