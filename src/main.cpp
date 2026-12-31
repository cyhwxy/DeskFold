#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <shellapi.h>

#include <atomic>
#include <string>
#include <vector>

#include "icon_worker.h"
#include "popup.h"
#include "shell_util.h"
#include "trace.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace {

constexpr UINT WM_APP_CLICK_AT = WM_APP + 10;
constexpr UINT WM_APP_FOREGROUND = WM_APP + 12;
constexpr UINT WM_APP_TRAY = WM_APP + 13;
constexpr UINT WM_APP_RCLICK = WM_APP + 14;
constexpr UINT WM_APP_MOUSEMOVE = WM_APP + 15;
constexpr UINT WM_APP_DESKTOP_DIRTY = WM_APP + 16;
constexpr UINT kTrayId = 1;
constexpr UINT kCmdExit = 1;
constexpr UINT_PTR kDesktopDirtyTimer = 1;

HWND g_mainHwnd = nullptr;
HINSTANCE g_hInst = nullptr;
HHOOK g_mouseHook = nullptr;
HHOOK g_kbdHook = nullptr;

// Cached desktop item rects + resolved folder path (empty when not a folder).
struct DesktopRectEntry {
    std::wstring name;
    RECT rect{};
    std::wstring folderPath;
};
std::vector<DesktopRectEntry> g_desktopRects;

void AddTrayIcon() {
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = g_mainHwnd;
    nid.uID = kTrayId;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                  GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                  LR_DEFAULTCOLOR);
    if (!nid.hIcon) nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"DeskFold — 单击桌面文件夹原地展开");
    Shell_NotifyIconW(NIM_ADD, &nid);
}

void RemoveTrayIcon() {
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = g_mainHwnd;
    nid.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, kCmdExit, L"退出 DeskFold");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_mainHwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, g_mainHwnd, nullptr);
    DestroyMenu(menu);
    PostMessageW(g_mainHwnd, WM_NULL, 0, 0);
}

bool IsPointOnDesktop(POINT pt, HWND* outAt) {
    HWND at = WindowFromPoint(pt);
    if (outAt) *outAt = at;
    if (!at) return false;
    HWND lv = GetDesktopListView();
    if (lv && (at == lv || IsChild(lv, at))) return true;
    HWND root = GetAncestor(at, GA_ROOT);
    return root && IsDesktopWindow(root);
}

// One-shot MSAA enumeration of every desktop icon (name + screen rect + folder path).
void RebuildDesktopRects() {
    g_desktopRects.clear();
    HWND lv = GetDesktopListView();
    if (!lv) return;
    std::vector<DesktopHit> hits;
    if (!EnumerateDesktopItems(lv, hits)) return;
    g_desktopRects.reserve(hits.size());
    for (auto& h : hits) {
        DesktopRectEntry e;
        e.name = std::move(h.name);
        e.rect = h.rect;
        ResolveDesktopFolderPath(e.name, e.folderPath);
        g_desktopRects.push_back(std::move(e));
    }
    Trace(L"RebuildDesktopRects: %d items", (int)g_desktopRects.size());
}

// Called on throttled mouse-move messages: warm the folder cache + icons before the click.
void OnHoverMove(POINT pt) {
    Popup& popup = Popup::Instance();
    if (popup.Visible()) return;
    for (const auto& e : g_desktopRects) {
        if (!PtInRect(&e.rect, pt)) continue;
        if (e.folderPath.empty()) return;
        if (!IsPointOnDesktop(pt, nullptr)) return;
        popup.Prefetch(e.folderPath);
        return;
    }
}

