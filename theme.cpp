#include "theme.hpp"

#include <algorithm>
#include <array>
#include <dwmapi.h>
#include <objbase.h>
#include <objidl.h>
#include <uxtheme.h>

using std::max;
using std::min;
#include <gdiplus.h>

namespace {

int luminance(COLORREF color) {
    return (299 * GetRValue(color) + 587 * GetGValue(color) + 114 * GetBValue(color)) / 1000;
}

bool isLightColor(COLORREF color) {
    return luminance(color) > 152;
}

void replaceBrush(HBRUSH& brush, COLORREF color) {
    if (brush) DeleteObject(brush);
    brush = CreateSolidBrush(color);
}

Gdiplus::Color toGdip(ColorA c) {
    return Gdiplus::Color(c.a, c.r, c.g, c.b);
}

void addRoundRectCornersPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h,
                             float rTL, float rTR, float rBR, float rBL) {
    const float maxR = min(w, h) * 0.5f;
    rTL = max(0.0f, min(rTL, maxR));
    rTR = max(0.0f, min(rTR, maxR));
    rBR = max(0.0f, min(rBR, maxR));
    rBL = max(0.0f, min(rBL, maxR));

    if (rTL > 0.5f) path.AddArc(x, y, rTL * 2.0f, rTL * 2.0f, 180.0f, 90.0f);
    else path.AddLine(x, y, x, y);

    if (rTR > 0.5f) path.AddArc(x + w - rTR * 2.0f, y, rTR * 2.0f, rTR * 2.0f, 270.0f, 90.0f);
    else path.AddLine(x + w, y, x + w, y);

    if (rBR > 0.5f) path.AddArc(x + w - rBR * 2.0f, y + h - rBR * 2.0f, rBR * 2.0f, rBR * 2.0f, 0.0f, 90.0f);
    else path.AddLine(x + w, y + h, x + w, y + h);

    if (rBL > 0.5f) path.AddArc(x, y + h - rBL * 2.0f, rBL * 2.0f, rBL * 2.0f, 90.0f, 90.0f);
    else path.AddLine(x, y + h, x, y + h);

    path.CloseFigure();
}

constexpr size_t kMaxIconRes = 33;
struct CachedIcon {
    Gdiplus::Bitmap* bitmap{};
    IStream* source{};
};
std::array<CachedIcon, kMaxIconRes> gIconCache{};

struct CachedFont {
    PCWSTR face{};
    float size{};
    bool semibold{};
    Gdiplus::Font* font{};
};
std::array<CachedFont, 48> gFontCache{};
size_t gNextFont{};

const Gdiplus::Font* cachedFont(PCWSTR face, float size, bool semibold) {
    for (const auto& entry : gFontCache) {
        if (entry.font && entry.size == size && entry.semibold == semibold &&
            (entry.face == face || lstrcmpW(entry.face, face) == 0))
            return entry.font;
    }
    Gdiplus::FontFamily requested(face);
    Gdiplus::FontFamily fallback(L"Segoe UI");
    const auto* family = requested.IsAvailable() ? &requested : &fallback;
    auto* font = new Gdiplus::Font(family, size, semibold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                                  Gdiplus::UnitPixel);
    if (!font || font->GetLastStatus() != Gdiplus::Ok) {
        delete font;
        return nullptr;
    }
    auto& entry = gFontCache[gNextFont];
    gNextFont = (gNextFont + 1) % gFontCache.size();
    delete entry.font;
    entry = {face, size, semibold, font};
    return font;
}

void clearIconCache() {
    for (auto& icon : gIconCache) {
        delete icon.bitmap;
        if (icon.source) icon.source->Release();
        icon = {};
    }
}

