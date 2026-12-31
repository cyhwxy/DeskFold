#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "shell_util.h"

constexpr UINT WM_APP_ICON_READY = WM_APP + 1;
constexpr UINT WM_APP_FOLDER_ENUM = WM_APP + 2;

struct IconResult {
    std::wstring parsing;
    int px = 0;
    bool thumb = false;  // true: thumbnail/iconOnly=false, false: plain icon only
    HICON icon = nullptr;
};

struct FolderEnumResult {
    std::wstring folder;
    std::vector<DeskItem> items;
};

// Starts a small pool of MTA worker threads (3). Idle workers block on a CV (0 CPU).
void StartIconWorkers();

// High priority: fetch icon (thumb=false -> IShellItemImageFactory iconOnly=true)
// or thumbnail (thumb=true -> iconOnly=false) for one item; posts WM_APP_ICON_READY.
void EnqueueIconRequest(HWND notifyHwnd, std::wstring parsing, int px, bool thumb);

// Low priority: enumerate folder and prefetch plain icons for its items;
// posts WM_APP_FOLDER_ENUM with the item list.
void EnqueueFolderPrefetch(HWND notifyHwnd, std::wstring folder, int px);
