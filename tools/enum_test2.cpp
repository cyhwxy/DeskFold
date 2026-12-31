// Step-by-step probe of shell enumeration APIs.
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <cstdio>
#include <string>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "shlwapi.lib")
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;

int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (argc < 2) return 1;
    std::wstring path = argv[1];

    PWSTR desk = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desk))) {
        wprintf(L"FOLDERID_Desktop = %s\n", desk);
        CoTaskMemFree(desk);
    }

    ComPtr<IShellItem> folder;
    HRESULT hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&folder));
    wprintf(L"SHCreateItemFromParsingName hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr)) return 1;

    ComPtr<IEnumShellItems> enumer;
    hr = folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&enumer));
    wprintf(L"BindToHandler(BHID_EnumItems) hr=0x%08lx enumer=%p\n", (unsigned long)hr, enumer.Get());
    if (FAILED(hr)) return 1;

    for (int i = 0; i < 5; ++i) {
        ComPtr<IShellItem> child;
        ULONG fetched = 0;
        hr = enumer->Next(1, child.GetAddressOf(), &fetched);
        wprintf(L"Next[%d] hr=0x%08lx fetched=%lu\n", i, (unsigned long)hr, fetched);
        if (hr != S_OK) break;
        SFGAOF attr = 0;
        HRESULT ahr = child->GetAttributes(SFGAO_FOLDER | SFGAO_HIDDEN | SFGAO_STREAM, &attr);
        PWSTR nm = nullptr;
        child->GetDisplayName(SIGDN_NORMALDISPLAY, &nm);
        wprintf(L"  attr hr=0x%08lx attr=0x%08lx name=%s\n", (unsigned long)ahr, (unsigned long)attr, nm ? nm : L"");
        if (nm) CoTaskMemFree(nm);
    }

    // Compare with the classic SHBindToObject + IShellFolder path
    ComPtr<IShellFolder> sf;
    hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&sf));
    wprintf(L"as IShellFolder hr=0x%08lx\n", (unsigned long)hr);
    return 0;
}
