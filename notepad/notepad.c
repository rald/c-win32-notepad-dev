#define UNICODE
#define _UNICODE
#define _WIN32_IE 0x0500
#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shellapi.h>
#include <wchar.h>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
typedef HRESULT (WINAPI *PFN_SetWindowTheme)(HWND, LPCWSTR, LPCWSTR);

#define IDC_EDIT            101
#define IDC_STATUS          102

#define IDM_FILE_NEW        1001
#define IDM_FILE_OPEN       1002
#define IDM_FILE_SAVE       1003
#define IDM_FILE_SAVEAS     1004
#define IDM_FILE_EXIT       1005

#define IDM_EDIT_UNDO       2001
#define IDM_EDIT_REDO       2008
#define IDM_EDIT_CUT        2002
#define IDM_EDIT_COPY       2003
#define IDM_EDIT_PASTE      2004
#define IDM_EDIT_DELETE     2005
#define IDM_EDIT_SELECTALL  2006
#define IDM_EDIT_GOTO       2007

#define IDM_VIEW_STATUSBAR  3003
#define IDM_VIEW_WORDWRAP   3004

#define IDC_GOTO_EDIT       4001

#define UNDO_STACK_CAP      256

typedef struct {
    WCHAR *text;
    DWORD  selStart;
    DWORD  selEnd;
} TextSnapshot;

static HWND         g_hEdit = NULL;
static HWND         g_hStatus = NULL;
static HFONT        g_hFont = NULL;
static BOOL         g_bShowStatus = TRUE;
static BOOL         g_bWordWrap = FALSE;
static WCHAR        g_szFilePath[MAX_PATH] = L"";
static WCHAR        g_szInitialDir[MAX_PATH] = L"";

static TextSnapshot g_undoStack[UNDO_STACK_CAP];
static int          g_undoCount = 0;
static TextSnapshot g_redoStack[UNDO_STACK_CAP];
static int          g_redoCount = 0;
static TextSnapshot g_currentSnap = {NULL, 0, 0};
static BOOL         g_bApplyingHistory = FALSE;
static WNDPROC      g_origEditProc = NULL;

static void UpdateStatusBar(void);
static BOOL LoadFileToEdit(HWND hwnd, LPCWSTR path);
static void LayoutControls(HWND hwnd, int w, int h);
static LRESULT CALLBACK EditSubclassProc(HWND hEdit, UINT msg, WPARAM wParam, LPARAM lParam);
static void ApplyLightThemeRecursive(HWND hwnd);

