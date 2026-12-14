#include "guide.h"
#include "theme.hpp"
#include "updates.hpp"

#include <algorithm>
#include <cmath>
#include <commctrl.h>
#include <shellapi.h>

namespace guide {
namespace {
constexpr PCWSTR textFont = L"Segoe UI Variable Text";
constexpr PCWSTR displayFont = L"Segoe UI Variable Display";
constexpr PCWSTR symbols = L"Segoe Fluent Icons";
constexpr UINT line = DT_SINGLELINE | DT_VCENTER | DT_LEFT;
constexpr UINT center = DT_SINGLELINE | DT_VCENTER | DT_CENTER;
constexpr int actions[] = {ID_GUIDE_OPEN, ID_GUIDE_LATER, ID_GUIDE_DONE};
constexpr RECT header{0, 0, 1248, 128};
constexpr RECT starButton{1122, 17, 1233, 45};
constexpr RECT loadingButton{3, 7, 130, 35};
constexpr RECT savedButton{3, 7, 130, 35};

struct Layout {
    float scale{};
    int width{}, height{}, left{}, top{};
    bool stacked{};

    explicit Layout(RECT bounds) {
        const int w = bounds.right, h = bounds.bottom;
        stacked = w * 10 < h * 11;
        width = stacked ? 760 : 1080;
        height = stacked ? 840 : 600;
        scale = std::min(static_cast<float>(w) / width, static_cast<float>(h) / height);
        left = (w - px(width)) / 2;
        top = (h - px(height)) / 2;
    }
    int px(int n) const { return static_cast<int>(std::lround(n * scale)); }
    RECT rect(int x, int y, int w, int h) const {
        return {left + px(x), top + px(y), left + px(x + w), top + px(y + h)};
    }
    RECT action(int id) const {
        if (id == ID_GUIDE_OPEN) return rect(width - 228, 119, 176, 38);
        return rect(width - (id == ID_GUIDE_DONE ? 146 : 262), height - 52, 110, 36);
    }
};

struct Page {
    HWND window{};
    Theme theme;
    int forcedTheme{-1};
    bool failedOpen{};

