#define NOMINMAX
#include "popup.h"
#include "icon_worker.h"
#include "trace.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwchar>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")

std::atomic<bool> g_popupVisible{false};

namespace {

constexpr float kPad = 10.0f;
constexpr float kHeaderH = 26.0f;
constexpr float kCellW = 78.0f;
constexpr float kCellH = 94.0f;
constexpr float kIconDip = 48.0f;
constexpr float kIconTop = 6.0f;
constexpr float kTextGap = 5.0f;
constexpr float kTextH = 34.0f;
constexpr int kMaxCols = 4;
constexpr int kMaxRows = 4;
constexpr float kRadius = 6.0f;         // cell highlight rounding
constexpr float kWindowRadius = 8.0f;   // matches Win11 DWM popup rounding
constexpr uint64_t kEnumCacheTtlMs = 5000;
constexpr size_t kIconCacheMax = 1024;

// Animation timings (ms) and slide distances (DIP).
constexpr double kOpenAnimMs = 150.0;
constexpr double kSwitchAnimMs = 90.0;
constexpr double kCloseAnimMs = 90.0;
constexpr double kHoverAnimMs = 110.0;
constexpr double kIconFadeMs = 120.0;
constexpr float kOpenSlideDip = 6.0f;
constexpr float kCloseSlideDip = 3.0f;
constexpr UINT_PTR kAnimTimerId = 1;
constexpr UINT kAnimIntervalMs = 15;

inline float EaseOutCubic(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

PopupPalette MakeLight() {
    PopupPalette p;
    p.bg = D2D1::ColorF(0xF9F9F9, 1.0f);
    p.text = D2D1::ColorF(0x1B1B1B, 1.0f);
    p.secondary = D2D1::ColorF(0x606060, 1.0f);
    p.hover = D2D1::ColorF(0x000000, 0.045f);
    p.pressed = D2D1::ColorF(0x000000, 0.085f);
    p.skeleton = D2D1::ColorF(0x000000, 0.06f);
    p.scroll = D2D1::ColorF(0x000000, 0.22f);
    p.border = D2D1::ColorF(0x000000, 0.08f);
    p.accent = D2D1::ColorF(0x0067C0, 1.0f);
    return p;
}

PopupPalette MakeDark() {
    PopupPalette p;
    p.bg = D2D1::ColorF(0x2B2B2B, 1.0f);
    p.text = D2D1::ColorF(0xFFFFFF, 1.0f);
    p.secondary = D2D1::ColorF(0xC8C8C8, 1.0f);
    p.hover = D2D1::ColorF(0xFFFFFF, 0.06f);
    p.pressed = D2D1::ColorF(0xFFFFFF, 0.10f);
    p.skeleton = D2D1::ColorF(0xFFFFFF, 0.08f);
    p.scroll = D2D1::ColorF(0xFFFFFF, 0.28f);
    p.border = D2D1::ColorF(0xFFFFFF, 0.08f);
    p.accent = D2D1::ColorF(0x60CDFF, 1.0f);
    return p;
}

std::wstring IconKey(const std::wstring& parsing, int px, bool thumb) {
    std::wstring k = parsing;
    k += L'|';
    k += std::to_wstring(px);
    k += thumb ? L't' : L'i';
    return k;
}

void AddEllipsis(IDWriteFactory* dw, IDWriteTextLayout* layout) {
    DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    Microsoft::WRL::ComPtr<IDWriteInlineObject> sign;
    if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(layout, &sign)))
        layout->SetTrimming(&tr, sign.Get());
}

}  // namespace

Popup& Popup::Instance() {
    static Popup p;
    return p;
}

bool Popup::Init(HINSTANCE hInst) {
    hInst_ = hInst;

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"DeskFoldPopup";
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_LAYERED,
                            L"DeskFoldPopup", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;

    int corner = 2;  // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf())))
        return false;

    ComPtr<IUnknown> unk;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), &unk)))
        return false;
    unk.As(&dw_);

    if (FAILED(dw_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f,
                                     L"zh-CN", &itemFormat_)))
        return false;
    itemFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    itemFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    itemFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);

    if (FAILED(dw_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f,
                                     L"zh-CN", &headerFormat_)))
        return false;
    headerFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    headerFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    headerFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

    if (FAILED(dw_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.5f,
                                     L"zh-CN", &emptyFormat_)))
        return false;
    emptyFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    emptyFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    emptyFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    // Prewarm the Direct2D device + render target once at startup so the first
    // click does not pay the ~280ms device creation cost.
    widthPx_ = 332;
    heightPx_ = 234;
    dpi_ = 96;
    scale_ = 1.0f;
    iconPx_ = 48;
    ApplyTheme();
    EnsureRenderTarget();

    return true;
}

