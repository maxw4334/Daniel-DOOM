/* Daniel DOOM Alphas: a small Windows launcher for the Doom 0.3 / 0.4 / 0.5 alphas.
   Point it at id's zip (or the unpacked DOOM.WAD), pick a level, press Play. */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "alphadata.h"

#define NBUILD 3
static const int build_ver[NBUILD] = { ALPHA_05, ALPHA_04, ALPHA_03 };
static const wchar_t *build_name[NBUILD] = {
    L"Alpha 0.5  (May 22, 1993)", L"Alpha 0.4  (April 2, 1993)", L"Alpha 0.3  (February 28, 1993)" };
static const wchar_t *build_key[NBUILD] = { L"path05", L"path04", L"path03" };
static const wchar_t *build_dir[NBUILD] = { L"0.5", L"0.4", L"0.3" };
static const wchar_t *build_exe[NBUILD] = { L"daniel-doom-alpha05.exe", L"daniel-doom-alpha04.exe", L"daniel-doom-alpha03.exe" };

enum { ID_BUILD = 100, ID_LEVEL, ID_DISPLAY, ID_BROWSE, ID_PLAY, ID_TIMER };

static HWND hwnd, cb_build, cb_level, cb_display, st_data, st_status;
static wchar_t home[MAX_PATH];          /* folder this launcher is in */
static wchar_t ini[MAX_PATH];
static wchar_t datapath[NBUILD][MAX_PATH];
static char maps[NBUILD][64][9];
static int nmaps[NBUILD];
static HANDLE game_proc;
static wchar_t game_log[MAX_PATH];
static DWORD game_started;

static void status(const wchar_t *s) { SetWindowTextW(st_status, s); }