void OnClickAt(POINT pt) {
    double t0 = QpcMs();
    Popup& popup = Popup::Instance();
    if (popup.Visible()) {
        RECT pr = popup.ScreenRect();
        if (PtInRect(&pr, pt)) return;  // popup handles its own mouse input
    }

    // Fast path: cached desktop rects, no MSAA round-trip.
    for (const auto& e : g_desktopRects) {
        if (!PtInRect(&e.rect, pt)) continue;
        if (!IsPointOnDesktop(pt, nullptr)) {
            Trace(L"OnClickAt fast '%s' not-on-desktop (%ld,%ld)", e.name.c_str(), pt.x, pt.y);
            popup.Hide();
            return;
        }
        if (e.folderPath.empty()) {
            Trace(L"OnClickAt fast '%s' not-a-folder (%ld,%ld)", e.name.c_str(), pt.x, pt.y);
            popup.Hide();
            return;
        }
        if (popup.Visible() && _wcsicmp(popup.FolderPath().c_str(), e.folderPath.c_str()) == 0)
            return;
        Trace(L"OnClickAt fast '%s' +%.2fms", e.name.c_str(), QpcMs() - t0);
        popup.Show(e.folderPath, e.rect);
        Trace(L"  Show done +%.2fms", QpcMs() - t0);
        return;
    }

    // Slow path: point not covered by the cache (empty desktop area or stale cache).
    HWND at = WindowFromPoint(pt);
    wchar_t cls[64]{};
    if (at) GetClassNameW(at, cls, 63);
    Trace(L"OnClickAt slow (%ld,%ld) +%.2fms at=%p cls=%s", pt.x, pt.y, QpcMs() - t0, (void*)at, cls);
    HWND lv = GetDesktopListView();
    bool onDesktop = false;
    if (at) {
        if (lv && (at == lv || IsChild(lv, at))) {
            onDesktop = true;
        } else {
            HWND root = GetAncestor(at, GA_ROOT);
            if (root && IsDesktopWindow(root)) onDesktop = true;
        }
    }
    if (!onDesktop) {
        popup.Hide();
        return;
    }

    DesktopHit hit;
    if (!lv || !HitTestDesktopItem(lv, pt, hit)) {
        Trace(L"  hit FAIL +%.2fms", QpcMs() - t0);
        popup.Hide();
        return;
    }
    Trace(L"  hit='%s' rect=(%ld,%ld,%ld,%ld) +%.2fms", hit.name.c_str(), hit.rect.left,
          hit.rect.top, hit.rect.right, hit.rect.bottom, QpcMs() - t0);

    std::wstring folder;
    if (!ResolveDesktopFolderPath(hit.name, folder)) {
        popup.Hide();
        return;
    }

    Trace(L"  folder='%s' +%.2fms", folder.c_str(), QpcMs() - t0);
    if (popup.Visible() && _wcsicmp(popup.FolderPath().c_str(), folder.c_str()) == 0) return;
    popup.Show(folder, hit.rect);
    Trace(L"  Show done +%.2fms", QpcMs() - t0);
    // We found an item the cached rects did not cover -> refresh them shortly.
    PostMessageW(g_mainHwnd, WM_APP_DESKTOP_DIRTY, 0, 0);
}

void OnRClick() {
    Popup& popup = Popup::Instance();
    if (!popup.Visible()) return;
    POINT pt;
    GetCursorPos(&pt);
    RECT pr = popup.ScreenRect();
    if (PtInRect(&pr, pt)) return;  // right-click inside popup: ignore
    popup.Hide();
}

void OnForeground(HWND fg) {
    Popup& popup = Popup::Instance();
    if (!popup.Visible()) return;
    if (fg == popup.Hwnd()) return;
    if (IsDesktopWindow(fg)) return;
    popup.Hide();
}

void CALLBACK ForegroundProc(HWINEVENTHOOK, DWORD, HWND hwnd, LONG, LONG, DWORD, DWORD) {
    if (g_popupVisible.load(std::memory_order_relaxed) && g_mainHwnd)
        PostMessageW(g_mainHwnd, WM_APP_FOREGROUND, (WPARAM)hwnd, 0);
}