Gdiplus::Bitmap* getIconBitmap(int resId) {
    if (resId <= 0 || static_cast<size_t>(resId) >= kMaxIconRes) return nullptr;
    auto& cached = gIconCache[resId];
    if (cached.bitmap) return cached.bitmap;
    const HMODULE mod = GetModuleHandleW(nullptr);
    const HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!res) return nullptr;
    const DWORD size = SizeofResource(mod, res);
    const HGLOBAL loaded = LoadResource(mod, res);
    const void* bytes = loaded ? LockResource(loaded) : nullptr;
    if (!bytes || !size) return nullptr;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!mem) return nullptr;
    void* dst = GlobalLock(mem);
    if (!dst) {
        GlobalFree(mem);
        return nullptr;
    }
    std::memcpy(dst, bytes, size);
    GlobalUnlock(mem);
    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(mem, TRUE, &stream))) {
        GlobalFree(mem);
        return nullptr;
    }
    Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromStream(stream);
    if (!bmp || bmp->GetLastStatus() != Gdiplus::Ok) {
        delete bmp;
        stream->Release();
        return nullptr;
    }
    // GDI+ can decode from the stream on later draws.
    cached = {bmp, stream};
    return bmp;
}

} // namespace

GdiplusSession::GdiplusSession() {
    Gdiplus::GdiplusStartupInput input{};
    active_ = Gdiplus::GdiplusStartup(&token_, &input, nullptr) == Gdiplus::Ok;
}

GdiplusSession::~GdiplusSession() {
    clearIconCache();
    for (auto& entry : gFontCache) {
        delete entry.font;
        entry = {};
    }
    if (active_) Gdiplus::GdiplusShutdown(token_);
}

bool DoubleBuffer::Surface::reserve(int requiredWidth, int requiredHeight) {
    if (bitmap && width >= requiredWidth && height >= requiredHeight) return true;
    if (!dc) dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    const int nextWidth = std::max(width, requiredWidth);
    const int nextHeight = std::max(height, requiredHeight);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = nextWidth;
    bmi.bmiHeader.biHeight = -nextHeight;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const auto next = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!next) return false;
    const HGDIOBJ previous = SelectObject(dc, next);
    if (!previous || previous == HGDI_ERROR) {
        DeleteObject(next);
        return false;
    }
    if (bitmap) DeleteObject(bitmap);
    else original = previous;
    bitmap = next;
    pixels = static_cast<DWORD*>(bits);
    width = nextWidth;
    height = nextHeight;
    return true;
}

DoubleBuffer::Surface::~Surface() {
    if (bitmap) {
        SelectObject(dc, original);
        DeleteObject(bitmap);
    }
    if (dc) DeleteDC(dc);
}

DoubleBuffer::DoubleBuffer(HDC target, const RECT& bounds, bool temporary) : target_(target), bounds_(bounds) {
    RECT clip{};
    const int clipType = GetClipBox(target, &clip);
    if (clipType == ERROR || clipType == NULLREGION || !IntersectRect(&dirty_, &bounds, &clip)) return;
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    // Keep controls and full-page paints on separate surfaces so a slider drag never resizes the page DIB.
    static thread_local std::array<Surface, 2> pool{};
    auto& reusable = pool[height <= 128 ? 0 : 1];
    auto& picked = temporary || reusable.inUse ? fallback_ : reusable;
    if (!picked.reserve(width, height)) return;
    savedDc_ = SaveDC(picked.dc);
    if (!savedDc_) return;
    surface_ = &picked;
    picked.inUse = true;
    memDc_ = picked.dc;
    GdiFlush();
    for (LONG y = dirty_.top; y < dirty_.bottom; ++y) {
        DWORD* row = picked.pixels + static_cast<size_t>(y - bounds.top) * picked.width;
        std::fill_n(row + dirty_.left - bounds.left, dirty_.right - dirty_.left, 0u);
    }
    SetViewportOrgEx(memDc_, -bounds.left, -bounds.top, nullptr);
    IntersectClipRect(memDc_, dirty_.left, dirty_.top, dirty_.right, dirty_.bottom);
}

void DoubleBuffer::makeOpaque() {
    if (!surface_) return;
    GdiFlush();
    for (LONG y = dirty_.top; y < dirty_.bottom; ++y) {
        DWORD* row = surface_->pixels + static_cast<size_t>(y - bounds_.top) * surface_->width;
        for (LONG x = dirty_.left; x < dirty_.right; ++x) row[x - bounds_.left] |= 0xFF000000u;
    }
}