void Popup::Show(const std::wstring& folderPath, const RECT& iconRectScreen) {
    double t0 = QpcMs();
    if (!hwnd_) return;
    // Switching while already visible just swaps content (with an opacity pulse).
    // A window that is still fading out is revived without the open slide.
    bool switched = visible_;
    bool wasClosing = closing_;
    closing_ = false;
    winAnimHideAtEnd_ = false;

    folderPath_ = folderPath;
    uint64_t nowTick = GetTickCount64();
    bool fromCache = false;
    {
        auto it = folderCache_.find(folderPath);
        if (it != folderCache_.end() && nowTick - it->second.tick < kEnumCacheTtlMs) {
            items_ = it->second.items;
            fromCache = true;
        }
    }
    if (!fromCache) {
        items_.clear();
        std::vector<DeskItem> tmp;
        bool truncated = false;
        EnumerateDeskItems(folderPath, tmp, &truncated);
        items_.reserve(tmp.size());
        for (auto& t : tmp) {
            Item it;
            it.name = std::move(t.name);
            it.path = std::move(t.path);
            it.parsing = std::move(t.parsing);
            it.isFolder = t.isFolder;
            items_.push_back(std::move(it));
        }
    }

    Trace(L"    enum count=%d cached=%d +%.2fms", (int)items_.size(), (int)fromCache, QpcMs() - t0);
    HMONITOR mon = MonitorFromRect(&iconRectScreen, MONITOR_DEFAULTTONEAREST);
    dpi_ = 96;
    UINT dpiY = 96;
    if (mon) GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpi_, &dpiY);
    scale_ = dpi_ / 96.0f;
    iconPx_ = (int)lroundf(kIconDip * scale_);

    RefreshTheme();

    int count = (int)items_.size();
    cols_ = count == 0 ? 1 : std::min(kMaxCols, count);
    totalRows_ = count == 0 ? 1 : (count + cols_ - 1) / cols_;
    visibleRows_ = std::min(kMaxRows, totalRows_);
    scrollRow_ = 0;
    hover_ = sel_ = pressed_ = -1;
    hoverFrom_ = -1;

    widthDip_ = count == 0 ? (kPad * 2 + 180.0f) : (kPad * 2 + cols_ * kCellW);
    float gridH = count == 0 ? 56.0f : visibleRows_ * kCellH;
    heightDip_ = kPad + kHeaderH + gridH + kPad;
    widthPx_ = (int)lroundf(widthDip_ * scale_);
    heightPx_ = (int)lroundf(heightDip_ * scale_);

    RECT wa{};
    MONITORINFO mi{sizeof(mi)};
    if (mon && GetMonitorInfoW(mon, &mi)) {
        wa = mi.rcWork;
    } else {
        wa = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }

    int iconCx = (iconRectScreen.left + iconRectScreen.right) / 2;
    int gap = (int)lroundf(6.0f * scale_);
    int x = iconCx - widthPx_ / 2;
    int y = iconRectScreen.bottom + gap;
    if (y + heightPx_ > wa.bottom) {
        int above = iconRectScreen.top - gap - heightPx_;
        if (above >= wa.top)
            y = above;
        else
            y = wa.bottom - heightPx_;
    }
    if (x + widthPx_ > wa.right) x = wa.right - widthPx_;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;

    // Render target is persistent; only the back-buffer DIB is reallocated on size change.
    if (rt_ && rtDpi_ != dpi_) DiscardRenderTarget();
    bool rtOk = EnsureRenderTarget();
    Trace(L"    rtok=%d +%.2fms", (int)rtOk, QpcMs() - t0);

    CreateItemLayouts();
    ApplyCachedIcons();
    folderCache_[folderPath] = FolderCache{nowTick, items_};
    if (folderCache_.size() > 64) {
        uint64_t cutoff = nowTick > 60000 ? nowTick - 60000 : 0;
        for (auto i = folderCache_.begin(); i != folderCache_.end();) {
            if (i->second.tick < cutoff && i->first != folderPath)
                i = folderCache_.erase(i);
            else
                ++i;
        }
    }
    Trace(L"    layouts+icons +%.2fms", QpcMs() - t0);

    visible_ = true;
    g_popupVisible.store(true, std::memory_order_relaxed);

    // Open / switch animation: fade (DWM layered alpha) + short upward slide.
    // Content is painted once up-front; the per-frame cost is only attribute and
    // window-position updates, so the animation adds no repaint work.
    int startY = y;
    int fromAlpha = 0;
    double dur = kOpenAnimMs;
    if (switched) {
        fromAlpha = 150;
        dur = kSwitchAnimMs;
    } else if (wasClosing) {
        fromAlpha = winAlpha_;
        dur = kSwitchAnimMs;
    } else {
        startY = y + (int)lroundf(kOpenSlideDip * scale_);
        if (startY + heightPx_ > wa.bottom) startY = wa.bottom - heightPx_;
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, x, startY, widthPx_, heightPx_,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    winAlpha_ = fromAlpha;
    SetLayeredWindowAttributes(hwnd_, 0, (BYTE)winAlpha_, LWA_ALPHA);
    Trace(L"    setwindowpos +%.2fms", QpcMs() - t0);
    InvalidateRect(hwnd_, nullptr, FALSE);
    UpdateWindow(hwnd_);
    Trace(L"    painted +%.2fms", QpcMs() - t0);

    EnqueueAsyncIcons();
    winAnimActive_ = true;
    winAnimHideAtEnd_ = false;
    winAnimT0_ = QpcMs();
    winAnimDur_ = dur;
    winAlphaFrom_ = (float)fromAlpha;
    winAlphaTo_ = 255.0f;
    winAnimX_ = x;
    winYFrom_ = startY;
    winYTo_ = y;
    EnsureAnimTimer();
    Trace(L"    shown +%.2fms", QpcMs() - t0);
}

