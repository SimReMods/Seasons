// InstallShield-style setup wizard (same pages and look as the modern SetupWindow), shown over a
// full-screen blue-to-black backdrop with the product name in the top left corner.

#include "common.h"

enum Page { P_WELCOME, P_DEST, P_MAINT, P_READY, P_REMOVE, P_PROGRESS, P_BACKUP_FAILED, P_FINISH };

static const int g_allControls[] = {
    IDC_EXT_TITLE, IDC_EXT_TEXT, IDC_LAUNCH, IDC_AUTOUPDATE, IDC_AUTOUPDATE_NOTE,
    IDC_HDR_TITLE, IDC_HDR_SUB, IDC_HDR_LINE, IDC_BODY, IDC_BODY2, IDC_WARN, IDC_GROUP, IDC_DIR, IDC_DIR_INFO,
    IDC_BROWSE, IDC_OPT_UPDATE, IDC_OPT_UPDATE_DESC, IDC_OPT_REMOVE, IDC_OPT_REMOVE_DESC,
    IDC_BRAND, IDC_LINE_SHORT, IDC_LINE_FULL,
};

#define PAGE_BG     RGB(0xF2, 0xF2, 0xF2)
#define WHITE       RGB(0xFF, 0xFF, 0xFF)
#define MAROON      RGB(0x80, 0x00, 0x00)
#define RED         RGB(0xCC, 0x00, 0x00)
#define DIM_GRAY    RGB(0x69, 0x69, 0x69)
#define BRAND_GRAY  RGB(0xCC, 0xCC, 0xCC)

static HWND g_wiz;
static char *g_game;
static char g_installed[64];
static int g_page, g_history[16], g_depth;
static BOOL g_exterior, g_remove, g_busy, g_dirWarn, g_launched;
static HBITMAP g_sides[ART_SIDES], g_logo;
static HBRUSH g_pageBrush, g_whiteBrush;
static HFONT g_bold;
static int g_colPx, g_bottomPx, g_headerPx;
static int g_autoUpdate = -1;   // update check box on the Ready page: -1 = not decided yet for this game folder
static int g_backupChoice;      // P_BACKUP_FAILED page: -1 = waiting, 0 = cancel, 1 = continue without a backup

// ------------------------------------------------------------------ helpers

static void Text(int id, const char *text) { SetDlgItemTextA(g_wiz, id, text); }
static void Show(int id, BOOL show) { ShowWindow(GetDlgItem(g_wiz, id), show ? SW_SHOW : SW_HIDE); }
static void Enable(int id, BOOL enable) { EnableWindow(GetDlgItem(g_wiz, id), enable); }

static void Layout(BOOL exterior)
{
    for (int i = 0; i < (int)(sizeof g_allControls / sizeof g_allControls[0]); i++) Show(g_allControls[i], FALSE);
    g_exterior = exterior;
    Show(IDC_BRAND, !exterior);
    Show(IDC_LINE_SHORT, !exterior);
    Show(IDC_LINE_FULL, exterior);
    if (!exterior)
    {
        Show(IDC_HDR_TITLE, TRUE);
        Show(IDC_HDR_SUB, TRUE);
        Show(IDC_HDR_LINE, TRUE);
    }
    Show(IDC_BACK, TRUE);
    Show(IDCANCEL, TRUE);
    Enable(IDC_BACK, g_depth > 0);
    Enable(IDOK, TRUE);
    Enable(IDCANCEL, TRUE);
    Text(IDOK, "&Next >");
}

static void Header(const char *title, const char *subtitle)
{
    Text(IDC_HDR_TITLE, title);
    Text(IDC_HDR_SUB, subtitle);
}

