#define UNICODE
#define _UNICODE
#define _WIN32_IE 0x0500
#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shellapi.h>
#include <wchar.h>

#define IDC_E 101
#define IDC_S 102
#define IDC_G 4001
#define IDM_NEW 1001
#define IDM_OPEN 1002
#define IDM_SAVE 1003
#define IDM_SAVEAS 1004
#define IDM_EXIT 1005
#define IDM_UNDO 2001
#define IDM_REDO 2008
#define IDM_CUT 2002
#define IDM_COPY 2003
#define IDM_PASTE 2004
#define IDM_DEL 2005
#define IDM_ALL 2006
#define IDM_GOTO 2007
#define IDM_SB 3003
#define IDM_WW 3004
#define CAP 256

typedef struct { WCHAR *t; DWORD a, b; } Snap;
static HWND hE, hS;
static HFONT hF;
static BOOL bS = 1, bW, bHist;
static WCHAR path[MAX_PATH], dir[MAX_PATH];
static Snap uS[CAP], rS[CAP], cur;
static int uC, rC;
static WNDPROC origE;

static void *alloc(size_t n) { return HeapAlloc(GetProcessHeap(), 0, n); }
static void free_p(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
static void free_snap(Snap *s) { free_p(s->t); s->t = 0; s->a = s->b = 0; }
static void clear_snaps(Snap *a, int *c) { for (int i = 0; i < *c; i++) free_snap(&a[i]); *c = 0; }

static void push_snap(Snap *a, int *c, Snap s) {
    if (*c >= CAP) { free_snap(&a[0]); memmove(a, a + 1, (CAP - 1) * sizeof(Snap)); *c = CAP - 1; }
    a[(*c)++] = s;
}

static WCHAR *get_edit_text(int *out_len) {
    int n = GetWindowTextLengthW(hE); if (n < 0) n = 0;
    WCHAR *b = alloc((n + 1) * 2);
    if (!b) return 0;
    if (n) GetWindowTextW(hE, b, n + 1); else *b = 0;
    if (out_len) *out_len = n;
    return b;
}

static void snap_now(Snap *o) {
    free_snap(o);
    o->t = get_edit_text(0);
    SendMessageW(hE, EM_GETSEL, (WPARAM)&o->a, (LPARAM)&o->b);
}

static void upd_sb(void) {
    if (!hS || !bS || !hE) return;
    DWORD s = 0; SendMessageW(hE, EM_GETSEL, (WPARAM)&s, 0);
    int ln = SendMessageW(hE, EM_LINEFROMCHAR, s, 0);
    int ls = SendMessageW(hE, EM_LINEINDEX, ln, 0);
    WCHAR b[64]; wsprintfW(b, L"  Ln %d, Col %d", ln + 1, (int)s - (ls < 0 ? 0 : ls) + 1);
    SendMessageW(hS, SB_SETTEXTW, 0, (LPARAM)b);
}

static void upd_title(HWND w) {
    WCHAR t[MAX_PATH + 32];
    wsprintfW(t, L"%s%s - Notepad", SendMessageW(hE, EM_GETMODIFY, 0, 0) ? L"*" : L"", *path ? path : L"Untitled");
    SetWindowTextW(w, t);
}

static void sync_menu(HWND w) {
    HMENU m = GetMenu(w); if (!m) return;
    CheckMenuItem(m, IDM_SB, bS ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_WW, bW ? MF_CHECKED : MF_UNCHECKED);
    EnableMenuItem(m, IDM_UNDO, uC ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_REDO, rC ? MF_ENABLED : MF_GRAYED);
}

static void layout(HWND w, int cw, int ch) {
    (void)w;
    int sh = 0;
    if (hS && bS) {
        RECT r; ShowWindow(hS, SW_SHOW); SendMessageW(hS, WM_SIZE, 0, 0);
        GetWindowRect(hS, &r); sh = r.bottom - r.top;
    } else if (hS) ShowWindow(hS, SW_HIDE);
    if (hE) MoveWindow(hE, 0, 0, cw, ch > sh ? ch - sh : 0, 1);
}

static LRESULT CALLBACK edit_proc(HWND e, UINT m, WPARAM wp, LPARAM lp) {
    LRESULT r = CallWindowProcW(origE, e, m, wp, lp);
    if (m == WM_LBUTTONUP || m == WM_LBUTTONDOWN || m == WM_MOUSEMOVE || m == WM_KEYDOWN ||
        m == WM_KEYUP || m == WM_CHAR || m == EM_SETSEL || m == EM_REPLACESEL ||
        m == WM_PASTE || m == WM_CUT || m == WM_CLEAR || m == WM_SETTEXT) upd_sb();
    return r;
}

static void apply_snap(HWND w, Snap *s, BOOL mod) {
    bHist = 1;
    SetWindowTextW(hE, s->t ? s->t : L"");
    SendMessageW(hE, EM_SETSEL, s->a, s->b);
    SendMessageW(hE, EM_SCROLLCARET, 0, 0);
    SendMessageW(hE, EM_SETMODIFY, mod, 0);
    bHist = 0;
    upd_title(w); upd_sb(); sync_menu(w);
}

static void hist_step(HWND w, Snap *src, int *sc, Snap *dst, int *dc, BOOL mod) {
    if (!*sc) return;
    Snap x = src[--(*sc)];
    if (cur.t) push_snap(dst, dc, cur);
    cur = x;
    apply_snap(w, &cur, mod);
}

static void rec_edit(HWND w) {
    if (bHist) return;
    Snap n = {0}; snap_now(&n);
    if (!cur.t) { cur = n; sync_menu(w); return; }
    if (!wcscmp(cur.t, n.t ? n.t : L"")) { free_snap(&n); return; }
    push_snap(uS, &uC, cur); cur = n; clear_snaps(rS, &rC); sync_menu(w);
}

static void mk_edit(HWND w, BOOL wrap) {
    int n = 0; WCHAR *t = hE ? get_edit_text(&n) : 0;
    DWORD a = 0, b = 0; BOOL mod = 0;
    if (hE) { SendMessageW(hE, EM_GETSEL, (WPARAM)&a, (LPARAM)&b); mod = SendMessageW(hE, EM_GETMODIFY, 0, 0); DestroyWindow(hE); }
    DWORD st = WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL;
    if (!wrap) st |= WS_HSCROLL | ES_AUTOHSCROLL;
    hE = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", st, 0, 0, 0, 0, w, (HMENU)IDC_E, GetModuleHandleW(0), 0);
    origE = (WNDPROC)SetWindowLongPtrW(hE, GWLP_WNDPROC, (LONG_PTR)edit_proc);
    if (hF) SendMessageW(hE, WM_SETFONT, (WPARAM)hF, 0);
    bHist = 1;
    SetWindowTextW(hE, t ? t : L"");
    int nn = GetWindowTextLengthW(hE);
    if ((int)b > nn) b = nn; if ((int)a > nn) a = nn;
    SendMessageW(hE, EM_SETSEL, a, b); SendMessageW(hE, EM_SCROLLCARET, 0, 0); SendMessageW(hE, EM_SETMODIFY, mod, 0);
    bHist = 0;
    free_p(t);
    RECT r; GetClientRect(w, &r); layout(w, r.right, r.bottom);
    if (GetFocus() == w || IsChild(w, GetFocus())) SetFocus(hE);
    upd_sb();
}

static WCHAR *to_crlf(const WCHAR *s, int len) {
    WCHAR *d = alloc((size_t)len * 2 * 2 + 4);
    if (!d) return 0;
    int j = 0;
    for (int i = 0; i < len; i++) {
        if (s[i] == '\r' || s[i] == '\n') {
            d[j++] = '\r'; d[j++] = '\n';
            if (s[i] == '\r' && i + 1 < len && s[i + 1] == '\n') i++;
        } else d[j++] = s[i];
    }
    d[j] = 0; return d;
}

static BOOL load_file(HWND w, LPCWSTR p) {
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD sz = GetFileSize(f, 0), rd = 0;
    char *raw = alloc(sz + 3);
    if (!raw || !ReadFile(f, raw, sz, &rd, 0)) { free_p(raw); CloseHandle(f); return 0; }
    raw[rd] = raw[rd + 1] = 0; CloseHandle(f);

    WCHAR *tmp = 0; int wlen = 0;
    if (rd >= 2 && (BYTE)raw[0] == 0xFF && (BYTE)raw[1] == 0xFE) {
        wlen = (rd - 2) / 2; tmp = alloc((wlen + 1) * 2); memcpy(tmp, raw + 2, wlen * 2); tmp[wlen] = 0;
    } else {
        const char *b = raw; DWORD bl = rd;
        if (rd >= 3 && (BYTE)raw[0] == 0xEF && (BYTE)raw[1] == 0xBB && (BYTE)raw[2] == 0xBF) { b += 3; bl -= 3; }
        UINT cp = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, b, bl, 0, 0) || !bl ? CP_UTF8 : CP_ACP;
        DWORD fl = cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
        wlen = MultiByteToWideChar(cp, fl, b, bl, 0, 0);
        tmp = alloc((wlen + 1) * 2);
        MultiByteToWideChar(cp, fl, b, bl, tmp, wlen); tmp[wlen] = 0;
    }
    free_p(raw);
    WCHAR *wb = to_crlf(tmp, wlen); free_p(tmp);
    if (!wb) return 0;

    bHist = 1; SetWindowTextW(hE, wb); SendMessageW(hE, EM_SETMODIFY, 0, 0); bHist = 0;
    free_p(wb);
    lstrcpynW(path, p, MAX_PATH);
    clear_snaps(uS, &uC); clear_snaps(rS, &rC); snap_now(&cur);
    upd_title(w); upd_sb(); sync_menu(w);
    return 1;
}