DoubleBuffer::~DoubleBuffer() {
    if (!surface_) return;
    RestoreDC(memDc_, savedDc_);
    BitBlt(target_, dirty_.left, dirty_.top, dirty_.right - dirty_.left, dirty_.bottom - dirty_.top,
           memDc_, dirty_.left - bounds_.left, dirty_.top - bounds_.top, SRCCOPY);
    surface_->inUse = false;
}

COLORREF blend(COLORREF first, COLORREF second, int percent) {
    const int p = std::clamp(percent, 0, 100);
    const auto mix = [p](int a, int b) { return (a * (100 - p) + b * p) / 100; };
    return RGB(mix(GetRValue(first), GetRValue(second)),
               mix(GetGValue(first), GetGValue(second)),
               mix(GetBValue(first), GetBValue(second)));
}

Theme::~Theme() {
    if (fillBrush) DeleteObject(fillBrush);
}

void Theme::update(HWND window, int demoTheme) {
    HIGHCONTRASTW highContrast{sizeof(highContrast)};
    contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(highContrast), &highContrast, 0) &&
        (highContrast.dwFlags & HCF_HIGHCONTRASTON);
    DWORD isLight = 1, bytes = sizeof(isLight);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &isLight, &bytes);
    dark = (demoTheme < 0 ? isLight == 0 : demoTheme == 1) && !contrast;

    // SystemAccentColorLight2 in Dark Mode, Base in Light Mode
    accent = dark ? RGB(96, 205, 255) : RGB(0, 103, 192);
    BYTE palette[32]{};
    DWORD paletteSize = sizeof(palette);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &paletteSize) == ERROR_SUCCESS &&
        paletteSize >= 24) {
        const int idx = dark ? 1 : 3;
        accent = RGB(palette[idx * 4], palette[idx * 4 + 1], palette[idx * 4 + 2]);
    }

    onAccent = isLightColor(accent) ? RGB(14, 14, 16) : RGB(255, 255, 255);
    accentHover = blend(accent, dark ? RGB(255, 255, 255) : RGB(0, 0, 0), 10);
    accentPressed = blend(accent, RGB(0, 0, 0), 16);

    if (dark) {
        background = RGB(32, 32, 32);
        card = RGB(43, 43, 45);
        text = RGB(255, 255, 255);
        secondary = RGB(190, 190, 194);
        border = RGB(58, 58, 62);
        fill = RGB(46, 46, 49);
        disabled = RGB(115, 115, 120);

        contentFrameFill = rgba(255, 255, 255, 7);       // 2.5% white
        contentFrameBorder = rgba(255, 255, 255, 15);    // 6% white
        telemetryFill = rgba(255, 255, 255, 10);         // 4% white

        cardFill = rgba(255, 255, 255, 13);              // 5% white
        cardHover = rgba(255, 255, 255, 19);             // 7.5% white
        cardBorder = rgba(255, 255, 255, 18);            // 7% white
        cardTopHighlight = rgba(255, 255, 255, 23);      // 9% white top edge
        dividerColor = rgba(255, 255, 255, 13);          // 5% white

        controlFill = rgba(255, 255, 255, 15);           // 6% white
        controlHover = rgba(255, 255, 255, 23);          // 9% white
        controlPressed = rgba(255, 255, 255, 10);        // 4% white
        controlBorder = rgba(255, 255, 255, 20);         // 8% white

        segmentWellFill = rgba(0, 0, 0, 64);             // 25% black well
        segmentWellBorder = rgba(255, 255, 255, 15);     // 6% white
        segmentActiveFill = rgba(255, 255, 255, 42);
        segmentActiveBorder = rgba(255, 255, 255, 36);   // 14% white border

        inputUnderline = rgba(255, 255, 255, 90);        // 35% white bottom line
        navActiveFill = fromColorRef(accent, 32);
        navHoverFill = rgba(255, 255, 255, 13);          // 5% white
        navPressedFill = rgba(255, 255, 255, 9);

        textPrimary = rgba(255, 255, 255, 255);          // #FFFFFF
        textSecondary = rgba(255, 255, 255, 189);        // 74% white
        textTertiary = rgba(255, 255, 255, 158);
        textDisabled = rgba(255, 255, 255, 101);

        statusOk = RGB(108, 203, 95);                    // Win11 #6CCB5F green
        statusWarn = RGB(248, 198, 82);
        statusErr = RGB(246, 124, 134);
        dangerHoverFill = rgba(246, 100, 112, 34);
        dangerHoverBorder = rgba(246, 100, 112, 76);
    } else {
        background = RGB(243, 243, 243);
        card = RGB(255, 255, 255);
        text = RGB(24, 24, 27);
        secondary = RGB(84, 84, 92);
        border = RGB(224, 224, 228);
        fill = RGB(252, 252, 253);
        disabled = RGB(150, 150, 156);

        contentFrameFill = rgba(255, 255, 255, 46);
        contentFrameBorder = rgba(0, 0, 0, 16);
        telemetryFill = rgba(255, 255, 255, 150);

        cardFill = rgba(255, 255, 255, 222);
        cardHover = rgba(255, 255, 255, 214);
        cardBorder = rgba(0, 0, 0, 18);
        cardTopHighlight = rgba(255, 255, 255, 230);
        dividerColor = rgba(0, 0, 0, 14);

        controlFill = rgba(255, 255, 255, 204);
        controlHover = rgba(246, 246, 249, 224);
        controlPressed = rgba(238, 238, 242, 200);
        controlBorder = rgba(0, 0, 0, 32);

        segmentWellFill = rgba(0, 0, 0, 14);
        segmentWellBorder = rgba(0, 0, 0, 16);
        segmentActiveFill = rgba(255, 255, 255, 235);
        segmentActiveBorder = rgba(0, 0, 0, 22);

        inputUnderline = rgba(0, 0, 0, 110);
        navActiveFill = fromColorRef(accent, 24);
        navHoverFill = rgba(0, 0, 0, 9);
        navPressedFill = rgba(0, 0, 0, 6);

        textPrimary = rgba(0, 0, 0, 232);
        textSecondary = rgba(0, 0, 0, 178);
        textTertiary = rgba(0, 0, 0, 149);
        textDisabled = rgba(0, 0, 0, 102);

        statusOk = RGB(15, 128, 62);
        statusWarn = RGB(164, 102, 12);
        statusErr = RGB(192, 40, 48);
        dangerHoverFill = rgba(196, 43, 52, 24);
        dangerHoverBorder = rgba(196, 43, 52, 60);
    }

    if (contrast) {
        background = card = GetSysColor(COLOR_WINDOW);
        fill = GetSysColor(COLOR_BTNFACE);
        secondary = text = GetSysColor(COLOR_WINDOWTEXT);
        border = GetSysColor(COLOR_WINDOWTEXT);
        disabled = GetSysColor(COLOR_GRAYTEXT);
        accent = accentHover = accentPressed = GetSysColor(COLOR_HIGHLIGHT);
        onAccent = GetSysColor(COLOR_HIGHLIGHTTEXT);
        contentFrameFill = telemetryFill = cardFill = cardHover = fromColorRef(card, 255);
        contentFrameBorder = cardBorder = cardTopHighlight = dividerColor = controlBorder = fromColorRef(border, 255);
        controlFill = controlHover = controlPressed = segmentWellFill = segmentActiveFill = fromColorRef(fill, 255);
        segmentWellBorder = segmentActiveBorder = inputUnderline = fromColorRef(border, 255);
        navActiveFill = navHoverFill = navPressedFill = fromColorRef(fill, 255);
        textPrimary = textSecondary = textTertiary = fromColorRef(text, 255);
        textDisabled = fromColorRef(disabled, 255);
        statusOk = statusWarn = statusErr = text;
        dangerHoverFill = fromColorRef(fill, 255);
        dangerHoverBorder = fromColorRef(border, 255);
    }

    selectedRow = contrast ? navActiveFill : fromColorRef(accent, dark ? 29 : 23);
    replaceBrush(fillBrush, fill);

    const BOOL useDark = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &useDark, sizeof(useDark));
    const auto corners = contrast ? DWMWCP_DEFAULT : DWMWCP_ROUND;
    DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));

    const auto backdrop = contrast ? DWMSBT_NONE : DWMSBT_MAINWINDOW;
    const HRESULT micaHr = DwmSetWindowAttribute(window, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
    const bool useMica = !contrast && SUCCEEDED(micaHr);
    const MARGINS margins = useMica ? MARGINS{-1, -1, -1, -1} : MARGINS{0, 0, 0, 0};
    micaActive = SUCCEEDED(DwmExtendFrameIntoClientArea(window, &margins)) && useMica;
}