void Popup::ClearContent() {
    closing_ = false;
    winAnimHideAtEnd_ = false;
    items_.clear();
    headerLayout_.Reset();
    emptyLayout_.Reset();
    hover_ = sel_ = pressed_ = -1;
    hoverFrom_ = -1;
    scrollRow_ = 0;
    folderPath_.clear();
}

void Popup::EnsureAnimTimer() {
    if (hwnd_ && !animTimer_) animTimer_ = SetTimer(hwnd_, kAnimTimerId, kAnimIntervalMs, nullptr);
}

void Popup::KillAnimTimer() {
    if (animTimer_ && hwnd_) KillTimer(hwnd_, kAnimTimerId);
    animTimer_ = 0;
}

void Popup::OnAnimTimer() {
    double now = QpcMs();
    bool contentDirty = false;

    if (winAnimActive_) {
        double raw = winAnimDur_ > 0 ? (now - winAnimT0_) / winAnimDur_ : 1.0;
        float e = EaseOutCubic((float)(raw < 0 ? 0 : raw));
        bool done = raw >= 1.0;
        if (done) e = 1.0f;
        int alpha = (int)lroundf(winAlphaFrom_ + (winAlphaTo_ - winAlphaFrom_) * e);
        if (alpha < 0) alpha = 0;
        if (alpha > 255) alpha = 255;
        if (alpha != winAlpha_ || done) {
            winAlpha_ = alpha;
            SetLayeredWindowAttributes(hwnd_, 0, (BYTE)alpha, LWA_ALPHA);
        }
        int y = winYFrom_ + (int)lroundf((float)(winYTo_ - winYFrom_) * e);
        if (done) y = winYTo_;
        SetWindowPos(hwnd_, HWND_TOPMOST, winAnimX_, y, 0, 0, SWP_NOACTIVATE | SWP_NOSIZE);
        if (done) {
            winAnimActive_ = false;
            if (winAnimHideAtEnd_) {
                if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
                ClearContent();
            } else {
                winAlpha_ = (int)lroundf(winAlphaTo_);
                SetLayeredWindowAttributes(hwnd_, 0, (BYTE)winAlpha_, LWA_ALPHA);
            }
        }
    }

    bool animating = winAnimActive_;
    if (visible_) {
        if (hover_ != hoverFrom_) {
            if ((now - hoverAnimT0_) / kHoverAnimMs >= 1.0) {
                hoverFrom_ = hover_;
                contentDirty = true;  // one final paint without the fading-out cell
            } else {
                animating = true;
                contentDirty = true;
            }
        }
        for (auto& it : items_) {
            if (it.iconAppearMs > 0) {
                if (now - it.iconAppearMs >= kIconFadeMs) {
                    it.iconAppearMs = 0;  // finished: one final opaque paint
                    contentDirty = true;
                } else {
                    animating = true;
                    contentDirty = true;
                }
            }
        }
    }
    if (contentDirty && hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    if (!animating) KillAnimTimer();
}

void Popup::Hide() {
    bool wasVisible = visible_;
    if (!wasVisible) {
        if (closing_) return;
        ClearContent();
        return;
    }
    visible_ = false;
    g_popupVisible.store(false, std::memory_order_relaxed);
    if (hwnd_ && GetCapture() == hwnd_) ReleaseCapture();
    hoverFrom_ = -1;
    hover_ = sel_ = pressed_ = -1;
    if (!hwnd_) {
        closing_ = false;
        ClearContent();
        return;
    }

    // Fade out (and drift down slightly); the actual hide + content release
    // happen in OnAnimTimer once the animation finishes.
    closing_ = true;
    RECT wr{};
    GetWindowRect(hwnd_, &wr);
    winAnimActive_ = true;
    winAnimHideAtEnd_ = true;
    winAnimT0_ = QpcMs();
    winAnimDur_ = kCloseAnimMs;
    winAnimX_ = wr.left;
    winAlphaFrom_ = (float)winAlpha_;
    winAlphaTo_ = 0.0f;
    winYFrom_ = wr.top;
    winYTo_ = wr.top + (int)lroundf(kCloseSlideDip * scale_);
    EnsureAnimTimer();
}

void Popup::Prefetch(const std::wstring& folderPath) {
    uint64_t now = GetTickCount64();
    auto it = lastPrefetch_.find(folderPath);
    if (it != lastPrefetch_.end() && now - it->second < 3000) return;
    lastPrefetch_[folderPath] = now;
    if (lastPrefetch_.size() > 128) lastPrefetch_.clear();
    UINT dpi = GetDpiForSystem();
    int px = (int)lroundf(kIconDip * dpi / 96.0f);
    EnqueueFolderPrefetch(hwnd_, folderPath, px);
}

RECT Popup::ScreenRect() const {
    RECT r{};
    if (hwnd_ && visible_) GetWindowRect(hwnd_, &r);
    return r;
}

void Popup::RefreshTheme() {
    dark_ = ReadAppsUseDarkTheme();
    uint32_t rgb = 0;
    if (ReadWindowsAccentColor(rgb)) accentRgb_ = rgb;
    ApplyTheme();
}

void Popup::ApplyTheme() {
    colors_ = dark_ ? MakeDark() : MakeLight();
    // Accent follows the live Windows accent colour, lifted toward white on the
    // dark panel and deepened slightly on the light panel so it stays legible.
    {
        auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
        float ar = (float)((accentRgb_ >> 16) & 0xFF) / 255.0f;
        float ag = (float)((accentRgb_ >> 8) & 0xFF) / 255.0f;
        float ab = (float)(accentRgb_ & 0xFF) / 255.0f;
        if (dark_) {
            ar = mix(ar, 1.0f, 0.35f);
            ag = mix(ag, 1.0f, 0.35f);
            ab = mix(ab, 1.0f, 0.35f);
        } else {
            ar *= 0.90f;
            ag *= 0.90f;
            ab *= 0.90f;
        }
        colors_.accent = D2D1::ColorF(ar, ag, ab, 1.0f);
    }
    if (hwnd_) {
        BOOL d = dark_ ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &d, sizeof(d));
    }
    auto set = [](ID2D1SolidColorBrush* b, const D2D1_COLOR_F& c) {
        if (b) b->SetColor(c);
    };
    set(bgBrush_.Get(), colors_.bg);
    set(textBrush_.Get(), colors_.text);
    set(secondaryBrush_.Get(), colors_.secondary);
    set(hoverBrush_.Get(), colors_.hover);
    set(pressedBrush_.Get(), colors_.pressed);
    set(skeletonBrush_.Get(), colors_.skeleton);
    set(scrollBrush_.Get(), colors_.scroll);
    set(borderBrush_.Get(), colors_.border);
    set(accentBrush_.Get(), colors_.accent);
}

