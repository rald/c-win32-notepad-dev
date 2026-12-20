#define UNICODE
#define _UNICODE
#define _WIN32_IE 0x0500
#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <wchar.h>

#define IDC_EDIT            101
#define IDC_STATUS          102

#define IDM_FILE_NEW        1001
#define IDM_FILE_OPEN       1002
#define IDM_FILE_SAVE       1003
#define IDM_FILE_SAVEAS     1004
#define IDM_FILE_EXIT       1005

#define IDM_EDIT_UNDO       2001
#define IDM_EDIT_CUT        2002
#define IDM_EDIT_COPY       2003
#define IDM_EDIT_PASTE      2004
#define IDM_EDIT_DELETE     2005
#define IDM_EDIT_SELECTALL  2006
#define IDM_EDIT_GOTO       2007

#define IDM_VIEW_LIGHT      3001
#define IDM_VIEW_DARK       3002
#define IDM_VIEW_STATUSBAR  3003

#define IDC_GOTO_EDIT       4001

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

#ifndef CDRF_DODEFAULT
#define CDRF_DODEFAULT 0x00000000
#endif

#ifndef SB_SETBKCOLOR
#define SB_SETBKCOLOR (WM_USER + 1)
#endif

typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);

static HWND   g_hEdit = NULL;
static HWND   g_hStatus = NULL;
static HFONT  g_hFont = NULL;
static HBRUSH g_hEditBrush = NULL;
static HBRUSH g_hStatusBrush = NULL;
static BOOL   g_bDarkTheme = FALSE;
static BOOL   g_bShowStatus = TRUE;
static WCHAR  g_szFilePath[MAX_PATH] = L"";

static COLORREF GetEditBg(void)     { return g_bDarkTheme ? RGB(30, 30, 30)    : RGB(255, 255, 255); }
static COLORREF GetEditFg(void)     { return g_bDarkTheme ? RGB(220, 220, 220) : RGB(20, 20, 20); }
static COLORREF GetStatusBg(void)   { return g_bDarkTheme ? RGB(45, 45, 48)    : RGB(240, 240, 240); }
static COLORREF GetStatusFg(void)   { return g_bDarkTheme ? RGB(200, 200, 200) : RGB(40, 40, 40); }

static void SetAppTitle(HWND hwnd) {
    WCHAR title[MAX_PATH + 48];
    const WCHAR *name = g_szFilePath[0] ? g_szFilePath : L"Untitled";
    BOOL dirty = (BOOL)SendMessageW(g_hEdit, EM_GETMODIFY, 0, 0);
    wsprintfW(title, L"%s%s - Notepad", dirty ? L"*" : L"", name);
    SetWindowTextW(hwnd, title);
}

static void UpdateStatusBar(void) {
    if (!g_hStatus || !g_bShowStatus || !g_hEdit) return;

    DWORD selStart = 0;
    SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&selStart, 0);

    int line = (int)SendMessageW(g_hEdit, EM_LINEFROMCHAR, (WPARAM)selStart, 0);
    int lineStart = (int)SendMessageW(g_hEdit, EM_LINEINDEX, (WPARAM)line, 0);
    if (lineStart < 0) lineStart = 0;
    int col = (int)selStart - lineStart;
    if (col < 0) col = 0;

    WCHAR buf[64];
    wsprintfW(buf, L"  Ln %d, Col %d   |   %s",
              line + 1, col + 1, g_bDarkTheme ? L"Dark" : L"Light");
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)buf);
}

static void ApplyTitlebarDarkMode(HWND hwnd, BOOL dark) {
    HMODULE hDwm = GetModuleHandleW(L"dwmapi.dll");
    BOOL loaded = FALSE;
    if (!hDwm) {
        hDwm = LoadLibraryW(L"dwmapi.dll");
        loaded = (hDwm != NULL);
    }
    if (hDwm) {
        PFN_DwmSetWindowAttribute pfn =
            (PFN_DwmSetWindowAttribute)GetProcAddress(hDwm, "DwmSetWindowAttribute");
        if (pfn) {
            BOOL val = dark ? TRUE : FALSE;
            pfn(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &val, sizeof(val));
        }
        if (loaded) FreeLibrary(hDwm);
    }
}

