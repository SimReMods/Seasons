// The Sims: Seasons - setup for Windows 95/98/ME (also runs on newer Windows).
// Autorun menu: same look as the modern setup (MainWindow.axaml). Build with Open Watcom 2.0: build.bat.

#include "common.h"

enum { HIT_NONE = -1, HIT_MAXIS = ART_BUTTONS, HIT_PILL };
enum { B_INSTALL, B_DISCORD, B_WEBSITE, B_INFO, B_EXIT };

static const char *g_labels[ART_BUTTONS] = { "Install", "Open Discord", "Visit TheSims.com", "More Information", "Exit" };
static BOOL g_enabled[ART_BUTTONS] = { TRUE, TRUE, TRUE, TRUE, TRUE };

static HWND g_menu, g_edit;
static HBITMAP g_bg, g_overlayBmp, g_states[ART_BUTTONS][3], g_maxisHover, g_maxisGlow, g_pill[3];
static HFONT g_labelFont, g_versionFont, g_titleFont, g_textFont, g_pillFont;
static HBRUSH g_editBrush;
static COLORREF g_editColor;
static int g_hover = HIT_NONE, g_pressed = HIT_NONE;
static BOOL g_overlay, g_busy;
static char g_game[MAX_PATH];

#define LABEL_COLOR      RGB(0x00, 0x00, 0x86)
#define LABEL_HOVER      RGB(0x00, 0x30, 0xE0)
#define LABEL_DISABLED   RGB(0x50, 0x5F, 0xB4)
#define LABEL_DIMMED     RGB(0x00, 0x05, 0x42)   // label colour under the overlay's #99000814
#define VERSION_COLOR    RGB(0x40, 0x4C, 0xA6)
#define VERSION_DIMMED   RGB(0x1A, 0x23, 0x4E)
#define TITLE_COLOR      RGB(0x14, 0x30, 0x7A)
#define TEXT_COLOR       RGB(0x1A, 0x24, 0x40)
#define OVERLAY_TITLE_H  27

static HFONT MakeFont(const char *face, int px, BOOL bold)
{
    return CreateFontA(-px, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, face);
}

static HBITMAP Bmp(int id)
{
    return (HBITMAP)LoadImageA(g_inst, MAKEINTRESOURCEA(id), IMAGE_BITMAP, 0, 0, LR_DEFAULTCOLOR);
}