static BOOL save_file(HWND w, LPCWSTR p) {
    int wl = 0; WCHAR *wb = get_edit_text(&wl);
    int ul = WideCharToMultiByte(CP_UTF8, 0, wb, wl, 0, 0, 0, 0);
    char *ub = alloc(ul + 1);
    WideCharToMultiByte(CP_UTF8, 0, wb, wl, ub, ul, 0, 0); ub[ul] = 0;
    HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    DWORD wr = 0; BOOL ok = 0;
    if (f != INVALID_HANDLE_VALUE) { ok = WriteFile(f, ub, ul, &wr, 0); CloseHandle(f); }
    free_p(ub); free_p(wb);
    if (ok) { SendMessageW(hE, EM_SETMODIFY, 0, 0); lstrcpynW(path, p, MAX_PATH); upd_title(w); }
    return ok;
}

static BOOL dlg_file(HWND w, BOOL save) {
    if (!*dir) GetCurrentDirectoryW(MAX_PATH, dir);
    WCHAR p[MAX_PATH] = L"";
    if (save && *path) {
        WCHAR fp[MAX_PATH]; GetFullPathNameW(path, MAX_PATH, fp, 0);
        WCHAR *bs = wcsrchr(fp, '\\'); if (bs) lstrcpynW(p, bs + 1, MAX_PATH);
    }
    OPENFILENAMEW o = {sizeof(o), w, 0, save ? L"Text (*.txt)\0*.txt\0All\0*.*\0" : L"All\0*.*\0Text (*.txt)\0*.txt\0",
                     0, 0, 1, p, MAX_PATH, 0, 0, save ? dir : dir, 0,
                     (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST) | OFN_EXPLORER | OFN_NOCHANGEDIR,
                     0, 0, save ? L"txt" : 0, 0, 0, 0};
    if (!(save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o))) return 0;
    if (save ? !save_file(w, p) : !load_file(w, p)) {
        MessageBoxW(w, save ? L"Save failed" : L"Open failed", L"Error", MB_ICONERROR); return 0;
    }
    return 1;
}