    RECT bounds() const {
        RECT client{};
        GetClientRect(window, &client);
        return client;
    }
    void position(HMONITOR monitor) {
        MONITORINFO info{sizeof(info)};
        const bool hasWork = GetMonitorInfoW(monitor, &info) != FALSE;
        RECT target{};
        HWND owner = GetWindow(window, GW_OWNER);
        if (owner && !IsIconic(owner) && GetWindowRect(owner, &target) && !IsRectEmpty(&target)) {
            const int ow = target.right - target.left, oh = target.bottom - target.top;
            const int dx = std::max(8, ow / 36), dy = std::max(8, oh / 36);
            int w = std::max(320, ow - 2 * dx);
            int h = std::max(240, oh - 2 * dy);
            int x = target.left + (ow - w) / 2;
            int y = target.top + (oh - h) / 2;
            if (hasWork) {
                const RECT r = info.rcWork;
                w = std::min(w, static_cast<int>(r.right - r.left));
                h = std::min(h, static_cast<int>(r.bottom - r.top));
                x = std::clamp(x, static_cast<int>(r.left), static_cast<int>(r.right - w));
                y = std::clamp(y, static_cast<int>(r.top), static_cast<int>(r.bottom - h));
            }
            SetWindowPos(window, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
            return;
        }
        if (!hasWork) return;
        const RECT r = info.rcWork;
        const int w = std::min(920, static_cast<int>(r.right - r.left) - 32);
        const int h = std::min(700, static_cast<int>(r.bottom - r.top) - 32);
        SetWindowPos(window, nullptr, r.left + (r.right - r.left - w) / 2,
                     r.top + (r.bottom - r.top - h) / 2, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    void layout() const {
        const Layout layout(bounds());
        for (const int id : actions) {
            const RECT r = layout.action(id);
            MoveWindow(GetDlgItem(window, id), r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
        }
        InvalidateRect(window, nullptr, FALSE);
    }
    bool paint(HDC target) const {
        const RECT client = bounds();
        if (IsRectEmpty(&client)) return false;
        DoubleBuffer buffer(target, client, true);
        HDC dc = buffer.dc();
        if (!theme.micaActive) fillRectA(dc, client, fromColorRef(theme.background));
        const Layout l(client);
        const int w = l.width;
        const float u = l.scale;
        const ColorA primary = theme.textPrimary, secondary = theme.textSecondary;
        const ColorA accent = fromColorRef(theme.accent);
        const ColorA gold = rgba(239, 182, 59);
        const ColorA github = rgba(13, 17, 23);
        const auto label = [&](PCWSTR text, int x, int y, int width, int height, float size,
                               bool bold, ColorA color, UINT flags = line) {
            drawTextA(dc, textFont, size * u, bold, text, l.rect(x, y, width, height), color, flags);
        };
        const auto step = [&](PCWSTR number, PCWSTR title, int x, int y, int room) {
            fillRoundRectA(dc, l.rect(x, y, 28, 28), 14 * u, theme.navActiveFill);
            label(number, x, y, 28, 28, 14, true, accent, center);
            label(title, x + 40, y, room - 40, 28, 18, true, primary);
        };
        const auto panel = [&](int x, int y, int width, int height) {
            fillRoundRectA(dc, l.rect(x, y, width, height), 10 * u, theme.cardFill, theme.cardBorder);
        };

        drawTextA(dc, symbols, 34 * u, false, L"\uE735", l.rect(28, 22, 48, 48),
                  theme.contrast ? primary : theme.dark ? gold : rgba(179, 112, 5), center);
        drawTextA(dc, displayFont, 28 * u, true, L"Как поставить звезду на GitHub",
                  l.rect(88, 14, w - 112, 38), primary, line);
        label(L"Звезда поможет другим владельцам Phantom PRO найти драйвер. Это бесплатно.",
              89, 52, w - 115, 24, 14, false, secondary);

        const int firstHeight = l.stacked ? 194 : 210;
        panel(30, 94, w - 60, firstHeight);
        step(L"1", L"Откройте страницу проекта", 52, 110, w - 294);
        label(l.stacked ? L"Войдите через Sign in или создайте аккаунт через Sign up." :
                          L"Если вы ещё не вошли в GitHub, нажмите Sign in. Чтобы создать аккаунт, выберите Sign up.",
              92, 140, w - 340, 24, 14, false, secondary);

        // Align the highlight to the clickable part of Star, excluding the list dropdown.
        const int shotWidth = w - 120;
        const int shotHeight = MulDiv(shotWidth, header.bottom, header.right);
        const int shotY = 177 + (firstHeight - 101 - shotHeight) / 2;
        fillRoundRectA(dc, l.rect(52, 177, w - 104, firstHeight - 101), 7 * u, github);
        bool complete = drawImageRegionA(dc, IMG_REPOSITORY, header, l.rect(60, shotY, shotWidth, shotHeight));
        const auto imageX = [&](int x) { return 60 + MulDiv(x, shotWidth, header.right); };
        const auto imageY = [&](int y) { return shotY + MulDiv(y, shotHeight, header.bottom); };
        const int xStar = imageX(starButton.left), yStar = imageY(starButton.top);
        strokeRoundRectA(dc, l.rect(xStar - 5, yStar - 5, imageX(1205) - xStar + 10,
                                     imageY(starButton.bottom) - yStar + 10), 6 * u, gold, 2 * u);

        const int col = l.stacked ? w - 60 : (w - 76) / 2;
        const int row = 94 + firstHeight + 16;
        const int cardH = l.stacked ? 218 : 196;
        for (int i = 0; i < 2; ++i) {
            const int x = 30 + (l.stacked ? 0 : i * (col + 16));
            const int y = row + (l.stacked ? i * (cardH + 16) : 0);
            panel(x, y, col, cardH);
            step(i ? L"3" : L"2", i ? L"Проверьте результат" : L"Нажмите Star", x + 22, y + 18, col - 44);
            const PCWSTR body = i
                ? L"Жёлтая звезда и надпись Starred означают, что всё готово. Повторное нажатие снимет звезду."
                : L"Справа вверху рядом с Fork нажмите Star. Стрелка открывает меню списков. Дождитесь конца загрузки.";
            label(body, x + 22, y + 55, col - 44, 58, 14.5f, false, secondary, DT_WORDBREAK);
            const int mid = x + col / 2, cy = y + cardH - 56;
            fillRoundRectA(dc, l.rect(x + 22, cy - 36, col - 44, 72), 7 * u, github);
            if (!i) {
                complete &= drawImageRegionA(dc, IMG_REPOSITORY, starButton, l.rect(mid - 180, cy - 18, 143, 36));
                drawTextA(dc, symbols, 19 * u, false, L"\uE72A", l.rect(mid - 27, cy - 18, 34, 36),
                          rgba(163, 174, 186), center);
                complete &= drawImageRegionA(dc, IMG_PENDING, loadingButton, l.rect(mid + 17, cy - 18, 163, 36));
            } else {
                complete &= drawImageRegionA(dc, IMG_STARRED, savedButton, l.rect(mid - 82, cy - 18, 163, 36));
            }
        }

        const int footer = l.height - 68;
        drawDividerA(dc, l.left + l.px(30), l.left + l.px(w - 30), l.top + l.px(footer), theme.dividerColor);
        label(failedOpen ? L"Не удалось открыть браузер. Проверьте браузер по умолчанию в Windows." :
                           L"«Готово» скроет подсказку. «Позже» напомнит через пять открытий.",
              32, footer + 4, w - 310, 60, 13, false, failedOpen ? fromColorRef(theme.statusErr) : secondary,
              DT_WORDBREAK | DT_VCENTER);
        return complete;
    }

    void drawButton(const DRAWITEMSTRUCT& item) const {
        DoubleBuffer buffer(item.hDC, item.rcItem);
        HDC dc = buffer.dc();
        const RECT r = item.rcItem;
        const float u = Layout(bounds()).scale;
        const bool primary = item.CtlID == ID_GUIDE_OPEN;
        const bool pressed = (item.itemState & ODS_SELECTED) != 0;
        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(item.hwndItem, &cursor);
        const bool hover = PtInRect(&r, cursor) != FALSE;
        if (!theme.micaActive) fillRectA(dc, r, fromColorRef(theme.background));
        if (primary) fillRectA(dc, r, theme.cardFill);
        const auto bg = primary ? fromColorRef(pressed ? theme.accentPressed : hover ? theme.accentHover : theme.accent)
                                : pressed ? theme.controlPressed : hover ? theme.controlHover : theme.controlFill;
        const auto ink = primary ? fromColorRef(theme.onAccent) : theme.textPrimary;
        fillRoundRectA(dc, r, 6 * u, bg, theme.controlBorder);
        wchar_t text[40]{};
        GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
        RECT caption = r;
        if (primary) {
            caption.right -= static_cast<int>(20 * u);
            RECT icon = r;
            icon.left = r.right - static_cast<int>(40 * u);
            icon.right -= static_cast<int>(14 * u);
            drawTextA(dc, symbols, 13 * u, false, L"\uE8A7", icon, ink, center);
        }
        drawTextA(dc, textFont, 14 * u, primary, text, caption, ink, center);
        if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
            RECT ring = r;
            InflateRect(&ring, -3, -3);
            strokeRoundRectA(dc, ring, 4 * u, ink, 1.5f * u);
        }
    }
};

LRESULT CALLBACK buttonProc(HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT track{sizeof(track), TME_QUERY, window, 0};
        TrackMouseEvent(&track);
        if (!(track.dwFlags & TME_LEAVE) || track.hwndTrack != window) {
            track = {sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
            InvalidateRect(window, nullptr, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) InvalidateRect(window, nullptr, FALSE);
    else if (msg == WM_SETCURSOR) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
    }
    return DefSubclassProc(window, msg, wp, lp);
}

INT_PTR CALLBACK dialogProc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto* page = reinterpret_cast<Page*>(GetWindowLongPtrW(window, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        page = reinterpret_cast<Page*>(lp);
        SetWindowLongPtrW(window, DWLP_USER, lp);
        page->window = window;
        page->theme.update(window, page->forcedTheme);
        for (int id : actions) SetWindowSubclass(GetDlgItem(window, id), buttonProc, 1, 0);
        page->position(MonitorFromWindow(GetWindow(window, GW_OWNER), MONITOR_DEFAULTTONEAREST));
        page->layout();
        return TRUE;
    }
    if (!page) return FALSE;
    switch (msg) {
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT ps{};
        HDC dc = msg == WM_PAINT ? BeginPaint(window, &ps) : reinterpret_cast<HDC>(wp);
        if (dc) page->paint(dc);
        if (msg == WM_PAINT) EndPaint(window, &ps);
        return TRUE;
    }
    case WM_DRAWITEM:
        page->drawButton(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) page->layout();
        return TRUE;
    case WM_DPICHANGED:
        page->position(MonitorFromRect(reinterpret_cast<const RECT*>(lp), MONITOR_DEFAULTTONEAREST));
        return TRUE;
    case WM_DISPLAYCHANGE:
        page->position(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST));
        return TRUE;
    case WM_SETTINGCHANGE: case WM_THEMECHANGED: case WM_DWMCOLORIZATIONCOLORCHANGED:
        page->theme.update(window, page->forcedTheme);
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        return TRUE;
    case WM_CLOSE:
        EndDialog(window, IDCANCEL);
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wp) != BN_CLICKED) return FALSE;
        switch (LOWORD(wp)) {
        case ID_GUIDE_OPEN:
            page->failedOpen = reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open",
                updates::repository, nullptr, nullptr, SW_SHOWNORMAL)) <= 32;
            InvalidateRect(window, nullptr, FALSE);
            return TRUE;
        case ID_GUIDE_DONE: case ID_GUIDE_LATER: case IDCANCEL:
            EndDialog(window, LOWORD(wp));
            return TRUE;
        }
        break;
    }
    return FALSE;
}
} // namespace

