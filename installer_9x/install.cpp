// Package, install state and install / uninstall for the Windows 9x setup.
//
// Package (made by make_package.py), next to SETUP9X.EXE:
//   DATA\MANIFEST.TXT   "version=<v>", then "<size><TAB><relative path>" per file, optionally followed by
//                       "<TAB>new" (only on Windows 8 and newer: the winmm.dll mod loader) or
//                       "<TAB>old<TAB><file in DATA>" (only on Windows 7 and older: the gimex.dll mod loader)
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

// The winmm.dll mod loader needs Windows 7 or newer and keeps the game from starting on XP. Older Windows, and
// Windows 7 as well, get gimex_loader.dll in place of the game's gimex.dll instead.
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

// ------------------------------------------------------------------ install / uninstall

static void SetError(char *error, const char *what, const char *path)
{
    char err[256] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, GetLastError(), 0, err, sizeof err, NULL);
    wsprintfA(error, "%s\n%s\n\n%s", what, path, err);
}

static void RestoreBackup(const char *game, const char *rel)
{
    char bak[MAX_PATH], dest[MAX_PATH], relBak[MAX_PATH];
    Join(relBak, BACKUP_DIR, rel);
    Join(bak, game, relBak);
    Join(dest, game, rel);
    if (FileExists(bak) && !FileExists(dest)) MoveFileA(bak, dest);
}

#define GIMEX       "gimex.dll"
#define GIMEX_ORIG  "gimex_orig.dll"
#define WINMM       "winmm.dll"

// Puts the game's gimex.dll back once the gimex loader is gone (uninstall, or the loader left the package).
static void UndoGimexRename(const char *game, State *s)
{
    char orig[MAX_PATH], gimex[MAX_PATH];
    if (!s->gimexRenamed) return;
    Join(orig, game, GIMEX_ORIG);
    Join(gimex, game, GIMEX);
    if (FileExists(orig) && !FileExists(gimex)) MoveFileA(orig, gimex);
    s->gimexRenamed = FALSE;
}

BOOL Install(const char *game, ProgressFn progress, char *error)
{
    State s;
    if (!LoadState(game, &s)) memset(&s, 0, sizeof s);
    lstrcpynA(s.version, g_version, sizeof s.version);

    char src[MAX_PATH], dest[MAX_PATH], bak[MAX_PATH], relBak[MAX_PATH];
    BOOL ok = TRUE;
    error[0] = 0;

    // files of the installed version that this version no longer has
    for (int i = s.files.n - 1; i >= 0; i--)
    {
        if (ListFind(&g_files, s.files.v[i]) >= 0) continue;
        Join(dest, game, s.files.v[i]);
        DeleteAny(dest);
        int b = ListFind(&s.backups, s.files.v[i]);
        if (b >= 0)
        {
            RestoreBackup(game, s.files.v[i]);
            ListRemove(&s.backups, b);
        }
        ListRemove(&s.files, i);
    }
    if (ListFind(&g_files, GIMEX) < 0) UndoGimexRename(game, &s);

    // gimex.dll mod loader (old Windows): the game's own gimex.dll is renamed to gimex_orig.dll, which the loader
    // passes everything on to, and winmm.dll (the other loader, which keeps the game from starting on XP) is put aside.
    if (ListFind(&g_files, GIMEX) >= 0 && ListFind(&s.files, GIMEX) < 0)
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
                StateFree(&s);
                return FALSE;
            }
            if (!MoveFileA(gimex, orig))
            {
                SetError(error, "Could not rename the game's " GIMEX " to " GIMEX_ORIG ":", gimex);
                SaveState(game, &s);
                StateFree(&s);
                return FALSE;
            }
            s.gimexRenamed = TRUE;
        }
    }
    if (ListFind(&g_files, GIMEX) >= 0 && ListFind(&s.files, WINMM) < 0 && ListFind(&s.backups, WINMM) < 0)
    {
        Join(dest, game, WINMM);
        if (FileExists(dest))
        {
            Join(relBak, BACKUP_DIR, WINMM);
            Join(bak, game, relBak);
            MakeParentDirs(bak);
            if (!MoveReplace(dest, bak))
            {
                SetError(error, "Could not move " WINMM " aside (the game does not start with it on this Windows):", dest);
                SaveState(game, &s);
                StateFree(&s);
                return FALSE;
            }
            ListAdd(&s.backups, WINMM);
            SaveState(game, &s);
        }
    }

    DWORD total = (DWORD)(BytesNeeded() / 1024) + 1, done = 0;
    for (int i = 0; i < g_files.n && ok; i++)
    {
        const char *rel = g_files.v[i];
        Join(src, g_data, g_sources.v[i]);
        Join(dest, game, rel);
        progress(done, total, dest);

        // keep the original game file the first time we replace it
        if (FileExists(dest) && ListFind(&s.files, rel) < 0 && ListFind(&s.backups, rel) < 0)
        {
            Join(relBak, BACKUP_DIR, rel);
            Join(bak, game, relBak);
            MakeParentDirs(bak);
            if (!MoveReplace(dest, bak))
            {
                SetError(error, "Could not back up the original file:", dest);
                ok = FALSE;
                break;
            }
            ListAdd(&s.backups, rel);
        }

        MakeDirs(game, rel, &s.dirs);
        SetFileAttributesA(dest, FILE_ATTRIBUTE_NORMAL);
        if (!CopyFileA(src, dest, FALSE))
        {
            SetError(error, "Could not copy the file:", dest);
            ok = FALSE;
            break;
        }
        ListAddUnique(&s.files, rel);
        done += g_sizes[i] / 1024;
    }

    // always record what is in the game folder now, so Uninstall can clean up after an error too
    if (!SaveState(game, &s) && ok)
    {
        Join(dest, game, STATE_FILE);
        SetError(error, "Could not save the setup state:", dest);
        ok = FALSE;
    }
    StateFree(&s);
    progress(ok ? total : done, total, ok ? "Done." : "");
    return ok;
}

static int CompareLengthDesc(const void *a, const void *b)
{
    return lstrlenA(*(char *const *)b) - lstrlenA(*(char *const *)a);
}

BOOL Uninstall(const char *game, ProgressFn progress, char *error)
{
    State s;
    char path[MAX_PATH];
    error[0] = 0;
    if (!LoadState(game, &s))
    {
        lstrcpyA(error, "Seasons is not installed in this folder.");
        return FALSE;
    }

    for (int i = 0; i < s.files.n; i++)
    {
        Join(path, game, s.files.v[i]);
        progress(i, s.files.n, path);
        DeleteAny(path);
        if (FileExists(path))
        {
            SetError(error, "Could not remove the file:", path);
            StateFree(&s);
            return FALSE;
        }
    }
    UndoGimexRename(game, &s);
    for (int i = 0; i < s.backups.n; i++) RestoreBackup(game, s.backups.v[i]);

    qsort(s.dirs.v, s.dirs.n, sizeof(char *), CompareLengthDesc);
    for (int i = 0; i < s.dirs.n; i++)
    {
        Join(path, game, s.dirs.v[i]);
        RemoveDirectoryA(path);   // only succeeds when empty
    }

    Join(path, game, STATE_FILE);
    DeleteAny(path);
    Join(path, game, STATE_DIR);
    RemoveEmptyDirs(path);
    StateFree(&s);
    progress(1, 1, "Done.");
    return TRUE;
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