static BOOL confirm_save(HWND w) {
    if (!SendMessageW(hE, EM_GETMODIFY, 0, 0)) return 1;
    int r = MessageBoxW(w, L"Save changes?", L"Notepad", MB_YESNOCANCEL | MB_ICONQUESTION);
    return r == IDYES ? (*path ? save_file(w, path) : dlg_file(w, 1)) : r == IDNO;
}

static void add_w(BYTE **p, WORD v) { *(WORD *)*p = v; *p += 2; }
static void add_s(BYTE **p, LPCWSTR s) { int l = (lstrlenW(s) + 1) * 2; memcpy(*p, s, l); *p += l; }

static INT_PTR CALLBACK goto_proc(HWND d, UINT m, WPARAM wp, LPARAM lp) {
    (void)lp;
    if (m == WM_INITDIALOG) {
        DWORD s = 0; SendMessageW(hE, EM_GETSEL, (WPARAM)&s, 0);
        int ln = SendMessageW(hE, EM_LINEFROMCHAR, s, 0), ls = SendMessageW(hE, EM_LINEINDEX, ln, 0);
        WCHAR b[32]; wsprintfW(b, L"%d:%d", ln + 1, (int)s - (ls < 0 ? 0 : ls) + 1);
        SetDlgItemTextW(d, IDC_G, b); SendDlgItemMessageW(d, IDC_G, EM_SETSEL, 0, -1); return 0;
    }
    if (m == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        if (LOWORD(wp) == IDOK) {
            WCHAR b[64]; GetDlgItemTextW(d, IDC_G, b, 64);
            int ln = 1, co = 1; swscanf(b, L"%d%*[,:]%d", &ln, &co);
            int lc = SendMessageW(hE, EM_GETLINECOUNT, 0, 0);
            ln = ln < 1 ? 1 : (ln > lc ? lc : ln);
            int ls = SendMessageW(hE, EM_LINEINDEX, ln - 1, 0); if (ls < 0) ls = 0;
            int ll = SendMessageW(hE, EM_LINELENGTH, ls, 0);
            int pos = ls + (co > 1 ? (co - 1 > ll ? ll : co - 1) : 0);
            SendMessageW(hE, EM_SETSEL, pos, pos); SendMessageW(hE, EM_SCROLLCARET, 0, 0); SetFocus(hE); upd_sb();
        }
        EndDialog(d, LOWORD(wp)); return 1;
    }
    return 0;
}