static void Blit(HDC dc, HBITMAP bmp, int x, int y, int w, int h)
{
    HDC mem = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(dc, x, y, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
}

// ------------------------------------------------------------------ state

static void RefreshState()
{
    char installed[64] = "";
    InstalledVersion(g_game, installed);
    g_labels[B_INSTALL] = ActionLabel(installed);
    InvalidateRect(g_menu, NULL, FALSE);
}

static void LabelRect(HDC dc, int i, RECT *r)
{
    const ArtButton &b = g_artButtons[i];
    SIZE size;
    HGDIOBJ old = SelectObject(dc, g_labelFont);
    GetTextExtentPoint32A(dc, g_labels[i], lstrlenA(g_labels[i]), &size);
    SelectObject(dc, old);
    SetRect(r, b.labelRight - size.cx, b.labelBottom - size.cy, b.labelRight, b.labelBottom);
}

static int HitTest(int x, int y)
{
    if (g_overlay)
        return x >= PILL_X && x < PILL_X + PILL_W && y >= PILL_Y && y < PILL_Y + PILL_H ? HIT_PILL : HIT_NONE;
    HDC dc = GetDC(g_menu);
    int hit = HIT_NONE;
    for (int i = 0; i < ART_BUTTONS && hit == HIT_NONE; i++)
    {
        const ArtButton &b = g_artButtons[i];
        RECT r;
        LabelRect(dc, i, &r);
        POINT p = { x, y };
        if ((x - b.cx) * (x - b.cx) + (y - b.cy) * (y - b.cy) <= b.r * b.r || PtInRect(&r, p)) hit = i;
    }
    ReleaseDC(g_menu, dc);
    if (hit == HIT_NONE && x >= MAXIS_X && x < MAXIS_X + MAXIS_W && y >= MAXIS_Y && y < MAXIS_Y + MAXIS_H)
        hit = HIT_MAXIS;
    return hit;
}

// ------------------------------------------------------------------ painting

static void DrawLabels(HDC dc, BOOL dimmed)
{
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ old = SelectObject(dc, g_labelFont);
    for (int i = 0; i < ART_BUTTONS; i++)
    {
        RECT r;
        LabelRect(dc, i, &r);
        SetTextColor(dc, dimmed ? LABEL_DIMMED : !g_enabled[i] ? LABEL_DISABLED : g_hover == i ? LABEL_HOVER : LABEL_COLOR);
        DrawTextA(dc, g_labels[i], -1, &r, DT_RIGHT | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(dc, g_versionFont);
    SetTextColor(dc, dimmed ? VERSION_DIMMED : VERSION_COLOR);
    char version[80];
    wsprintfA(version, "v%s", g_version);
    RECT r = { 0, 0, 640 - 10, 480 - 8 };
    DrawTextA(dc, version, -1, &r, DT_RIGHT | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
}

static void Paint(HDC target)
{
    HDC dc = CreateCompatibleDC(target);
    HBITMAP frame = CreateCompatibleBitmap(target, 640, 480);
    HGDIOBJ oldFrame = SelectObject(dc, frame);

    if (!g_overlay)
    {
        Blit(dc, g_bg, 0, 0, 640, 480);
        // button rectangles overlap; draw disabled buttons last so a neighbour's hover image can't cover them
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < ART_BUTTONS; i++)
            {
                if (g_enabled[i] == (pass == 1)) continue;
                const ArtButton &b = g_artButtons[i];
                int state = !g_enabled[i] ? 2 : g_pressed == i && g_hover == i ? 1 : g_hover == i ? 0 : -1;
                if (state >= 0) Blit(dc, g_states[i][state], b.x, b.y, b.w, b.h);
            }
        if (g_hover == HIT_MAXIS)
            Blit(dc, g_pressed == HIT_MAXIS ? g_maxisGlow : g_maxisHover, MAXIS_X, MAXIS_Y, MAXIS_W, MAXIS_H);
        DrawLabels(dc, FALSE);
    }
    else
    {
        Blit(dc, g_overlayBmp, 0, 0, 640, 480);
        SaveDC(dc);
        ExcludeClipRect(dc, PANEL_X, PANEL_Y, PANEL_X + PANEL_W, PANEL_Y + PANEL_H);
        DrawLabels(dc, TRUE);
        RestoreDC(dc, -1);

        SetBkMode(dc, TRANSPARENT);
        HGDIOBJ old = SelectObject(dc, g_titleFont);
        SetTextColor(dc, TITLE_COLOR);
        RECT r = { PANEL_INNER_X, PANEL_INNER_Y, PANEL_INNER_X + PANEL_INNER_W, PANEL_INNER_Y + OVERLAY_TITLE_H };
        DrawTextA(dc, "More Information", -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

        int pill = g_pressed == HIT_PILL && g_hover == HIT_PILL ? 2 : g_hover == HIT_PILL ? 1 : 0;
        Blit(dc, g_pill[pill], PILL_X, PILL_Y, PILL_W, PILL_H);
        SelectObject(dc, g_pillFont);
        SetTextColor(dc, pill ? RGB(0x6F, 0xF6, 0xFF) : RGB(255, 255, 255));
        RECT p = { PILL_X + 2, PILL_Y + 2, PILL_X + PILL_W - 8, PILL_Y + PILL_H - 6 };
        DrawTextA(dc, "Close", -1, &p, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
    }

    BitBlt(target, 0, 0, 640, 480, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFrame);
    DeleteObject(frame);
    DeleteDC(dc);
}

// ------------------------------------------------------------------ "More Information" overlay

static void ShowOverlay()
{
    static const char intro[] =
        "Install copies the package into your The Sims folder, merging with the existing folders. "
        "Any Maxis file it replaces is backed up first, and Uninstall puts everything back.\r\n\r\n";
    // where the saved games backup goes (BackupSaves in install.cpp)
    char root[MAX_PATH], saves[MAX_PATH + 300];
    if (SaveBackupRoot(root))
        wsprintfA(saves, "Your saved games (the UserData folders) are backed up to %s before every install, update or "
                         "removal. These copies are never deleted or restored automatically.\r\n\r\n", root);
    else
        lstrcpyA(saves, "Your saved games (the UserData folders) are backed up to " SAVE_BACKUP_FALLBACK " in your game "
                        "folder before every install, update or removal. These copies are never deleted or restored "
                        "automatically.\r\n\r\n");
    char *readme = LoadReadme();
    const char *body = readme ? readme : "The package readme is not available.";
    char *text = (char *)malloc(sizeof intro + strlen(saves) + strlen(body) + 1);
    strcpy(text, intro);
    strcat(text, saves);
    strcat(text, body);
    free(readme);

    g_overlay = TRUE;
    g_hover = g_pressed = HIT_NONE;
    int top = PANEL_INNER_Y + OVERLAY_TITLE_H + 10;
    // read-only edit; its background is the panel gradient's colour in the middle of the text area
    double t = ((top + PILL_Y - 10) / 2.0 - PANEL_Y) / (PANEL_H - 1);
    g_editColor = RGB((int)(0xF4 + (0xC9 - 0xF4) * t), (int)(0xF8 + (0xDB - 0xF8) * t), (int)(0xFF + (0xF5 - 0xFF) * t));
    g_editBrush = CreateSolidBrush(g_editColor);
    g_edit = CreateWindowExA(0, "EDIT", text, WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                             PANEL_INNER_X, top, PANEL_INNER_W, PILL_Y - 10 - top, g_menu, NULL, g_inst, NULL);
    SendMessageA(g_edit, WM_SETFONT, (WPARAM)g_textFont, FALSE);
    free(text);
    SetFocus(g_edit);
    InvalidateRect(g_menu, NULL, FALSE);
}

static void CloseOverlay()
{
    DestroyWindow(g_edit);
    g_edit = NULL;
    DeleteObject(g_editBrush);
    g_overlay = FALSE;
    g_hover = g_pressed = HIT_NONE;
    SetFocus(g_menu);
    InvalidateRect(g_menu, NULL, FALSE);
}

// ------------------------------------------------------------------ actions

static void Activate(int hit)
{
    switch (hit)
    {
    case B_INSTALL:
    {
        BOOL launched = FALSE;
        g_busy = TRUE;
        ShowWindow(g_menu, SW_HIDE);
        RunWizard(g_menu, g_game, &launched);
        g_busy = FALSE;
        if (launched)
        {
            DestroyWindow(g_menu);
            return;
        }
        ShowWindow(g_menu, SW_SHOW);
        SetForegroundWindow(g_menu);
        RefreshState();
        break;
    }
    case B_DISCORD:
        ShellExecuteA(g_menu, "open", DISCORD_URL, NULL, NULL, SW_SHOWNORMAL);
        break;
    case B_WEBSITE:
        ShellExecuteA(g_menu, "open", WEBSITE_URL, NULL, NULL, SW_SHOWNORMAL);
        break;
    case B_INFO:
        ShowOverlay();
        break;
    case B_EXIT:
        DestroyWindow(g_menu);
        break;
    case HIT_MAXIS:
        ShowAbout(g_menu);
        break;
    case HIT_PILL:
        CloseOverlay();
        break;
    }
}

static void SetHover(int hit)
{
    if (hit == g_hover) return;
    g_hover = hit;
    InvalidateRect(g_menu, NULL, FALSE);
    if (hit != HIT_NONE) SetTimer(g_menu, 1, 50, NULL);   // notices when the mouse leaves the window
}

static LRESULT CALLBACK MenuProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        Paint(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE:
        if (!g_busy) SetHover(HitTest((short)LOWORD(lp), (short)HIWORD(lp)));
        return 0;
    case WM_TIMER:
    {
        POINT p;
        GetCursorPos(&p);
        if (WindowFromPoint(p) != hwnd && g_pressed == HIT_NONE)
        {
            KillTimer(hwnd, 1);
            SetHover(HIT_NONE);
        }
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && g_hover != HIT_NONE && (g_hover >= ART_BUTTONS || g_enabled[g_hover]))
        {
            HCURSOR hand = LoadCursorA(NULL, MAKEINTRESOURCEA(32649));   // IDC_HAND (Windows 98 has none)
            SetCursor(hand ? hand : LoadCursorA(NULL, IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
    {
        if (g_busy) return 0;
        int hit = HitTest((short)LOWORD(lp), (short)HIWORD(lp));
        if (hit != HIT_NONE && (hit >= ART_BUTTONS || g_enabled[hit]))
        {
            g_pressed = hit;
            SetHover(hit);
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        else if (!g_overlay)
        {
            ReleaseCapture();
            SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);   // drag the window
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_pressed != HIT_NONE)
        {
            int pressed = g_pressed;
            g_pressed = HIT_NONE;
            ReleaseCapture();
            int hit = HitTest((short)LOWORD(lp), (short)HIWORD(lp));
            SetHover(hit);
            InvalidateRect(hwnd, NULL, FALSE);
            if (hit == pressed)
            {
                PlayClick();
                Activate(hit);
            }
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_edit)
        {
            SetTextColor((HDC)wp, TEXT_COLOR);
            SetBkColor((HDC)wp, g_editColor);
            return (LRESULT)g_editBrush;
        }
        break;
    case WM_CLOSE:
        if (!g_busy) DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show)
{
    g_inst = inst;
    InitCommonControls();

    char exe[MAX_PATH];
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    char *slash = strrchr(exe, '\\');
    if (slash) *slash = 0;
    Join(g_data, exe, "DATA");
    if (!LoadManifest())
    {
        MessageBoxA(NULL, "The DATA folder (DATA\\MANIFEST.TXT) was not found next to SETUP9X.EXE.\n"
                          "Please extract the whole package before running setup.", PRODUCT " Setup", MB_OK | MB_ICONERROR);
        return 1;
    }

    g_bg = Bmp(IDB_BG);
    g_overlayBmp = Bmp(IDB_OVERLAY);
    for (int i = 0; i < ART_BUTTONS; i++)
        for (int k = 0; k < 3; k++) g_states[i][k] = Bmp(IDB_BUTTON0 + 3 * i + k);
    g_maxisHover = Bmp(IDB_MAXIS_HOVER);
    g_maxisGlow = Bmp(IDB_MAXIS_GLOW);
    for (int k = 0; k < 3; k++) g_pill[k] = Bmp(IDB_PILL0 + k);
    g_labelFont = MakeFont("Comic Sans MS", 13, TRUE);
    g_versionFont = MakeFont("Comic Sans MS", 10, FALSE);
    g_titleFont = MakeFont("Comic Sans MS", 20, TRUE);
    g_textFont = MakeFont("Comic Sans MS", 13, FALSE);
    g_pillFont = MakeFont("Comic Sans MS", 17, TRUE);

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = MenuProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconA(inst, MAKEINTRESOURCEA(IDI_SETUP));
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "SeasonsSetup9xMenu";
    RegisterClassA(&wc);

    int x = (GetSystemMetrics(SM_CXSCREEN) - 640) / 2, y = (GetSystemMetrics(SM_CYSCREEN) - 480) / 2;
    g_menu = CreateWindowExA(WS_EX_APPWINDOW, wc.lpszClassName, PRODUCT, WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                             x, y, 640, 480, NULL, NULL, inst, NULL);
    DetectGame(g_game);
    RefreshState();
    ShowWindow(g_menu, show);
    UpdateWindow(g_menu);
    PlayStartup();

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0))
    {
        if (g_overlay && msg.message == WM_KEYDOWN && (msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN))
        {
            CloseOverlay();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}
