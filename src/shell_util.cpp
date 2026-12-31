#define NOMINMAX
#include "shell_util.h"
#include "trace.h"

#include <shobjidl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <oleacc.h>
#include <wrl/client.h>
#include <algorithm>
#include <mutex>

using Microsoft::WRL::ComPtr;

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "oleacc.lib")

HRESULT EnumerateDeskItems(const std::wstring& folderPath,
                             std::vector<DeskItem>& items,
                             bool* truncated) {
    items.clear();
    if (truncated) *truncated = false;

    ComPtr<IShellItem> folder;
    HRESULT hr = SHCreateItemFromParsingName(folderPath.c_str(), nullptr, IID_PPV_ARGS(&folder));
    if (FAILED(hr)) return hr;

    ComPtr<IEnumShellItems> enumer;
    hr = folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&enumer));
    if (FAILED(hr)) return hr;

    for (;;) {
        ComPtr<IShellItem> child;
        hr = enumer->Next(1, &child, nullptr);
        if (hr != S_OK) break;

        SFGAOF attr = 0;
        if (FAILED(child->GetAttributes(SFGAO_FOLDER | SFGAO_HIDDEN, &attr)))
            continue;
        if (attr & SFGAO_HIDDEN) continue;

        DeskItem it;
        it.isFolder = (attr & SFGAO_FOLDER) != 0;

        PWSTR p = nullptr;
        if (SUCCEEDED(child->GetDisplayName(SIGDN_NORMALDISPLAY, &p))) {
            it.name = p;
            CoTaskMemFree(p);
            p = nullptr;
        }
        if (it.name.empty()) continue;

        if (SUCCEEDED(child->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
            it.path = p;
            CoTaskMemFree(p);
            p = nullptr;
        }
        if (SUCCEEDED(child->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &p))) {
            it.parsing = p;
            CoTaskMemFree(p);
            p = nullptr;
        }
        if (it.parsing.empty()) it.parsing = it.path;
        if (it.path.empty()) it.path = it.parsing;
        if (it.parsing.empty()) continue;

        items.push_back(std::move(it));
        if ((int)items.size() >= kMaxItems) {
            if (truncated) *truncated = true;
            break;
        }
    }

    std::sort(items.begin(), items.end(), [](const DeskItem& a, const DeskItem& b) {
        if (a.isFolder != b.isFolder) return a.isFolder;
        return StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0;
    });
    return S_OK;
}

HICON GetShellItemImage(const std::wstring& parsingPath, int px, bool iconOnly) {
    ComPtr<IShellItem> item;
    HRESULT hr = SHCreateItemFromParsingName(parsingPath.c_str(), nullptr, IID_PPV_ARGS(&item));
    if (FAILED(hr)) {
        Trace(L"GetShellItemImage: SHCreateItemFromParsingName hr=0x%08lX path=%s", (unsigned long)hr, parsingPath.c_str());
        return nullptr;
    }
    ComPtr<IShellItemImageFactory> fac;
    if (FAILED(item.As(&fac))) return nullptr;

    HBITMAP hbm = nullptr;
    SIIGBF flags = SIIGBF_BIGGERSIZEOK;
    if (iconOnly) flags |= SIIGBF_ICONONLY;
    hr = fac->GetImage(SIZE{px, px}, flags, &hbm);
    if (FAILED(hr) || !hbm) {
        Trace(L"GetShellItemImage: GetImage hr=0x%08lX hbm=%p px=%d iconOnly=%d path=%s", (unsigned long)hr, (void*)hbm, px, (int)iconOnly, parsingPath.c_str());
        return nullptr;
    }

    BITMAP bm{};
    HBITMAP hbmMask = nullptr;
    if (GetObjectW(hbm, sizeof(bm), &bm))
        hbmMask = CreateBitmap(bm.bmWidth, bm.bmHeight, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = hbm;
    ii.hbmMask = hbmMask;
    HICON hicon = CreateIconIndirect(&ii);
    if (!hicon) Trace(L"GetShellItemImage: CreateIconIndirect FAIL bm=%dx%d bpp=%d err=%lu", (int)bm.bmWidth, (int)bm.bmHeight, (int)bm.bmBitsPixel, GetLastError());
    if (hbmMask) DeleteObject(hbmMask);
    DeleteObject(hbm);
    return hicon;
}

static HWND FindDefView() {
    HWND progman = FindWindowW(L"Progman", nullptr);
    HWND def = progman ? FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr) : nullptr;
    if (def) return def;

    struct Ctx { HWND def; } ctx{nullptr};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        wchar_t cls[32]{};
        GetClassNameW(h, cls, 31);
        if (_wcsicmp(cls, L"WorkerW") == 0) {
            HWND d = FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr);
            if (d) {
                ((Ctx*)lp)->def = d;
                return FALSE;
            }
        }
        return TRUE;
    }, (LPARAM)&ctx);
    return ctx.def;
}

HWND GetDesktopListView() {
    static HWND cached = nullptr;
    if (cached && IsWindow(cached)) return cached;
    cached = nullptr;
    HWND def = FindDefView();
    if (!def) return nullptr;
    cached = FindWindowExW(def, nullptr, L"SysListView32", nullptr);
    return cached;
}