static void RebuildThemeBrushes(void) {
    if (g_hEditBrush)   { DeleteObject(g_hEditBrush);   g_hEditBrush = NULL; }
    if (g_hStatusBrush) { DeleteObject(g_hStatusBrush); g_hStatusBrush = NULL; }

    g_hEditBrush   = CreateSolidBrush(GetEditBg());
    g_hStatusBrush = CreateSolidBrush(GetStatusBg());
}

static void SyncMenuChecks(HWND hwnd) {
    HMENU hMenu = GetMenu(hwnd);
    if (!hMenu) return;

    CheckMenuRadioItem(hMenu, IDM_VIEW_LIGHT, IDM_VIEW_DARK,
                       g_bDarkTheme ? IDM_VIEW_DARK : IDM_VIEW_LIGHT,
                       MF_BYCOMMAND);
    CheckMenuItem(hMenu, IDM_VIEW_STATUSBAR,
                  MF_BYCOMMAND | (g_bShowStatus ? MF_CHECKED : MF_UNCHECKED));
}

static void ApplyTheme(HWND hwnd, BOOL dark) {
    g_bDarkTheme = dark;
    RebuildThemeBrushes();
    ApplyTitlebarDarkMode(hwnd, dark);
    SyncMenuChecks(hwnd);

    if (g_hEdit) {
        InvalidateRect(g_hEdit, NULL, TRUE);
    }
    if (g_hStatus) {
        SendMessageW(g_hStatus, SB_SETBKCOLOR, 0, (LPARAM)GetStatusBg());
        InvalidateRect(g_hStatus, NULL, TRUE);
    }
    UpdateStatusBar();
    DrawMenuBar(hwnd);
}

static void LayoutControls(HWND hwnd, int w, int h) {
    (void)hwnd;
    int statusH = 0;
    if (g_hStatus && g_bShowStatus) {
        ShowWindow(g_hStatus, SW_SHOW);
        SendMessageW(g_hStatus, WM_SIZE, 0, 0);
        RECT rcStatus = {0};
        GetWindowRect(g_hStatus, &rcStatus);
        statusH = rcStatus.bottom - rcStatus.top;
    } else if (g_hStatus) {
        ShowWindow(g_hStatus, SW_HIDE);
    }

    if (g_hEdit) {
        int editH = (h - statusH > 0) ? (h - statusH) : 0;
        MoveWindow(g_hEdit, 0, 0, w, editH, TRUE);
    }
}

static WCHAR *NormalizeNewlinesToCRLF(const WCHAR *src, int len, int *outLen) {
    int extra = 0;
    for (int i = 0; i < len; i++) {
        if (src[i] == L'\n' && (i == 0 || src[i - 1] != L'\r')) {
            extra++;
        } else if (src[i] == L'\r' && (i + 1 >= len || src[i + 1] != L'\n')) {
            extra++;
        }
    }

    int dstLen = len + extra;
    WCHAR *dst = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (size_t)(dstLen + 1) * sizeof(WCHAR));
    if (!dst) return NULL;

    int j = 0;
    for (int i = 0; i < len; i++) {
        if (src[i] == L'\r') {
            dst[j++] = L'\r';
            dst[j++] = L'\n';
            if (i + 1 < len && src[i + 1] == L'\n') {
                i++;
            }
        } else if (src[i] == L'\n') {
            dst[j++] = L'\r';
            dst[j++] = L'\n';
        } else {
            dst[j++] = src[i];
        }
    }
    dst[j] = L'\0';
    if (outLen) *outLen = j;
    return dst;
}