Result show(HWND owner, int forcedTheme) {
    Page page;
    page.forcedTheme = forcedTheme;
    const auto choice = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_STAR_GUIDE),
                                        owner, dialogProc, reinterpret_cast<LPARAM>(&page));
    if (choice == ID_GUIDE_DONE) return Result::done;
    if (choice == ID_GUIDE_LATER) return Result::later;
    return choice == IDCANCEL ? Result::closed : Result::failed;
}

bool selfTest(HWND owner) {
    Page page;
    page.forcedTheme = 0;
    HWND dialog = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_STAR_GUIDE),
                                     owner, dialogProc, reinterpret_cast<LPARAM>(&page));
    if (!dialog) return false;
    bool ok = !IsWindowVisible(dialog);
    for (const SIZE size : {SIZE{1080, 600}, SIZE{760, 840}}) {
        const RECT before = page.bounds();
        RECT frame{};
        GetWindowRect(dialog, &frame);
        SetWindowPos(dialog, nullptr, 0, 0, size.cx + frame.right - frame.left - before.right,
                     size.cy + frame.bottom - frame.top - before.bottom, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        HDC dc = CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), size.cx, -size.cy, 1, 32, BI_RGB};
        void* data{};
        HBITMAP image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
        HGDIOBJ old = image ? SelectObject(dc, image) : nullptr;
        if (old && old != HGDI_ERROR) {
            ok &= page.paint(dc);
            SelectObject(dc, old);
        } else ok = false;
        if (image) DeleteObject(image);
        if (dc) DeleteDC(dc);
        const RECT client = page.bounds();
        for (int id : actions) {
            RECT r{};
            GetWindowRect(GetDlgItem(dialog, id), &r);
            MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT*>(&r), 2);
            const RECT expected = Layout(client).action(id);
            ok &= EqualRect(&expected, &r) && !IsRectEmpty(&r);
        }
        page.forcedTheme = 1;
        page.theme.update(dialog, 1);
    }
    DestroyWindow(dialog);
    return ok;
}
} // namespace guide