void Popup::CreateBrushes() {
    if (!rt_) return;
    rt_->CreateSolidColorBrush(colors_.bg, &bgBrush_);
    rt_->CreateSolidColorBrush(colors_.text, &textBrush_);
    rt_->CreateSolidColorBrush(colors_.secondary, &secondaryBrush_);
    rt_->CreateSolidColorBrush(colors_.hover, &hoverBrush_);
    rt_->CreateSolidColorBrush(colors_.pressed, &pressedBrush_);
    rt_->CreateSolidColorBrush(colors_.skeleton, &skeletonBrush_);
    rt_->CreateSolidColorBrush(colors_.scroll, &scrollBrush_);
    rt_->CreateSolidColorBrush(colors_.border, &borderBrush_);
    rt_->CreateSolidColorBrush(colors_.accent, &accentBrush_);
}

bool Popup::EnsureRenderTarget() {
    if (rt_) {
        if (rtDpi_ != dpi_) return false;  // caller must DiscardRenderTarget first
        return EnsureBackBuffer(widthPx_, heightPx_);
    }
    if (!d2dFactory_ || widthPx_ <= 0 || heightPx_ <= 0) return false;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        (float)dpi_, (float)dpi_);
    ComPtr<ID2D1DCRenderTarget> rt;
    if (FAILED(d2dFactory_->CreateDCRenderTarget(&props, &rt))) return false;
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt_ = rt;
    rtDpi_ = dpi_;
    CreateBrushes();
    return EnsureBackBuffer(widthPx_, heightPx_);
}