static void SetDwmLightMode(HWND hwnd) {
    if (!hwnd) return;
    HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
    if (!hDwm) return;
    PFN_DwmSetWindowAttribute pfnSetAttr =
        (PFN_DwmSetWindowAttribute)GetProcAddress(hDwm, "DwmSetWindowAttribute");
    if (pfnSetAttr) {
        BOOL dark = FALSE;
        pfnSetAttr(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    }
    FreeLibrary(hDwm);
}

static void SetExplorerTheme(HWND hwnd) {
    if (!hwnd) return;
    HMODULE hTheme = LoadLibraryW(L"uxtheme.dll");
    if (!hTheme) return;
    PFN_SetWindowTheme pfnSetTheme =
        (PFN_SetWindowTheme)GetProcAddress(hTheme, "SetWindowTheme");
    if (pfnSetTheme) {
        pfnSetTheme(hwnd, L"Explorer", NULL);
    }
    FreeLibrary(hTheme);
}

static void ApplyLightThemeToWindow(HWND hwnd) {
    if (!hwnd) return;
    SetDwmLightMode(hwnd);
    SetExplorerTheme(hwnd);
}

static void ApplyLightThemeRecursive(HWND hwnd) {
    if (!hwnd) return;
    ApplyLightThemeToWindow(hwnd);
    HWND child = GetWindow(hwnd, GW_CHILD);
    while (child) {
        ApplyLightThemeRecursive(child);
        child = GetWindow(child, GW_HWNDNEXT);
    }
}

static UINT_PTR CALLBACK LightFileDialogHook(HWND hdlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    (void)wParam;
    (void)lParam;
    switch (msg) {
        case WM_INITDIALOG: {
            HWND parent = GetParent(hdlg);
            ApplyLightThemeRecursive(parent ? parent : hdlg);
            ApplyLightThemeRecursive(hdlg);
            break;
        }
        case WM_SHOWWINDOW:
            ApplyLightThemeRecursive(hdlg);
            break;
    }
    return 0;
}

static void EnsureInitialDir(void) {
    if (g_szInitialDir[0] == L'\0') {
        DWORD len = GetCurrentDirectoryW(MAX_PATH, g_szInitialDir);
        if (len == 0 || len >= MAX_PATH) {
            lstrcpynW(g_szInitialDir, L".", MAX_PATH);
        }
    }
}

static void FreeSnapshot(TextSnapshot *snap) {
    if (!snap) return;
    if (snap->text) {
        HeapFree(GetProcessHeap(), 0, snap->text);
        snap->text = NULL;
    }
    snap->selStart = 0;
    snap->selEnd = 0;
}

static void ClearSnapshotArray(TextSnapshot *arr, int *count) {
    for (int i = 0; i < *count; i++) {
        FreeSnapshot(&arr[i]);
    }
    *count = 0;
}

static BOOL CaptureEditSnapshot(TextSnapshot *out) {
    if (!g_hEdit || !out) return FALSE;
    int len = GetWindowTextLengthW(g_hEdit);
    if (len < 0) len = 0;

    WCHAR *buf = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (size_t)(len + 1) * sizeof(WCHAR));
    if (!buf) return FALSE;

    if (len > 0) {
        GetWindowTextW(g_hEdit, buf, len + 1);
    } else {
        buf[0] = L'\0';
    }

    DWORD selStart = 0, selEnd = 0;
    SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&selStart, (LPARAM)&selEnd);

    FreeSnapshot(out);
    out->text = buf;
    out->selStart = selStart;
    out->selEnd = selEnd;
    return TRUE;
}

static void PushSnapshot(TextSnapshot *arr, int *count, TextSnapshot snap) {
    if (*count >= UNDO_STACK_CAP) {
        FreeSnapshot(&arr[0]);
        memmove(&arr[0], &arr[1], (size_t)(UNDO_STACK_CAP - 1) * sizeof(TextSnapshot));
        *count = UNDO_STACK_CAP - 1;
    }
    arr[(*count)++] = snap;
}

static BOOL SnapshotsEqualText(const TextSnapshot *a, const TextSnapshot *b) {
    const WCHAR *sa = (a && a->text) ? a->text : L"";
    const WCHAR *sb = (b && b->text) ? b->text : L"";
    return wcscmp(sa, sb) == 0;
}

static void ResetHistoryToCurrentEdit(void) {
    ClearSnapshotArray(g_undoStack, &g_undoCount);
    ClearSnapshotArray(g_redoStack, &g_redoCount);
    FreeSnapshot(&g_currentSnap);
    CaptureEditSnapshot(&g_currentSnap);
}