static BOOL LoadFileToEdit(HWND hwnd, LPCWSTR path) {
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return FALSE;

    DWORD size = GetFileSize(hFile, NULL);
    if (size == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return FALSE;
    }

    char *raw = (char *)HeapAlloc(GetProcessHeap(), 0, (size_t)size + 3);
    if (!raw) {
        CloseHandle(hFile);
        return FALSE;
    }

    DWORD read = 0;
    if (!ReadFile(hFile, raw, size, &read, NULL)) {
        HeapFree(GetProcessHeap(), 0, raw);
        CloseHandle(hFile);
        return FALSE;
    }
    raw[read] = '\0';
    raw[read + 1] = '\0';
    CloseHandle(hFile);

    WCHAR *wbuf = NULL;
    int wlen = 0;

    if (read >= 2 && (unsigned char)raw[0] == 0xFF && (unsigned char)raw[1] == 0xFE) {
        /* UTF-16 LE BOM */
        int charCount = (int)((read - 2) / 2);
        wbuf = NormalizeNewlinesToCRLF((const WCHAR *)(raw + 2), charCount, &wlen);
    } else if (read >= 3 && (unsigned char)raw[0] == 0xEF &&
               (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        /* UTF-8 BOM */
        const char *body = raw + 3;
        DWORD bodyLen = read - 3;
        int rawWLen = MultiByteToWideChar(CP_UTF8, 0, body, (int)bodyLen, NULL, 0);
        WCHAR *tmp = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (size_t)(rawWLen + 1) * sizeof(WCHAR));
        if (tmp) {
            MultiByteToWideChar(CP_UTF8, 0, body, (int)bodyLen, tmp, rawWLen);
            tmp[rawWLen] = L'\0';
            wbuf = NormalizeNewlinesToCRLF(tmp, rawWLen, &wlen);
            HeapFree(GetProcessHeap(), 0, tmp);
        }
    } else {
        /* UTF-8 (fallback to ANSI if invalid UTF-8) */
        int rawWLen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw, (int)read, NULL, 0);
        UINT codePage = (rawWLen > 0 || read == 0) ? CP_UTF8 : CP_ACP;
        DWORD flags = (codePage == CP_UTF8) ? MB_ERR_INVALID_CHARS : 0;
        rawWLen = MultiByteToWideChar(codePage, flags, raw, (int)read, NULL, 0);
        WCHAR *tmp = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (size_t)(rawWLen + 1) * sizeof(WCHAR));
        if (tmp) {
            MultiByteToWideChar(codePage, flags, raw, (int)read, tmp, rawWLen);
            tmp[rawWLen] = L'\0';
            wbuf = NormalizeNewlinesToCRLF(tmp, rawWLen, &wlen);
            HeapFree(GetProcessHeap(), 0, tmp);
        }
    }

    HeapFree(GetProcessHeap(), 0, raw);
    if (!wbuf) return FALSE;

    SetWindowTextW(g_hEdit, wbuf);
    SendMessageW(g_hEdit, EM_SETMODIFY, FALSE, 0);

    HeapFree(GetProcessHeap(), 0, wbuf);

    lstrcpynW(g_szFilePath, path, MAX_PATH);
    SetAppTitle(hwnd);
    UpdateStatusBar();
    return TRUE;
}

