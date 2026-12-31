#pragma once

#include <windows.h>
#include <dwmapi.h>
#include <cstdint>
#include <string>
#include <vector>

#pragma comment(lib, "dwmapi.lib")

struct DeskItem {
    std::wstring name;     // display name
    std::wstring path;     // filesystem path if available, otherwise parsing path
    std::wstring parsing;  // absolute parsing path (for SHCreateItemFromParsingName)
    bool isFolder = false;
};

struct DesktopHit {
    std::wstring name;
    RECT rect{};  // screen coordinates
};

constexpr int kMaxItems = 300;

HRESULT EnumerateDeskItems(const std::wstring& folderPath,
                             std::vector<DeskItem>& items,
                             bool* truncated = nullptr);

// Get a shell image (icon or thumbnail) for a parsing path. Caller owns the HICON (DestroyIcon).
// iconOnly=true forces the plain icon (fast, no thumbnail extraction).
HICON GetShellItemImage(const std::wstring& parsingPath, int px, bool iconOnly);

HWND GetDesktopListView();
bool IsDesktopWindow(HWND hwnd);
bool HitTestDesktopItem(HWND listView, POINT pt, DesktopHit& hit);
// Enumerate all desktop items (name + screen rect) via MSAA.
bool EnumerateDesktopItems(HWND listView, std::vector<DesktopHit>& out);
bool ResolveDesktopFolderPath(const std::wstring& displayName, std::wstring& outPath);

inline bool ReadAppsUseDarkTheme() {
    DWORD v = 1, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) != ERROR_SUCCESS)
        return false;
    return v == 0;
}

// Current Windows accent colour as 0xRRGGBB. Reads the DWM AccentColor value
// (stored 0xAABBGGRR) and falls back to DwmGetColorizationColor.
inline bool ReadWindowsAccentColor(uint32_t& rgbOut) {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
                     RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS) {
        DWORD rgb = ((v & 0xFF) << 16) | (v & 0xFF00) | ((v >> 16) & 0xFF);
        if (rgb != 0) {
            rgbOut = rgb;
            return true;
        }
    }
    DWORD c = 0;
    BOOL opaque = FALSE;
    if (SUCCEEDED(DwmGetColorizationColor(&c, &opaque))) {
        rgbOut = c & 0xFFFFFF;
        return true;
    }
    return false;
}