static void Redraw()
{
    RedrawWindow(g_wiz, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static void UpdateDest()
{
    char text[400], exe[MAX_PATH], path[MAX_PATH];
    Text(IDC_DIR, g_game[0] ? g_game : "(no folder selected)");
    g_dirWarn = FALSE;
    text[0] = 0;
    if (g_game[0])
    {
        if (!FindGameExe(g_game, exe) || (Join(path, g_game, "GameData"), !DirExists(path)))
        {
            lstrcpyA(text, "This folder does not look like a Sims folder.");
            g_dirWarn = TRUE;
        }
        else if (InstalledVersion(g_game, g_installed))
            wsprintfA(text, "Complete Collection / CD  -  Seasons %s installed", g_installed);
        else
            lstrcpyA(text, "Complete Collection / CD");
    }
    Text(IDC_DIR_INFO, text);
    Enable(IDOK, g_game[0] != 0);
    InvalidateRect(GetDlgItem(g_wiz, IDC_DIR_INFO), NULL, TRUE);
}

// ------------------------------------------------------------------ pages

static void ShowPage(int page)
{
    char text[2048], warn[1024];
    g_page = page;
    switch (page)
    {
    case P_WELCOME:
        Layout(TRUE);
        Show(IDC_EXT_TITLE, TRUE);
        Show(IDC_EXT_TEXT, TRUE);
        Text(IDC_EXT_TITLE, "Welcome to the Setup Wizard for " PRODUCT);
        wsprintfA(text, "The Setup Wizard will install " PRODUCT " %s on your computer. To continue, click Next.\n\n"
                        "It is strongly recommended that you close The Sims and all other programs before continuing.\n\n"
                        "Your saved games will be backed up before any changes are made, and every original game file "
                        "Setup replaces is kept so it can be restored when you remove Seasons.",
                  g_version);
        Text(IDC_EXT_TEXT, text);
        break;

    case P_DEST:
        Layout(FALSE);
        Header("Choose Destination Location", "Select the copy of The Sims to install Seasons into.");
        Show(IDC_BODY, TRUE);
        Show(IDC_GROUP, TRUE);
        Show(IDC_DIR, TRUE);
        Show(IDC_DIR_INFO, TRUE);
        Show(IDC_BROWSE, TRUE);
        Text(IDC_BODY, "Setup will install " PRODUCT " in the following folder.\n\n"
                       "To install to this folder, click Next. To install to a different folder, click Browse and select "
                       "another folder (the folder of The Sims that contains Sims.exe).");
        UpdateDest();
        break;

    case P_MAINT:
    {
        Layout(FALSE);
        Header("Program Maintenance", "Upgrade, repair, or remove the program.");
        Show(IDC_BODY, TRUE);
        Show(IDC_OPT_UPDATE, TRUE);
        Show(IDC_OPT_UPDATE_DESC, TRUE);
        Show(IDC_OPT_REMOVE, TRUE);
        Show(IDC_OPT_REMOVE_DESC, TRUE);
        wsprintfA(text, PRODUCT " %s is already installed in this folder:\n%s\n\nWhat would you like to do?", g_installed, g_game);
        Text(IDC_BODY, text);
        int c = CompareVersions(g_version, g_installed);
        if (c > 0) wsprintfA(text, "Upgrade to %s", g_version);
        else if (c < 0) wsprintfA(text, "Replace with older version %s", g_version);
        else lstrcpyA(text, "Repair");
        Text(IDC_OPT_UPDATE, text);
        Text(IDC_OPT_UPDATE_DESC, c > 0 ? "Install the new version over the installed one." :
                                  c < 0 ? "The installed version is newer than this setup." :
                                          "Reinstall the same version, restoring changed or missing files.");
        Text(IDC_OPT_REMOVE_DESC, "Uninstall " PRODUCT " and restore the original game files.");
        CheckRadioButton(g_wiz, IDC_OPT_UPDATE, IDC_OPT_REMOVE, g_remove ? IDC_OPT_REMOVE : IDC_OPT_UPDATE);
        break;
    }

    case P_READY:
    {
        Layout(FALSE);
        const char *verb = ActionLabel(g_installed);
        wsprintfA(text, "Ready to %s", verb);
        Header(text, "The wizard is ready to begin.");
        Show(IDC_BODY2, TRUE);
        Show(IDC_WARN, TRUE);
        if (!g_installed[0]) wsprintfA(text, "Setup is ready to install " PRODUCT " %s.", g_version);
        else if (lstrcmpA(verb, "Upgrade") == 0) wsprintfA(text, "Setup is ready to upgrade " PRODUCT " from %s to %s.", g_installed, g_version);
        else if (lstrcmpA(verb, "Downgrade") == 0) wsprintfA(text, "Setup is ready to replace " PRODUCT " %s with the OLDER version %s.", g_installed, g_version);
        else wsprintfA(text, "Setup is ready to repair " PRODUCT " %s.", g_version);
        wsprintfA(text + lstrlenA(text), "\n\nGame folder:\n%s\n\nGame version: Complete Collection / CD\n\nClick %s to begin, or Back to change your choices.",
                  g_game, verb);
        Text(IDC_BODY2, text);

        char path[MAX_PATH];
        BOOL canUpdate = CanAutoUpdate();
        if (canUpdate)
        {
            // first install: on; reinstall: keep what the player chose last time
            Join(path, g_game, AUTOUPDATE_FILE);
            if (g_autoUpdate < 0) g_autoUpdate = !g_installed[0] || FileExists(path);
        }
        // older Windows: shown, but off and greyed out, with the reason below it (the warnings move down a line)
        CheckDlgButton(g_wiz, IDC_AUTOUPDATE, canUpdate && g_autoUpdate > 0 ? BST_CHECKED : BST_UNCHECKED);
        Enable(IDC_AUTOUPDATE, canUpdate);
        Show(IDC_AUTOUPDATE, TRUE);
        Show(IDC_AUTOUPDATE_NOTE, !canUpdate);
        RECT wr = { 128, canUpdate ? 158 : 168, 128 + 220, 202 };
        MapDialogRect(g_wiz, &wr);
        MoveWindow(GetDlgItem(g_wiz, IDC_WARN), wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top, FALSE);
        warn[0] = 0;
        if (!LooksLikeSimsFolder(g_game))
            lstrcatA(warn, "Warning: This folder does not look like a Sims folder (expected Sims.exe and GameData).\n");
        Join(path, g_game, "ExpansionPack7");
        if (!DirExists(path))
            lstrcatA(warn, "Warning: The Sims: Makin' Magic (ExpansionPack7) was not found. Seasons is meant to be installed "
                           "on top of the complete game with all expansion packs.\n");
        // the game itself ends at ExpansionPack7: ExpansionPack8 without a setup record means Seasons was copied in by hand
        Join(path, g_game, "ExpansionPack8");
        if (!g_installed[0] && DirExists(path))
            lstrcatA(warn, "Warning: Seasons seems to have been copied in by hand. Remove can't bring back the original "
                           "game files unless you kept your own backup.\n");
        if (strchr(g_version, '-'))
            wsprintfA(warn + lstrlenA(warn), "Warning: This is a beta version (%s). There might be bugs.\n", g_version);
        double needed = BytesNeeded() + 32.0 * 1024 * 1024, free = FreeBytes(g_game);
        if (free >= 0 && free < needed)
        {
            wsprintfA(warn + lstrlenA(warn), "Not enough disk space: about %lu MB is needed, only %lu MB is free.",
                      (unsigned long)(needed / 1048576), (unsigned long)(free / 1048576));
            Enable(IDOK, FALSE);
        }
        Text(IDC_WARN, warn);
        wsprintfA(text, "&%s", verb);
        Text(IDOK, text);
        break;
    }

    case P_REMOVE:
        Layout(FALSE);
        Header("Remove the Program", "You have chosen to remove " PRODUCT " from your game.");
        Show(IDC_BODY2, TRUE);
        wsprintfA(text, "Setup is ready to remove " PRODUCT " %s from:\n%s\n\n"
                        "Every file Seasons added will be deleted and the original game files it replaced will be restored. "
                        "Your saved games are backed up first.\n\n"
                        "Click Remove to continue, or Back to change your choice.", g_installed, g_game);
        Text(IDC_BODY2, text);
        Text(IDOK, "&Remove");
        break;

    case P_BACKUP_FAILED:
        Layout(TRUE);
        Show(IDC_EXT_TITLE, TRUE);
        Show(IDC_EXT_TEXT, TRUE);
        Show(IDC_BACK, FALSE);
        Text(IDC_EXT_TITLE, "Saved Games Not Backed Up");
        Text(IDOK, "&Continue");
        break;

    case P_FINISH:
        Layout(TRUE);
        Show(IDC_EXT_TITLE, TRUE);
        Show(IDC_EXT_TEXT, TRUE);
        Show(IDC_BACK, FALSE);
        Show(IDCANCEL, FALSE);
        Text(IDOK, "&Finish");
        break;
    }
    Redraw();
}

static void Go(int page)
{
    if (g_depth < 16) g_history[g_depth++] = g_page;
    ShowPage(page);
}

// ------------------------------------------------------------------ install

// While copying, the wizard is hidden and a small status box sits in the bottom right corner of the backdrop
// (file being copied, InstallShield-style percentage bar, Cancel), like the original The Sims setup.

static HWND g_copy;
static int g_percent;

// Pictures in the middle of the backdrop while copying (installer_assets/install), each for 10 seconds in a loop.
#define SLIDE_TIMER 1
#define SLIDE_MS    10000
static HWND g_backdrop;
static int g_slide = -1;   // index shown, -1: none

static void ShowSlides(BOOL show)
{
    if (ART_SLIDES == 0 || !g_backdrop) return;
    g_slide = show ? 0 : -1;
    if (show) SetTimer(g_backdrop, SLIDE_TIMER, SLIDE_MS, NULL);
    else KillTimer(g_backdrop, SLIDE_TIMER);
    InvalidateRect(g_backdrop, NULL, FALSE);
    UpdateWindow(g_backdrop);
}

static void DrawPercentBar(const DRAWITEMSTRUCT *d)
{
    RECT r = d->rcItem;
    DrawEdge(d->hDC, &r, EDGE_SUNKEN, BF_RECT | BF_ADJUST);
    RECT fill = r, rest = r;
    fill.right = rest.left = r.left + (r.right - r.left) * g_percent / 100;
    HBRUSH navy = CreateSolidBrush(RGB(0, 0, 0x80));
    FillRect(d->hDC, &fill, navy);
    FillRect(d->hDC, &rest, (HBRUSH)GetStockObject(WHITE_BRUSH));
    DeleteObject(navy);

    // the percentage, black over white and white over the navy part
    char text[8];
    wsprintfA(text, "%d%%", g_percent);
    HGDIOBJ oldFont = SelectObject(d->hDC, (HFONT)SendMessageA(d->hwndItem, WM_GETFONT, 0, 0));
    SetBkMode(d->hDC, TRANSPARENT);
    HRGN clip = CreateRectRgnIndirect(&rest);
    SelectClipRgn(d->hDC, clip);
    SetTextColor(d->hDC, RGB(0, 0, 0));
    DrawTextA(d->hDC, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SetRectRgn(clip, fill.left, fill.top, fill.right, fill.bottom);
    SelectClipRgn(d->hDC, clip);
    SetTextColor(d->hDC, RGB(255, 255, 255));
    DrawTextA(d->hDC, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectClipRgn(d->hDC, NULL);
    DeleteObject(clip);
    SelectObject(d->hDC, oldFont);
}

static BOOL CALLBACK CopyProc(HWND hwnd, UINT msg, WPARAM, LPARAM lp)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        RECT r;
        GetWindowRect(hwnd, &r);
        SetWindowPos(hwnd, HWND_TOP, GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left) - 12,
                     GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top) - 12, 0, 0, SWP_NOSIZE);
        return FALSE;
    }
    case WM_DRAWITEM:
        if (((DRAWITEMSTRUCT *)lp)->CtlID != IDC_COPY_BAR) break;
        DrawPercentBar((DRAWITEMSTRUCT *)lp);
        return TRUE;
    }
    return FALSE;
}