bool Popup::EnsureBackBuffer(int wPx, int hPa) {
    if (!rt_) return false;
    if (wPx <= 0 || hPa <= 0) return false;
    if (rtW_ == (UINT32)wPx && rtH_ == (UINT32)hPa && memDC_ && dib_) {
        RECT rc{0, 0, wPx, hPa};
        return SUCCEEDED(rt_->BindDC(memDC_, &rc));
    }
    ReleaseBackBuffer();
    if (!memDC_) memDC_ = CreateCompatibleDC(nullptr);
    if (!memDC_) return false;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = wPx;
    bi.bmiHeader.biHeight = -hPa;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    dib_ = CreateDIBSection(memDC_, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib_) return false;
    dibOld_ = SelectObject(memDC_, dib_);
    rtW_ = (UINT32)wPx;
    rtH_ = (UINT32)hPa;
    RECT rc{0, 0, wPx, hPa};
    return SUCCEEDED(rt_->BindDC(memDC_, &rc));
}

void Popup::ReleaseBackBuffer() {
    if (memDC_) {
        if (dibOld_) {
            SelectObject(memDC_, dibOld_);
            dibOld_ = nullptr;
        }
    }
    if (dib_) {
        DeleteObject(dib_);
        dib_ = nullptr;
    }
    if (memDC_) {
        DeleteDC(memDC_);
        memDC_ = nullptr;
    }
    rtW_ = rtH_ = 0;
}

void Popup::DiscardRenderTarget() {
    bgBrush_.Reset();
    textBrush_.Reset();
    secondaryBrush_.Reset();
    hoverBrush_.Reset();
    pressedBrush_.Reset();
    skeletonBrush_.Reset();
    scrollBrush_.Reset();
    borderBrush_.Reset();
    accentBrush_.Reset();
    rt_.Reset();
    ReleaseBackBuffer();
    rtDpi_ = 0;
    // Bitmaps are device-dependent: drop them together with the render target.
    iconCache_.clear();
    for (auto& it : items_) it.bmp.Reset();
}

// HICON -> premultiplied BGRA DIB via DrawIconEx, uploaded directly as a D2D bitmap.
Popup::ComPtr<ID2D1Bitmap> Popup::IconToBitmap(HICON hicon) {
    if (!rt_ || !hicon) return nullptr;
    ICONINFO ii{};
    if (!GetIconInfo(hicon, &ii)) return nullptr;
    HBITMAP color = ii.hbmColor;
    HBITMAP mask = ii.hbmMask;
    ComPtr<ID2D1Bitmap> out;
    BITMAP bm{};
    if (color && GetObjectW(color, sizeof(bm), &bm) && bm.bmWidth > 0 && bm.bmHeight > 0 &&
        bm.bmBitsPixel == 32) {
        int w = bm.bmWidth, h = bm.bmHeight;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;  // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        HDC mem = CreateCompatibleDC(screen);
        HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (dib && bits) {
            HGDIOBJ old = SelectObject(mem, dib);
            DrawIconEx(mem, 0, 0, hicon, w, h, 0, nullptr, DI_NORMAL);
            SelectObject(mem, old);
            D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                (float)dpi_, (float)dpi_);
            if (FAILED(rt_->CreateBitmap(D2D1::SizeU((UINT32)w, (UINT32)h), bits, (UINT32)(w * 4),
                                         props, &out))) {
                out.Reset();
            }
        }
        if (mem) DeleteDC(mem);
        if (dib) DeleteObject(dib);
    }
    if (color) DeleteObject(color);
    if (mask) DeleteObject(mask);
    return out;
}

void Popup::CreateItemLayouts() {
    headerLayout_.Reset();
    emptyLayout_.Reset();
    if (!dw_) return;

    for (auto& it : items_) {
        if (it.layout || !itemFormat_) continue;
        ComPtr<IDWriteTextLayout> layout;
        if (SUCCEEDED(dw_->CreateTextLayout(it.name.c_str(), (UINT32)it.name.size(),
                                            itemFormat_.Get(), kCellW - 6.0f, kTextH, &layout))) {
            AddEllipsis(dw_.Get(), layout.Get());
            it.layout = layout;
        }
    }

    std::wstring title = folderPath_;
    size_t pos = title.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos + 1 < title.size()) title = title.substr(pos + 1);
    if (headerFormat_ && !title.empty()) {
        if (SUCCEEDED(dw_->CreateTextLayout(title.c_str(), (UINT32)title.size(),
                                            headerFormat_.Get(), widthDip_ - 2 * kPad, 20.0f,
                                            &headerLayout_)))
            AddEllipsis(dw_.Get(), headerLayout_.Get());
    }

    if (items_.empty() && emptyFormat_) {
        const wchar_t* msg = L"此文件夹为空";
        if (FAILED(dw_->CreateTextLayout(msg, (UINT32)wcslen(msg), emptyFormat_.Get(),
                                         widthDip_ - 2 * kPad, 24.0f, &emptyLayout_)))
            emptyLayout_.Reset();
    }
}

void Popup::ApplyCachedIcons() {
    for (auto& it : items_) {
        it.bmp.Reset();
        it.iconAppearMs = 0;
        if (!it.isFolder) {
            auto t = iconCache_.find(IconKey(it.parsing, iconPx_, true));
            if (t != iconCache_.end()) {
                it.bmp = t->second;
                continue;
            }
        }
        auto i = iconCache_.find(IconKey(it.parsing, iconPx_, false));
        if (i != iconCache_.end()) it.bmp = i->second;
    }
}