static BOOL SaveEditToFile(HWND hwnd, LPCWSTR path) {
    int wlen = GetWindowTextLengthW(g_hEdit);
    WCHAR *wbuf = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (size_t)(wlen + 1) * sizeof(WCHAR));
    if (!wbuf) return FALSE;

    GetWindowTextW(g_hEdit, wbuf, wlen + 1);

    int u8len = WideCharToMultiByte(CP_UTF8, 0, wbuf, wlen, NULL, 0, NULL, NULL);
    char *u8buf = (char *)HeapAlloc(GetProcessHeap(), 0, (size_t)u8len + 1);
    if (!u8buf) {
        HeapFree(GetProcessHeap(), 0, wbuf);
        return FALSE;
    }

    WideCharToMultiByte(CP_UTF8, 0, wbuf, wlen, u8buf, u8len, NULL, NULL);
    u8buf[u8len] = '\0';

    HANDLE hFile = CreateFileW(path, GENERIC_WRITE, 0, NULL,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        HeapFree(GetProcessHeap(), 0, u8buf);
        HeapFree(GetProcessHeap(), 0, wbuf);
        return FALSE;
    }

    DWORD written = 0;
    BOOL ok = WriteFile(hFile, u8buf, (DWORD)u8len, &written, NULL);
    CloseHandle(hFile);

    HeapFree(GetProcessHeap(), 0, u8buf);
    HeapFree(GetProcessHeap(), 0, wbuf);

    if (ok) {
        SendMessageW(g_hEdit, EM_SETMODIFY, FALSE, 0);
        lstrcpynW(g_szFilePath, path, MAX_PATH);
        SetAppTitle(hwnd);
    }
    return ok;
}