static void SyncMenuState(HWND hwnd) {
    HMENU hMenu = GetMenu(hwnd);
    if (!hMenu) return;

    CheckMenuItem(hMenu, IDM_VIEW_STATUSBAR,
                  MF_BYCOMMAND | (g_bShowStatus ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_WORDWRAP,
                  MF_BYCOMMAND | (g_bWordWrap ? MF_CHECKED : MF_UNCHECKED));

    EnableMenuItem(hMenu, IDM_EDIT_UNDO,
                   MF_BYCOMMAND | (g_undoCount > 0 ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(hMenu, IDM_EDIT_REDO,
                   MF_BYCOMMAND | (g_redoCount > 0 ? MF_ENABLED : MF_GRAYED));
}

static void RecreateEditControl(HWND hwnd, BOOL wrap) {
    if (!hwnd) return;

    int len = g_hEdit ? GetWindowTextLengthW(g_hEdit) : 0;
    if (len < 0) len = 0;

    WCHAR *text = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (size_t)(len + 1) * sizeof(WCHAR));
    if (!text) return;
    if (len > 0 && g_hEdit) {
        GetWindowTextW(g_hEdit, text, len + 1);
    } else {
        text[0] = L'\0';
    }

    DWORD selStart = 0, selEnd = 0;
    BOOL modified = FALSE;
    if (g_hEdit) {
        SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&selStart, (LPARAM)&selEnd);
        modified = (BOOL)SendMessageW(g_hEdit, EM_GETMODIFY, 0, 0);
        DestroyWindow(g_hEdit);
        g_hEdit = NULL;
    }

    DWORD style = WS_CHILD | WS_VISIBLE | WS_VSCROLL |
                  ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL;
    if (!wrap) {
        style |= WS_HSCROLL | ES_AUTOHSCROLL;
    }

    g_hEdit = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", L"",
        style,
        0, 0, 0, 0,
        hwnd, (HMENU)IDC_EDIT, GetModuleHandleW(NULL), NULL
    );

    if (g_hEdit) {
        g_origEditProc = (WNDPROC)SetWindowLongPtrW(g_hEdit, GWLP_WNDPROC, (LONG_PTR)EditSubclassProc);
        if (g_hFont) {
            SendMessageW(g_hEdit, WM_SETFONT, (WPARAM)g_hFont, FALSE);
        }

        g_bApplyingHistory = TRUE;
        SetWindowTextW(g_hEdit, text);
        int newLen = GetWindowTextLengthW(g_hEdit);
        if ((int)selEnd > newLen) selEnd = (DWORD)newLen;
        if ((int)selStart > newLen) selStart = (DWORD)newLen;
        SendMessageW(g_hEdit, EM_SETSEL, (WPARAM)selStart, (LPARAM)selEnd);
        SendMessageW(g_hEdit, EM_SCROLLCARET, 0, 0);
        SendMessageW(g_hEdit, EM_SETMODIFY, (WPARAM)(modified ? TRUE : FALSE), 0);
        g_bApplyingHistory = FALSE;

        ApplyLightThemeRecursive(g_hEdit);
    }

    HeapFree(GetProcessHeap(), 0, text);

    RECT rc = {0};
    GetClientRect(hwnd, &rc);
    LayoutControls(hwnd, rc.right - rc.left, rc.bottom - rc.top);
    if (GetFocus() == hwnd || IsChild(hwnd, GetFocus())) {
        SetFocus(g_hEdit);
    }
    UpdateStatusBar();
}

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
    wsprintfW(buf, L"  Ln %d, Col %d", line + 1, col + 1);
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)buf);
}

static LRESULT CALLBACK EditSubclassProc(HWND hEdit, UINT msg, WPARAM wParam, LPARAM lParam) {
    LRESULT res = CallWindowProcW(g_origEditProc, hEdit, msg, wParam, lParam);
    switch (msg) {
        case WM_LBUTTONUP:
        case WM_LBUTTONDOWN:
        case WM_MOUSEMOVE:
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_CHAR:
        case EM_SETSEL:
        case EM_REPLACESEL:
        case WM_PASTE:
        case WM_CUT:
        case WM_CLEAR:
        case WM_SETTEXT:
            UpdateStatusBar();
            break;
    }
    return res;
}

static void RecordEditChange(HWND hwnd) {
    if (g_bApplyingHistory) return;

    TextSnapshot next = {NULL, 0, 0};
    if (!CaptureEditSnapshot(&next)) return;

    if (!g_currentSnap.text) {
        g_currentSnap = next;
        SyncMenuState(hwnd);
        return;
    }

    if (SnapshotsEqualText(&g_currentSnap, &next)) {
        FreeSnapshot(&next);
        return;
    }

    PushSnapshot(g_undoStack, &g_undoCount, g_currentSnap);
    g_currentSnap = next;
    ClearSnapshotArray(g_redoStack, &g_redoCount);
    SyncMenuState(hwnd);
}

static void ApplySnapshotToEdit(HWND hwnd, const TextSnapshot *snap, BOOL modified) {
    if (!g_hEdit || !snap) return;

    g_bApplyingHistory = TRUE;
    SetWindowTextW(g_hEdit, snap->text ? snap->text : L"");
    SendMessageW(g_hEdit, EM_SETSEL, (WPARAM)snap->selStart, (LPARAM)snap->selEnd);
    SendMessageW(g_hEdit, EM_SCROLLCARET, 0, 0);
    SendMessageW(g_hEdit, EM_SETMODIFY, (WPARAM)(modified ? TRUE : FALSE), 0);
    g_bApplyingHistory = FALSE;

    SetAppTitle(hwnd);
    UpdateStatusBar();
    SyncMenuState(hwnd);
}

