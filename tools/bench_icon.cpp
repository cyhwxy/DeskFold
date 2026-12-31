// Micro-benchmark: icon retrieval costs for .lnk items in a folder.
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <cstdio>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;

static double NowMs() {
    static LARGE_INTEGER f{};
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (argc < 2) return 1;
    std::wstring dir = argv[1];
    std::vector<std::wstring> files;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                files.push_back(dir + L"\\" + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    wprintf(L"files=%zu\n", files.size());

    for (int round = 0; round < 2; ++round) {
        wprintf(L"--- round %d: IShellItemImageFactory per-item ---\n", round);
        double tAll = NowMs();
        for (auto& f : files) {
            double t0 = NowMs();
            ComPtr<IShellItem> item;
            HRESULT hr = SHCreateItemFromParsingName(f.c_str(), nullptr, IID_PPV_ARGS(&item));
            double t1 = NowMs();
            ComPtr<IShellItemImageFactory> fac;
            if (SUCCEEDED(hr)) hr = item.As(&fac);
            HBITMAP hbm = nullptr;
            HRESULT hr2 = FAILED(hr) ? hr : fac->GetImage(SIZE{48, 48}, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &hbm);
            double t2 = NowMs();
            wprintf(L"  create=%.1fms getimage=%.1fms hr=0x%08lx %s\n", t1 - t0, t2 - t1, (unsigned long)hr2,
                    f.c_str() + dir.size() + 1);
            if (hbm) DeleteObject(hbm);
        }
        wprintf(L"  total=%.1fms\n", NowMs() - tAll);
    }

    for (int round = 0; round < 2; ++round) {
        wprintf(L"--- round %d: SHGetFileInfoW(SHGFI_ICON|LARGEICON) ---\n", round);
        for (auto& f : files) {
            double t0 = NowMs();
            SHFILEINFOW sfi{};
            DWORD_PTR r = SHGetFileInfoW(f.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON);
            double t1 = NowMs();
            wprintf(L"  %.1fms r=%p %s\n", t1 - t0, (void*)r, f.c_str() + dir.size() + 1);
            if (sfi.hIcon) DestroyIcon(sfi.hIcon);
        }
    }

    // Parallel IShellItemImageFactory across threads (each thread CoInit MTA)
    {
        wprintf(L"--- parallel GetImage (1 thread per item) ---\n");
        double tAll = NowMs();
        std::vector<std::thread> ths;
        std::atomic<int> done{0};
        for (auto& f : files) {
            ths.emplace_back([&, f]() {
                CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                double t0 = NowMs();
                ComPtr<IShellItem> item;
                if (SUCCEEDED(SHCreateItemFromParsingName(f.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
                    ComPtr<IShellItemImageFactory> fac;
                    if (SUCCEEDED(item.As(&fac))) {
                        HBITMAP hbm = nullptr;
                        if (SUCCEEDED(fac->GetImage(SIZE{48, 48}, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &hbm))) {
                            if (hbm) DeleteObject(hbm);
                        }
                    }
                }
                wprintf(L"  thread done in %.1fms\n", NowMs() - t0);
                CoUninitialize();
                done++;
            });
        }
        for (auto& t : ths) t.join();
        wprintf(L"  parallel total=%.1fms\n", NowMs() - tAll);
    }
    return 0;
}