void fillRectA(HDC dc, const RECT& rect, ColorA color) {
    const float w = static_cast<float>(rect.right - rect.left);
    const float h = static_cast<float>(rect.bottom - rect.top);
    if (w <= 0.0f || h <= 0.0f || color.a == 0) return;
    Gdiplus::Graphics g(dc);
    Gdiplus::SolidBrush brush(toGdip(color));
    g.FillRectangle(&brush, static_cast<float>(rect.left), static_cast<float>(rect.top), w, h);
}

void fillRoundRectCornersA(HDC dc, const RECT& rect, float rTL, float rTR, float rBR, float rBL,
                           ColorA fill, ColorA border, float borderWidth, ColorA topHighlight) {
    const float w = static_cast<float>(rect.right - rect.left);
    const float h = static_cast<float>(rect.bottom - rect.top);
    if (w <= 0.0f || h <= 0.0f) return;

    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

    const bool hasBorder = border.a > 0 && borderWidth > 0.0f;
    const float half = hasBorder ? borderWidth * 0.5f : 0.0f;
    Gdiplus::GraphicsPath path;
    addRoundRectCornersPath(path,
                            static_cast<float>(rect.left) + half,
                            static_cast<float>(rect.top) + half,
                            max(0.5f, w - (hasBorder ? borderWidth : 0.0f)),
                            max(0.5f, h - (hasBorder ? borderWidth : 0.0f)),
                            rTL, rTR, rBR, rBL);
    if (fill.a > 0) {
        Gdiplus::SolidBrush brush(toGdip(fill));
        g.FillPath(&brush, &path);
    }
    if (hasBorder) {
        Gdiplus::Pen pen(toGdip(border), borderWidth);
        g.DrawPath(&pen, &path);
    }
    if (topHighlight.a > 0 && w > (rTL + rTR + 2.0f)) {
        Gdiplus::Pen hiPen(toGdip(topHighlight), 1.0f);
        g.DrawLine(&hiPen,
                   static_cast<float>(rect.left) + rTL, static_cast<float>(rect.top) + 0.5f,
                   static_cast<float>(rect.right) - rTR, static_cast<float>(rect.top) + 0.5f);
    }
}