static BOOL PromptOpen(HWND hwnd) {
    WCHAR path[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {0};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;

    if (GetOpenFileNameW(&ofn)) {
        if (!LoadFileToEdit(hwnd, path)) {
            MessageBoxW(hwnd, L"Failed to open file.", L"Error", MB_ICONERROR);
            return FALSE;
        }
        return TRUE;
    }
    return FALSE;
}

static BOOL PromptSaveAs(HWND hwnd) {
    WCHAR path[MAX_PATH] = L"";
    lstrcpynW(path, g_szFilePath, MAX_PATH);

    OPENFILENAMEW ofn = {0};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.lpstrDefExt = L"txt";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT;

    if (GetSaveFileNameW(&ofn)) {
        if (!SaveEditToFile(hwnd, path)) {
            MessageBoxW(hwnd, L"Failed to save file.", L"Error", MB_ICONERROR);
            return FALSE;
        }
        return TRUE;
    }
    return FALSE;
}

static BOOL SaveCurrentFile(HWND hwnd) {
    if (g_szFilePath[0]) {
        if (!SaveEditToFile(hwnd, g_szFilePath)) {
            MessageBoxW(hwnd, L"Failed to save file.", L"Error", MB_ICONERROR);
            return FALSE;
        }
        return TRUE;
    }
    return PromptSaveAs(hwnd);
}

static BOOL ConfirmDiscardChanges(HWND hwnd) {
    if (!SendMessageW(g_hEdit, EM_GETMODIFY, 0, 0)) return TRUE;

    int res = MessageBoxW(hwnd, L"Save changes before continuing?",
                          L"Notepad", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (res == IDYES) {
        return SaveCurrentFile(hwnd);
    }
    return (res == IDNO);
}

static void GoToLineCol(int targetLine1, int targetCol1) {
    int lineCount = (int)SendMessageW(g_hEdit, EM_GETLINECOUNT, 0, 0);
    if (lineCount < 1) return;

    if (targetLine1 < 1) targetLine1 = 1;
    if (targetLine1 > lineCount) targetLine1 = lineCount;

    int lineIdx = targetLine1 - 1;
    int lineStart = (int)SendMessageW(g_hEdit, EM_LINEINDEX, (WPARAM)lineIdx, 0);
    if (lineStart < 0) lineStart = 0;
    int lineLen = (int)SendMessageW(g_hEdit, EM_LINELENGTH, (WPARAM)lineStart, 0);

    int colIdx = (targetCol1 > 0) ? (targetCol1 - 1) : 0;
    if (colIdx > lineLen) colIdx = lineLen;

    int pos = lineStart + colIdx;
    SendMessageW(g_hEdit, EM_SETSEL, (WPARAM)pos, (LPARAM)pos);
    SendMessageW(g_hEdit, EM_SCROLLCARET, 0, 0);
    SetFocus(g_hEdit);
    UpdateStatusBar();
}

static void ParseLineColInput(LPCWSTR text, int *outLine, int *outCol) {
    *outLine = 1;
    *outCol = 1;

    while (*text == L' ' || *text == L'\t') text++;
    if (!*text) return;

    int line = 0;
    while (*text >= L'0' && *text <= L'9') {
        line = line * 10 + (*text - L'0');
        text++;
    }
    if (line < 1) line = 1;
    *outLine = line;

    while (*text == L' ' || *text == L'\t') text++;
    if (*text == L':' || *text == L',') {
        text++;
        while (*text == L' ' || *text == L'\t') text++;
        int col = 0;
        while (*text >= L'0' && *text <= L'9') {
            col = col * 10 + (*text - L'0');
            text++;
        }
        if (col < 1) col = 1;
        *outCol = col;
    }
}

/* In-memory DLGTEMPLATE helper for Go To Line:Column */
static void AppendDlgWord(BYTE **p, WORD v) {
    *(WORD *)(*p) = v;
    *p += sizeof(WORD);
}

static void AppendDlgStr(BYTE **p, LPCWSTR s) {
    int len = lstrlenW(s) + 1;
    memcpy(*p, s, (size_t)len * sizeof(WCHAR));
    *p += (size_t)len * sizeof(WCHAR);
}

static void AlignDlgDword(BYTE **p) {
    ULONG_PTR addr = (ULONG_PTR)(*p);
    ULONG_PTR aligned = (addr + 3u) & ~3u;
    *p = (BYTE *)aligned;
}

static INT_PTR CALLBACK GoToDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    (void)lParam;
    switch (msg) {
        case WM_INITDIALOG: {
            DWORD selStart = 0;
            SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&selStart, 0);
            int line = (int)SendMessageW(g_hEdit, EM_LINEFROMCHAR, (WPARAM)selStart, 0) + 1;
            int lineStart = (int)SendMessageW(g_hEdit, EM_LINEINDEX, (WPARAM)(line - 1), 0);
            if (lineStart < 0) lineStart = 0;
            int col = (int)selStart - lineStart + 1;
            if (col < 1) col = 1;

            WCHAR init[32];
            wsprintfW(init, L"%d:%d", line, col);
            SetDlgItemTextW(hDlg, IDC_GOTO_EDIT, init);
            SendDlgItemMessageW(hDlg, IDC_GOTO_EDIT, EM_SETSEL, 0, -1);
            SetFocus(GetDlgItem(hDlg, IDC_GOTO_EDIT));
            return FALSE;
        }
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDOK: {
                    WCHAR buf[64] = L"";
                    GetDlgItemTextW(hDlg, IDC_GOTO_EDIT, buf, 64);
                    int line = 1, col = 1;
                    ParseLineColInput(buf, &line, &col);
                    GoToLineCol(line, col);
                    EndDialog(hDlg, IDOK);
                    return TRUE;
                }
                case IDCANCEL:
                    EndDialog(hDlg, IDCANCEL);
                    return TRUE;
            }
            break;
    }
    return FALSE;
}