/* Shortens a path that is too wide for the label to "C:\Program Files\Maxis\...\" plus as many of its last characters
   as fit (same rule as FitPath in the modern setup). */
static void FitPath(HWND label, const char *path, char *out, int outSize)
{
    RECT r;
    HDC dc = GetDC(label);
    HFONT old = (HFONT)SelectObject(dc, (HFONT)SendMessageA(label, WM_GETFONT, 0, 0));
    int width, len = lstrlenA(path), cut = 0, seps, keep, i, lo, hi;
    char head[MAX_PATH + 4];
    SIZE sz;
    GetClientRect(label, &r);
    width = r.right - r.left;

#define FITS(s) (GetTextExtentPoint32A(dc, (s), lstrlenA(s), &sz), sz.cx <= width)
    lstrcpynA(out, path, outSize);
    if (!FITS(out) && len < MAX_PATH)
    {
        /* keep the drive and the first two folders ("C:\Program Files\Maxis\"), or only the first one, or nothing,
           whichever still leaves room for the end of the path (its last 16 characters) */
        const char *end = path + (len > 16 ? len - 16 : 0);
        lstrcpyA(head, "...");
        for (keep = 3; keep >= 2 && !cut; keep--)
        {
            int at = 0;
            for (i = 0, seps = 0; i < len && !at; i++)
                if ((path[i] == '\\' || path[i] == '/') && ++seps == keep) at = i + 1;
            if (!at) continue;
            lstrcpynA(head, path, at + 1);
            lstrcatA(head, "...");
            wsprintfA(out, "%s%s", head, end);
            if (FITS(out)) cut = at; else lstrcpyA(head, "...");
        }

        lo = cut > 1 ? cut : 1;
        hi = len - 1;
        while (lo < hi)                                   /* first tail start that fits (binary search) */
        {
            int mid = (lo + hi) / 2;
            wsprintfA(out, "%s%s", head, path + mid);
            if (FITS(out)) hi = mid; else lo = mid + 1;
        }
        wsprintfA(out, "%s%s", head, path + lo);
    }
#undef FITS
    SelectObject(dc, old);
    ReleaseDC(label, dc);
}