void fillRoundRectA(HDC dc, const RECT& rect, float radius, ColorA fill,
                    ColorA border, float borderWidth) {
    fillRoundRectCornersA(dc, rect, radius, radius, radius, radius, fill, border, borderWidth);
}

void fillContentFrameA(HDC dc, const RECT& rect, float topLeftRadius, ColorA fill, ColorA border) {
    const float x = static_cast<float>(rect.left);
    const float y = static_cast<float>(rect.top);
    const float w = static_cast<float>(rect.right - rect.left);
    const float h = static_cast<float>(rect.bottom - rect.top);
    if (w <= 0.0f || h <= 0.0f) return;

    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

    const float r = max(0.0f, min(topLeftRadius, min(w, h) * 0.5f));
    Gdiplus::GraphicsPath path;
    if (r > 0.5f) {
        path.AddArc(x + 0.5f, y + 0.5f, r * 2.0f, r * 2.0f, 180.0f, 90.0f);
        path.AddLine(x + r, y + 0.5f, x + w + 2.0f, y + 0.5f);
        path.AddLine(x + w + 2.0f, y + 0.5f, x + w + 2.0f, y + h + 2.0f);
        path.AddLine(x + w + 2.0f, y + h + 2.0f, x + 0.5f, y + h + 2.0f);
        path.AddLine(x + 0.5f, y + h + 2.0f, x + 0.5f, y + r);
        path.CloseFigure();
    } else {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
    }
    if (fill.a > 0) {
        Gdiplus::SolidBrush brush(toGdip(fill));
        g.FillPath(&brush, &path);
    }
    if (border.a > 0) {
        Gdiplus::Pen pen(toGdip(border), 1.0f);
        g.DrawPath(&pen, &path);
    }
}