bool IsDesktopWindow(HWND hwnd) {
    if (!hwnd) return false;
    wchar_t cls[64]{};
    if (!GetClassNameW(hwnd, cls, 63)) return false;
    if (!_wcsicmp(cls, L"Progman") || !_wcsicmp(cls, L"WorkerW") ||
        !_wcsicmp(cls, L"SHELLDLL_DefView") || !_wcsicmp(cls, L"SysListView32"))
        return true;
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (root && root != hwnd) {
        if (GetClassNameW(root, cls, 63) &&
            (!_wcsicmp(cls, L"Progman") || !_wcsicmp(cls, L"WorkerW")))
            return true;
    }
    return false;
}

static ComPtr<IAccessible> DesktopAcc(HWND lv) {
    static ComPtr<IAccessible> s_acc;
    static HWND s_lv = nullptr;
    if (!s_acc || s_lv != lv) {
        s_acc.Reset();
        s_lv = lv;
        if (FAILED(AccessibleObjectFromWindow(lv, (DWORD)OBJID_CLIENT, IID_IAccessible,
                                              (void**)s_acc.GetAddressOf())))
            return nullptr;
    }
    return s_acc;
}

// The desktop listview window can sit at an offset from the virtual-screen
// origin (seen when the display layout changes / a virtual monitor appears)
// while MSAA continues to report item coordinates relative to the window's
// old origin. Normalize MSAA rects back into physical screen coordinates.
static POINT DesktopAccOffset(HWND lv) {
    RECT r{};
    GetWindowRect(lv, &r);
    return POINT{r.left - GetSystemMetrics(SM_XVIRTUALSCREEN),
                 r.top - GetSystemMetrics(SM_YVIRTUALSCREEN)};
}

bool EnumerateDesktopItems(HWND lv, std::vector<DesktopHit>& out) {
    out.clear();
    if (!lv || !IsWindow(lv)) return false;
    ComPtr<IAccessible> accp = DesktopAcc(lv);
    if (!accp) return false;
    IAccessible* acc = accp.Get();
    long n = 0;
    if (FAILED(acc->get_accChildCount(&n)) || n <= 0) return false;
    POINT off = DesktopAccOffset(lv);
    out.reserve((size_t)n);
    for (long i = 1; i <= n; ++i) {
        VARIANT child;
        VariantInit(&child);
        child.vt = VT_I4;
        child.lVal = i;
        BSTR name = nullptr;
        if (FAILED(acc->get_accName(child, &name)) || !name) continue;
        DesktopHit h;
        h.name.assign(name, SysStringLen(name));
        SysFreeString(name);
        long l = 0, t = 0, w = 0, hh = 0;
        if (FAILED(acc->accLocation(&l, &t, &w, &hh, child))) continue;
        h.rect = RECT{l - off.x, t - off.y, l + w - off.x, t + hh - off.y};
        out.push_back(std::move(h));
    }
    return !out.empty();
}

bool HitTestDesktopItem(HWND lv, POINT pt, DesktopHit& hit) {
    if (!lv || !IsWindow(lv)) return false;

    ComPtr<IAccessible> s_acc = DesktopAcc(lv);
    if (!s_acc) return false;

    VARIANT v;
    VariantInit(&v);
    if (FAILED(s_acc->accHitTest(pt.x, pt.y, &v))) {
        s_acc.Reset();
        return false;
    }

    ComPtr<IAccessible> childAcc;
    VARIANT childId;
    VariantInit(&childId);
    if (v.vt == VT_I4) {
        if (v.lVal == 0) return false;  // desktop background, not an item
        childId = v;
    } else if (v.vt == VT_DISPATCH && v.pdispVal) {
        if (FAILED(v.pdispVal->QueryInterface(IID_PPV_ARGS(&childAcc)))) return false;
        childId.vt = VT_I4;
        childId.lVal = CHILDID_SELF;
    } else {
        return false;
    }

    IAccessible* acc = childAcc ? childAcc.Get() : s_acc.Get();
    BSTR name = nullptr;
    if (FAILED(acc->get_accName(childId, &name)) || !name) return false;
    hit.name.assign(name, SysStringLen(name));
    SysFreeString(name);
    if (hit.name.empty()) return false;

    long l = 0, t = 0, w = 0, h = 0;
    POINT off = DesktopAccOffset(lv);
    if (SUCCEEDED(acc->accLocation(&l, &t, &w, &h, childId))) {
        hit.rect = RECT{l - off.x, t - off.y, l + w - off.x, t + h - off.y};
    } else {
        hit.rect = RECT{pt.x - 16, pt.y - 16, pt.x + 16, pt.y + 16};
    }
    return true;
}

bool ResolveDesktopFolderPath(const std::wstring& displayName, std::wstring& outPath) {
    static std::wstring s_user, s_public;
    static bool s_inited = false;
    if (!s_inited) {
        s_inited = true;
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, KF_FLAG_DONT_VERIFY, nullptr, &p))) {
            s_user = p;
            CoTaskMemFree(p);
        }
        p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_PublicDesktop, KF_FLAG_DONT_VERIFY, nullptr, &p))) {
            s_public = p;
            CoTaskMemFree(p);
        }
    }
    const std::wstring* dirs[2] = {&s_user, &s_public};
    for (auto* dir : dirs) {
        if (dir->empty()) continue;
        std::wstring cand = *dir + L"\\" + displayName;
        DWORD a = GetFileAttributesW(cand.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
            outPath = std::move(cand);
            return true;
        }
    }
    return false;
}
