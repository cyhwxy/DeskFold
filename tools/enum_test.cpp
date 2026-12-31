// Standalone probe: compile with build.bat env to test EnumerateDeskItems on a folder.
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#include "../src/shell_util.h"

int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (argc < 2) return 1;
    std::vector<DeskItem> items;
    bool trunc = false;
    HRESULT hr = EnumerateDeskItems(argv[1], items, &trunc);
    wprintf(L"hr=0x%08lx count=%zu trunc=%d\n", (unsigned long)hr, items.size(), (int)trunc);
    for (auto& it : items) wprintf(L"  [%d] %s | %s | %s\n", (int)it.isFolder, it.name.c_str(), it.path.c_str(), it.parsing.c_str());
    return 0;
}