void Popup::EnqueueAsyncIcons() {
    if (!hwnd_) return;
    for (auto& it : items_) {
        // Icon-only extraction (IShellItemImageFactory ICONONLY): faster and far
        // lighter than shell thumbnails, and identical for shortcuts/folders.
        if (!it.bmp) EnqueueIconRequest(hwnd_, it.parsing, iconPx_, /*thumb=*/false);
    }
}

void Popup::OnIconReady(IconResult* res) {
    if (!res) return;
    HICON hicon = res->icon;
    if (hicon && rt_) {
        ComPtr<ID2D1Bitmap> bmp = IconToBitmap(hicon);
        if (bmp) {
            std::wstring key = IconKey(res->parsing, res->px, res->thumb);
            if (iconCache_.size() >= kIconCacheMax) iconCache_.clear();
            iconCache_[key] = bmp;
            if (visible_ && res->px == iconPx_) {
                bool changed = false;
                double now = QpcMs();
                for (auto& it : items_) {
                    if (it.parsing != res->parsing) continue;
                    if (res->thumb) {
                        if (!it.isFolder) {
                            it.bmp = bmp;
                            it.iconAppearMs = now;
                            changed = true;
                        }
                    } else if (!it.bmp) {
                        it.bmp = bmp;
                        it.iconAppearMs = now;
                        changed = true;
                    }
                }
                if (changed) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    EnsureAnimTimer();
                }
            }
        }
    }
    if (hicon) DestroyIcon(hicon);
    delete res;
}

void Popup::OnFolderEnum(FolderEnumResult* res) {
    if (!res) return;
    FolderCache fc;
    fc.tick = GetTickCount64();
    fc.items.reserve(res->items.size());
    for (auto& t : res->items) {
        Item it;
        it.name = std::move(t.name);
        it.path = std::move(t.path);
        it.parsing = std::move(t.parsing);
        it.isFolder = t.isFolder;
        fc.items.push_back(std::move(it));
    }
    if (folderCache_.size() > 64) {
        uint64_t cutoff = fc.tick > 60000 ? fc.tick - 60000 : 0;
        for (auto i = folderCache_.begin(); i != folderCache_.end();) {
            if (i->second.tick < cutoff)
                i = folderCache_.erase(i);
            else
                ++i;
        }
    }
    folderCache_[res->folder] = std::move(fc);
    delete res;
}