static void PerformUndo(HWND hwnd) {
    if (g_undoCount <= 0) return;

    TextSnapshot prev = g_undoStack[--g_undoCount];
    if (g_currentSnap.text) {
        PushSnapshot(g_redoStack, &g_redoCount, g_currentSnap);
    }
    g_currentSnap = prev;

    ApplySnapshotToEdit(hwnd, &g_currentSnap, g_undoCount > 0 || g_szFilePath[0] != L'\0');
}

static void PerformRedo(HWND hwnd) {
    if (g_redoCount <= 0) return;

    TextSnapshot next = g_redoStack[--g_redoCount];
    if (g_currentSnap.text) {
        PushSnapshot(g_undoStack, &g_undoCount, g_currentSnap);
    }
    g_currentSnap = next;

    ApplySnapshotToEdit(hwnd, &g_currentSnap, TRUE);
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
        int charCount = (int)((read - 2) / 2);
        wbuf = NormalizeNewlinesToCRLF((const WCHAR *)(raw + 2), charCount, &wlen);
    } else if (read >= 3 && (unsigned char)raw[0] == 0xEF &&
               (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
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

    g_bApplyingHistory = TRUE;
    SetWindowTextW(g_hEdit, wbuf);
    SendMessageW(g_hEdit, EM_SETMODIFY, FALSE, 0);
    g_bApplyingHistory = FALSE;

    HeapFree(GetProcessHeap(), 0, wbuf);

    lstrcpynW(g_szFilePath, path, MAX_PATH);
    ResetHistoryToCurrentEdit();
    SetAppTitle(hwnd);
    UpdateStatusBar();
    SyncMenuState(hwnd);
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

static void ExtractDirFromPath(LPCWSTR path, WCHAR *outDir, size_t outCap) {
    if (!path || !path[0] || !outDir || outCap == 0) return;
    lstrcpynW(outDir, path, (int)outCap);
    WCHAR *lastSep = NULL;
    for (WCHAR *p = outDir; *p; p++) {
        if (*p == L'\\' || *p == L'/') {
            lastSep = p;
        }
    }
    if (lastSep) {
        if (lastSep == outDir || (lastSep == outDir + 2 && outDir[1] == L':')) {
            lastSep[1] = L'\0';
        } else {
            *lastSep = L'\0';
        }
    }
}

static BOOL PromptOpen(HWND hwnd) {
    EnsureInitialDir();
    ApplyLightThemeToWindow(hwnd);
    WCHAR path[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {0};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrInitialDir = g_szInitialDir;
    ofn.lpstrFilter = L"All Files (*.*)\0*.*\0Text Files (*.txt)\0*.txt\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_ENABLEHOOK;
    ofn.lpfnHook = LightFileDialogHook;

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
    EnsureInitialDir();
    ApplyLightThemeToWindow(hwnd);
    WCHAR path[MAX_PATH] = L"";
    WCHAR initDir[MAX_PATH] = L"";
    lstrcpynW(initDir, g_szInitialDir, MAX_PATH);

    if (g_szFilePath[0]) {
        WCHAR fullPath[MAX_PATH] = L"";
        if (GetFullPathNameW(g_szFilePath, MAX_PATH, fullPath, NULL) > 0) {
            ExtractDirFromPath(fullPath, initDir, MAX_PATH);
            WCHAR *base = fullPath;
            for (WCHAR *p = fullPath; *p; p++) {
                if (*p == L'\\' || *p == L'/') base = p + 1;
            }
            lstrcpynW(path, base, MAX_PATH);
        } else {
            lstrcpynW(path, g_szFilePath, MAX_PATH);
        }
    }

    OPENFILENAMEW ofn = {0};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrInitialDir = initDir;
    ofn.lpstrFilter = L"Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.lpstrDefExt = L"txt";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_ENABLEHOOK;
    ofn.lpfnHook = LightFileDialogHook;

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

    AppendDlgWord(&p, 0);
    AppendDlgWord(&p, 0);
    AppendDlgStr(&p, L"Go To Line:Column");
    AppendDlgWord(&p, 9);
    AppendDlgStr(&p, L"Segoe UI");

    AlignDlgDword(&p);
    DLGITEMTEMPLATE *it = (DLGITEMTEMPLATE *)p;
    it->style = WS_CHILD | WS_VISIBLE | SS_LEFT;
    it->x = 8; it->y = 8; it->cx = 159; it->cy = 12;
    it->id = (WORD)-1;
    p += sizeof(DLGITEMTEMPLATE);
    AppendDlgWord(&p, 0xFFFF); AppendDlgWord(&p, 0x0082);
    AppendDlgStr(&p, L"Line or Line:Column (e.g. 12 or 12:4):");
    AppendDlgWord(&p, 0);

    AlignDlgDword(&p);
    it = (DLGITEMTEMPLATE *)p;
    it->style = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL;
    it->x = 8; it->y = 22; it->cx = 159; it->cy = 14;
    it->id = IDC_GOTO_EDIT;
    p += sizeof(DLGITEMTEMPLATE);
    AppendDlgWord(&p, 0xFFFF); AppendDlgWord(&p, 0x0081);
    AppendDlgStr(&p, L"");
    AppendDlgWord(&p, 0);

    AlignDlgDword(&p);
    it = (DLGITEMTEMPLATE *)p;
    it->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON;
    it->x = 64; it->y = 44; it->cx = 50; it->cy = 14;
    it->id = IDOK;
    p += sizeof(DLGITEMTEMPLATE);
    AppendDlgWord(&p, 0xFFFF); AppendDlgWord(&p, 0x0080);
    AppendDlgStr(&p, L"Go To");
    AppendDlgWord(&p, 0);

    AlignDlgDword(&p);
    it = (DLGITEMTEMPLATE *)p;
    it->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
    it->x = 118; it->y = 44; it->cx = 49; it->cy = 14;
    it->id = IDCANCEL;
    p += sizeof(DLGITEMTEMPLATE);
    AppendDlgWord(&p, 0xFFFF); AppendDlgWord(&p, 0x0080);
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
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_REDO,      L"&Redo\tCtrl+Y");
    AppendMenuW(hEdit, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_CUT,       L"Cu&t\tCtrl+X");
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_COPY,      L"&Copy\tCtrl+C");
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_PASTE,     L"&Paste\tCtrl+V");
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_DELETE,    L"De&lete\tDel");
    AppendMenuW(hEdit, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_SELECTALL, L"Select &All\tCtrl+A");
    AppendMenuW(hEdit, MF_STRING, IDM_EDIT_GOTO,      L"&Go To Line:Column...\tCtrl+G");

    HMENU hView = CreatePopupMenu();
    AppendMenuW(hView, MF_STRING, IDM_VIEW_WORDWRAP,  L"&Word Wrap");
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
        { FCONTROL | FVIRTKEY, 'Y', IDM_EDIT_REDO },
        { FCONTROL | FVIRTKEY, 'X', IDM_EDIT_CUT },
        { FCONTROL | FVIRTKEY, 'C', IDM_EDIT_COPY },
        { FCONTROL | FVIRTKEY, 'V', IDM_EDIT_PASTE },
        { FCONTROL | FVIRTKEY, 'A', IDM_EDIT_SELECTALL },
        { FCONTROL | FVIRTKEY, 'G', IDM_EDIT_GOTO },
    };
    return CreateAcceleratorTableW(accels, (int)(sizeof(accels) / sizeof(accels[0])));
}