static void OnProgress(DWORD done, DWORD total, const char *text)
{
    int percent = total ? (int)((double)done * 100 / total) : 0;
    if (percent > 100) percent = 100;
    if (g_copy)
    {
        char shown[MAX_PATH + 8];
        FitPath(GetDlgItem(g_copy, IDC_COPY_FILE), text, shown, sizeof shown);
        SetDlgItemTextA(g_copy, IDC_COPY_FILE, shown);
        if (percent != g_percent)
        {
            g_percent = percent;
            InvalidateRect(GetDlgItem(g_copy, IDC_COPY_BAR), NULL, FALSE);
        }
    }
    Pump(g_copy);
}

static void Finish(BOOL ok, const char *title, const char *text, BOOL offerLaunch)
{
    char exe[MAX_PATH];
    g_depth = 0;
    ShowPage(P_FINISH);
    Text(IDC_EXT_TITLE, title);
    Text(IDC_EXT_TEXT, text);
    if (ok && offerLaunch && FindGameExe(g_game, exe))
    {
        Show(IDC_LAUNCH, TRUE);
        CheckDlgButton(g_wiz, IDC_LAUNCH, BST_CHECKED);
    }
    SetFocus(GetDlgItem(g_wiz, IDOK));
}

// Hides the wizard and shows the copy status box (or the other way round).
static void ShowCopyBox(BOOL show)
{
    if (show)
    {
        g_percent = 0;
        ShowWindow(g_wiz, SW_HIDE);
        ShowSlides(TRUE);
        g_copy = CreateDialogParamA(g_inst, MAKEINTRESOURCEA(IDD_COPY), GetParent(g_wiz), (DLGPROC)CopyProc, 0);
        ShowWindow(g_copy, SW_SHOW);
        Pump(g_copy);
        return;
    }
    DestroyWindow(g_copy);
    g_copy = NULL;
    ShowSlides(FALSE);
    ShowWindow(g_wiz, SW_SHOW);
}

