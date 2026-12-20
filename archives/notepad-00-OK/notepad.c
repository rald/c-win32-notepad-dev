#define UNICODE
#define _UNICODE
#include <windows.h>
#include <commdlg.h>

#define IDC_EDIT        101
#define IDM_FILE_NEW    1001
#define IDM_FILE_OPEN   1002
#define IDM_FILE_SAVE   1003
#define IDM_FILE_EXIT   1004

static HWND g_hEdit = NULL;
static HFONT g_hFont = NULL;
static WCHAR g_szFilePath[MAX_PATH] = L"";

static void SetAppTitle(HWND hwnd) {
    WCHAR title[MAX_PATH + 32];
    const WCHAR *name = g_szFilePath[0] ? g_szFilePath : L"Untitled";
    wsprintfW(title, L"%s - Notepad", name);
    SetWindowTextW(hwnd, title);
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

    char *raw = (char *)HeapAlloc(GetProcessHeap(), 0, size + 1);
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
    CloseHandle(hFile);

    int wlen = MultiByteToWideChar(CP_UTF8, 0, raw, (int)read, NULL, 0);
    WCHAR *wbuf = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (wlen + 1) * sizeof(WCHAR));
    if (!wbuf) {
        HeapFree(GetProcessHeap(), 0, raw);
        return FALSE;
    }

    MultiByteToWideChar(CP_UTF8, 0, raw, (int)read, wbuf, wlen);
    wbuf[wlen] = L'\0';

    SetWindowTextW(g_hEdit, wbuf);
    SendMessageW(g_hEdit, EM_SETMODIFY, FALSE, 0);

    HeapFree(GetProcessHeap(), 0, wbuf);
    HeapFree(GetProcessHeap(), 0, raw);

    lstrcpynW(g_szFilePath, path, MAX_PATH);
    SetAppTitle(hwnd);
    return TRUE;
}

static BOOL SaveEditToFile(HWND hwnd, LPCWSTR path) {
    int wlen = GetWindowTextLengthW(g_hEdit);
    WCHAR *wbuf = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (wlen + 1) * sizeof(WCHAR));
    if (!wbuf) return FALSE;

    GetWindowTextW(g_hEdit, wbuf, wlen + 1);

    int u8len = WideCharToMultiByte(CP_UTF8, 0, wbuf, wlen, NULL, 0, NULL, NULL);
    char *u8buf = (char *)HeapAlloc(GetProcessHeap(), 0, u8len + 1);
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

static BOOL ConfirmDiscardChanges(HWND hwnd) {
    if (!SendMessageW(g_hEdit, EM_GETMODIFY, 0, 0)) return TRUE;

    int res = MessageBoxW(hwnd, L"Save changes before continuing?",
                          L"Notepad", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (res == IDYES) {
        return g_szFilePath[0] ? SaveEditToFile(hwnd, g_szFilePath) : PromptSaveAs(hwnd);
    }
    return (res == IDNO);
}

static HMENU BuildMenu(void) {
    HMENU hBar = CreateMenu();
    HMENU hFile = CreatePopupMenu();

    AppendMenuW(hFile, MF_STRING, IDM_FILE_NEW,  L"&New");
    AppendMenuW(hFile, MF_STRING, IDM_FILE_OPEN, L"&Open...");
    AppendMenuW(hFile, MF_STRING, IDM_FILE_SAVE, L"&Save As...");
    AppendMenuW(hFile, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hFile, MF_STRING, IDM_FILE_EXIT, L"E&xit");

    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hFile, L"&File");
    return hBar;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            SetMenu(hwnd, BuildMenu());

            g_hEdit = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL |
                ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_NOHIDESEL,
                0, 0, 0, 0,
                hwnd, (HMENU)IDC_EDIT, GetModuleHandleW(NULL), NULL
            );

            g_hFont = CreateFontW(
                -16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas"
            );
            if (g_hFont) {
                SendMessageW(g_hEdit, WM_SETFONT, (WPARAM)g_hFont, TRUE);
            }

            SetAppTitle(hwnd);
            return 0;
        }

        case WM_SIZE: {
            int w = LOWORD(lParam);
            int h = HIWORD(lParam);
            if (g_hEdit) {
                MoveWindow(g_hEdit, 0, 0, w, h, TRUE);
            }
            return 0;
        }

        case WM_SETFOCUS:
            if (g_hEdit) SetFocus(g_hEdit);
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDM_FILE_NEW:
                    if (ConfirmDiscardChanges(hwnd)) {
                        SetWindowTextW(g_hEdit, L"");
                        SendMessageW(g_hEdit, EM_SETMODIFY, FALSE, 0);
                        g_szFilePath[0] = L'\0';
                        SetAppTitle(hwnd);
                    }
                    break;
                case IDM_FILE_OPEN:
                    if (ConfirmDiscardChanges(hwnd)) {
                        PromptOpen(hwnd);
                    }
                    break;
                case IDM_FILE_SAVE:
                    PromptSaveAs(hwnd);
                    break;
                case IDM_FILE_EXIT:
                    SendMessageW(hwnd, WM_CLOSE, 0, 0);
                    break;
            }
            return 0;

        case WM_CLOSE:
            if (!ConfirmDiscardChanges(hwnd)) return 0;
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (g_hFont) DeleteObject(g_hFont);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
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

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}

#if defined(__MINGW32__) && !defined(__MINGW64_VERSION_MAJOR)
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow) {
    (void)lpCmd;
    return wWinMain(hInst, hPrev, GetCommandLineW(), nShow);
}
#endif