void strokeRoundRectA(HDC dc, const RECT& rect, float radius, ColorA border, float borderWidth) {
    fillRoundRectA(dc, rect, radius, rgba(0, 0, 0, 0), border, borderWidth);
}

void fillCircleA(HDC dc, float cx, float cy, float radius, ColorA fill,
                 ColorA border, float borderWidth) {
    if (radius <= 0.0f) return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

    const float d = radius * 2.0f;
    if (fill.a > 0) {
        Gdiplus::SolidBrush brush(toGdip(fill));
        g.FillEllipse(&brush, cx - radius, cy - radius, d, d);
    }
    if (border.a > 0 && borderWidth > 0.0f) {
        Gdiplus::Pen pen(toGdip(border), borderWidth);
        g.DrawEllipse(&pen, cx - radius, cy - radius, d, d);
    }
}

void drawDividerA(HDC dc, int left, int right, int y, ColorA color) {
    if (right <= left || color.a == 0) return;
    fillRectA(dc, {left, y, right, y + 1}, color);
}

void fillCapsuleA(HDC dc, float left, float top, float width, float height, ColorA fill) {
    if (fill.a == 0 || width <= 0.0f || height <= 0.0f) return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    const float radius = std::min(width, height) * 0.5f;
    Gdiplus::GraphicsPath path;
    addRoundRectCornersPath(path, left, top, width, height, radius, radius, radius, radius);
    Gdiplus::SolidBrush brush(toGdip(fill));
    g.FillPath(&brush, &path);
}

bool drawImageRegionA(HDC dc, int resId, RECT source, RECT destination) {
    auto* image = getIconBitmap(resId);
    if (!image || IsRectEmpty(&source) || IsRectEmpty(&destination) ||
        source.left < 0 || source.top < 0 || source.right > static_cast<LONG>(image->GetWidth()) ||
        source.bottom > static_cast<LONG>(image->GetHeight())) return false;
    Gdiplus::Graphics graphics(dc);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    Gdiplus::ImageAttributes edges;
    edges.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
    const Gdiplus::Rect target(destination.left, destination.top, destination.right - destination.left,
                               destination.bottom - destination.top);
    return graphics.DrawImage(image, target, source.left, source.top, source.right - source.left,
                              source.bottom - source.top, Gdiplus::UnitPixel, &edges) == Gdiplus::Ok;
}

void drawIconResA(HDC dc, int resId, const RECT& rect, float sizePx, ColorA tint, float angleDeg) {
    if (sizePx < 4.0f || tint.a == 0) return;
    Gdiplus::Bitmap* bmp = getIconBitmap(resId);
    if (!bmp) return;
    Gdiplus::Graphics g(dc);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

    const float cx = static_cast<float>(rect.left + rect.right) * 0.5f;
    const float cy = static_cast<float>(rect.top + rect.bottom) * 0.5f;
    if (angleDeg != 0.0f) {
        g.TranslateTransform(cx, cy);
        g.RotateTransform(angleDeg);
        g.TranslateTransform(-cx, -cy);
    }
    const float x = cx - sizePx * 0.5f;
    const float y = cy - sizePx * 0.5f;
    Gdiplus::ColorMatrix cm = {{
        {static_cast<float>(tint.r) / 255.0f, 0, 0, 0, 0},
        {0, static_cast<float>(tint.g) / 255.0f, 0, 0, 0},
        {0, 0, static_cast<float>(tint.b) / 255.0f, 0, 0},
        {0, 0, 0, static_cast<float>(tint.a) / 255.0f, 0},
        {0, 0, 0, 0, 1.0f}
    }};
    Gdiplus::ImageAttributes attrs;
    attrs.SetColorMatrix(&cm, Gdiplus::ColorMatrixFlagsDefault, Gdiplus::ColorAdjustTypeBitmap);
    const Gdiplus::RectF dest(x, y, sizePx, sizePx);
    g.DrawImage(bmp, dest, 0.0f, 0.0f, static_cast<float>(bmp->GetWidth()),
                static_cast<float>(bmp->GetHeight()), Gdiplus::UnitPixel, &attrs);
}