static void show_goto(HWND w) {
    BYTE buf[512] = {0}, *p = buf;
    DLGTEMPLATE *dt = (DLGTEMPLATE *)p;
    dt->style = DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_SETFONT;
    dt->cdit = 4; dt->cx = 175; dt->cy = 68; p += sizeof(*dt);
    add_w(&p, 0); add_w(&p, 0); add_s(&p, L"Go To"); add_w(&p, 9); add_s(&p, L"Segoe UI");
    struct { short x, y, cx, cy; WORD id, cls; LPCWSTR txt; } items[] = {
        {8, 8, 159, 12, -1, 0x0082, L"Line[:Col]:"},
        {8, 22, 159, 14, IDC_G, 0x0081, L""},
        {64, 44, 50, 14, IDOK, 0x0080, L"Go To"},
        {118, 44, 49, 14, IDCANCEL, 0x0080, L"Cancel"},
    };
    for (int i = 0; i < 4; i++) {
        p = (BYTE *)(((ULONG_PTR)p + 3) & ~3u);
        DLGITEMTEMPLATE *it = (DLGITEMTEMPLATE *)p;
        it->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (i == 1 ? WS_BORDER | ES_AUTOHSCROLL : (i == 2 ? BS_DEFPUSHBUTTON : 0));
        it->x = items[i].x; it->y = items[i].y; it->cx = items[i].cx; it->cy = items[i].cy; it->id = items[i].id;
        p += sizeof(*it); add_w(&p, 0xFFFF); add_w(&p, items[i].cls); add_s(&p, items[i].txt); add_w(&p, 0);
    }
    DialogBoxIndirectParamW(GetModuleHandleW(0), (LPCDLGTEMPLATE)buf, w, goto_proc, 0);
}

