#pragma once

#include <windows.h>

class GdiplusSession {
public:
    GdiplusSession();
    ~GdiplusSession();
    GdiplusSession(const GdiplusSession&) = delete;
    GdiplusSession& operator=(const GdiplusSession&) = delete;

private:
    ULONG_PTR token_{};
    bool active_{};
};

class DoubleBuffer {
public:
    DoubleBuffer(HDC target, const RECT& bounds, bool temporary = false);
    ~DoubleBuffer();
    DoubleBuffer(const DoubleBuffer&) = delete;
    DoubleBuffer& operator=(const DoubleBuffer&) = delete;

    HDC dc() const { return memDc_ ? memDc_ : target_; }
    void makeOpaque();

private:
    struct Surface {
        HDC dc{};
        HBITMAP bitmap{};
        HGDIOBJ original{};
        DWORD* pixels{};
        int width{}, height{};
        bool inUse{};
        bool reserve(int width, int height);
        ~Surface();
    };
    HDC target_{};
    HDC memDc_{};
    Surface fallback_{};
    Surface* surface_{};
    int savedDc_{};
    RECT bounds_{};
    RECT dirty_{};
};

struct ColorA {
    BYTE r{}, g{}, b{}, a{255};
};

inline ColorA rgba(BYTE r, BYTE g, BYTE b, BYTE a = 255) { return {r, g, b, a}; }
inline ColorA fromColorRef(COLORREF c, BYTE a = 255) {
    return {GetRValue(c), GetGValue(c), GetBValue(c), a};
}

class Theme {
public:
    ~Theme();
    void update(HWND window, int demoTheme);

    bool micaActive{};
    bool dark{}, contrast{};

    COLORREF background{}, card{}, text{}, secondary{}, border{}, fill{};
    COLORREF accent{}, accentHover{}, accentPressed{}, onAccent{}, disabled{};
    COLORREF statusOk{}, statusWarn{}, statusErr{};

    // WinUI 3 / PowerToys translucent surfaces over native Mica
    ColorA contentFrameFill{}, contentFrameBorder{};
    ColorA telemetryFill{}, selectedRow{};
    ColorA cardFill{}, cardHover{}, cardBorder{}, cardTopHighlight{}, dividerColor{};
    ColorA controlFill{}, controlHover{}, controlPressed{}, controlBorder{};
    ColorA segmentWellFill{}, segmentWellBorder{}, segmentActiveFill{}, segmentActiveBorder{};
    ColorA inputUnderline{}, navActiveFill{}, navHoverFill{}, navPressedFill{};
    ColorA textPrimary{}, textSecondary{}, textTertiary{}, textDisabled{};
    ColorA dangerHoverFill{}, dangerHoverBorder{};

    HBRUSH fillBrush{};
};

void fillRectA(HDC dc, const RECT& rect, ColorA color);
void fillRoundRectA(HDC dc, const RECT& rect, float radius, ColorA fill,
                    ColorA border = {0, 0, 0, 0}, float borderWidth = 1.0f);
void fillRoundRectCornersA(HDC dc, const RECT& rect, float rTL, float rTR, float rBR, float rBL,
                           ColorA fill, ColorA border = {0, 0, 0, 0}, float borderWidth = 1.0f,
                           ColorA topHighlight = {0, 0, 0, 0});
void fillContentFrameA(HDC dc, const RECT& rect, float topLeftRadius, ColorA fill, ColorA border);
void strokeRoundRectA(HDC dc, const RECT& rect, float radius, ColorA border, float borderWidth = 1.0f);
void fillCircleA(HDC dc, float cx, float cy, float radius, ColorA fill,
                 ColorA border = {0, 0, 0, 0}, float borderWidth = 0.0f);
void drawDividerA(HDC dc, int left, int right, int y, ColorA color);
void drawIconResA(HDC dc, int resId, const RECT& rect, float sizePx, ColorA tint, float angleDeg = 0.0f);
bool drawImageRegionA(HDC dc, int resId, RECT source, RECT destination);
void fillCapsuleA(HDC dc, float left, float top, float width, float height, ColorA fill);
void drawProgressRingA(HDC dc, float cx, float cy, float radius, float thickness,
                       float startDeg, float sweepDeg, ColorA trackColor, ColorA arcColor);
void drawBatteryA(HDC dc, const RECT& rect, int percent, bool charging, bool online, const Theme& theme);

void drawTextA(HDC dc, PCWSTR face, float sizePx, bool semibold, PCWSTR text,
               const RECT& rect, ColorA color, UINT format);
int measureTextWidthA(HDC dc, PCWSTR face, float sizePx, bool semibold, PCWSTR text);

HICON createAppIcon(COLORREF accent, int size);
void applyControlTheme(HWND hwnd, bool dark, bool combo = false);
COLORREF blend(COLORREF first, COLORREF second, int percent);