void drawProgressRingA(HDC dc, float cx, float cy, float radius, float thickness,
                       float startDeg, float sweepDeg, ColorA trackColor, ColorA arcColor) {
    if (radius <= 1.0f || thickness <= 0.5f) return;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

    const float d = radius * 2.0f;
    if (trackColor.a > 0) {
        Gdiplus::Pen trackPen(toGdip(trackColor), thickness);
        g.DrawEllipse(&trackPen, cx - radius, cy - radius, d, d);
    }
    if (arcColor.a > 0 && sweepDeg > 0.5f) {
        Gdiplus::Pen arcPen(toGdip(arcColor), thickness);
        arcPen.SetStartCap(Gdiplus::LineCapRound);
        arcPen.SetEndCap(Gdiplus::LineCapRound);
        g.DrawArc(&arcPen, cx - radius, cy - radius, d, d, startDeg, sweepDeg);
    }
}

void drawBatteryA(HDC dc, const RECT& rect, int percent, bool charging, bool online, const Theme& theme) {
    const float x = static_cast<float>(rect.left);
    const float y = static_cast<float>(rect.top);
    const float w = static_cast<float>(rect.right - rect.left);
    const float h = static_cast<float>(rect.bottom - rect.top);
    if (w < 12.0f || h < 7.0f) return;

    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

    const float nubW = max(1.8f, h * 0.16f);
    const float nubH = h * 0.44f;
    const float bodyW = w - nubW - 1.2f;
    const float stroke = max(1.1f, h * 0.10f);
    const ColorA outlineColor = online ? theme.textSecondary : theme.textDisabled;

    Gdiplus::GraphicsPath body;
    addRoundRectCornersPath(body, x + stroke * 0.5f, y + stroke * 0.5f, bodyW - stroke, h - stroke,
                            h * 0.22f, h * 0.22f, h * 0.22f, h * 0.22f);
    Gdiplus::Pen pen(toGdip(outlineColor), stroke);
    g.DrawPath(&pen, &body);

    Gdiplus::GraphicsPath nub;
    addRoundRectCornersPath(nub, x + bodyW + 0.6f, y + (h - nubH) * 0.5f, nubW, nubH,
                            nubW * 0.4f, nubW * 0.4f, nubW * 0.4f, nubW * 0.4f);
    Gdiplus::SolidBrush nubBrush(toGdip(outlineColor));
    g.FillPath(&nubBrush, &nub);

    if (online && percent >= 0) {
        const int clamped = std::clamp(percent, 0, 100);
        const float pad = stroke + 1.3f;
        const float innerMaxW = max(0.0f, bodyW - pad * 2.0f);
        const float fillW = innerMaxW * (static_cast<float>(clamped) / 100.0f);
        if (fillW > 1.0f) {
            ColorA fillColor = fromColorRef(theme.statusOk, 255);
            if (charging) fillColor = rgba(96, 205, 255, 255);
            else if (clamped <= 15) fillColor = fromColorRef(theme.statusErr, 255);
            else if (clamped <= 30) fillColor = fromColorRef(theme.statusWarn, 255);
            if (theme.contrast) fillColor = fromColorRef(theme.accent, 255);

            Gdiplus::GraphicsPath inner;
            addRoundRectCornersPath(inner, x + pad, y + pad, fillW, max(1.5f, h - pad * 2.0f),
                                    1.2f, 1.2f, 1.2f, 1.2f);
            Gdiplus::SolidBrush fillBrush(toGdip(fillColor));
            g.FillPath(&fillBrush, &inner);
        }
    }
}

