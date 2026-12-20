// NepDate: tiny Win32 app showing today's Bikram Sambat date beside the taskbar clock.
// No runtime dependencies. Build: see .github/workflows/build.yml
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>
#include "bsconv.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

#define WM_TRAY       (WM_USER + 1)
#define ID_AUTOSTART  1001
#define ID_EXIT       1002
#define TIMER_ID      1
#define TIMER_MS      60000   // one cheap tick per minute: date rollover + stay-on-top

static const wchar_t *kClass   = L"NepDateWnd";
static const wchar_t *kRunKey  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t *kRunName = L"NepDate";

static const wchar_t *kMonths[12] = {
    L"बैशाख", L"जेठ", L"असार", L"श्रावण", L"भदौ", L"असोज",
    L"कार्तिक", L"मंसिर", L"पौष", L"माघ", L"फाल्गुन", L"चैत्र"};
static const wchar_t *kDays[7] = {
    L"आइतबार", L"सोमबार", L"मङ्गलबार", L"बुधबार", L"बिहीबार", L"शुक्रबार", L"शनिबार"};
static const wchar_t kDigits[10] = {L'०',L'१',L'२',L'३',L'४',L'५',L'६',L'७',L'८',L'९'};

static HWND g_hwnd;
static HANDLE g_mtx;
static bool g_exiting;
static HFONT g_font;
static NOTIFYICONDATAW g_nid;
static UINT g_taskbarCreated;
static wchar_t g_short[64];   // "२०८३ बैशाख १५"
static wchar_t g_long[128];   // "आइतबार, १५ बैशाख २०८३"
static int g_textW, g_textH;

// ---------- helpers ----------
static void NepNum(int n, wchar_t *out) {          // int -> Nepali digits
    wchar_t tmp[16]; swprintf(tmp, 16, L"%d", n);
    int i = 0; for (; tmp[i]; i++) out[i] = kDigits[tmp[i] - L'0'];
    out[i] = 0;
}

static bool LightTheme() {
    DWORD v = 0, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &v, &sz);
    return v != 0;
}

static bool AutostartOn() {
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunName, RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}
static void SetAutostart(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t path[MAX_PATH + 2];
        DWORD n = GetModuleFileNameW(NULL, path + 1, MAX_PATH);
        path[0] = L'"'; path[n + 1] = L'"'; path[n + 2] = 0;
        RegSetValueExW(k, kRunName, 0, REG_SZ, (BYTE *)path, (DWORD)((n + 3) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, kRunName);
    }
    RegCloseKey(k);
}

// ---------- date text ----------
static void UpdateText() {
    SYSTEMTIME st; GetLocalTime(&st);
    int y, m, d;
    if (ad_to_bs(st.wYear, st.wMonth, st.wDay, &y, &m, &d)) {
        wchar_t ny[16], nd[16];
        NepNum(y, ny); NepNum(d, nd);
        swprintf(g_short, 64, L"%ls %ls %ls", ny, kMonths[m - 1], nd);
        swprintf(g_long, 128, L"%ls, %ls %ls %ls", kDays[st.wDayOfWeek], nd, kMonths[m - 1], ny);
    } else {
        wcscpy(g_short, L"BS ?"); wcscpy(g_long, L"Date outside table range");
    }
    wcsncpy(g_nid.szTip, g_long, 127);
    g_nid.szTip[127] = 0;
}

// ---------- layout ----------
// Win11's taskbar draws above every topmost window, so we live INSIDE the taskbar:
// turn our popup into a child of Shell_TrayWnd.
static void Attach(HWND tray) {
    if (GetParent(g_hwnd) == tray) return;
    LONG_PTR st = GetWindowLongPtrW(g_hwnd, GWL_STYLE);
    st = (st & ~(LONG_PTR)WS_POPUP) | WS_CHILD | WS_VISIBLE;
    SetWindowLongPtrW(g_hwnd, GWL_STYLE, st);
    SetParent(g_hwnd, tray);
}