static void ShowGoToDialog(HWND hwnd) {
    BYTE buf[512] = {0};
    BYTE *p = buf;

    DLGTEMPLATE *dt = (DLGTEMPLATE *)p;
    dt->style = DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_SETFONT;
    dt->cdit = 4;
    dt->x = 0; dt->y = 0; dt->cx = 175; dt->cy = 68;
    p += sizeof(DLGTEMPLATE);

    AppendDlgWord(&p, 0);               /* menu */
    AppendDlgWord(&p, 0);               /* class */
    AppendDlgStr(&p, L"Go To Line:Column");
    AppendDlgWord(&p, 9);               /* font size */
    AppendDlgStr(&p, L"Segoe UI");

    /* Label */
    AlignDlgDword(&p);
    DLGITEMTEMPLATE *it = (DLGITEMTEMPLATE *)p;
    it->style = WS_CHILD | WS_VISIBLE | SS_LEFT;
    it->x = 8; it->y = 8; it->cx = 159; it->cy = 12;
    it->id = (WORD)-1;
    p += sizeof(DLGITEMTEMPLATE);
    AppendDlgWord(&p, 0xFFFF); AppendDlgWord(&p, 0x0082); /* STATIC */
    AppendDlgStr(&p, L"Line or Line:Column (e.g. 12 or 12:4):");
    AppendDlgWord(&p, 0);

    /* Edit */
    AlignDlgDword(&p);
    it = (DLGITEMTEMPLATE *)p;
    it->style = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL;
    it->x = 8; it->y = 22; it->cx = 159; it->cy = 14;
    it->id = IDC_GOTO_EDIT;
    p += sizeof(DLGITEMTEMPLATE);
    AppendDlgWord(&p, 0xFFFF); AppendDlgWord(&p, 0x0081); /* EDIT */
    AppendDlgStr(&p, L"");
    AppendDlgWord(&p, 0);

    /* OK */
    AlignDlgDword(&p);
    it = (DLGITEMTEMPLATE *)p;
    it->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON;
    it->x = 64; it->y = 44; it->cx = 50; it->cy = 14;
    it->id = IDOK;
    p += sizeof(DLGITEMTEMPLATE);
    AppendDlgWord(&p, 0xFFFF); AppendDlgWord(&p, 0x0080); /* BUTTON */
    AppendDlgStr(&p, L"Go To");
    AppendDlgWord(&p, 0);

    /* Cancel */
    AlignDlgDword(&p);
    it = (DLGITEMTEMPLATE *)p;
    it->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
    it->x = 118; it->y = 44; it->cx = 49; it->cy = 14;
    it->id = IDCANCEL;
    p += sizeof(DLGITEMTEMPLATE);
    AppendDlgWord(&p, 0xFFFF); AppendDlgWord(&p, 0x0080); /* BUTTON */
    AppendDlgStr(&p, L"Cancel");
    AppendDlgWord(&p, 0);

    DialogBoxIndirectParamW(GetModuleHandleW(NULL), (LPCDLGTEMPLATE)buf,
                            hwnd, (DLGPROC)GoToDlgProc, 0);
}

static HMENU BuildMenu(void) {
    HMENU hBar = CreateMenu();

    HMENU hFile = CreatePopupMenu();
    AppendMenuW(hFile, MF_STRING, IDM_FILE_NEW,    L"&New\tCtrl+N");
    AppendMenuW(hFile, MF_STRING, IDM_FILE_OPEN,   L"&Open...\tCtrl+O");
    AppendMenuW(hFile, MF_STRING, IDM_FILE_SAVE,   L"&Save\tCtrl+S");
    AppendMenuW(hFile, MF_STRING, IDM_FILE_SAVEAS, L"Save &As...");
    AppendMenuW(hFile, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hFile, MF_STRING, IDM_FILE_EXIT,   L"E&xit");

    HMENU hEdit = CreatePopupMenu();
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_UNDO,      L"&Undo\tCtrl+Z");
    AppendMenuW(hEdit, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_CUT,       L"Cu&t\tCtrl+X");
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_COPY,      L"&Copy\tCtrl+C");
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_PASTE,     L"&Paste\tCtrl+V");
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_DELETE,    L"De&lete\tDel");
    AppendMenuW(hEdit, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_SELECTALL, L"Select &All\tCtrl+A");
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_GOTO,      L"&Go To Line:Column...\tCtrl+G");

    HMENU hView = CreatePopupMenu();
    AppendMenuW(hView, MF_STRING, IDM_VIEW_LIGHT,     L"&Light Theme");
    AppendMenuW(hView, MF_STRING, IDM_VIEW_DARK,      L"&Dark Theme");
    AppendMenuW(hView, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hView, MF_STRING, IDM_VIEW_STATUSBAR, L"&Status Bar");

    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hFile, L"&File");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hEdit, L"&Edit");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hView, L"&View");
    return hBar;
}