void CALLBACK DesktopObjectProc(HWINEVENTHOOK, DWORD, HWND hwnd, LONG, LONG, DWORD, DWORD) {
    if (!g_mainHwnd || !hwnd) return;
    HWND lv = GetDesktopListView();
    if (!lv) return;
    if (hwnd != lv && hwnd != GetParent(lv)) return;
    static ULONGLONG s_lastPost = 0;
    ULONGLONG now = GetTickCount64();
    if (now - s_lastPost < 300) return;
    s_lastPost = now;
    PostMessageW(g_mainHwnd, WM_APP_DESKTOP_DIRTY, 0, 0);
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_APP_CLICK_AT:
            OnClickAt(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        case WM_APP_RCLICK:
            OnRClick();
            return 0;
        case WM_APP_MOUSEMOVE:
            OnHoverMove(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        case WM_APP_DESKTOP_DIRTY:
            SetTimer(hwnd, kDesktopDirtyTimer, 350, nullptr);
            return 0;
        case WM_TIMER:
            if (wp == kDesktopDirtyTimer) {
                KillTimer(hwnd, kDesktopDirtyTimer);
                RebuildDesktopRects();
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        case WM_APP_POPUP_KEY:
            Popup::Instance().OnKey((UINT)wp);
            return 0;
        case WM_APP_FOREGROUND:
            OnForeground((HWND)wp);
            return 0;
        case WM_APP_TRAY:
            if ((UINT)lp == WM_RBUTTONUP || (UINT)lp == WM_CONTEXTMENU) ShowTrayMenu();
            return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == kCmdExit) {
                DestroyWindow(hwnd);
                return 0;
            }
            return 0;
        case WM_DESTROY:
            RemoveTrayIcon();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

LRESULT CALLBACK MouseHookProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        auto* ms = (const MSLLHOOKSTRUCT*)lp;
        if (wp == WM_LBUTTONDOWN) {
            PostMessageW(g_mainHwnd, WM_APP_CLICK_AT, 0, MAKELPARAM(ms->pt.x, ms->pt.y));
        } else if (wp == WM_RBUTTONDOWN) {
            if (g_popupVisible.load(std::memory_order_relaxed))
                PostMessageW(g_mainHwnd, WM_APP_RCLICK, 0, 0);
        } else if (wp == WM_MOUSEMOVE) {
            static ULONGLONG s_lastMove = 0;
            ULONGLONG now = GetTickCount64();
            if (now - s_lastMove >= 25) {
                s_lastMove = now;
                PostMessageW(g_mainHwnd, WM_APP_MOUSEMOVE, 0, MAKELPARAM(ms->pt.x, ms->pt.y));
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

LRESULT CALLBACK KbdHookProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN)) {
        if (g_popupVisible.load(std::memory_order_relaxed)) {
            auto* ks = (const KBDLLHOOKSTRUCT*)lp;
            switch (ks->vkCode) {
                case VK_ESCAPE:
                case VK_RETURN:
                case VK_SPACE:
                case VK_LEFT:
                case VK_RIGHT:
                case VK_UP:
                case VK_DOWN:
                    PostMessageW(g_mainHwnd, WM_APP_POPUP_KEY, ks->vkCode, 0);
                    return 1;
                default:
                    break;
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

DWORD WINAPI HookThread(LPVOID) {
    g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseHookProc, g_hInst, 0);
    g_kbdHook = SetWindowsHookExW(WH_KEYBOARD_LL, KbdHookProc, g_hInst, 0);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    g_hInst = hInst;

    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\DeskFold_SingleInstance_v1");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"DeskFoldMain";
    RegisterClassExW(&wc);
    g_mainHwnd = CreateWindowExW(0, L"DeskFoldMain", L"DeskFold", WS_OVERLAPPED, 0, 0, 0, 0,
                                 nullptr, nullptr, hInst, nullptr);
    if (!g_mainHwnd) return 1;

    {
        double t0 = QpcMs();
        Popup::Instance().Init(hInst);  // includes D2D prewarm
        Trace(L"startup: popup init (prewarm) %.2fms", QpcMs() - t0);
        t0 = QpcMs();
        StartIconWorkers();
        AddTrayIcon();
        RebuildDesktopRects();
        Trace(L"startup: workers+tray+rects %.2fms", QpcMs() - t0);
    }

    SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, ForegroundProc, 0, 0,
                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_LOCATIONCHANGE, nullptr, DesktopObjectProc,
                    0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    CreateThread(nullptr, 0, HookThread, nullptr, 0, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}