static void Reposition() {
    HWND tray = FindWindowW(L"Shell_TrayWnd", NULL);
    if (!tray) return;
    Attach(tray);
    RECT tb; GetWindowRect(tray, &tb);
    int tbW = tb.right - tb.left, tbH = tb.bottom - tb.top;
    bool vertical = tbH > tbW;

    // (Re)build font sized to the taskbar thickness.
    int thick = vertical ? tbW : tbH;
    if (g_font) DeleteObject(g_font);
    g_font = CreateFontW(-(thick * 30 / 100), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH, L"Nirmala UI");
    HDC dc = GetDC(g_hwnd);
    HGDIOBJ old = SelectObject(dc, g_font);
    SIZE sz; GetTextExtentPoint32W(dc, g_short, (int)wcslen(g_short), &sz);
    SelectObject(dc, old); ReleaseDC(g_hwnd, dc);
    g_textW = sz.cx; g_textH = sz.cy;

    int pad = thick / 4;
    int w = vertical ? tbW : sz.cx + pad * 2;
    int h = vertical ? sz.cy + pad * 2 : tbH;

    // Sit just left of (or above) the notification area / clock.
    RECT nt = {0};
    HWND notify = FindWindowExW(tray, NULL, L"TrayNotifyWnd", NULL);
    bool haveNotify = notify && GetWindowRect(notify, &nt) && nt.right > nt.left;
    int x, y;
    if (vertical) {
        x = tb.left;
        y = (haveNotify ? nt.top : tb.bottom - 120) - h;
    } else {
        x = (haveNotify ? nt.left : tb.right - 200) - w;
        y = tb.top;
    }
    // Child windows use coordinates relative to the taskbar.
    SetWindowPos(g_hwnd, HWND_TOP, x - tb.left, y - tb.top, w, h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    InvalidateRect(g_hwnd, NULL, TRUE);
}

static void AddTrayIcon() {
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void ShowMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (AutostartOn() ? MF_CHECKED : 0), ID_AUTOSTART, L"Start with Windows");
    AppendMenuW(menu, MF_STRING, ID_EXIT, L"Exit");
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_hwnd);                    // required so the menu closes properly
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, NULL);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

// ---------- window proc ----------
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        bool light = LightTheme();
        HBRUSH br = CreateSolidBrush(light ? RGB(243, 243, 243) : RGB(32, 32, 32));
        FillRect(dc, &rc, br); DeleteObject(br);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, light ? RGB(0, 0, 0) : RGB(255, 255, 255));
        HGDIOBJ old = SelectObject(dc, g_font);
        DrawTextW(dc, g_short, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_TIMER:
        UpdateText();
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
        Reposition();
        return 0;
    case WM_DISPLAYCHANGE: case WM_DPICHANGED: case WM_SETTINGCHANGE:
    case WM_TIMECHANGE: case WM_THEMECHANGED:
        UpdateText(); Reposition(); return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC) { UpdateText(); Reposition(); }
        return TRUE;
    case WM_RBUTTONUP: ShowMenu(); return 0;
    case WM_TRAY:
        if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP) ShowMenu();
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == ID_AUTOSTART) SetAutostart(!AutostartOn());
        else if (LOWORD(wp) == ID_EXIT) { g_exiting = true; DestroyWindow(h); }
        return 0;
    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        KillTimer(h, TIMER_ID);
        if (!g_exiting) {   // taskbar (our parent) died, e.g. Explorer restarted: relaunch
            wchar_t self[MAX_PATH];
            GetModuleFileNameW(NULL, self, MAX_PATH);
            if (g_mtx) { ReleaseMutex(g_mtx); CloseHandle(g_mtx); g_mtx = NULL; }
            ShellExecuteW(NULL, L"open", self, L"--wait", NULL, SW_SHOWNORMAL);
        }
        PostQuitMessage(0);
        return 0;
    default:
        if (msg == g_taskbarCreated && g_taskbarCreated) {   // Explorer restarted
            AddTrayIcon(); Reposition(); return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------- entry ----------
int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR cmd, int) {
    if (cmd && wcsstr(cmd, L"--wait"))   // relaunched: wait for the new taskbar
        for (int i = 0; i < 40 && !FindWindowW(L"Shell_TrayWnd", NULL); i++) Sleep(500);
    g_mtx = CreateMutexW(NULL, TRUE, L"NepDateSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    SetProcessDPIAware();

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = WndProc; wc.hInstance = hi; wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
                             kClass, L"NepDate", WS_POPUP, 0, 0, 10, 10, NULL, NULL, hi, NULL);
    SetLayeredWindowAttributes(g_hwnd, 0, 255, LWA_ALPHA);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    UpdateText();
    AddTrayIcon();
    Reposition();
    SetTimer(g_hwnd, TIMER_ID, TIMER_MS, NULL);
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); // trim RAM

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    if (g_font) DeleteObject(g_font);
    if (g_mtx) ReleaseMutex(g_mtx);
    return 0;
}