// The saved games backup failed: shows the error in red with Continue / Cancel and waits for the choice.
// Continue asks once more (No is the default). TRUE = continue without a backup.
static BOOL AskContinueWithoutBackup(const char *error)
{
    char text[1400];
    ShowPage(P_BACKUP_FAILED);
    wsprintfA(text, "Your saved games could not be backed up:\n%.900s\n\nContinue WITHOUT a backup?", error);
    Text(IDC_EXT_TEXT, text);
    SetFocus(GetDlgItem(g_wiz, IDCANCEL));
    g_backupChoice = -1;
    MSG m;
    while (g_backupChoice < 0)
    {
        if (GetMessageA(&m, NULL, 0, 0) <= 0)
        {
            PostQuitMessage((int)m.wParam);
            return FALSE;
        }
        if (!IsDialogMessageA(g_wiz, &m))
        {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    return g_backupChoice == 1;
}

static void Run()
{
    char error[1024], text[2048], backup[MAX_PATH], summary[MAX_PATH + 64], reason[96];
    BOOL remove = g_remove;
    g_busy = TRUE;
    g_page = P_PROGRESS;
    ShowCopyBox(TRUE);

    // 1. saved games backup, like the modern setup ("<date time> before upgrade 1.2.0")
    if (remove) lstrcpyA(reason, "remove");
    else
    {
        lstrcpyA(reason, ActionLabel(g_installed));
        CharLowerA(reason);
        wsprintfA(reason + lstrlenA(reason), " %.60s", g_version);
    }
    if (BackupSaves(g_game, reason, OnProgress, backup, error))
    {
        if (backup[0]) wsprintfA(summary, "Your saved games were backed up to:\n%s", backup);
        else lstrcpyA(summary, "No saved games were found to back up.");
    }
    else
    {
        ShowCopyBox(FALSE);   // ask in the wizard
        if (!AskContinueWithoutBackup(error))
        {
            g_busy = FALSE;
            Finish(FALSE, "Setup was cancelled", "Nothing was changed.\n\nClick Finish to close Setup.", FALSE);
            return;
        }
        lstrcpyA(summary, "Saved games were NOT backed up.");
        ShowCopyBox(TRUE);
    }

    // 2. install / uninstall
    OnProgress(0, 1, "");
    BOOL ok = remove ? Uninstall(g_game, OnProgress, error) : Install(g_game, OnProgress, error);
    g_busy = FALSE;
    ShowCopyBox(FALSE);

    if (ok && remove) SetAutoUpdate(g_game, FALSE);
    else if (ok && CanAutoUpdate()) SetAutoUpdate(g_game, g_autoUpdate > 0);

    if (ok && remove)
    {
        wsprintfA(text, PRODUCT " has been removed and the original game files were restored.\n\n%s\n\n"
                        "Click Finish to close Setup.", summary);
        Finish(TRUE, "Uninstall Complete", text, FALSE);
    }
    else if (ok)
    {
        wsprintfA(text, PRODUCT " %s has been installed.\n\n%s\n\nReplaced game files were backed up to:\n%s\\" STATE_DIR
                        "\n\nClick Finish to close Setup.", g_version, summary, g_game);
        Finish(TRUE, "Setup Complete", text, TRUE);
    }
    else
    {
        wsprintfA(text, "%s\nIf The Sims or another program is using these files, close it and try again.\n\n%s",
                  error, g_undoFailed ? "Setup could not put every file back yet. Close The Sims and run Setup "
                                        "again: it finishes putting the game back as it was first."
                                      : "Nothing was changed: every file was put back as it was.");
        Finish(FALSE, remove ? "Uninstall Failed" : "Setup Failed", text, FALSE);
    }
}

// ------------------------------------------------------------------ navigation

static int CALLBACK BrowseCallback(HWND hwnd, UINT msg, LPARAM, LPARAM data)
{
    if (msg == BFFM_INITIALIZED && data && ((char *)data)[0])
        SendMessageA(hwnd, BFFM_SETSELECTIONA, TRUE, data);
    return 0;
}

static void Browse()
{
    char dir[MAX_PATH];
    lstrcpyA(dir, g_game);
    BROWSEINFOA bi;
    memset(&bi, 0, sizeof bi);
    bi.hwndOwner = g_wiz;
    bi.lpszTitle = "Choose your The Sims folder (the one that contains Sims.exe):";
    bi.ulFlags = BIF_RETURNONLYFSDIRS;
    bi.lpfn = BrowseCallback;
    bi.lParam = (LPARAM)dir;
    LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
    if (!pidl) return;
    if (SHGetPathFromIDListA(pidl, dir))
    {
        int n = lstrlenA(dir);
        if (n > 3 && dir[n - 1] == '\\') dir[n - 1] = 0;
        lstrcpyA(g_game, dir);
        UpdateDest();
    }
    LPMALLOC m;
    if (SUCCEEDED(SHGetMalloc(&m)))
    {
        m->Free(pidl);
        m->Release();
    }
}

static void OnNext()
{
    char exe[MAX_PATH], text[300];
    switch (g_page)
    {
    case P_WELCOME:
        Go(P_DEST);
        break;
    case P_DEST:
        if (!g_game[0]) return;
        if (HasNewSetupInstall(g_game))
        {
            MessageBoxA(g_wiz, "Seasons was installed in this folder by the newer setup (SeasonsSetup.exe).\n"
                               "Please use that setup to update or remove it.", PRODUCT " Setup", MB_OK | MB_ICONEXCLAMATION);
            return;
        }
        if (!FindGameExe(g_game, exe) &&
            MessageBoxA(g_wiz, "This folder does not contain Sims.exe. Install here anyway?", PRODUCT " Setup",
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return;
        g_installed[0] = 0;
        InstalledVersion(g_game, g_installed);
        g_remove = FALSE;
        g_autoUpdate = -1;
        Go(g_installed[0] ? P_MAINT : P_READY);
        break;
    case P_MAINT:
        g_remove = IsDlgButtonChecked(g_wiz, IDC_OPT_REMOVE) == BST_CHECKED;
        Go(g_remove ? P_REMOVE : P_READY);
        break;
    case P_READY:
    case P_REMOVE:
        if (IsGameRunning())
        {
            wsprintfA(text, "The Sims is running. Please close the game, then click %s again.",
                      g_page == P_REMOVE ? "Remove" : ActionLabel(g_installed));
            MessageBoxA(g_wiz, text, PRODUCT " Setup", MB_OK | MB_ICONEXCLAMATION);
            return;
        }
        if (g_page == P_READY && ResetsInterests(g_installed))
        {
            wsprintfA(text, "Known Issue: upgrading from %s (prerelease8 or older) WILL RESET all sims' INTERESTS "
                            "(to random).\n\nDo you accept it?", g_installed);
            if (MessageBoxA(g_wiz, text, PRODUCT " Setup", MB_YESNO | MB_ICONEXCLAMATION | MB_DEFBUTTON2) != IDYES)
            {
                wsprintfA(text, "If you restore the saved games backup made BEFORE Seasons was installed, then you can "
                                "safely upgrade to %s WITHOUT resetting interests.", g_version);
                MessageBoxA(g_wiz, text, PRODUCT " Setup", MB_OK | MB_ICONINFORMATION);
                return;
            }
        }
        Run();
        break;
    case P_FINISH:
        if (IsWindowVisible(GetDlgItem(g_wiz, IDC_LAUNCH)) && IsDlgButtonChecked(g_wiz, IDC_LAUNCH) == BST_CHECKED)
            g_launched = LaunchGame(g_game);
        EndDialog(g_wiz, 1);
        break;
    }
}

// ------------------------------------------------------------------ painting

static void PaintBackground(HDC dc)
{
    RECT r;
    GetClientRect(g_wiz, &r);
    FillRect(dc, &r, g_pageBrush);

    // picture column on every page; same picture per page as the modern setup (its Step order: Welcome 0,
    // ChooseGame 1, Maintenance 2, Edition 3, Ready 4, ConfirmRemove 5, Progress 6, Finish 7)
    static const int stepOf[] = { 0, 1, 2, 4, 5, 6, 7 };   // P_WELCOME .. P_FINISH
    HBRUSH navy = CreateSolidBrush(RGB(0x0B, 0x23, 0x50));
    RECT col = { 0, 0, g_colPx, g_bottomPx };
    FillRect(dc, &col, navy);
    DeleteObject(navy);
    HDC side = CreateCompatibleDC(dc);
    HGDIOBJ oldSide = SelectObject(side, g_sides[stepOf[g_page] % ART_SIDES]);
    int h = g_bottomPx < SIDE_H ? g_bottomPx : SIDE_H;
    BitBlt(dc, 0, 0, g_colPx < SIDE_W ? g_colPx : SIDE_W, h, side, 0, (SIDE_H - h) / 2, SRCCOPY);
    SelectObject(side, oldSide);
    DeleteDC(side);

    if (g_exterior)
    {
        RECT white = { g_colPx, 0, r.right, g_bottomPx };
        FillRect(dc, &white, g_whiteBrush);
    }
    else
    {
        RECT header = { g_colPx, 0, r.right, g_headerPx };
        FillRect(dc, &header, g_whiteBrush);
        HDC mem = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(mem, g_logo);
        BitBlt(dc, r.right - 2 - LOGO_SIZE, (g_headerPx - LOGO_SIZE) / 2, LOGO_SIZE, LOGO_SIZE, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteDC(mem);
    }
}

static BOOL OnWhite(int id)
{
    if (g_exterior)
        return id == IDC_EXT_TITLE || id == IDC_EXT_TEXT || id == IDC_LAUNCH;
    return id == IDC_HDR_TITLE || id == IDC_HDR_SUB;
}

static BOOL CALLBACK WizardProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        g_wiz = hwnd;
        HICON icon = LoadIconA(g_inst, MAKEINTRESOURCEA(IDI_SETUP));
        SendMessageA(hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon);
        SendMessageA(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon);
        RECT r = { 120, 200, 0, 38 };   // picture column width, page bottom (above the brand label), header height (DLU)
        MapDialogRect(hwnd, &r);
        g_colPx = r.left;
        g_bottomPx = r.top;
        g_headerPx = r.bottom;

        LOGFONTA lf;
        GetObjectA((HFONT)SendMessageA(hwnd, WM_GETFONT, 0, 0), sizeof lf, &lf);
        lf.lfWeight = FW_BOLD;
        g_bold = CreateFontIndirectA(&lf);
        static const int boldIds[] = { IDC_EXT_TITLE, IDC_HDR_TITLE, IDC_OPT_UPDATE, IDC_OPT_REMOVE };
        for (int i = 0; i < 4; i++) SendDlgItemMessageA(hwnd, boldIds[i], WM_SETFONT, (WPARAM)g_bold, FALSE);

        g_depth = 0;
        ShowPage(P_WELCOME);
        SetFocus(GetDlgItem(hwnd, IDOK));
        return FALSE;
    }
    case WM_ERASEBKGND:
        PaintBackground((HDC)wp);
        SetWindowLongA(hwnd, DWL_MSGRESULT, TRUE);
        return TRUE;
    case WM_CTLCOLORDLG:
        return (BOOL)g_pageBrush;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    {
        int id = GetDlgCtrlID((HWND)lp);
        BOOL white = OnWhite(id);
        HDC dc = (HDC)wp;
        SetBkColor(dc, white ? WHITE : PAGE_BG);
        SetTextColor(dc, id == IDC_EXT_TEXT && g_page == P_BACKUP_FAILED ? RED : id == IDC_WARN ? MAROON : id == IDC_BRAND ? BRAND_GRAY :
                         id == IDC_DIR_INFO ? (g_dirWarn ? MAROON : DIM_GRAY) :
                         id == IDC_AUTOUPDATE_NOTE ? DIM_GRAY : RGB(0, 0, 0));
        return (BOOL)(white ? g_whiteBrush : g_pageBrush);
    }
    case WM_COMMAND:
        if (HIWORD(wp) != BN_CLICKED) break;
        if (g_page == P_BACKUP_FAILED && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL))
        {
            PlayClick();
            if (LOWORD(wp) == IDCANCEL) g_backupChoice = 0;
            else if (MessageBoxA(hwnd, "Your saved games will NOT be backed up.\n\n"
                                       "Please back them up yourself before clicking Yes.\n\n"
                                       "Continue without a backup?",
                                 PRODUCT " Setup", MB_YESNO | MB_ICONEXCLAMATION | MB_DEFBUTTON2) == IDYES)
                g_backupChoice = 1;
            return TRUE;
        }
        switch (LOWORD(wp))
        {
        case IDOK:
            if (g_busy) return TRUE;
            PlayClick();
            OnNext();
            return TRUE;
        case IDC_BACK:
            if (g_busy || g_depth == 0) return TRUE;
            PlayClick();
            ShowPage(g_history[--g_depth]);
            return TRUE;
        case IDCANCEL:
            if (g_busy) return TRUE;
            if (g_page != P_FINISH) PlayClick();
            if (g_page == P_FINISH) OnNext();
            else EndDialog(hwnd, 0);
            return TRUE;
        case IDC_BROWSE:
            PlayClick();
            Browse();
            return TRUE;
        case IDC_AUTOUPDATE:
            g_autoUpdate = IsDlgButtonChecked(hwnd, IDC_AUTOUPDATE) == BST_CHECKED;
            return TRUE;
        case IDC_OPT_UPDATE:
        case IDC_OPT_REMOVE:
            CheckRadioButton(hwnd, IDC_OPT_UPDATE, IDC_OPT_REMOVE, LOWORD(wp));
            return TRUE;
        }
        break;
    case WM_CLOSE:
        if (g_page == P_BACKUP_FAILED) g_backupChoice = 0;
        else if (!g_busy) EndDialog(hwnd, 0);
        return TRUE;
    }
    return FALSE;
}

// ------------------------------------------------------------------ backdrop

static LRESULT CALLBACK BackdropProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_TIMER && wp == SLIDE_TIMER && g_slide >= 0)
    {
        g_slide = (g_slide + 1) % (ART_SLIDES ? ART_SLIDES : 1);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    if (msg == WM_PAINT)
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT r;
        GetClientRect(hwnd, &r);
        // blue (#0000FF) fading to black, in 2 px bands
        for (int y = 0; y < r.bottom; y += 2)
        {
            RECT band = { 0, y, r.right, y + 2 };
            HBRUSH b = CreateSolidBrush(RGB(0, 0, 255 - 255 * y / (r.bottom > 1 ? r.bottom - 1 : 1)));
            FillRect(dc, &band, b);
            DeleteObject(b);
        }
        // product name: installer_assets/title.png baked by make_art.py into a picture + mask (bevelled silver text,
        // same image as the modern setup), drawn transparently the Windows 95 way
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP mask = (HBITMAP)LoadImageA(g_inst, MAKEINTRESOURCEA(IDB_TITLE_MASK), IMAGE_BITMAP, 0, 0, LR_DEFAULTCOLOR);
        HBITMAP title = (HBITMAP)LoadImageA(g_inst, MAKEINTRESOURCEA(IDB_TITLE), IMAGE_BITMAP, 0, 0, LR_DEFAULTCOLOR);
        HGDIOBJ old = SelectObject(mem, mask);
        BitBlt(dc, 28, 18, TITLE_W, TITLE_H, mem, 0, 0, SRCAND);
        SelectObject(mem, title);
        BitBlt(dc, 28, 18, TITLE_W, TITLE_H, mem, 0, 0, SRCPAINT);
        SelectObject(mem, old);
        DeleteDC(mem);
        DeleteObject(mask);
        DeleteObject(title);

        // copying: the current picture centred below the title, scaled down only if the screen is too small
        if (g_slide >= 0)
        {
            HBITMAP slide = (HBITMAP)LoadImageA(g_inst, MAKEINTRESOURCEA(IDB_SLIDE0 + g_slide), IMAGE_BITMAP, 0, 0,
                                                LR_DEFAULTCOLOR);
            BITMAP bm;
            if (slide && GetObjectA(slide, sizeof bm, &bm))
            {
                int top = 18 + TITLE_H + 8, availW = r.right - 32, availH = r.bottom - top - 16;
                int w = bm.bmWidth, h = bm.bmHeight;
                if (w > availW) { h = h * availW / w; w = availW; }
                if (h > availH) { w = w * availH / h; h = availH; }
                int x = (r.right - w) / 2, y = top + (availH - h) / 2;
                HDC src = CreateCompatibleDC(dc);
                HGDIOBJ prev = SelectObject(src, slide);
                if (w == bm.bmWidth && h == bm.bmHeight)
                    BitBlt(dc, x, y, w, h, src, 0, 0, SRCCOPY);
                else
                {
                    if (!SetStretchBltMode(dc, HALFTONE)) SetStretchBltMode(dc, COLORONCOLOR);   // 9x: no HALFTONE
                    SetBrushOrgEx(dc, 0, 0, NULL);
                    StretchBlt(dc, x, y, w, h, src, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
                }
                SelectObject(src, prev);
                DeleteDC(src);
            }
            if (slide) DeleteObject(slide);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

BOOL RunWizard(HWND, char *game, BOOL *launched)
{
    static BOOL registered;
    if (!registered)
    {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = BackdropProc;
        wc.hInstance = g_inst;
        wc.hIcon = LoadIconA(g_inst, MAKEINTRESOURCEA(IDI_SETUP));
        wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
        wc.lpszClassName = "SeasonsSetup9xBackdrop";
        RegisterClassA(&wc);
        registered = TRUE;
    }
    HWND backdrop = CreateWindowExA(WS_EX_APPWINDOW, "SeasonsSetup9xBackdrop", PRODUCT " Setup", WS_POPUP | WS_VISIBLE,
                                    0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
                                    NULL, NULL, g_inst, NULL);
    UpdateWindow(backdrop);
    g_backdrop = backdrop;

    g_game = game;
    g_launched = FALSE;
    g_busy = FALSE;
    for (int i = 0; i < ART_SIDES; i++)
        g_sides[i] = (HBITMAP)LoadImageA(g_inst, MAKEINTRESOURCEA(IDB_SIDE0 + i), IMAGE_BITMAP, 0, 0, LR_DEFAULTCOLOR);
    g_logo = (HBITMAP)LoadImageA(g_inst, MAKEINTRESOURCEA(IDB_LOGO), IMAGE_BITMAP, 0, 0, LR_DEFAULTCOLOR);
    g_pageBrush = CreateSolidBrush(PAGE_BG);
    g_whiteBrush = CreateSolidBrush(WHITE);

    int result = (int)DialogBoxParamA(g_inst, MAKEINTRESOURCEA(IDD_WIZARD), backdrop, (DLGPROC)WizardProc, 0);

    g_backdrop = NULL;
    DestroyWindow(backdrop);
    for (int i = 0; i < ART_SIDES; i++) DeleteObject(g_sides[i]);
    DeleteObject(g_logo);
    DeleteObject(g_pageBrush);
    DeleteObject(g_whiteBrush);
    DeleteObject(g_bold);
    *launched = g_launched;
    return result == 1;
}

// ------------------------------------------------------------------ about

static BOOL CALLBACK AboutProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM)
{
    static HBITMAP about;
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        about = (HBITMAP)LoadImageA(g_inst, MAKEINTRESOURCEA(IDB_ABOUT), IMAGE_BITMAP, 0, 0, LR_DEFAULTCOLOR);
        BITMAP bm;
        GetObjectA(about, sizeof bm, &bm);
        HWND pic = GetDlgItem(hwnd, IDC_ABOUT_PIC);
        SendMessageA(pic, STM_SETIMAGE, IMAGE_BITMAP, (LPARAM)about);
        SetWindowPos(pic, NULL, 0, 0, bm.bmWidth, bm.bmHeight, SWP_NOZORDER);
        SetWindowPos(GetDlgItem(hwnd, IDOK), NULL, (bm.bmWidth - 80) / 2, bm.bmHeight + 8, 80, 23, SWP_NOZORDER);
        RECT r = { 0, 0, bm.bmWidth, bm.bmHeight + 39 };
        AdjustWindowRectEx(&r, GetWindowLongA(hwnd, GWL_STYLE), FALSE, GetWindowLongA(hwnd, GWL_EXSTYLE));
        RECT owner;
        GetWindowRect(GetParent(hwnd), &owner);
        int w = r.right - r.left, h = r.bottom - r.top;
        SetWindowPos(hwnd, NULL, (owner.left + owner.right - w) / 2, (owner.top + owner.bottom - h) / 2, w, h, SWP_NOZORDER);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)
        {
            PlayClick();
            EndDialog(hwnd, 0);
            DeleteObject(about);
        }
        return TRUE;
    case WM_CLOSE:
        EndDialog(hwnd, 0);
        DeleteObject(about);
        return TRUE;
    }
    return FALSE;
}

void ShowAbout(HWND owner)
{
    DialogBoxParamA(g_inst, MAKEINTRESOURCEA(IDD_ABOUT), owner, (DLGPROC)AboutProc, 0);
}