void Popup::PaintInternal(HDC outDc) {
    if (!rt_ || !memDC_ || !dib_) return;
    RECT bound{0, 0, (LONG)rtW_, (LONG)rtH_};
    if (SUCCEEDED(rt_->BindDC(memDC_, &bound))) {
    rt_->BeginDraw();
    rt_->Clear(colors_.bg);

    if (headerLayout_)
        rt_->DrawTextLayout(D2D1::Point2F(kPad, kPad + 3.0f), headerLayout_.Get(), textBrush_.Get());

    int count = (int)items_.size();
    float gridTop = kPad + kHeaderH;
    double now = QpcMs();

    // Hover cross-fade progress (from -> to cell).
    float hFrac = 1.0f;
    if (hover_ != hoverFrom_) {
        double ht = (now - hoverAnimT0_) / kHoverAnimMs;
        hFrac = ht <= 0 ? 0.0f : ht >= 1.0 ? 1.0f : EaseOutCubic((float)ht);
    }

    if (count == 0) {
        if (emptyLayout_)
            rt_->DrawTextLayout(D2D1::Point2F(kPad, gridTop + 16.0f), emptyLayout_.Get(),
                                secondaryBrush_.Get());
    } else {
        int first = scrollRow_ * cols_;
        int last = std::min(count, (scrollRow_ + visibleRows_) * cols_);
        for (int idx = first; idx < last; ++idx) {
            int r = idx / cols_ - scrollRow_;
            int c = idx % cols_;
            float cx = kPad + c * kCellW;
            float cy = gridTop + r * kCellH;

            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                D2D1::RectF(cx + 3.0f, cy + 2.0f, cx + kCellW - 3.0f, cy + kCellH - 2.0f),
                kRadius, kRadius);
            if (idx == pressed_) {
                rt_->FillRoundedRectangle(rr, pressedBrush_.Get());
            } else {
                float hovA = 0.0f;
                if (idx == hover_)
                    hovA = hFrac;
                else if (idx == hoverFrom_ && hover_ != hoverFrom_)
                    hovA = 1.0f - hFrac;
                if (idx == sel_) hovA = std::max(hovA, 1.0f);
                if (hovA > 0.002f) {
                    D2D1_COLOR_F hc = colors_.hover;
                    hc.a *= hovA;
                    hoverBrush_->SetColor(hc);
                    rt_->FillRoundedRectangle(rr, hoverBrush_.Get());
                }
                if (idx == sel_)
                    rt_->DrawRoundedRectangle(rr, accentBrush_.Get(), 1.5f);
            }

            const Item& it = items_[idx];
            float ix = cx + (kCellW - kIconDip) * 0.5f;
            float iy = cy + kIconTop;
            D2D1_RECT_F irect = D2D1::RectF(ix, iy, ix + kIconDip, iy + kIconDip);
            if (it.bmp) {
                float iconOpacity = 1.0f;
                float iconScale = 1.0f;
                if (it.iconAppearMs > 0) {
                    double ft = (now - it.iconAppearMs) / kIconFadeMs;
                    if (ft < 1.0) {
                        float e = EaseOutCubic((float)(ft < 0 ? 0 : ft));
                        iconOpacity = e;
                        iconScale = 1.0f + (1.0f - e) * -0.12f;
                    }
                }
                if (iconOpacity < 1.0f || iconScale != 1.0f) {
                    float iw = kIconDip * iconScale;
                    float inset = (kIconDip - iw) * 0.5f;
                    D2D1_RECT_F dr = D2D1::RectF(ix + inset, iy + inset, ix + inset + iw,
                                                 iy + inset + iw);
                    rt_->DrawBitmap(it.bmp.Get(), dr, iconOpacity,
                                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                } else {
                    rt_->DrawBitmap(it.bmp.Get(), irect, 1.0f,
                                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }
            } else {
                D2D1_ROUNDED_RECT sr = D2D1::RoundedRect(
                    D2D1::RectF(ix + 6.0f, iy + 6.0f, ix + kIconDip - 6.0f, iy + kIconDip - 6.0f),
                    8.0f, 8.0f);
                rt_->FillRoundedRectangle(sr, skeletonBrush_.Get());
            }
            if (it.layout)
                rt_->DrawTextLayout(D2D1::Point2F(cx + 3.0f, cy + kIconTop + kIconDip + kTextGap),
                                    it.layout.Get(), textBrush_.Get());
        }
        hoverBrush_->SetColor(colors_.hover);  // restore after per-cell alpha tweaks

        if (totalRows_ > visibleRows_) {
            float trackTop = gridTop + 4.0f;
            float trackH = visibleRows_ * kCellH - 8.0f;
            float thumbH = std::max(20.0f, trackH * (float)visibleRows_ / (float)totalRows_);
            float thumbTop = trackTop + (trackH - thumbH) * (float)scrollRow_ /
                                            (float)std::max(1, totalRows_ - visibleRows_);
            float sbx = widthDip_ - 6.0f;
            D2D1_ROUNDED_RECT sb = D2D1::RoundedRect(
                D2D1::RectF(sbx, thumbTop, sbx + 3.0f, thumbTop + thumbH), 1.5f, 1.5f);
            rt_->FillRoundedRectangle(sb, scrollBrush_.Get());
        }
    }

    // 1px hairline outline all around the panel (inset 0.5px so it stays crisp).
    rt_->DrawRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, widthDip_ - 0.5f, heightDip_ - 0.5f),
                          kWindowRadius, kWindowRadius),
        borderBrush_.Get(), 1.0f);

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardRenderTarget();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    }
    if (outDc) BitBlt(outDc, 0, 0, (int)rtW_, (int)rtH_, memDC_, 0, 0, SRCCOPY);
}

int Popup::HitIndex(POINT p) const {
    if (items_.empty() || scale_ <= 0) return -1;
    float x = (float)p.x / scale_;
    float y = (float)p.y / scale_;
    if (x < kPad || y < kPad + kHeaderH) return -1;
    int c = (int)((x - kPad) / kCellW);
    int r = (int)((y - kPad - kHeaderH) / kCellH);
    if (c < 0 || c >= cols_ || r < 0 || r >= visibleRows_) return -1;
    int idx = (scrollRow_ + r) * cols_ + c;
    if (idx >= (int)items_.size()) return -1;
    return idx;
}

void Popup::SetHover(int idx) {
    if (hover_ == idx) return;
    hoverFrom_ = hover_;
    hover_ = idx;
    hoverAnimT0_ = QpcMs();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    EnsureAnimTimer();
}

void Popup::OnMouseMove(POINT pt) {
    TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
    TrackMouseEvent(&tme);
    SetHover(HitIndex(pt));
}

void Popup::OnMouseLeave() {
    SetHover(-1);
}