static unsigned char *slurp(const wchar_t *path, size_t *n)
{
    FILE *f = _wfopen(path, L"rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    unsigned char *b = len > 0 ? malloc(len) : NULL;
    if (b && fread(b, 1, len, f) != (size_t)len) { free(b); b = NULL; }
    fclose(f);
    *n = b ? (size_t)len : 0;
    return b;
}

static int file_exists(const wchar_t *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* Which alpha is in folder dir (ALPHA_NONE if none); fills the map list for it. */
static int scan_folder(const wchar_t *dir, char m[64][9], int *nm)
{
    wchar_t p[MAX_PATH];
    size_t n;
    swprintf(p, MAX_PATH, L"%ls\\DOOM.WAD", dir);
    unsigned char *w = slurp(p, &n);
    if (!w) { *nm = 0; return ALPHA_NONE; }
    int v = alpha_detect(w, n, m, 64, nm);
    free(w);
    return v;
}

static int build_index(int ver) { for (int i = 0; i < NBUILD; i++) if (build_ver[i] == ver) return i; return -1; }

static void refresh(void)
{
    int b = (int)SendMessageW(cb_build, CB_GETCURSEL, 0, 0);
    if (b < 0) b = 0;
    wchar_t buf[MAX_PATH + 64];
    if (datapath[b][0]) swprintf(buf, MAX_PATH + 64, L"%ls", datapath[b]);
    else swprintf(buf, MAX_PATH + 64, L"Not set: press Browse and pick doom0_%c.zip or its DOOM.WAD", build_dir[b][2]);
    SetWindowTextW(st_data, buf);

    wchar_t want[16] = L"";
    GetPrivateProfileStringW(L"launcher", L"level", L"", want, 16, ini);
    SendMessageW(cb_level, CB_RESETCONTENT, 0, 0);
    SendMessageW(cb_level, CB_ADDSTRING, 0, (LPARAM)L"Title screen (normal start)");
    int sel = 0;
    for (int i = 0; i < nmaps[b]; i++) {
        wchar_t w[16];
        swprintf(w, 16, L"%hs", maps[b][i]);
        /* 0.3: E1M4-E1M7 and E1M9 are copies of the empty menu room */
        if (build_ver[b] == ALPHA_03 && strcmp(maps[b][i], "E1M1") && strcmp(maps[b][i], "E1M2")
            && strcmp(maps[b][i], "E1M3") && strcmp(maps[b][i], "E1M8")) continue;
        SendMessageW(cb_level, CB_ADDSTRING, 0, (LPARAM)w);
        if (!wcscmp(w, want)) sel = (int)SendMessageW(cb_level, CB_GETCOUNT, 0, 0) - 1;
    }
    SendMessageW(cb_level, CB_SETCURSEL, sel, 0);
    EnableWindow(cb_level, datapath[b][0] != 0);

    if (!datapath[b][0]) status(L"Press Browse and pick the alpha's zip file (or its DOOM.WAD).");
    else status(L"Ready.");
    EnableWindow(GetDlgItem(hwnd, ID_PLAY), datapath[b][0] && build_exe[b]);
}

static void load_paths(void)
{
    for (int b = 0; b < NBUILD; b++) {
        wchar_t cand[3][MAX_PATH];
        GetPrivateProfileStringW(L"launcher", build_key[b], L"", cand[0], MAX_PATH, ini);
        swprintf(cand[1], MAX_PATH, L"%ls\\alphas\\%ls", home, build_dir[b]);
        swprintf(cand[2], MAX_PATH, L"%ls\\doom0_%c", home, build_dir[b][2]);
        datapath[b][0] = 0;
        nmaps[b] = 0;
        for (int c = 0; c < 3; c++) {
            if (!cand[c][0]) continue;
            int nm;
            if (scan_folder(cand[c], maps[b], &nm) == build_ver[b]) {
                wcscpy(datapath[b], cand[c]);
                nmaps[b] = nm;
                break;
            }
        }
    }
}

/* ---- Browse: a zip is unpacked into alphas\0.x next to the launcher ---- */
typedef struct { wchar_t dir[MAX_PATH]; unsigned char *wad; size_t wadn; int pass; } unzip_ctx;

static int unzip_cb(void *c, const char *name, const unsigned char *d, size_t n)
{
    unzip_ctx *u = c;
    if (u->pass == 0) {                 /* first pass: find the WAD to see which alpha it is */
        if (!_stricmp(name, "DOOM.WAD")) { u->wad = malloc(n); if (u->wad) { memcpy(u->wad, d, n); u->wadn = n; } return 1; }
        return 0;
    }
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%ls\\%hs", u->dir, name);
    FILE *f = _wfopen(p, L"wb");
    if (!f) return -1;
    int ok = fwrite(d, 1, n, f) == n;
    if (fclose(f)) ok = 0;
    return ok ? 0 : -1;
}

static void use_folder(int ver, const wchar_t *dir)
{
    int b = build_index(ver);
    wcscpy(datapath[b], dir);
    scan_folder(dir, maps[b], &nmaps[b]);
    WritePrivateProfileStringW(L"launcher", build_key[b], dir, ini);
    SendMessageW(cb_build, CB_SETCURSEL, b, 0);
    refresh();
}

static void browse(void)
{
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW of = { sizeof of };
    of.hwndOwner = hwnd;
    of.lpstrFilter = L"Doom alpha (doom0_*.zip, DOOM.WAD)\0*.zip;*.wad\0All files\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.lpstrTitle = L"Pick doom0_3.zip, doom0_4.zip or doom0_5.zip (or an alpha's DOOM.WAD)";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&of)) return;

    const wchar_t *ext = wcsrchr(file, L'.');
    if (ext && !_wcsicmp(ext, L".zip")) {
        size_t n;
        unsigned char *z = slurp(file, &n);
        if (!z) { MessageBoxW(hwnd, L"Could not read that file.", L"Daniel DOOM Alphas", MB_ICONERROR); return; }
        unzip_ctx u = { L"", NULL, 0, 0 };
        const char *err = zip_each(z, n, unzip_cb, &u);
        int nm, ver = u.wad ? alpha_detect(u.wad, u.wadn, maps[0], 0, &nm) : ALPHA_NONE;
        free(u.wad);
        if (err || ver == ALPHA_NONE) {
            free(z);
            wchar_t msg[400];
            if (err) swprintf(msg, 400, L"%hs", err);
            else wcscpy(msg, L"That zip doesn't contain a Doom 0.3, 0.4 or 0.5 alpha DOOM.WAD.");
            MessageBoxW(hwnd, msg, L"Daniel DOOM Alphas", MB_ICONERROR);
            return;
        }
        int b = build_index(ver);
        swprintf(u.dir, MAX_PATH, L"%ls\\alphas", home);
        CreateDirectoryW(u.dir, NULL);
        swprintf(u.dir, MAX_PATH, L"%ls\\alphas\\%ls", home, build_dir[b]);
        CreateDirectoryW(u.dir, NULL);
        u.pass = 1;
        status(L"Unpacking...");
        err = zip_each(z, n, unzip_cb, &u);
        free(z);
        if (err) {
            wchar_t msg[MAX_PATH + 200];
            swprintf(msg, MAX_PATH + 200, L"%hs\n\nFolder: %ls", err, u.dir);
            MessageBoxW(hwnd, msg, L"Daniel DOOM Alphas", MB_ICONERROR);
            refresh();
            return;
        }
        use_folder(ver, u.dir);
        return;
    }

    /* a WAD (or anything else): use the folder it is in */
    wchar_t dir[MAX_PATH];
    wcscpy(dir, file);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash) *slash = 0;
    int nm;
    char tmp[64][9];
    int ver = scan_folder(dir, tmp, &nm);
    if (ver == ALPHA_NONE) {
        MessageBoxW(hwnd, L"There's no Doom 0.3, 0.4 or 0.5 alpha DOOM.WAD in that folder.\n\n"
                          L"(Release DOOM.WAD / DOOM2.WAD files are for Daniel DOOM itself, not this launcher.)",
                    L"Daniel DOOM Alphas", MB_ICONERROR);
        return;
    }
    if (ver == ALPHA_04 || ver == ALPHA_03) {
        wchar_t exe[MAX_PATH];
        swprintf(exe, MAX_PATH, L"%ls\\DOOM.EXE", dir);
        if (!file_exists(exe)) {
            MessageBoxW(hwnd, ver == ALPHA_04
                        ? L"Doom 0.4 also needs its DOOM.EXE in the same folder as DOOM.WAD.\n\nThe easiest way: pick doom0_4.zip itself."
                        : L"Doom 0.3 also needs its DOOM.EXE in the same folder as DOOM.WAD.\n\nThe easiest way: pick doom0_3.zip itself.", L"Daniel DOOM Alphas", MB_ICONERROR);
            return;
        }
    }
    use_folder(ver, dir);
}

/* ---- Play ---- */
static void show_log_tail(DWORD code)
{
    size_t n;
    unsigned char *t = slurp(game_log, &n);
    char tail[1500] = "";
    if (t) {
        size_t s = n > sizeof tail - 1 ? n - (sizeof tail - 1) : 0;
        memcpy(tail, t + s, n - s);
        tail[n - s] = 0;
        free(t);
    }
    wchar_t msg[2400];
    swprintf(msg, 2400, L"The game stopped right away (exit code %lu).\n\nLast lines of %ls:\n\n%hs",
             (unsigned long)code, game_log, tail[0] ? tail : "(empty)");
    MessageBoxW(hwnd, msg, L"Daniel DOOM Alphas", MB_ICONWARNING);
}

static void play(void)
{
    int b = (int)SendMessageW(cb_build, CB_GETCURSEL, 0, 0);
    if (b < 0 || !build_exe[b] || !datapath[b][0]) return;
    if (game_proc) { status(L"The game is already running."); return; }

    wchar_t exe[MAX_PATH], cmd[2 * MAX_PATH + 200], level[16] = L"";
    swprintf(exe, MAX_PATH, L"%ls\\%ls", home, build_exe[b]);
    if (!file_exists(exe)) {
        wchar_t msg[MAX_PATH + 100];
        swprintf(msg, MAX_PATH + 100, L"%ls is missing.\nKeep the launcher in the same folder as the game files.", exe);
        MessageBoxW(hwnd, msg, L"Daniel DOOM Alphas", MB_ICONERROR);
        return;
    }
    int li = (int)SendMessageW(cb_level, CB_GETCURSEL, 0, 0);
    if (li > 0) SendMessageW(cb_level, CB_GETLBTEXT, li, (LPARAM)level);
    int full = SendMessageW(cb_display, CB_GETCURSEL, 0, 0) == 0;

    if (build_ver[b] == ALPHA_05)
        swprintf(cmd, sizeof cmd / sizeof *cmd, L"\"%ls\" -path \"%ls\"%ls%ls%ls", exe, datapath[b],
                 full ? L" -fullscreen" : L" -width 1280 -height 800", level[0] ? L" -warp " : L"", level);
    else
        swprintf(cmd, sizeof cmd / sizeof *cmd, L"\"%ls\" --dir \"%ls\"%ls%ls%ls", exe, datapath[b],
                 full ? L" --fullscreen" : L"", level[0] ? L" " : L"", level);

    WritePrivateProfileStringW(L"launcher", L"level", level, ini);
    wchar_t num[8];
    swprintf(num, 8, L"%d", b);
    WritePrivateProfileStringW(L"launcher", L"build", num, ini);
    WritePrivateProfileStringW(L"launcher", L"display", full ? L"fullscreen" : L"window", ini);

    swprintf(game_log, MAX_PATH, L"%ls\\daniel-doom-alpha%ls.log", home, build_ver[b] == ALPHA_05 ? L"05" : build_ver[b] == ALPHA_04 ? L"04" : L"03");
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE log = CreateFileW(game_log, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    STARTUPINFOW si = { sizeof si };
    if (log != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = log;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessW(exe, cmd, NULL, NULL, log != INVALID_HANDLE_VALUE, CREATE_NO_WINDOW, NULL, home, &si, &pi);
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    if (!ok) {
        wchar_t msg[MAX_PATH + 100];
        swprintf(msg, MAX_PATH + 100, L"Windows could not start %ls (error %lu).", exe, (unsigned long)GetLastError());
        MessageBoxW(hwnd, msg, L"Daniel DOOM Alphas", MB_ICONERROR);
        return;
    }
    CloseHandle(pi.hThread);
    game_proc = pi.hProcess;
    game_started = GetTickCount();
    status(L"Running...");
    SetTimer(hwnd, ID_TIMER, 250, NULL);
}

static void check_game(void)
{
    if (!game_proc || WaitForSingleObject(game_proc, 0) != WAIT_OBJECT_0) return;
    DWORD code = 0;
    GetExitCodeProcess(game_proc, &code);
    CloseHandle(game_proc);
    game_proc = NULL;
    KillTimer(hwnd, ID_TIMER);
    if (code != 0 && GetTickCount() - game_started < 15000) show_log_tail(code);
    status(code ? L"The game stopped with an error; see the log file next to the launcher." : L"Ready.");
}

/* ---- window ---- */
static HWND add(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id, HFONT font)
{
    HWND c = CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, hwnd, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    return c;
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == ID_BROWSE) browse();
        else if (LOWORD(wp) == ID_PLAY) play();
        else if (LOWORD(wp) == ID_BUILD && HIWORD(wp) == CBN_SELCHANGE) refresh();
        return 0;
    case WM_TIMER:
        check_game();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    (void)prev; (void)cmdline;
    GetModuleFileNameW(NULL, home, MAX_PATH);
    wchar_t *slash = wcsrchr(home, L'\\');
    if (slash) *slash = 0;
    swprintf(ini, MAX_PATH, L"%ls\\daniel-doom-alphas.ini", home);

    SetProcessDPIAware();
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1));
    wc.lpszClassName = L"DanielDoomAlphas";
    RegisterClassW(&wc);

    HDC dc = GetDC(NULL);
    int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
#define S(v) MulDiv((v), dpi, 96)
    RECT r = { 0, 0, S(560), S(250) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);
    hwnd = CreateWindowW(wc.lpszClassName, L"Daniel DOOM Alphas", style, CW_USEDEFAULT, CW_USEDEFAULT,
                         r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    NONCLIENTMETRICSW ncm = { sizeof ncm };
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
    HFONT font = CreateFontIndirectW(&ncm.lfMessageFont);

    add(L"STATIC", L"Build", 0, S(16), S(20), S(90), S(20), 0, font);
    cb_build = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, S(110), S(16), S(290), S(200), ID_BUILD, font);
    add(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, S(414), S(14), S(130), S(28), ID_BROWSE, font);
    add(L"STATIC", L"Level", 0, S(16), S(60), S(90), S(20), 0, font);
    cb_level = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, S(110), S(56), S(290), S(300), ID_LEVEL, font);
    add(L"STATIC", L"Display", 0, S(16), S(100), S(90), S(20), 0, font);
    cb_display = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, S(110), S(96), S(290), S(200), ID_DISPLAY, font);
    add(L"BUTTON", L"Play", BS_DEFPUSHBUTTON | WS_TABSTOP, S(414), S(92), S(130), S(32), ID_PLAY, font);
    add(L"STATIC", L"Data files", 0, S(16), S(144), S(90), S(20), 0, font);
    st_data = add(L"STATIC", L"", SS_PATHELLIPSIS, S(110), S(144), S(434), S(20), 0, font);
    st_status = add(L"STATIC", L"", 0, S(16), S(190), S(528), S(44), 0, font);

    for (int b = 0; b < NBUILD; b++) SendMessageW(cb_build, CB_ADDSTRING, 0, (LPARAM)build_name[b]);
    SendMessageW(cb_display, CB_ADDSTRING, 0, (LPARAM)L"Fullscreen");
    SendMessageW(cb_display, CB_ADDSTRING, 0, (LPARAM)L"Window");
    wchar_t disp[16];
    GetPrivateProfileStringW(L"launcher", L"display", L"fullscreen", disp, 16, ini);
    SendMessageW(cb_display, CB_SETCURSEL, wcscmp(disp, L"window") ? 0 : 1, 0);

    load_paths();
    int b = GetPrivateProfileIntW(L"launcher", L"build", -1, ini);
    if (b < 0 || b >= NBUILD) { b = 0; for (int i = 0; i < NBUILD; i++) if (datapath[i][0] && build_exe[i]) { b = i; break; } }
    SendMessageW(cb_build, CB_SETCURSEL, b, 0);
    refresh();

    ShowWindow(hwnd, show);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(hwnd, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}