static LRESULT CALLBACK wnd_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_CREATE: {
            INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_BAR_CLASSES}; InitCommonControlsEx(&icc);
            HMENU bar = CreateMenu(), f = CreatePopupMenu(), e = CreatePopupMenu(), v = CreatePopupMenu();
            AppendMenuW(f, 0, IDM_NEW, L"&New\tCtrl+N"); AppendMenuW(f, 0, IDM_OPEN, L"&Open...\tCtrl+O");
            AppendMenuW(f, 0, IDM_SAVE, L"&Save\tCtrl+S"); AppendMenuW(f, 0, IDM_SAVEAS, L"Save &As...");
            AppendMenuW(f, MF_SEPARATOR, 0, 0); AppendMenuW(f, 0, IDM_EXIT, L"E&xit");
            AppendMenuW(e, 0, IDM_UNDO, L"&Undo\tCtrl+Z"); AppendMenuW(e, 0, IDM_REDO, L"&Redo\tCtrl+Y");
            AppendMenuW(e, MF_SEPARATOR, 0, 0);
            AppendMenuW(e, 0, IDM_CUT, L"Cu&t\tCtrl+X"); AppendMenuW(e, 0, IDM_COPY, L"&Copy\tCtrl+C");
            AppendMenuW(e, 0, IDM_PASTE, L"&Paste\tCtrl+V"); AppendMenuW(e, 0, IDM_DEL, L"De&lete\tDel");
            AppendMenuW(e, MF_SEPARATOR, 0, 0);
            AppendMenuW(e, 0, IDM_ALL, L"Select &All\tCtrl+A"); AppendMenuW(e, 0, IDM_GOTO, L"&Go To...\tCtrl+G");
            AppendMenuW(v, 0, IDM_WW, L"&Word Wrap"); AppendMenuW(v, 0, IDM_SB, L"&Status Bar");
            AppendMenuW(bar, MF_POPUP, (UINT_PTR)f, L"&File"); AppendMenuW(bar, MF_POPUP, (UINT_PTR)e, L"&Edit");
            AppendMenuW(bar, MF_POPUP, (UINT_PTR)v, L"&View");
            SetMenu(w, bar);
            hS = CreateWindowExW(0, STATUSCLASSNAMEW, 0, WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, w, (HMENU)IDC_S, GetModuleHandleW(0), 0);
            hF = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
            mk_edit(w, 0); snap_now(&cur); sync_menu(w); upd_sb(); upd_title(w);
            LPCWSTR cl = ((CREATESTRUCTW *)lp)->lpCreateParams;
            if (cl && *cl) {
                WCHAR self[MAX_PATH]; GetModuleFileNameW(0, self, MAX_PATH);
                int argc = 0; LPWSTR *argv = CommandLineToArgvW(cl, &argc);
                for (int i = 0; i < argc; i++)
                    if (argv[i][0] && argv[i][0] != '-' && argv[i][0] != '/' && _wcsicmp(argv[i], self) && load_file(w, argv[i])) break;
                LocalFree(argv);
            }
            return 0;
        }
        case WM_SIZE: layout(w, LOWORD(lp), HIWORD(lp)); return 0;
        case WM_SETFOCUS: SetFocus(hE); return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_E && HIWORD(wp) == EN_CHANGE) { rec_edit(w); upd_title(w); upd_sb(); return 0; }
            switch (LOWORD(wp)) {
                case IDM_NEW: if (confirm_save(w)) { bHist = 1; SetWindowTextW(hE, L""); SendMessageW(hE, EM_SETMODIFY, 0, 0); bHist = 0; *path = 0; clear_snaps(uS, &uC); clear_snaps(rS, &rC); snap_now(&cur); upd_title(w); upd_sb(); sync_menu(w); } break;
                case IDM_OPEN: if (confirm_save(w)) dlg_file(w, 0); break;
                case IDM_SAVE: *path ? save_file(w, path) : dlg_file(w, 1); break;
                case IDM_SAVEAS: dlg_file(w, 1); break;
                case IDM_EXIT: SendMessageW(w, WM_CLOSE, 0, 0); break;
                case IDM_UNDO: hist_step(w, uS, &uC, rS, &rC, uC > 1 || *path); break;
                case IDM_REDO: hist_step(w, rS, &rC, uS, &uC, 1); break;
                case IDM_CUT: SendMessageW(hE, WM_CUT, 0, 0); break;
                case IDM_COPY: SendMessageW(hE, WM_COPY, 0, 0); break;
                case IDM_PASTE: SendMessageW(hE, WM_PASTE, 0, 0); break;
                case IDM_DEL: SendMessageW(hE, WM_CLEAR, 0, 0); break;
                case IDM_ALL: SendMessageW(hE, EM_SETSEL, 0, -1); upd_sb(); break;
                case IDM_GOTO: show_goto(w); break;
                case IDM_WW: bW = !bW; mk_edit(w, bW); sync_menu(w); break;
                case IDM_SB: { bS = !bS; sync_menu(w); RECT r; GetClientRect(w, &r); layout(w, r.right, r.bottom); upd_sb(); break; }
            }
            return 0;
        case WM_CLOSE: if (confirm_save(w)) DestroyWindow(w); return 0;
        case WM_DESTROY: clear_snaps(uS, &uC); clear_snaps(rS, &rC); free_snap(&cur); if (hF) DeleteObject(hF); PostQuitMessage(0); return 0;
    }
    LRESULT r = DefWindowProcW(w, m, wp, lp);
    if (m == WM_LBUTTONUP || m == WM_KEYUP) upd_sb();
    return r;
}