void Popup::OnLButtonDown(POINT pt) {
    int idx = HitIndex(pt);
    pressed_ = idx;
    if (idx >= 0) SetCapture(hwnd_);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Popup::OnLButtonUp(POINT pt) {
    int pressed = pressed_;
    if (GetCapture() == hwnd_) ReleaseCapture();
    int idx = HitIndex(pt);
    pressed_ = -1;
    if (idx >= 0 && idx == pressed) {
        Activate(idx);
        return;
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Popup::OnMouseWheel(int delta) {
    int maxScroll = totalRows_ - visibleRows_;
    if (maxScroll <= 0) return;
    int step = delta / WHEEL_DELTA;
    if (step == 0) step = delta > 0 ? 1 : -1;
    scrollRow_ = std::max(0, std::min(maxScroll, scrollRow_ - step));
    hover_ = -1;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Popup::EnsureSelVisible() {
    if (sel_ < 0) return;
    int row = sel_ / cols_;
    if (row < scrollRow_) scrollRow_ = row;
    if (row >= scrollRow_ + visibleRows_) scrollRow_ = row - visibleRows_ + 1;
    scrollRow_ = std::max(0, std::min(std::max(0, totalRows_ - visibleRows_), scrollRow_));
}

void Popup::OnKey(UINT vk) {
    if (!visible_) return;
    int count = (int)items_.size();
    switch (vk) {
        case VK_ESCAPE:
            Hide();
            return;
        case VK_RETURN:
        case VK_SPACE:
            if (count > 0) {
                if (sel_ < 0) sel_ = 0;
                Activate(sel_);
            }
            return;
        case VK_LEFT:
        case VK_RIGHT:
        case VK_UP:
        case VK_DOWN: {
            if (count == 0) return;
            if (sel_ < 0) {
                sel_ = 0;
            } else {
                int r = sel_ / cols_, c = sel_ % cols_;
                if (vk == VK_LEFT) {
                    if (c > 0) --c;
                } else if (vk == VK_RIGHT) {
                    if (c < cols_ - 1 && sel_ + 1 < count) ++c;
                } else if (vk == VK_UP) {
                    if (r > 0) --r;
                } else {
                    if ((r + 1) * cols_ < count) ++r;
                }
                sel_ = std::min(count - 1, r * cols_ + c);
            }
            hover_ = sel_;
            EnsureSelVisible();
            if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        default:
            return;
    }
}

void Popup::Activate(int idx) {
    if (idx < 0 || idx >= (int)items_.size()) return;
    std::wstring target = items_[idx].path.empty() ? items_[idx].parsing : items_[idx].path;
    std::wstring parsing = items_[idx].parsing;
    Hide();

    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"open";
    sei.lpFile = target.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei) && !parsing.empty() && parsing != target) {
        SHELLEXECUTEINFOW sei2{sizeof(sei2)};
        sei2.fMask = SEE_MASK_FLAG_NO_UI;
        sei2.lpVerb = L"open";
        sei2.lpFile = parsing.c_str();
        sei2.nShow = SW_SHOWNORMAL;
        ShellExecuteExW(&sei2);
    }
}

LRESULT CALLBACK Popup::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Popup* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = (CREATESTRUCTW*)lp;
        self = (Popup*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
        self->hwnd_ = hwnd;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    self = (Popup*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    return self->HandleMessage(msg, wp, lp);
}

LRESULT Popup::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd_, &ps);
            if (!rt_) {
                bool wasEmpty = true;
                if (EnsureRenderTarget()) {
                    if (wasEmpty) {
                        ApplyCachedIcons();
                        EnqueueAsyncIcons();
                    }
                }
            } else if (rtW_ != (UINT32)widthPx_ || rtH_ != (UINT32)heightPx_) {
                EnsureRenderTarget();
            }
            PaintInternal(ps.hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_MOUSEMOVE:
            OnMouseMove(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        case WM_MOUSELEAVE:
            OnMouseLeave();
            return 0;
        case WM_LBUTTONDOWN:
            OnLButtonDown(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        case WM_LBUTTONUP:
            OnLButtonUp(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        case WM_CAPTURECHANGED:
            pressed_ = -1;
            if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_MOUSEWHEEL:
            OnMouseWheel(GET_WHEEL_DELTA_WPARAM(wp));
            return 0;
        case WM_APP_ICON_READY:
            OnIconReady((IconResult*)lp);
            return 0;
        case WM_APP_FOLDER_ENUM:
            OnFolderEnum((FolderEnumResult*)lp);
            return 0;
        case WM_APP_POPUP_KEY:
            OnKey((UINT)wp);
            return 0;
        case WM_TIMER:
            if (wp == kAnimTimerId) {
                OnAnimTimer();
                return 0;
            }
            return DefWindowProcW(hwnd_, msg, wp, lp);
        case WM_SETTINGCHANGE:
            // Keep in sync with Windows personalisation (light/dark + accent) live.
            if (lp && _wcsicmp((const wchar_t*)lp, L"ImmersiveColorSet") == 0) {
                RefreshTheme();
                if (visible_ && hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_DWMCOLORIZATIONCOLORCHANGED:
            RefreshTheme();
            if (visible_ && hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}