static HACCEL BuildAccelerators(void) {
    ACCEL accels[] = {
        { FCONTROL | FVIRTKEY, 'N', IDM_FILE_NEW },
        { FCONTROL | FVIRTKEY, 'O', IDM_FILE_OPEN },
        { FCONTROL | FVIRTKEY, 'S', IDM_FILE_SAVE },
        { FCONTROL | FVIRTKEY, 'Z', IDM_EDIT_UNDO },
        { FCONTROL | FVIRTKEY, 'X', IDM_EDIT_CUT },
        { FCONTROL | FVIRTKEY, 'C', IDM_EDIT_COPY },
        { FCONTROL | FVIRTKEY, 'V', IDM_EDIT_PASTE },
        { FCONTROL | FVIRTKEY, 'A', IDM_EDIT_SELECTALL },
        { FCONTROL | FVIRTKEY, 'G', IDM_EDIT_GOTO },
    };
    return CreateAcceleratorTableW(accels, (int)(sizeof(accels) / sizeof(accels[0])));
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            INITCOMMONCONTROLSEX icc;
            icc.dwSize = sizeof(icc);
            icc.dwICC = ICC_BAR_CLASSES;
            InitCommonControlsEx(&icc);

            SetMenu(hwnd, BuildMenu());

            g_hEdit = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL |
                ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_NOHIDESEL,
                0, 0, 0, 0,
                hwnd, (HMENU)IDC_EDIT, GetModuleHandleW(NULL), NULL
            );

            g_hStatus = CreateWindowExW(
                0, STATUSCLASSNAMEW, NULL,
                WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                0, 0, 0, 0,
                hwnd, (HMENU)IDC_STATUS, GetModuleHandleW(NULL), NULL
            );

            g_hFont = CreateFontW(
                -16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas"
            );
            if (g_hFont) {
                SendMessageW(g_hEdit, WM_SETFONT, (WPARAM)g_hFont, TRUE);
            }

            ApplyTheme(hwnd, FALSE);
            SetAppTitle(hwnd);
            return 0;
        }

        case WM_SIZE: {
            int w = LOWORD(lParam);
            int h = HIWORD(lParam);
            LayoutControls(hwnd, w, h);
            return 0;
        }

        case WM_SETFOCUS:
            if (g_hEdit) SetFocus(g_hEdit);
            return 0;

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            HWND hCtrl = (HWND)lParam;
            HDC hdc = (HDC)wParam;
            if (hCtrl == g_hEdit) {
                SetTextColor(hdc, GetEditFg());
                SetBkColor(hdc, GetEditBg());
                return (LRESULT)g_hEditBrush;
            }
            if (hCtrl == g_hStatus) {
                SetTextColor(hdc, GetStatusFg());
                SetBkColor(hdc, GetStatusBg());
                return (LRESULT)g_hStatusBrush;
            }
            break;
        }

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDC_EDIT:
                    if (HIWORD(wParam) == EN_CHANGE) {
                        SetAppTitle(hwnd);
                        UpdateStatusBar();
                    }
                    break;

                /* File */
                case IDM_FILE_NEW:
                    if (ConfirmDiscardChanges(hwnd)) {
                        SetWindowTextW(g_hEdit, L"");
                        SendMessageW(g_hEdit, EM_SETMODIFY, FALSE, 0);
                        g_szFilePath[0] = L'\0';
                        SetAppTitle(hwnd);
                        UpdateStatusBar();
                    }
                    break;
                case IDM_FILE_OPEN:
                    if (ConfirmDiscardChanges(hwnd)) {
                        PromptOpen(hwnd);
                    }
                    break;
                case IDM_FILE_SAVE:
                    SaveCurrentFile(hwnd);
                    break;
                case IDM_FILE_SAVEAS:
                    PromptSaveAs(hwnd);
                    break;
                case IDM_FILE_EXIT:
                    SendMessageW(hwnd, WM_CLOSE, 0, 0);
                    break;

                /* Edit */
                case IDM_EDIT_UNDO:
                    SendMessageW(g_hEdit, WM_UNDO, 0, 0);
                    UpdateStatusBar();
                    break;
                case IDM_EDIT_CUT:
                    SendMessageW(g_hEdit, WM_CUT, 0, 0);
                    break;
                case IDM_EDIT_COPY:
                    SendMessageW(g_hEdit, WM_COPY, 0, 0);
                    break;
                case IDM_EDIT_PASTE:
                    SendMessageW(g_hEdit, WM_PASTE, 0, 0);
                    break;
                case IDM_EDIT_DELETE:
                    SendMessageW(g_hEdit, WM_CLEAR, 0, 0);
                    break;
                case IDM_EDIT_SELECTALL:
                    SendMessageW(g_hEdit, EM_SETSEL, 0, -1);
                    UpdateStatusBar();
                    break;
                case IDM_EDIT_GOTO:
                    ShowGoToDialog(hwnd);
                    break;

                /* View */
                case IDM_VIEW_LIGHT:
                    ApplyTheme(hwnd, FALSE);
                    break;
                case IDM_VIEW_DARK:
                    ApplyTheme(hwnd, TRUE);
                    break;
                case IDM_VIEW_STATUSBAR: {
                    g_bShowStatus = !g_bShowStatus;
                    SyncMenuChecks(hwnd);
                    RECT rc = {0};
                    GetClientRect(hwnd, &rc);
                    LayoutControls(hwnd, rc.right - rc.left, rc.bottom - rc.top);
                    UpdateStatusBar();
                    break;
                }
            }
            return 0;

        case WM_NOTIFY: {
            LPNMHDR nm = (LPNMHDR)lParam;
            if (nm && nm->idFrom == IDC_STATUS && nm->code == (UINT)NM_CUSTOMDRAW) {
                LPNMCUSTOMDRAW cd = (LPNMCUSTOMDRAW)lParam;
                SetTextColor(cd->hdc, GetStatusFg());
                SetBkColor(cd->hdc, GetStatusBg());
                return CDRF_DODEFAULT;
            }
            break;
        }

        case WM_CLOSE:
            if (!ConfirmDiscardChanges(hwnd)) return 0;
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (g_hEditBrush)   DeleteObject(g_hEditBrush);
            if (g_hStatusBrush) DeleteObject(g_hStatusBrush);
            if (g_hFont)        DeleteObject(g_hFont);
            PostQuitMessage(0);
            return 0;
    }

    LRESULT res = DefWindowProcW(hwnd, msg, wParam, lParam);
    if (msg == WM_LBUTTONUP || msg == WM_KEYUP) {
        UpdateStatusBar();
    }
    return res;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR lpCmd, int nShow) {
    (void)hPrev;
    (void)lpCmd;

    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_IBEAM);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"MinNotepadClass";

    if (!RegisterClassExW(&wc)) return 1;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Notepad",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 800, 600,
        NULL, NULL, hInst, NULL
    );
    if (!hwnd) return 1;

    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    HACCEL hAccel = BuildAccelerators();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!hAccel || !TranslateAcceleratorW(hwnd, hAccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (hAccel) DestroyAcceleratorTable(hAccel);
    return (int)msg.wParam;
}

#if defined(__MINGW32__) && !defined(__MINGW64_VERSION_MAJOR)
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow) {
    (void)lpCmd;
    return wWinMain(hInst, hPrev, GetCommandLineW(), nShow);
}
#endif