int WINAPI wWinMain(HINSTANCE hI, HINSTANCE hP, LPWSTR cmd, int nS) {
    (void)hP;
    WNDCLASSEXW wc = {sizeof(wc), 0, wnd_proc, 0, 0, hI, 0, LoadCursorW(0, IDC_IBEAM), (HBRUSH)(COLOR_WINDOW + 1), 0, L"MinNotepad", 0};
    RegisterClassExW(&wc);
    HWND w = CreateWindowExW(0, L"MinNotepad", L"Notepad", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 800, 600, 0, 0, hI, cmd);
    ShowWindow(w, nS); UpdateWindow(w);
    ACCEL ac[] = {{FCONTROL|FVIRTKEY,'N',IDM_NEW},{FCONTROL|FVIRTKEY,'O',IDM_OPEN},{FCONTROL|FVIRTKEY,'S',IDM_SAVE},{FCONTROL|FVIRTKEY,'Z',IDM_UNDO},{FCONTROL|FVIRTKEY,'Y',IDM_REDO},{FCONTROL|FVIRTKEY,'X',IDM_CUT},{FCONTROL|FVIRTKEY,'C',IDM_COPY},{FCONTROL|FVIRTKEY,'V',IDM_PASTE},{FCONTROL|FVIRTKEY,'A',IDM_ALL},{FCONTROL|FVIRTKEY,'G',IDM_GOTO}};
    HACCEL ha = CreateAcceleratorTableW(ac, 10);
    MSG m;
    while (GetMessageW(&m, 0, 0, 0) > 0)
        if (!ha || !TranslateAcceleratorW(w, ha, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    if (ha) DestroyAcceleratorTable(ha);
    return (int)m.wParam;
}
int WINAPI WinMain(HINSTANCE hI, HINSTANCE hP, LPSTR cmd, int nS) {
    (void)cmd; return wWinMain(hI, hP, GetCommandLineW(), nS);
}
