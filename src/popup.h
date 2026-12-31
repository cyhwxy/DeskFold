#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "shell_util.h"

extern std::atomic<bool> g_popupVisible;

constexpr UINT WM_APP_POPUP_KEY = WM_APP + 11;

struct IconResult;
struct FolderEnumResult;

struct PopupPalette {
    D2D1_COLOR_F bg, text, secondary, hover, pressed, skeleton, scroll, border, accent;
};

class Popup {
public:
    static Popup& Instance();

    bool Init(HINSTANCE hInst);
    void Show(const std::wstring& folderPath, const RECT& iconRectScreen);
    void Hide();
    void Prefetch(const std::wstring& folderPath);

    bool Visible() const { return visible_; }
    HWND Hwnd() const { return hwnd_; }
    const std::wstring& FolderPath() const { return folderPath_; }
    RECT ScreenRect() const;

    void OnIconReady(IconResult* res);
    void OnFolderEnum(FolderEnumResult* res);
    void OnKey(UINT vk);

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    struct Item {
        std::wstring name;
        std::wstring path;
        std::wstring parsing;
        bool isFolder = false;
        ComPtr<ID2D1Bitmap> bmp;
        ComPtr<IDWriteTextLayout> layout;
        double iconAppearMs = 0;  // QpcMs when a freshly arrived icon starts fading in
    };

    struct FolderCache {
        uint64_t tick = 0;
        std::vector<Item> items;
    };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    bool EnsureRenderTarget();
    bool EnsureBackBuffer(int wPx, int hPa);
    void ReleaseBackBuffer();
    void DiscardRenderTarget();
    void ApplyTheme();
    void RefreshTheme();
    void CreateBrushes();
    void CreateItemLayouts();
    void ApplyCachedIcons();
    void EnqueueAsyncIcons();
    ComPtr<ID2D1Bitmap> IconToBitmap(HICON hicon);
    void PaintInternal(HDC outDc);
    int HitIndex(POINT clientPt) const;
    void Activate(int idx);
    void SetHover(int idx);
    void EnsureSelVisible();
    void ClearContent();
    void EnsureAnimTimer();
    void KillAnimTimer();
    void OnAnimTimer();

    void OnMouseMove(POINT pt);
    void OnLButtonDown(POINT pt);
    void OnLButtonUp(POINT pt);
    void OnMouseLeave();
    void OnMouseWheel(int delta);

    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    bool visible_ = false;
    bool dark_ = false;
    uint32_t accentRgb_ = 0x0078D4;  // live Windows accent colour (0xRRGGBB)
    UINT dpi_ = 96;
    float scale_ = 1.0f;
    int iconPx_ = 48;
    int widthPx_ = 0, heightPx_ = 0;
    UINT32 rtW_ = 0, rtH_ = 0;
    UINT rtDpi_ = 0;
    float widthDip_ = 0, heightDip_ = 0;
    int cols_ = 1, totalRows_ = 1, visibleRows_ = 1, scrollRow_ = 0;
    int hover_ = -1, sel_ = -1, pressed_ = -1;
    int hoverFrom_ = -1;
    double hoverAnimT0_ = 0;
    std::wstring folderPath_;
    std::vector<Item> items_;
    PopupPalette colors_{};

    // Window animation (fade + slide) driven by DWM layered alpha; only runs
    // while an animation is in flight, then the timer is killed (0% idle CPU).
    UINT_PTR animTimer_ = 0;
    bool closing_ = false;
    bool winAnimActive_ = false;
    bool winAnimHideAtEnd_ = false;
    double winAnimT0_ = 0;
    double winAnimDur_ = 1;
    float winAlphaFrom_ = 255, winAlphaTo_ = 255;
    int winAlpha_ = 255;
    int winAnimX_ = 0, winYFrom_ = 0, winYTo_ = 0;

    // Device-dependent icon bitmaps (key: parsing|px|t or i). Kept across Hide;
    // cleared only when the render target is discarded.
    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>> iconCache_;
    // Fresh enumerations + item text layouts (layouts are reusable across shows).
    std::unordered_map<std::wstring, FolderCache> folderCache_;
    std::unordered_map<std::wstring, uint64_t> lastPrefetch_;

    ComPtr<ID2D1Factory> d2dFactory_;
    // Software (GDI-backed) Direct2D render target: no D3D11/DXGI device, no
    // extra driver threads, ~2MB working set instead of ~40MB for a HWND RT.
    ComPtr<ID2D1DCRenderTarget> rt_;
    HDC memDC_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ dibOld_ = nullptr;
    ComPtr<IDWriteFactory> dw_;
    ComPtr<IDWriteTextFormat> itemFormat_;
    ComPtr<IDWriteTextFormat> headerFormat_;
    ComPtr<IDWriteTextFormat> emptyFormat_;

    ComPtr<IDWriteTextLayout> headerLayout_;
    ComPtr<IDWriteTextLayout> emptyLayout_;

    ComPtr<ID2D1SolidColorBrush> bgBrush_;
    ComPtr<ID2D1SolidColorBrush> textBrush_;
    ComPtr<ID2D1SolidColorBrush> secondaryBrush_;
    ComPtr<ID2D1SolidColorBrush> hoverBrush_;
    ComPtr<ID2D1SolidColorBrush> pressedBrush_;
    ComPtr<ID2D1SolidColorBrush> skeletonBrush_;
    ComPtr<ID2D1SolidColorBrush> scrollBrush_;
    ComPtr<ID2D1SolidColorBrush> borderBrush_;
    ComPtr<ID2D1SolidColorBrush> accentBrush_;
};