void drawTextA(HDC dc, PCWSTR face, float sizePx, bool semibold, PCWSTR text,
               const RECT& rect, ColorA color, UINT format) {
    if (!text || !text[0] || color.a == 0) return;
    const float w = static_cast<float>(rect.right - rect.left);
    const float h = static_cast<float>(rect.bottom - rect.top);
    if (w <= 0.0f || h <= 0.0f) return;

    Gdiplus::Graphics g(dc);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

    const auto* font = cachedFont(face, sizePx, semibold);
    if (!font) return;

    Gdiplus::StringFormat sf(Gdiplus::StringFormat::GenericTypographic());
    sf.SetFormatFlags(sf.GetFormatFlags() | Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
    if (format & DT_SINGLELINE) sf.SetFormatFlags(sf.GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap);
    if (format & DT_END_ELLIPSIS) sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

    if (format & DT_CENTER) sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    else if (format & DT_RIGHT) sf.SetAlignment(Gdiplus::StringAlignmentFar);
    else sf.SetAlignment(Gdiplus::StringAlignmentNear);

    if (format & DT_VCENTER) sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    else if (format & DT_BOTTOM) sf.SetLineAlignment(Gdiplus::StringAlignmentFar);
    else sf.SetLineAlignment(Gdiplus::StringAlignmentNear);

    Gdiplus::SolidBrush brush(toGdip(color));
    const Gdiplus::RectF layout(static_cast<float>(rect.left), static_cast<float>(rect.top), w, h);
    g.DrawString(text, -1, font, layout, &sf, &brush);
}

int measureTextWidthA(HDC dc, PCWSTR face, float sizePx, bool semibold, PCWSTR text) {
    if (!text || !text[0]) return 0;
    Gdiplus::Graphics g(dc);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    const auto* font = cachedFont(face, sizePx, semibold);
    if (!font) return 0;
    Gdiplus::StringFormat sf(Gdiplus::StringFormat::GenericTypographic());
    sf.SetFormatFlags(sf.GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::RectF bounds{};
    g.MeasureString(text, -1, font, Gdiplus::PointF(0.0f, 0.0f), &sf, &bounds);
    return static_cast<int>(bounds.Width + 1.0f);
}

HICON createAppIcon(COLORREF accent, int size) {
    const int s = std::clamp(size, 16, 128);
    Gdiplus::Bitmap bmp(s, s, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    // Clean square rounded-rect badge (1:1 aspect ratio, zero squashing at 16x16)
    const float fs = static_cast<float>(s);
    const float pad = max(1.0f, fs * 0.06f);
    const float box = fs - pad * 2.0f;
    const float r = max(3.0f, box * 0.24f);
    Gdiplus::GraphicsPath bg;
    addRoundRectCornersPath(bg, pad, pad, box, box, r, r, r, r);
    Gdiplus::SolidBrush bgBrush(toGdip(fromColorRef(accent, 255)));
    g.FillPath(&bgBrush, &bg);

    // Minimalist crisp mouse silhouette centered inside the square badge
    const float mw = box * 0.48f;
    const float mh = box * 0.66f;
    const float mx = (fs - mw) * 0.5f;
    const float my = (fs - mh) * 0.5f;
    Gdiplus::GraphicsPath mousePath;
    addRoundRectCornersPath(mousePath, mx, my, mw, mh, mw * 0.48f, mw * 0.48f, mw * 0.48f, mw * 0.48f);
    const COLORREF fg = isLightColor(accent) ? RGB(18, 18, 20) : RGB(255, 255, 255);
    Gdiplus::Pen mousePen(toGdip(fromColorRef(fg, 245)), max(1.25f, fs * 0.085f));
    g.DrawPath(&mousePen, &mousePath);

    // Scroll wheel line
    const float wx = fs * 0.5f;
    Gdiplus::Pen wheelPen(toGdip(fromColorRef(fg, 245)), max(1.25f, fs * 0.085f));
    g.DrawLine(&wheelPen, wx, my + mh * 0.22f, wx, my + mh * 0.44f);

    HICON icon = nullptr;
    bmp.GetHICON(&icon);
    return icon;
}

void applyControlTheme(HWND hwnd, bool dark, bool combo) {
    if (!hwnd) return;
    if (dark) SetWindowTheme(hwnd, combo ? L"DarkMode_CFD" : L"DarkMode_Explorer", nullptr);
    else SetWindowTheme(hwnd, L"Explorer", nullptr);
}