static BOOL IsSamePathW(LPCWSTR a, LPCWSTR b) {
    WCHAR fullA[MAX_PATH] = {0};
    WCHAR fullB[MAX_PATH] = {0};
    if (!a || !b || !a[0] || !b[0]) return FALSE;
    if (GetFullPathNameW(a, MAX_PATH, fullA, NULL) == 0) return FALSE;
    if (GetFullPathNameW(b, MAX_PATH, fullB, NULL) == 0) return FALSE;
    return _wcsicmp(fullA, fullB) == 0;
}

static BOOL OpenFileFromCommandLine(HWND hwnd, LPCWSTR cmdLine) {
    if (!cmdLine || !cmdLine[0]) return FALSE;

    WCHAR selfPath[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, selfPath, MAX_PATH);

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(cmdLine, &argc);
    BOOL loaded = FALSE;

    if (argv && argc > 0) {
        for (int i = 0; i < argc; i++) {
            LPCWSTR arg = argv[i];
            if (!arg || !arg[0]) continue;
            if (wcscmp(arg, L"--") == 0) continue;
            if (arg[0] == L'-' || arg[0] == L'/') continue;
            if (IsSamePathW(arg, selfPath)) continue;

            if (LoadFileToEdit(hwnd, arg)) {
                loaded = TRUE;
                break;
            }
        }
    }

    if (argv) LocalFree(argv);
    return loaded;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            EnsureInitialDir();

            INITCOMMONCONTROLSEX icc;
            icc.dwSize = sizeof(icc);
            icc.dwICC = ICC_BAR_CLASSES;
            InitCommonControlsEx(&icc);

            SetMenu(hwnd, BuildMenu());

            DWORD editStyle = WS_CHILD | WS_VISIBLE | WS_VSCROLL |
                              ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL;
            if (!g_bWordWrap) {
                editStyle |= WS_HSCROLL | ES_AUTOHSCROLL;
            }

            g_hEdit = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", L"",
                editStyle,
                0, 0, 0, 0,
                hwnd, (HMENU)IDC_EDIT, GetModuleHandleW(NULL), NULL
            );
            if (g_hEdit) {
                g_origEditProc = (WNDPROC)SetWindowLongPtrW(g_hEdit, GWLP_WNDPROC, (LONG_PTR)EditSubclassProc);
            }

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

            ApplyLightThemeRecursive(hwnd);
            ResetHistoryToCurrentEdit();
            SyncMenuState(hwnd);
            UpdateStatusBar();
            SetAppTitle(hwnd);

            CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
            if (cs && cs->lpCreateParams) {
                OpenFileFromCommandLine(hwnd, (LPCWSTR)cs->lpCreateParams);
            }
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

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDC_EDIT:
                    if (HIWORD(wParam) == EN_CHANGE) {
                        RecordEditChange(hwnd);
                        SetAppTitle(hwnd);
                        UpdateStatusBar();
                    }
                    break;

                case IDM_FILE_NEW:
                    if (ConfirmDiscardChanges(hwnd)) {
                        g_bApplyingHistory = TRUE;
                        SetWindowTextW(g_hEdit, L"");
                        SendMessageW(g_hEdit, EM_SETMODIFY, FALSE, 0);
                        g_bApplyingHistory = FALSE;
                        g_szFilePath[0] = L'\0';
                        ResetHistoryToCurrentEdit();
                        SetAppTitle(hwnd);
                        UpdateStatusBar();
                        SyncMenuState(hwnd);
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

                case IDM_EDIT_UNDO:
                    PerformUndo(hwnd);
                    break;
                case IDM_EDIT_REDO:
                    PerformRedo(hwnd);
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

                case IDM_VIEW_WORDWRAP:
                    g_bWordWrap = !g_bWordWrap;
                    RecreateEditControl(hwnd, g_bWordWrap);
                    SyncMenuState(hwnd);
                    break;

                case IDM_VIEW_STATUSBAR: {
                    g_bShowStatus = !g_bShowStatus;
                    SyncMenuState(hwnd);
                    RECT rc = {0};
                    GetClientRect(hwnd, &rc);
                    LayoutControls(hwnd, rc.right - rc.left, rc.bottom - rc.top);
                    UpdateStatusBar();
                    break;
                }
            }
            return 0;

        case WM_CLOSE:
            if (!ConfirmDiscardChanges(hwnd)) return 0;
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            ClearSnapshotArray(g_undoStack, &g_undoCount);
            ClearSnapshotArray(g_redoStack, &g_redoCount);
            FreeSnapshot(&g_currentSnap);
            if (g_hFont) DeleteObject(g_hFont);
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
    EnsureInitialDir();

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
        NULL, NULL, hInst, (LPVOID)lpCmd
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
