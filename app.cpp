#include "anim.hpp"
#include "build_number.h"
#include "guide.h"
#include "install.hpp"
#include "mouse.hpp"
#include "text_buffer.hpp"
#include "theme.hpp"
#include "updates.hpp"

#include <algorithm>
#include <array>
#include <commctrl.h>
#include <commdlg.h>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <numbers>
#include <optional>
#include <process.h>
#include <shellapi.h>
#include <span>
#include <uxtheme.h>
#include <utility>
#include <vector>
#include <windowsx.h>

namespace {

using mouse::Job;
using mouse::Operation;
constexpr wchar_t windowClass[] = L"ArdorPhantomProWindow";
constexpr wchar_t windowTitle[] = L"Ardor Phantom Pro Nordic - Advanced Driver (Unofficial)";
constexpr wchar_t instanceMutex[] = L"Local\\ArdorPhantomPro.Interactive";
constexpr wchar_t startupMutex[] = L"Local\\ArdorPhantomPro.Startup";
constexpr wchar_t instanceProperty[] = L"ArdorPhantomPro.Interactive";
constexpr wchar_t demoProperty[] = L"ArdorPhantomPro.Demo";
constexpr wchar_t settingsKey[] = L"Software\\ArdorPhantomPro";
constexpr wchar_t trayPreference[] = L"MinimizeToTray";
constexpr UINT_PTR batteryTimer = 1, animTimer = 2, trayRetryTimer = 3, releaseTimer = 4;
constexpr UINT workComplete = WM_APP + 1, trayMessage = WM_APP + 2, activateInstance = WM_APP + 3;
constexpr UINT exitForUpdate = WM_APP + 4;
constexpr UINT onlinePollMs = 20000, reconnectPollMs = 5000;
constexpr int trayDebouncePresets[] = {0, 2, 8, 12};

constexpr PCWSTR rangeTip = L"Увеличивает дальность связи с ресивером и устойчивость к помехам. "
                            L"Мышь быстрее расходует заряд.";
constexpr PCWSTR kFontDisplay = L"Segoe UI Variable Display";
constexpr PCWSTR kFontText = L"Segoe UI Variable Text";
constexpr PCWSTR kFontIcons = L"Segoe Fluent Icons";

enum Control {
    refreshId = 101, addId, motionId, angleId, rippleId, sleepId, minimizeId,
    autostartId, backupId, restoreId, openTrayId, exitTrayId, debounceEditId,
    ledColorBtnId, ledOffMovId, peakEnableId, peakTimerId, clickResetId, factoryResetId, uninstallId,
    setupBrowseId = 130, setupAutoStartId, setupShortcutId, setupSkipId, setupNextId,
    cancelChangesId, applyChangesId,
    longRangeId,
    macroNewId, macroDelId, macroRecId, macroAddLmbId, macroAddRmbId, macroDelStepId, macroClearStepsId,
    macroListId, macroStepsListId, macroNameId, macroBtnComboId, macroRepeatComboId,
    pollSegId = 150,     // 150..155 (6 polling rates)
    macroRepeatCountId = 156, macroDelayMsId,
    lodSegId = 160,      // 160..161 (1 mm, 2 mm)
    sensorSegId = 165,   // 165..166 (LP, HP)
    ledModeSegId = 170,  // 170..176 (7 LED modes)
    dpiColorBtnId = 180, // 180..187 (8 DPI LED colors)
    dpiEffectId = 190,
    dongleLedSegId = 194, // 194..196 (3 receiver LED modes)
    macroDelaySegId = 197, // 197..198 (Real / Fixed delay)
    presetTrayId = 200,  // 200..203 (tray quick debounce)
    dpiTrayId = 210,     // 210..217 (tray quick DPI)
    radioId = 220,       // 220..227
    editId = 230,        // 230..237
    removeId = 240,      // 240..247
    lowBatteryId = 250, updatesId, githubId, starId, starMenuId, upgradeId, deferId,
    rateTrayId = 260,
    navigationId = 300   // 300..304
};

enum Tab { sensorTab, buttonsTab, macroTab, lightingTab, systemTab, tabCount };
enum WidgetStyle : UINT_PTR {
    pushStyle = 1, accentBtnStyle, checkStyle, radioStyle, navStyle, sliderStyle, comboStyle,
    editStyle, segmentStyle, iconBtnStyle, colorBtnStyle, colorPickStyle
};

enum IconRes {
    iconNavSensor = 1, iconNavButtons, iconNavLighting, iconNavSystem,
    iconPolling, iconLod, iconMotionSync, iconRipple = 9, iconSensorMode,
    iconDebounce, iconLedColor, iconLedBrightness, iconLedSleep,
    iconPeak, iconTray, iconAutoStart, iconBackup, iconFolder, iconShortcut,
    iconRefresh, iconTrash, iconLedSpeed = 23, iconDpiIndicator = 24,
    iconDpiColors = 25, iconLedMoveOff = 26, iconAngleSnap2 = 27, iconReset = 28, iconAppLogo = 29
};

constexpr PCWSTR pageNames[tabCount] = {L"Сенсор и DPI", L"Кнопки и тайминги", L"Макросы", L"Подсветка", L"Система"};
constexpr int navIcons[tabCount] = {iconNavSensor, iconNavButtons, iconLedSpeed, iconNavLighting, iconNavSystem};
constexpr PCWSTR dongleLedLabels[3] = {L"Частота", L"Заряд", L"Мин. заряд"};
constexpr PCWSTR macroDelayLabels[2] = {L"Реальная", L"Фикс."};
constexpr int macroAssignableButtons[] = {3, 4, 2, 5, 1}; // Back, Forward, MMB, DPI, RMB
constexpr PCWSTR macroButtonLabels[] = {
    L"Не назначен", L"Боковая 1 (Назад)", L"Боковая 2 (Вперёд)",
    L"Колесо (СКМ)", L"Кнопка DPI", L"ПКМ"
};
constexpr PCWSTR macroButtonShort[] = {
    L"ЛКМ", L"ПКМ", L"СКМ", L"Боковая 1", L"Боковая 2", L"DPI"
};
constexpr PCWSTR macroRepeatLabels[] = {
    L"1 раз", L"Указать кол-во", L"Пока зажата", L"Вкл / Выкл нажатием", L"До любой клавиши"
};
constexpr PCWSTR pollLabels[6] = {L"125", L"250", L"500", L"1000", L"2000", L"4000 Гц"};
constexpr PCWSTR lodLabels[2] = {L"1 мм", L"2 мм"};
constexpr PCWSTR sensorLabels[2] = {L"LP", L"HP"};
constexpr PCWSTR ledModeLabels[mouse::ledModeCount] = {
    L"Выкл", L"Радуга", L"Дыхание", L"Статика", L"Неон", L"Пульсация", L"Поток"
};
constexpr PCWSTR dpiEffectLabels[] = {L"Выкл", L"Статика", L"Мигание"};
constexpr PCWSTR clickPadTip = L"Локальная проверка: показывает число нажатий и минимальный интервал между ними. "
                               L"Интервал короче 20 мс обычно означает дребезг контакта.";
constexpr PCWSTR factoryResetTitle = L"Сброс настроек мыши";
constexpr PCWSTR factoryResetTip = L"Сбрасывает настройки в памяти мыши (DPI, частота опроса, Debounce, "
                                   L"параметры сенсора и подсветки) к заводским значениям. Потребуется подтверждение.";
constexpr PCWSTR uninstallTitle = L"Удаление драйвера";
constexpr PCWSTR uninstallTip = L"Полностью удаляет программу с компьютера: автозапуск, ярлык в меню «Пуск», "
                                L"настройки в реестре и файл драйвера. Настройки внутри мыши (EEPROM) не затрагиваются.";

int numericEditValue(PCWSTR text, int fallback, int low, int high) {
    if (!*text) return fallback;
    int number = 0;
    for (auto digit = text; *digit; ++digit) {
        if (*digit < L'0' || *digit > L'9') return fallback;
        number = std::min(high, number * 10 + (*digit - L'0'));
    }
    return std::max(low, number);
}

bool editWantsEnter(LPARAM param) {
    const auto* key = reinterpret_cast<const MSG*>(param);
    return key && key->wParam == VK_RETURN &&
        (key->message == WM_KEYDOWN || key->message == WM_CHAR);
}

std::wstring macroNameToWide(const char* name) {
    if (!name || !*name) return {};
    const bool utf8 = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, nullptr, 0) != 0;
    const UINT encoding = utf8 ? CP_UTF8 : CP_ACP;
    const int need = MultiByteToWideChar(encoding, 0, name, -1, nullptr, 0);
    if (need <= 1) return {};
    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(encoding, 0, name, -1, out.data(), need);
    out.pop_back();
    return out;
}

void wideToMacroName(PCWSTR wide, char* out, size_t maxBytes) {
    if (!out || maxBytes == 0) return;
    out[0] = '\0';
    if (!wide || !*wide) return;
    std::wstring s(wide);
    // The Ardor application uses Encoding.Default for the name field.
    BOOL substituted = FALSE;
    const UINT ansi = GetACP();
    const UINT encoding = (ansi != CP_UTF8 &&
        WideCharToMultiByte(ansi, WC_NO_BEST_FIT_CHARS, wide, -1, nullptr, 0, nullptr, &substituted) &&
        !substituted) ? ansi : CP_UTF8;
    while (!s.empty()) {
        const DWORD flags = encoding == CP_UTF8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
        const int need = WideCharToMultiByte(encoding, flags, s.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (need > 0 && static_cast<size_t>(need) <= maxBytes + 1) {
            WideCharToMultiByte(encoding, flags, s.c_str(), -1, out, static_cast<int>(maxBytes + 1), nullptr, nullptr);
            return;
        }
        s.pop_back();
    }
}

bool vkToHidUsage(UINT vk, mouse::Byte& outType, mouse::Byte& outCode) {
    switch (vk) {
    case VK_LCONTROL: case VK_CONTROL: outType = mouse::macroActionModify; outCode = 0x01; return true;
    case VK_LSHIFT:   case VK_SHIFT:   outType = mouse::macroActionModify; outCode = 0x02; return true;
    case VK_LMENU:    case VK_MENU:    outType = mouse::macroActionModify; outCode = 0x04; return true;
    case VK_LWIN:                      outType = mouse::macroActionModify; outCode = 0x08; return true;
    case VK_RCONTROL:                  outType = mouse::macroActionModify; outCode = 0x10; return true;
    case VK_RSHIFT:                    outType = mouse::macroActionModify; outCode = 0x20; return true;
    case VK_RMENU:                     outType = mouse::macroActionModify; outCode = 0x40; return true;
    case VK_RWIN:                      outType = mouse::macroActionModify; outCode = 0x80; return true;
    default: break;
    }
    outType = mouse::macroActionKey;
    if (vk >= 'A' && vk <= 'Z') { outCode = static_cast<mouse::Byte>(0x04 + (vk - 'A')); return true; }
    if (vk >= '1' && vk <= '9') { outCode = static_cast<mouse::Byte>(0x1E + (vk - '1')); return true; }
    if (vk == '0') { outCode = 0x27; return true; }
    if (vk >= VK_F1 && vk <= VK_F12) { outCode = static_cast<mouse::Byte>(0x3A + (vk - VK_F1)); return true; }
    if (vk >= VK_NUMPAD1 && vk <= VK_NUMPAD9) { outCode = static_cast<mouse::Byte>(0x59 + (vk - VK_NUMPAD1)); return true; }
    switch (vk) {
    case VK_RETURN:     outCode = 0x28; return true;
    case VK_BACK:       outCode = 0x2A; return true;
    case VK_TAB:        outCode = 0x2B; return true;
    case VK_SPACE:      outCode = 0x2C; return true;
    case VK_OEM_MINUS:  outCode = 0x2D; return true;
    case VK_OEM_PLUS:   outCode = 0x2E; return true;
    case VK_OEM_4:      outCode = 0x2F; return true;
    case VK_OEM_6:      outCode = 0x30; return true;
    case VK_OEM_5:      outCode = 0x31; return true;
    case VK_OEM_1:      outCode = 0x33; return true;
    case VK_OEM_7:      outCode = 0x34; return true;
    case VK_OEM_3:      outCode = 0x35; return true;
    case VK_OEM_COMMA:  outCode = 0x36; return true;
    case VK_OEM_PERIOD: outCode = 0x37; return true;
    case VK_OEM_2:      outCode = 0x38; return true;
    case VK_CAPITAL:    outCode = 0x39; return true;
    case VK_INSERT:     outCode = 0x49; return true;
    case VK_HOME:       outCode = 0x4A; return true;
    case VK_PRIOR:      outCode = 0x4B; return true;
    case VK_DELETE:     outCode = 0x4C; return true;
    case VK_END:        outCode = 0x4D; return true;
    case VK_NEXT:       outCode = 0x4E; return true;
    case VK_RIGHT:      outCode = 0x4F; return true;
    case VK_LEFT:       outCode = 0x50; return true;
    case VK_DOWN:       outCode = 0x51; return true;
    case VK_UP:         outCode = 0x52; return true;
    case VK_NUMPAD0:    outCode = 0x62; return true;
    default: return false;
    }
}

template <size_t cap>
void formatMacroKeyName(const mouse::MacroEvent& ev, wchar_t (&out)[cap]) {
    if (ev.type == mouse::macroActionMouse) {
        switch (ev.code) {
        case 0x01: wcscpy_s(out, cap, L"ЛКМ"); return;
        case 0x02: wcscpy_s(out, cap, L"ПКМ"); return;
        case 0x04: wcscpy_s(out, cap, L"СКМ"); return;
        case 0x08: wcscpy_s(out, cap, L"Боковая 1"); return;
        case 0x10: wcscpy_s(out, cap, L"Боковая 2"); return;
        default: text::write(out, L"Мышь 0x", text::HexByte{ev.code}); return;
        }
    }
    if (ev.type == mouse::macroActionModify) {
        switch (ev.code) {
        case 0x01: wcscpy_s(out, cap, L"Левый Ctrl"); return;
        case 0x02: wcscpy_s(out, cap, L"Левый Shift"); return;
        case 0x04: wcscpy_s(out, cap, L"Левый Alt"); return;
        case 0x08: wcscpy_s(out, cap, L"Левый Win"); return;
        case 0x10: wcscpy_s(out, cap, L"Правый Ctrl"); return;
        case 0x20: wcscpy_s(out, cap, L"Правый Shift"); return;
        case 0x40: wcscpy_s(out, cap, L"Правый Alt"); return;
        case 0x80: wcscpy_s(out, cap, L"Правый Win"); return;
        default: text::write(out, L"Mod 0x", text::HexByte{ev.code}); return;
        }
    }
    if (ev.neutral && ev.type == mouse::macroActionMove) {
        text::write(out, L"Движение (", static_cast<int8_t>(ev.code), L", ",
                    static_cast<int8_t>(ev.codeHi), L")");
        return;
    }
    if (ev.type != mouse::macroActionKey) {
        text::write(out, L"Код 0x", text::HexByte{ev.codeHi}, text::HexByte{ev.code});
        return;
    }
    if (ev.code >= 0x04 && ev.code <= 0x1D) {
        text::write(out, L"Клавиша ", static_cast<wchar_t>(L'A' + (ev.code - 0x04)));
        return;
    }
    if (ev.code >= 0x1E && ev.code <= 0x26) {
        text::write(out, L"Клавиша ", static_cast<wchar_t>(L'1' + (ev.code - 0x1E)));
        return;
    }
    if (ev.code == 0x27) { wcscpy_s(out, cap, L"Клавиша 0"); return; }
    if (ev.code >= 0x3A && ev.code <= 0x45) {
        text::write(out, L"F", 1 + (ev.code - 0x3A));
        return;
    }
    if (ev.code >= 0x59 && ev.code <= 0x61) {
        text::write(out, L"Num ", 1 + (ev.code - 0x59));
        return;
    }
    switch (ev.code) {
    case 0x28: wcscpy_s(out, cap, L"Enter"); return;
    case 0x29: wcscpy_s(out, cap, L"Esc"); return;
    case 0x2A: wcscpy_s(out, cap, L"Backspace"); return;
    case 0x2B: wcscpy_s(out, cap, L"Tab"); return;
    case 0x2C: wcscpy_s(out, cap, L"Пробел"); return;
    case 0x2D: wcscpy_s(out, cap, L"-"); return;
    case 0x2E: wcscpy_s(out, cap, L"="); return;
    case 0x2F: wcscpy_s(out, cap, L"["); return;
    case 0x30: wcscpy_s(out, cap, L"]"); return;
    case 0x31: wcscpy_s(out, cap, L"\\"); return;
    case 0x33: wcscpy_s(out, cap, L";"); return;
    case 0x34: wcscpy_s(out, cap, L"'"); return;
    case 0x35: wcscpy_s(out, cap, L"`"); return;
    case 0x36: wcscpy_s(out, cap, L","); return;
    case 0x37: wcscpy_s(out, cap, L"."); return;
    case 0x38: wcscpy_s(out, cap, L"/"); return;
    case 0x39: wcscpy_s(out, cap, L"Caps Lock"); return;
    case 0x49: wcscpy_s(out, cap, L"Insert"); return;
    case 0x4A: wcscpy_s(out, cap, L"Home"); return;
    case 0x4B: wcscpy_s(out, cap, L"Page Up"); return;
    case 0x4C: wcscpy_s(out, cap, L"Delete"); return;
    case 0x4D: wcscpy_s(out, cap, L"End"); return;
    case 0x4E: wcscpy_s(out, cap, L"Page Down"); return;
    case 0x4F: wcscpy_s(out, cap, L"Вправо"); return;
    case 0x50: wcscpy_s(out, cap, L"Влево"); return;
    case 0x51: wcscpy_s(out, cap, L"Вниз"); return;
    case 0x52: wcscpy_s(out, cap, L"Вверх"); return;
    case 0x62: wcscpy_s(out, cap, L"Num 0"); return;
    default: text::write(out, L"Код 0x", text::HexByte{ev.code}); return;
    }
}

class InstanceLock {
public:
    explicit InstanceLock(PCWSTR name) : mutex_(name ? CreateMutexW(nullptr, FALSE, name) : nullptr) {}
    ~InstanceLock() {
        if (owned_) ReleaseMutex(mutex_);
        if (mutex_) CloseHandle(mutex_);
    }
    InstanceLock(const InstanceLock&) = delete;
    InstanceLock& operator=(const InstanceLock&) = delete;

    DWORD acquire(DWORD timeout = 0) {
        if (owned_) return WAIT_OBJECT_0;
        if (!mutex_) return WAIT_FAILED;
        const DWORD state = WaitForSingleObject(mutex_, timeout);
        owned_ = state == WAIT_OBJECT_0 || state == WAIT_ABANDONED;
        return owned_ ? WAIT_OBJECT_0 : state;
    }

private:
    HANDLE mutex_{};
    bool owned_{};
};

HWND existingWindow(PCWSTR className = windowClass) {
    HWND previous{};
    while ((previous = FindWindowExW(nullptr, previous, className, nullptr)) != nullptr)
        if (GetPropW(previous, instanceProperty)) return previous;
    return nullptr;
}

bool activateWindow(HWND existing, bool forceSetup) {
    DWORD process{};
    const DWORD thread = GetWindowThreadProcessId(existing, &process);
    if (!thread) return false;
    if (process) AllowSetForegroundWindow(process);
    if (GetPropW(existing, instanceProperty))
        return PostMessageW(existing, activateInstance, forceSetup, 0) != FALSE;
    if (thread == GetCurrentThreadId()) ShowWindow(existing, SW_RESTORE);
    else if (!ShowWindowAsync(existing, SW_RESTORE)) return false;
    SetForegroundWindow(existing);
    return true;
}

bool activateExisting(bool forceSetup, PCWSTR className = windowClass) {
    HWND existing = existingWindow(className);
    if (!existing) {
        existing = FindWindowExW(nullptr, nullptr, className, nullptr);
        while (existing && GetPropW(existing, demoProperty))
            existing = FindWindowExW(nullptr, existing, className, nullptr);
    }
    return existing && activateWindow(existing, forceSetup);
}

struct RunningApp {
    HWND window{};
    DWORD process{};
    DWORD build{};
    std::wstring exe;
};

std::vector<RunningApp> runningApplications() {
    std::vector<RunningApp> apps;
    HWND window{};
    while ((window = FindWindowExW(nullptr, window, windowClass, nullptr)) != nullptr) {
        if (GetPropW(window, demoProperty)) continue;
        DWORD pid{};
        GetWindowThreadProcessId(window, &pid);
        if (!pid || pid == GetCurrentProcessId()) continue;
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) continue;
        std::wstring path(32768, L'\0');
        DWORD size = static_cast<DWORD>(path.size());
        const BOOL found = QueryFullProcessImageNameW(process, 0, path.data(), &size);
        CloseHandle(process);
        if (!found) continue;
        path.resize(size);
        if (const auto build = install::applicationBuild(path))
            apps.push_back({window, pid, *build, std::move(path)});
    }
    return apps;
}

bool closeForUpdate(const RunningApp& app, DWORD timeout) {
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, app.process);
    if (!process) return GetLastError() == ERROR_INVALID_PARAMETER;

    bool requested = false;
    DWORD owner{};
    if (!GetWindowThreadProcessId(app.window, &owner) || owner != app.process) {
        requested = true;
    } else if (IsWindowEnabled(app.window)) {
        if (app.build) requested = PostMessageW(app.window, exitForUpdate, 0, 0) != FALSE;
        // The last builds without version resources use this command for the tray's Exit action.
        else if (GetPropW(app.window, instanceProperty))
            requested = PostMessageW(app.window, WM_COMMAND, MAKEWPARAM(112, BN_CLICKED), 0) != FALSE;
    }
    const bool exited = WaitForSingleObject(process, requested ? timeout : 0) == WAIT_OBJECT_0;
    CloseHandle(process);
    return exited;
}

struct StartupUpdate {
    std::wstring target;
    std::wstring error;
    bool forwarded{};
};

StartupUpdate planStartupUpdate() {
    const auto running = runningApplications();
    for (const auto& app : running)
        if (app.build >= ARDOR_BUILD_NUMBER && activateWindow(app.window, false))
            return {{}, {}, true};

    const auto from = install::currentExePath();
    const auto installed = install::installedExecutable(running.empty() ? std::wstring{} : running.front().exe);
    const auto installedBuild = install::applicationBuild(installed);
    const bool separate = installedBuild && !install::pathsEqual(from, installed);
    if (separate && *installedBuild >= ARDOR_BUILD_NUMBER) {
        if (!install::launchInstalledExecutable(installed))
            return {{}, L"Не удалось открыть уже установленную сборку."};
        return {{}, {}, true};
    }

    const ULONGLONG deadline = GetTickCount64() + 12000;
    for (const auto& app : running) {
        const auto now = GetTickCount64();
        if (app.build >= ARDOR_BUILD_NUMBER || now >= deadline ||
            !closeForUpdate(app, static_cast<DWORD>(deadline - now)))
            return {{}, L"Предыдущую сборку не удалось закрыть. Закройте её через «Выход» в трее и снова запустите новый файл."};
    }
    return {separate ? installed : std::wstring{}};
}

int testInstanceLock() {
    const auto name = L"Local\\ArdorPhantomPro.SelfTest." + std::to_wstring(GetCurrentProcessId());
    const auto probe = [&]() {
        const HANDLE thread = CreateThread(nullptr, 0, [](LPVOID context) -> DWORD {
            InstanceLock lock(static_cast<PCWSTR>(context));
            return lock.acquire();
        }, const_cast<PWSTR>(name.c_str()), 0, nullptr);
        if (!thread) return WAIT_FAILED;
        DWORD status = WAIT_FAILED;
        if (WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0) GetExitCodeThread(thread, &status);
        CloseHandle(thread);
        return status;
    };
    {
        InstanceLock lock(name.c_str());
        if (lock.acquire() != WAIT_OBJECT_0 || lock.acquire() != WAIT_OBJECT_0 || probe() != WAIT_TIMEOUT) return 55;
    }
    return probe() == WAIT_OBJECT_0 ? 0 : 55;
}

bool testInstanceActivation(HINSTANCE instance) {
    constexpr wchar_t testClass[] = L"ArdorPhantomPro.SelfTest.Window";
    WNDCLASSEXW type{sizeof(type)};
    type.hInstance = instance;
    type.lpfnWndProc = DefWindowProcW;
    type.lpszClassName = testClass;
    if (!RegisterClassExW(&type)) return false;
    const auto create = [&]() {
        return CreateWindowExW(WS_EX_TOOLWINDOW, testClass, L"", WS_POPUP,
                               0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    };
    const HWND registered = create(), legacy = create();
    MSG activation{};
    const bool posted = registered && legacy && SetPropW(registered, instanceProperty, reinterpret_cast<HANDLE>(1)) &&
        activateExisting(true, testClass) &&
        PeekMessageW(&activation, registered, activateInstance, activateInstance, PM_REMOVE) && activation.wParam == TRUE;
    if (registered) {
        RemovePropW(registered, instanceProperty);
        DestroyWindow(registered);
    }
    const bool restored = legacy && activateExisting(false, testClass) && IsWindowVisible(legacy);
    const bool demoIgnored = legacy && SetPropW(legacy, demoProperty, reinterpret_cast<HANDLE>(1)) &&
        !activateExisting(false, testClass);
    if (legacy) {
        RemovePropW(legacy, demoProperty);
        DestroyWindow(legacy);
    }
    UnregisterClassW(testClass, instance);
    return posted && restored && demoIgnored;
}

struct CardVisual {
    RECT rect{};
    float rTL{8.0f}, rTR{8.0f}, rBR{8.0f}, rBL{8.0f};
    int iconRes{};
    PCWSTR title{};
    PCWSTR tooltip{};
    int headerHeight{};
    int rightReserve{};
    bool dividerBelowHeader{};
};

struct SectionHeading {
    RECT rect{};
    PCWSTR text{};
};

struct StageControls {
    HWND radio{}, slider{}, edit{}, remove{};
};

constexpr ColorA transparent{0, 0, 0, 0};

BYTE scaledAlpha(BYTE alpha, float t) {
    return static_cast<BYTE>(std::lround(static_cast<float>(alpha) * std::clamp(t, 0.0f, 1.0f)));
}

ColorA opacity(ColorA color, float t) {
    color.a = scaledAlpha(color.a, t);
    return color;
}

ColorA mixColor(ColorA a, ColorA b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const auto mix = [t](BYTE x, BYTE y) {
        return static_cast<BYTE>(std::lround(std::lerp(static_cast<float>(x), static_cast<float>(y), t)));
    };
    if (!a.a) a = {b.r, b.g, b.b, 0};
    if (!b.a) b = {a.r, a.g, a.b, 0};
    return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
}

RECT rectIn(HWND child, HWND parent) {
    RECT rect{};
    GetClientRect(child, &rect);
    MapWindowPoints(child, parent, reinterpret_cast<POINT*>(&rect), 2);
    return rect;
}

struct WidgetMotion {
    WidgetStyle style{};
    anim::Tween hover, press;
    anim::Spring selection, sliderPosition, sliderRadius;
    bool sliderPressed{};
    bool sliderReady{};
};

struct SegmentMotion {
    Tab tab{};
    std::span<HWND> buttons;
    anim::Spring left{.stiffness = 500.0f, .damping = 34.0f};
    anim::Spring right{.stiffness = 500.0f, .damping = 34.0f};
    RECT target{};
    bool ready{};
};

struct ClickWave {
    POINT point{};
    float remaining{};
};

struct ClickStats {
    std::uint64_t count{};
    LONGLONG lastQpc{};
    std::optional<double> minMs;
};

struct Page {
    HWND window{};
    std::array<CardVisual, 12> cards{};
    size_t cardCount{};
    std::array<SectionHeading, 6> headings{};
    size_t headingCount{};
    std::array<RECT, 6> segWells{};
    size_t segWellCount{};
    std::array<RECT, mouse::slots> stageRows{};
    std::array<RECT, mouse::slots> stageDots{};
    std::array<RECT, mouse::slots> entryBorders{};
    RECT titleRect{}, syncRect{};
    RECT debounceEntryRect{}, debounceTicksRect{};
    RECT cordedHintRect{}, ledBriValRect{}, ledSpdValRect{};
    RECT technicalRect{};
    RECT macroNameBoxRect{}, macroRepeatBoxRect{}, macroDelayBoxRect{};
    RECT macroLblBtnRect{}, macroLblRepRect{}, macroLblDelayRect{}, macroStepsHintRect{};
    int scroll{}, height{}, width{}, viewportHeight{};
    int layoutWidth{}, layoutCount{};
    UINT layoutDpi{};
    bool layoutCorded{};
};

class App {
public:
    App(HINSTANCE instance, bool demo, int demoTheme, bool setupMode = false, bool startMinimized = false)
        : instance_(instance), demo_(demo), demoTheme_(demoTheme),
          setupMode_(setupMode), startMinimized_(startMinimized), device_(demo) {}
    int run(int show);
    static int selfTest(HINSTANCE instance);
    static int smokeTest(HINSTANCE instance);

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK pageProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                     UINT_PTR pageIndex, DWORD_PTR context);
    static LRESULT CALLBACK setupProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR id, DWORD_PTR context);
    static LRESULT CALLBACK overlayProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                        UINT_PTR id, DWORD_PTR context);
    static LRESULT CALLBACK widgetProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                       UINT_PTR style, DWORD_PTR context);
    static LRESULT CALLBACK clickPadProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                         UINT_PTR id, DWORD_PTR context);
    static LRESULT CALLBACK macroListProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                          UINT_PTR id, DWORD_PTR context);
    static LRESULT CALLBACK macroHookProc(int nCode, WPARAM wParam, LPARAM lParam);
    static unsigned __stdcall worker(void* context);
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam);
    void dispatchMessage(MSG& message);
    int createWindow();
    bool testControlInput();
    HWND control(HWND parent, PCWSTR type, PCWSTR label, DWORD style, int id = 0);
    HWND button(HWND parent, PCWSTR text, int id, DWORD style = BS_PUSHBUTTON,
                WidgetStyle customStyle = pushStyle);
    HWND combo(HWND parent, int id);
    void skin(HWND window, WidgetStyle style);
    bool createPages();
    bool ensurePages();
    void updateFonts();
    void layout(bool snapSegments = true);
    int layoutPage(Tab tab, int width, bool place);
    void move(HWND window, int x, int y, int width, int height) const;
    RECT scaledRect(int left, int top, int width, int height) const;
    int scale(int size) const { return MulDiv(size, static_cast<int>(dpi_), 96); }
    float scalef(float size) const { return size * static_cast<float>(dpi_) / 96.0f; }
    int logical(int pixels) const { return MulDiv(pixels, 96, static_cast<int>(dpi_)); }
    void scrollPage(Tab tab, int request, int delta = 0);
    void revealFocus(HWND control);
    void switchTab(Tab tab, bool focusMenu = false);
    void paintWindow(HDC dc);
    void paintSetup(HDC dc);
    void paintOverlay(HDC dc);
    void paintWidget(HWND window, HDC dc, const WidgetMotion& motion);
    void paintPage(Tab tab, HDC dc);
    void paintClickPad(HDC dc);
    void recordClick(size_t buttonIndex, POINT point);
    void layoutSetup();
    void resizeWindowForMode(bool setup);
    void enterSetupMode();
    void enterMainMode();
    void runSetupInstall(bool keepCurrentLocation);
    void uninstallDriver();
    void updateOverlay();
    void updateOverlayFrame();
    void recoverWindowPaint();
    void readAnimationPreference();
    void refreshAnimationInterval();
    void ensureAnimTimer();
    void stopAnimTimer();
    bool hasActiveAnimations() const;
    void animateFrame();
    void stepAnimations(float dt, bool settle = false);
    bool motionEnabled() const { return animationsEnabled_ && motionReady_; }
    void updateNavPill();
    RECT navPillRect() const;
    void updateSegments(bool snap);
    RECT segmentPillRect(const SegmentMotion& group, HWND target) const;
    void updateWidgetMotion(HWND widget, WidgetMotion& motion, UINT message, LPARAM lParam);
    WidgetMotion* findWidgetMotion(HWND widget);
    void updateSliderPosition(HWND slider, bool tracking);
    void invalidateHelp() const;
    void refreshTheme();
    void showDeviceSettings(bool preserveInput = false);
    bool hasPendingChanges() const { return draft_ != settings_; }
    bool canEdit() const { return online_ && loaded_ && !setupMode_ && !exitPending_ && !foregroundBusy(); }
    void updateDraftActions();
    void updateActiveStage();
    void resetDraft();
    void schedulePoll();
    void pollDevice();
    void updateEnabled();
    void updateStatus();
    void setStageValue(int index, int dpi);
    int stageValue(int index) const;
    void setDebounceDraft(int ms);
    int debounceEditValue() const;
    void commitStageDpiIfChanged(int index);
    void commitDebounceIfChanged();
    bool pickColor(COLORREF initial, COLORREF& chosen);
    void setHoverHelp(PCWSTR text);
    void updateHoverHelp(HWND source, POINT point);
    void readPreferences();
    bool saveNumber(PCWSTR key, DWORD value) const;
    void syncPreferences();
    void changePreference(int id, bool enabled);
    void trackOpening(bool visible);
    void startUpdateCheck();
    void receiveRelease(updates::Release release);
    void layoutNotices(int bottom);
    void openStarMenu();
    void updateBatteryAlert();
    void starChoice(bool done);
    void deferRelease();
    bool showUpgrade() const { return !release_.tag.empty() && release_.tag != dismissed_; }
    bool showStar() const { return !starDone_ && opens_ >= 5 && !showUpgrade(); }
    void addTrayIcon();
    void initTooltips();
    void bindControlTip(HWND target, PCWSTR text);
    void updatePageTooltips(Tab tab);
    void openTrayMenu(POINT cursor);
    void showWindow();
    void start(Job job);
    void finish();
    bool foregroundBusy() const;
    void editStageCount(int removeIndex);
    void backupDialog(bool save);
    void command(int id, int notification, HWND source);
    void fillTimerCombo(HWND combo, std::span<const int> presets, int current);
    int macroBoundButton(int slot) const;
    mouse::Byte macroRepeatByte(int slot) const;
    void bindMacroToButton(int slot, int buttonIndex, mouse::Byte repeatByte);
    void refreshMacroUI(bool preserveNameFocus = false);
    void startMacroRecording();
    void stopMacroRecording();
    void recordMacroKey(bool down, mouse::Byte type, mouse::Byte code);
    void addMacroMouseClick(mouse::Byte mouseMask);
    void drawMacroListItem(const DRAWITEMSTRUCT& dis) const;
    void drawMacroStepItem(const DRAWITEMSTRUCT& dis) const;

    HINSTANCE instance_{};
    HWND window_{}, refresh_{}, tooltip_{}, overlay_{}, setupPage_{}, cancelButton_{}, applyButton_{};
    HWND setupBrowse_{}, setupAutoStart_{}, setupShortcut_{}, setupSkip_{}, setupNext_{};
    std::wstring setupDir_;
    bool setupMode_{}, setupRequested_{}, startMinimized_{}, autoStart_{};
    RECT setupCards_[3]{}, setupHeroIcon_{}, setupTitleR_{};
    RECT setupFrameR_{}, setupFooterR_{}, setupPathR_{};
    RECT setupBrandTitle1_{}, setupBrandTitle2_{}, setupBrandSubR_{};
    bool overlayVisible_{}, overlayBlocking_{};
    BYTE overlayOpacity_{};
    PCWSTR overlayCaption_{};
    bool animationsEnabled_{true}, motionReady_{}, animTimerRunning_{};
    bool navPillReady_{}, refreshRunning_{}, refreshClicked_{};
    UINT animInterval_{16};
    LARGE_INTEGER animFrequency_{}, animCounter_{};
    float spinnerAngle_{}, syncPhase_{}, refreshAngle_{}, refreshFinishFrom_{}, refreshFinishT_{1.0f};
    anim::Spring navPillTop_, navPillBottom_;
    LONG navPillLeft_{}, navPillRight_{};
    anim::Spring pageSlide_{.stiffness = 380.0f, .damping = 32.0f};
    anim::Spring overlayScale_{.value = 1.0f, .target = 1.0f};
    anim::Tween overlayAlpha_, helpAlpha_;
    std::array<SegmentMotion, 7> segments_{};
    std::array<anim::Tween, mouse::slots> rowAlpha_{};
    std::array<HWND, tabCount> navigation_{};
    std::array<Page, tabCount> pages_{};
    std::array<StageControls, mouse::slots> stages_{};
    std::array<HWND, 160> controls_{};
    std::array<WidgetMotion, 160> widgetMotion_{};
    size_t controlCount_{};
    bool widgetSetupFailed_{};
    HFONT editFont_{};
    HICON iconSmall_{}, iconLarge_{};
    HMONITOR monitor_{};
    UINT dpi_{96}, taskbarCreated_{}, pollInterval_{};
    static constexpr int kSidebarW = 210;
    static constexpr int kMainWinW = 920;
    static constexpr int kMainWinH = 712;
    static constexpr int kSetupWinW = 700;
    static constexpr int kSetupWinH = 412;
    static constexpr int footerH = 48;
    static constexpr int footerButtonSpace = 20 + 104 + 8 + 116;
    RECT footerRect_{};
    Tab selected_{sensorTab};
    bool demo_{}, online_{}, loaded_{}, charging_{}, busy_{}, exitPending_{}, pollNeedsFullRead_{};
    HWND lowBattery_{}, updatesToggle_{}, github_{}, star_{}, starMenu_{}, upgrade_{}, defer_{};
    bool lowAlert_{}, warned_{}, checkUpdates_{true}, checkStarted_{}, counted_{}, starDone_{};
    DWORD opens_{};
    std::wstring dismissed_;
    updates::Release release_;
    std::shared_ptr<updates::Check> check_;
    ULONGLONG checkDeadline_{};
    bool minimizeToTray_{}, trayAdded_{}, trayVersion4_{}, syncing_{}, statusKnown_{};
    int demoTheme_{-1}, percent_{-1};
    PCWSTR hoverHelp_{}, displayedHelp_{};
    COLORREF customColors_[16]{};
    HANDLE worker_{};
    Theme theme_;
    mouse::Device device_;
    mouse::Settings settings_{mouse::decode(mouse::demoImage())};
    mouse::Settings draft_{settings_};
    mouse::StageSources stageSources_{mouse::originalStages};
    bool draftRecovery_{}, pendingAppearance_{}, activeStageEdited_{};
    Job job_{};
    std::optional<Job> pending_;
    wchar_t notice_[384]{};
    bool noticeError_{}, macroConflict_{}, macrosReady_{}, deferredPages_{};
    bool dirtyMacros() const { return draft_.macros != settings_.macros || draft_.buttons != settings_.buttons; }
    NOTIFYICONDATAW tray_{};

    // Controls
    HWND pollSeg_[6]{}, lodSeg_[2]{}, sensorSeg_[2]{},
         ledModeSeg_[mouse::ledModeCount]{}, dpiEffectSeg_[3]{};
    HWND dpiColorBtn_[mouse::slots]{};
    HWND addStage_{}, motion_{}, angle_{}, ripple_{};
    HWND debounceSlider_{}, debounceEdit_{}, clickReset_{}, clickPad_{};
    std::array<ClickStats, 3> clickStats_{};
    std::array<float, 3> clickFlash_{};
    std::array<ClickWave, 8> clickWaves_{};
    size_t nextWave_{};
    LARGE_INTEGER clickFrequency_{};
    HWND ledColorBtn_{}, ledBriSlider_{}, ledSpdSlider_{}, ledOffMov_{};
    HWND lightsTimerCombo_{}, peakTimerCombo_{}, peakEnabled_{}, minimize_{}, autostart_{},
         backupButton_{}, restoreButton_{}, factoryReset_{}, uninstall_{};
    HWND longRange_{}, dongleLedSeg_[3]{};
    HWND macroList_{}, macroNew_{}, macroDel_{}, macroName_{}, macroBtnCombo_{},
         macroRepeatCombo_{}, macroRepeatCount_{}, macroRec_{}, macroDelaySeg_[2]{},
         macroDelayMs_{}, macroStepsList_{}, macroAddLmb_{}, macroAddRmb_{},
         macroDelStep_{}, macroClearSteps_{};
    int selectedMacro_{-1};
    bool macroFixedDelay_{false};
    int macroFixedDelayMs_{25};
    int macroRepeatCountVal_{2};
    bool macroRecording_{false};
    ULONGLONG macroLastTick_{0};
    std::array<bool, 256> macroKeyDown_{};
    bool dialogOpen_{};
};

App* gMacroRecorderApp = nullptr;
HHOOK gMacroHook = nullptr;

HWND App::control(HWND parent, PCWSTR type, PCWSTR text, DWORD style, int id) {
    if (controlCount_ == controls_.size()) return nullptr;
    const HWND child = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style, 0, 0, 0, 0,
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
    controls_[controlCount_++] = child;
    return child;
}

HWND App::button(HWND parent, PCWSTR text, int id, DWORD style, WidgetStyle customStyle) {
    const HWND result = control(parent, WC_BUTTONW, text, WS_TABSTOP | style, id);
    WidgetStyle look = customStyle;
    if (customStyle == pushStyle) {
        if (id >= navigationId) look = navStyle;
        else if (style == BS_AUTOCHECKBOX) look = checkStyle;
        else if (style == BS_RADIOBUTTON) look = radioStyle;
    }
    skin(result, look);
    return result;
}

HWND App::combo(HWND parent, int id) {
    const HWND result = control(parent, WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL |
                                 CBS_DROPDOWNLIST | CBS_HASSTRINGS, id);
    skin(result, comboStyle);
    return result;
}

void App::skin(HWND window, WidgetStyle style) {
    auto* motion = findWidgetMotion(window);
    if (!motion || !SetWindowSubclass(window, widgetProc, static_cast<UINT_PTR>(motion - widgetMotion_.data()),
                                       reinterpret_cast<DWORD_PTR>(this))) {
        widgetSetupFailed_ = true;
        return;
    }
    motion->style = style;
    if (style == checkStyle) motion->selection = {.stiffness = 520.0f, .damping = 34.0f};
    if (style == radioStyle) motion->selection = {.stiffness = 540.0f, .damping = 28.0f};
    motion->sliderRadius.snap(5.2f);
}

WidgetMotion* App::findWidgetMotion(HWND widget) {
    const auto end = controls_.begin() + controlCount_;
    const auto entry = std::find(controls_.begin(), end, widget);
    return widget && entry != end ? &widgetMotion_[entry - controls_.begin()] : nullptr;
}

RECT App::scaledRect(int left, int top, int width, int height) const {
    return {scale(left), scale(top), scale(left + width), scale(top + height)};
}

void App::fillTimerCombo(HWND comboBox, std::span<const int> presets, int current) {
    const auto selected = SendMessageW(comboBox, CB_GETCURSEL, 0, 0);
    if (selected != CB_ERR &&
        SendMessageW(comboBox, CB_GETITEMDATA, static_cast<WPARAM>(selected), 0) == current) return;
    SendMessageW(comboBox, CB_RESETCONTENT, 0, 0);
    const auto add = [comboBox](int units) {
        wchar_t label[32]{};
        if (units < 6) text::write(label, units * 10, L" сек");
        else if (units % 6 == 0) text::write(label, units / 6, L" мин");
        else text::write(label, units / 6, L" мин ", units % 6 * 10, L" сек");
        const auto item = SendMessageW(comboBox, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        if (item >= 0) SendMessageW(comboBox, CB_SETITEMDATA, static_cast<WPARAM>(item), units);
        return item;
    };
    LRESULT index = CB_ERR;
    for (const int units : presets) {
        const LRESULT item = add(units);
        if (units == current) index = item;
    }
    if (index == CB_ERR) index = add(current);
    SendMessageW(comboBox, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
}

bool App::createPages() {
    // Sidebar refresh and navigation
    refresh_ = button(window_, L"Обновить", refreshId, BS_PUSHBUTTON, iconBtnStyle);
    for (int i = 0; i < tabCount; ++i)
        navigation_[i] = button(window_, pageNames[i], navigationId + i, BS_CHECKBOX | BS_PUSHLIKE);

    for (int i = 0; i < tabCount; ++i) {
        pages_[i].window = CreateWindowExW(WS_EX_CONTROLPARENT, WC_STATICW, L"",
            WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_VSCROLL, 0, 0, 0, 0,
            window_, nullptr, instance_, nullptr);
        if (!pages_[i].window || !SetWindowSubclass(pages_[i].window, pageProc,
            static_cast<UINT_PTR>(i), reinterpret_cast<DWORD_PTR>(this))) return false;
    }

    // Section 1: Sensor & DPI (default tab!)
    HWND page = pages_[sensorTab].window;
    for (int i = 0; i < 6; ++i)
        pollSeg_[i] = button(page, pollLabels[i], pollSegId + i, BS_CHECKBOX | BS_PUSHLIKE, segmentStyle);

    addStage_ = button(page, L"Добавить ступень", addId);
    for (int i = 0; i < mouse::slots; ++i) {
        StageControls& stage = stages_[i];
        stage.radio = button(page, L"", radioId + i, BS_RADIOBUTTON);
        stage.slider = control(page, TRACKBAR_CLASSW, L"DPI", WS_TABSTOP | TBS_NOTICKS);
        skin(stage.slider, sliderStyle);
        SendMessageW(stage.slider, TBM_SETRANGE, TRUE,
                     MAKELPARAM(mouse::minDpi / mouse::dpiStep, mouse::maxDpi / mouse::dpiStep));
        SendMessageW(stage.slider, TBM_SETPAGESIZE, 0, 4);
        stage.edit = control(page, WC_EDITW, L"", WS_TABSTOP | ES_NUMBER |
                             ES_AUTOHSCROLL | ES_RIGHT, editId + i);
        skin(stage.edit, editStyle);
        SendMessageW(stage.edit, EM_SETLIMITTEXT, 5, 0);
        stage.remove = button(page, L"", removeId + i);
    }

    for (int i = 0; i < 2; ++i) {
        lodSeg_[i] = button(page, lodLabels[i], lodSegId + i, BS_CHECKBOX | BS_PUSHLIKE, segmentStyle);
        sensorSeg_[i] = button(page, sensorLabels[i], sensorSegId + i, BS_CHECKBOX | BS_PUSHLIKE, segmentStyle);
    }
    motion_ = button(page, L"", motionId, BS_AUTOCHECKBOX);
    angle_ = button(page, L"", angleId, BS_AUTOCHECKBOX);
    ripple_ = button(page, L"", rippleId, BS_AUTOCHECKBOX);

    // Section 2: Buttons & Timings (pure engineering — zero presets, zero Apply button!)
    page = pages_[buttonsTab].window;
    debounceSlider_ = control(page, TRACKBAR_CLASSW, L"Debounce Time", WS_TABSTOP | TBS_NOTICKS);
    skin(debounceSlider_, sliderStyle);
    SendMessageW(debounceSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(0, mouse::maxDebounce));
    SendMessageW(debounceSlider_, TBM_SETPAGESIZE, 0, 2);
    debounceEdit_ = control(page, WC_EDITW, L"", WS_TABSTOP | ES_NUMBER |
                            ES_AUTOHSCROLL | ES_RIGHT, debounceEditId);
    skin(debounceEdit_, editStyle);
    SendMessageW(debounceEdit_, EM_SETLIMITTEXT, 5, 0);
    clickReset_ = button(page, L"Сбросить", clickResetId);
    clickPad_ = control(page, WC_STATICW, L"Тест клика", SS_NOTIFY);
    if (!clickPad_ || !SetWindowSubclass(clickPad_, clickPadProc, 1, reinterpret_cast<DWORD_PTR>(this)))
        return false;
    QueryPerformanceFrequency(&clickFrequency_);

    // Section 3: Macros (Макросы)
    page = pages_[macroTab].window;
    macroList_ = control(page, WC_LISTBOXW, L"",
                         WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
                         macroListId);
    if (!macroList_ || !SetWindowSubclass(macroList_, macroListProc, 1, reinterpret_cast<DWORD_PTR>(this)))
        return false;
    macroNew_ = button(page, L"+ Новый", macroNewId);
    macroDel_ = button(page, L"Удалить", macroDelId);
    macroBtnCombo_ = combo(page, macroBtnComboId);
    for (PCWSTR lbl : macroButtonLabels)
        SendMessageW(macroBtnCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl));
    macroRepeatCombo_ = combo(page, macroRepeatComboId);
    for (PCWSTR lbl : macroRepeatLabels)
        SendMessageW(macroRepeatCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl));
    macroRepeatCount_ = control(page, WC_EDITW, L"2", WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL | ES_RIGHT,
                                macroRepeatCountId);
    skin(macroRepeatCount_, editStyle);
    SendMessageW(macroRepeatCount_, EM_SETLIMITTEXT, 3, 0);
    macroName_ = control(page, WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, macroNameId);
    skin(macroName_, editStyle);
    SendMessageW(macroName_, EM_SETLIMITTEXT, mouse::maxMacroNameLen, 0);
    macroRec_ = button(page, L"● Записать", macroRecId, BS_PUSHBUTTON, accentBtnStyle);
    for (int i = 0; i < 2; ++i)
        macroDelaySeg_[i] = button(page, macroDelayLabels[i], macroDelaySegId + i,
                                   BS_CHECKBOX | BS_PUSHLIKE, segmentStyle);
    macroDelayMs_ = control(page, WC_EDITW, L"25", WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL | ES_RIGHT,
                            macroDelayMsId);
    skin(macroDelayMs_, editStyle);
    SendMessageW(macroDelayMs_, EM_SETLIMITTEXT, 5, 0);
    macroStepsList_ = control(page, WC_LISTBOXW, L"",
                              WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
                              macroStepsListId);
    if (!macroStepsList_ || !SetWindowSubclass(macroStepsList_, macroListProc, 2, reinterpret_cast<DWORD_PTR>(this)))
        return false;
    macroAddLmb_ = button(page, L"+ ЛКМ", macroAddLmbId);
    macroAddRmb_ = button(page, L"+ ПКМ", macroAddRmbId);
    macroDelStep_ = button(page, L"Удалить", macroDelStepId);
    macroClearSteps_ = button(page, L"Очистить", macroClearStepsId);

    // Section 4: Lighting (Подсветка)
    page = pages_[lightingTab].window;
    for (int i = 0; i < mouse::ledModeCount; ++i)
        ledModeSeg_[i] = button(page, ledModeLabels[i], ledModeSegId + i, BS_CHECKBOX | BS_PUSHLIKE, segmentStyle);
    for (int i = 0; i < 3; ++i)
        dpiEffectSeg_[i] = button(page, dpiEffectLabels[i], dpiEffectId + i, BS_CHECKBOX | BS_PUSHLIKE, segmentStyle);
    ledColorBtn_ = button(page, L"Выбрать цвет…", ledColorBtnId, BS_PUSHBUTTON, colorPickStyle);
    ledBriSlider_ = control(page, TRACKBAR_CLASSW, L"Яркость", WS_TABSTOP | TBS_NOTICKS);
    skin(ledBriSlider_, sliderStyle);
    SendMessageW(ledBriSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(1, 10));
    ledSpdSlider_ = control(page, TRACKBAR_CLASSW, L"Скорость", WS_TABSTOP | TBS_NOTICKS);
    skin(ledSpdSlider_, sliderStyle);
    SendMessageW(ledSpdSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(1, 10));
    ledOffMov_ = button(page, L"", ledOffMovId, BS_AUTOCHECKBOX);
    for (int i = 0; i < mouse::slots; ++i) {
        wchar_t lbl[12]{};
        text::write(lbl, L"#", i + 1);
        dpiColorBtn_[i] = button(page, lbl, dpiColorBtnId + i, BS_PUSHBUTTON, colorBtnStyle);
    }

    // Section 5: System
    page = pages_[systemTab].window;
    lightsTimerCombo_ = combo(page, sleepId);
    peakEnabled_ = button(page, L"", peakEnableId, BS_AUTOCHECKBOX);
    peakTimerCombo_ = combo(page, peakTimerId);
    minimize_ = button(page, L"", minimizeId, BS_AUTOCHECKBOX);
    autostart_ = button(page, L"", autostartId, BS_AUTOCHECKBOX);
    lowBattery_ = button(page, L"", lowBatteryId, BS_AUTOCHECKBOX);
    updatesToggle_ = button(page, L"", updatesId, BS_AUTOCHECKBOX);
    backupButton_ = button(page, L"Экспорт…", backupId);
    restoreButton_ = button(page, L"Импорт…", restoreId);
    longRange_ = button(page, L"", longRangeId, BS_AUTOCHECKBOX);
    for (int i = 0; i < 3; ++i)
        dongleLedSeg_[i] = button(page, dongleLedLabels[i], dongleLedSegId + i,
                                  BS_CHECKBOX | BS_PUSHLIKE, segmentStyle);
    factoryReset_ = button(page, L"Сбросить…", factoryResetId);
    uninstall_ = button(page, L"Удалить…", uninstallId);
    github_ = button(window_, L"Advanced Driver · Unofficial · " ARDOR_TAG L" — GitHub", githubId);
    star_ = button(window_, L"Поддержать проект", starId);
    starMenu_ = button(window_, L"Скрыть предложение о поддержке", starMenuId);
    upgrade_ = button(window_, L"Обновить", upgradeId, BS_PUSHBUTTON, accentBtnStyle);
    defer_ = button(window_, L"Позже", deferId);
    cancelButton_ = button(window_, L"Отменить", cancelChangesId);
    applyButton_ = button(window_, L"Применить", applyChangesId, BS_PUSHBUTTON, accentBtnStyle);

    // First-run Greeting / Setup Screen (native Win11 OOBE on Mica)
    setupPage_ = CreateWindowExW(WS_EX_CONTROLPARENT, WC_STATICW, L"",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0,
        window_, nullptr, instance_, nullptr);
    if (!setupPage_ || !SetWindowSubclass(setupPage_, setupProc, 1, reinterpret_cast<DWORD_PTR>(this)))
        return false;
    setupBrowse_ = button(setupPage_, L"Обзор…", setupBrowseId);
    setupAutoStart_ = button(setupPage_, L"", setupAutoStartId, BS_AUTOCHECKBOX);
    setupShortcut_ = button(setupPage_, L"", setupShortcutId, BS_AUTOCHECKBOX);
    setupSkip_ = button(setupPage_, L"Оставить здесь", setupSkipId);
    setupNext_ = button(setupPage_, L"Установить", setupNextId, BS_PUSHBUTTON, accentBtnStyle);
    Button_SetCheck(setupShortcut_, BST_CHECKED);

    if (widgetSetupFailed_) return false;
    for (size_t i = 0; i < controlCount_; ++i)
        if (!controls_[i]) return false;

    // Input-blocking translucent loading overlay with animated WinUI 3 ProgressRing
    overlay_ = CreateWindowExW(WS_EX_LAYERED, WC_STATICW, L"", WS_CHILD | WS_CLIPSIBLINGS,
        0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    if (!overlay_ || !SetWindowSubclass(overlay_, overlayProc, 1, reinterpret_cast<DWORD_PTR>(this)))
        return false;

    segments_[0].tab = segments_[1].tab = segments_[2].tab = sensorTab;
    segments_[3].tab = segments_[4].tab = lightingTab;
    segments_[5].tab = systemTab;
    segments_[6].tab = macroTab;
    segments_[0].buttons = pollSeg_;
    segments_[1].buttons = lodSeg_;
    segments_[2].buttons = sensorSeg_;
    segments_[3].buttons = ledModeSeg_;
    segments_[4].buttons = dpiEffectSeg_;
    segments_[5].buttons = dongleLedSeg_;
    segments_[6].buttons = macroDelaySeg_;

    syncPreferences();
    updateFonts();
    initTooltips();
    refreshTheme();
    Button_SetCheck(navigation_[sensorTab], BST_CHECKED);
    ShowWindow(pages_[sensorTab].window, SW_SHOWNA);
    showDeviceSettings();
    if (setupMode_) enterSetupMode();
    motionReady_ = true;
    return true;
}

void App::bindControlTip(HWND target, PCWSTR text) {
    if (!tooltip_ || !target || !text) return;
    TTTOOLINFOW ti{sizeof(ti)};
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = window_;
    ti.uId = reinterpret_cast<UINT_PTR>(target);
    ti.lpszText = const_cast<LPWSTR>(text);
    SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
}

LRESULT CALLBACK tooltipProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                             UINT_PTR, DWORD_PTR) {
    // A tooltip can overlap the next control and would otherwise take its click and focus.
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefSubclassProc(window, message, wParam, lParam);
}

void App::initTooltips() {
    tooltip_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        window_, nullptr, instance_, nullptr);
    if (!tooltip_) return;
    if (!SetWindowSubclass(tooltip_, tooltipProc, 1, 0)) {
        DestroyWindow(tooltip_);
        tooltip_ = nullptr;
        return;
    }
    SendMessageW(tooltip_, TTM_SETMAXTIPWIDTH, 0, scale(320));
    SendMessageW(tooltip_, TTM_SETDELAYTIME, TTDT_INITIAL, 250);
    SendMessageW(tooltip_, TTM_SETDELAYTIME, TTDT_AUTOPOP, 12000);
    SendMessageW(tooltip_, TTM_ACTIVATE, TRUE, 0);

    bindControlTip(refresh_, L"Перечитать состояние связи, заряд батареи и настройки из памяти мыши");
    for (HWND h : pollSeg_)
        bindControlTip(h, L"Частота опроса (Polling Rate): скорость передачи данных от мыши к ПК (125–4000 Гц)");
    bindControlTip(addStage_, L"Добавить новую ступень чувствительности DPI (максимум 6)");
    for (int i = 0; i < mouse::slots; ++i) {
        bindControlTip(stages_[i].radio, L"Активировать эту ступень DPI");
        bindControlTip(stages_[i].slider, L"Настройка DPI (50–26 000, шаг 50). Сохраняется при отпускании");
        bindControlTip(stages_[i].edit, L"Точный ввод DPI (50–26 000). Нажмите Enter для сохранения");
        bindControlTip(stages_[i].remove, L"Удалить ступень DPI");
    }
    for (HWND h : lodSeg_)
        bindControlTip(h, L"Высота отрыва (LOD): дистанция над ковриком, на которой сенсор перестаёт отслеживать движение");
    bindControlTip(motion_, L"Motion Sync: синхронизация опроса сенсора PAW3395 с USB-интервалами ПК для более плавного трекинга");
    bindControlTip(angle_, L"Угловая привязка (Angle Snapping): аппаратное выравнивание близких к прямым линий");
    bindControlTip(ripple_, L"Сглаживание (Ripple Control): фильтрация высокочастотного дрожания на высоких DPI");
    for (HWND h : sensorSeg_)
        bindControlTip(h, L"Режим сенсора: LP — экономия батареи, HP — максимальная скорость отклика");
    bindControlTip(debounceSlider_, L"Debounce Time: минимальная пауза между кликами (0–20 мс). Сохраняется при отпускании");
    bindControlTip(debounceEdit_, L"Точный ввод Debounce Time (0–20 мс). Нажмите Enter для сохранения");
    bindControlTip(clickPad_, clickPadTip);
    for (HWND h : ledModeSeg_)
        bindControlTip(h, L"Включите подсветку нижним переключателем мыши. Для проводного режима сначала включите её без кабеля.");
    bindControlTip(ledColorBtn_, L"Цвет используется в режимах «Дыхание» и «Статика»");
    bindControlTip(ledBriSlider_, L"Яркость подсветки корпуса (1–10). Сохраняется при отпускании");
    bindControlTip(ledSpdSlider_, L"Скорость анимации эффектов подсветки (1–10). Сохраняется при отпускании");
    bindControlTip(ledOffMov_, L"Автоматически выключать подсветку во время движения мыши для экономии заряда");
    for (HWND h : dpiEffectSeg_) bindControlTip(h, L"Режим подсветки логотипа для текущей ступени DPI");
    for (HWND h : dpiColorBtn_)
        bindControlTip(h, L"Изменить цвет LED-индикатора для этой ступени DPI");
    bindControlTip(lightsTimerCombo_, L"Время бездействия до выключения подсветки");
    bindControlTip(peakEnabled_, L"Использовать отдельный таймер максимальной производительности сенсора");
    bindControlTip(peakTimerCombo_, L"Период бездействия для режима максимальной производительности");
    bindControlTip(github_, L"Открыть проект на GitHub");
    bindControlTip(star_, L"Как поставить звезду на GitHub — инструкция с примерами");
    bindControlTip(starMenu_, L"Напомнить позже или больше не показывать");
    bindControlTip(longRange_, rangeTip);
    bindControlTip(lowBattery_, L"Одно уведомление при заряде ниже 15 %. Для этого включите трей.");
    bindControlTip(updatesToggle_, L"При запуске проверять последнюю версию на GitHub без отправки данных мыши");
    bindControlTip(minimize_, L"При закрытии окна утилита остаётся работать в системном трее");
    bindControlTip(autostart_, L"Автоматически запускать драйвер в системном трее при входе в Windows");
    bindControlTip(backupButton_, L"Сохранить настройки без макросов и параметров ресивера");
    bindControlTip(restoreButton_, L"Восстановить настройки мыши из ранее сохранённого файла .bin");
    bindControlTip(factoryReset_, factoryResetTip);
    bindControlTip(uninstall_, uninstallTip);
    bindControlTip(setupBrowse_, L"Выбрать другую папку для установки драйвера");
    bindControlTip(setupAutoStart_, L"Добавляет драйвер в автозагрузку Windows (запуск свёрнутым в трей)");
    bindControlTip(setupShortcut_, L"Создаёт ярлык в меню «Пуск» для быстрого запуска");
    bindControlTip(setupSkip_, L"Применить выбранные параметры установки и запустить драйвер из текущей папки");
    bindControlTip(setupNext_, L"Перенести драйвер в выбранную папку и запустить его оттуда");
}

void App::updatePageTooltips(Tab tab) {
    if (!tooltip_) return;
    const Page& page = pages_[tab];
    RECT visible{};
    GetClientRect(page.window, &visible);
    constexpr UINT_PTR firstCardTool = 1000;
    for (size_t i = 0; i < page.cards.size(); ++i) {
        TTTOOLINFOW del{sizeof(del)};
        del.hwnd = page.window;
        del.uId = firstCardTool + i;
        SendMessageW(tooltip_, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&del));
    }
    for (size_t i = 0; i < page.cardCount; ++i) {
        if (!page.cards[i].tooltip) continue;
        TTTOOLINFOW ti{sizeof(ti)};
        ti.uFlags = TTF_SUBCLASS;
        ti.hwnd = page.window;
        ti.uId = firstCardTool + i;
        RECT card = page.cards[i].rect;
        if (page.cards[i].dividerBelowHeader && page.cards[i].headerHeight > 0)
            card.bottom = card.top + page.cards[i].headerHeight;
        if (!IntersectRect(&ti.rect, &visible, &card)) continue;
        ti.lpszText = const_cast<LPWSTR>(page.cards[i].tooltip);
        SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    }
}

void App::updateFonts() {
    const HFONT next = CreateFontW(-scale(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, 0, kFontText);
    if (!next) return;
    for (size_t i = 0; i < controlCount_; ++i)
        SendMessageW(controls_[i], WM_SETFONT, reinterpret_cast<WPARAM>(next), TRUE);
    if (editFont_) DeleteObject(editFont_);
    editFont_ = next;
}

void App::move(HWND controlWindow, int x, int y, int width, int height) const {
    SetWindowPos(controlWindow, nullptr, scale(x), scale(y), scale(std::max(width, 1)),
                 scale(height), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
}

int App::layoutPage(Tab tab, int width, bool place) {
    Page& page = pages_[tab];
    if (place) {
        page.cardCount = 0;
        page.headingCount = 0;
        page.segWellCount = 0;
        page.debounceEntryRect = {};
        page.debounceTicksRect = {};
        page.technicalRect = {};
    }

    // Content Area: compact padding 14px 20px, max-width 760px
    const int padX = 20;
    const int available = std::max(360, std::min(width - 2 * padX, 760));
    const int x = padX;
    const int offset = page.scroll;
    constexpr int inset = 14;
    constexpr int stackGap = 2; // PowerToys 2px card stack gap

    const auto pos = [&](HWND controlWindow, int left, int top, int w, int h) {
        if (place) move(controlWindow, left, top - offset, w, h);
    };
    const auto rectAt = [&](int left, int top, int w, int h) {
        return scaledRect(left, top - offset, w, h);
    };
    const auto addHeading = [&](int left, int top, int w, PCWSTR text) {
        if (place && page.headingCount < page.headings.size())
            page.headings[page.headingCount++] = {rectAt(left, top, w, 20), text};
    };
    const auto addCard = [&](int left, int top, int w, int h, float rTL, float rTR, float rBR, float rBL,
                             int iconRes, PCWSTR title, PCWSTR tooltip, int headerHeight,
                             int rightReserve = 16, bool dividerBelowHeader = false) {
        if (place && page.cardCount < page.cards.size())
            page.cards[page.cardCount++] = {
                rectAt(left, top, w, h), rTL, rTR, rBR, rBL,
                iconRes, title, tooltip, scale(headerHeight), scale(rightReserve),
                dividerBelowHeader
            };
    };
    const auto addWell = [&](int left, int top, int w, int h) {
        if (place && page.segWellCount < page.segWells.size())
            page.segWells[page.segWellCount++] = rectAt(left, top, w, h);
    };

    // Keep the full status capsule within the animation invalidation area.
    if (place) {
        page.titleRect = rectAt(x, 12, available - 168, 30);
        page.syncRect = rectAt(x + available - 160, 15, 160, 24);
    }
    int y = 50;

    if (tab == sensorTab) {
        // Block A: Polling Rate Segmented Control (48px tall)
        const int pollH = 48;
        const int segWidths[6] = {42, 42, 42, 50, 50, 66};
        constexpr int segWellPad = 2;
        int totalSegW = segWellPad * 2 + 5 * 2;
        for (int w : segWidths) totalSegW += w;
        const int wellX = x + available - inset - totalSegW;
        addCard(x, y, available, pollH, 8.0f, 8.0f, 8.0f, 8.0f,
                iconPolling, L"Частота опроса (Polling Rate)",
                L"Частота передачи данных от мыши к ПК (125–4000 Гц). Выше значение — ниже задержка ввода, но выше расход заряда.",
                pollH, totalSegW + inset + 12);
        addWell(wellX, y + 9, totalSegW, 30);
        int sx = wellX + segWellPad;
        for (int i = 0; i < 6; ++i) {
            pos(pollSeg_[i], sx, y + 11, segWidths[i], 26);
            sx += segWidths[i] + 2;
        }
        y += pollH + 10;

        // Block B: DPI Profiles (PAW3395) — comfortable 36px row pitch (32px when 6 stages)
        const int dpiHeaderH = 42;
        const int rowH = draft_.count >= mouse::maxEnabledStages ? 32 : 36;
        const int dpiH = dpiHeaderH + draft_.count * rowH + 8;
        addCard(x, y, available, dpiH, 8.0f, 8.0f, 8.0f, 8.0f,
                iconNavSensor, L"Профили DPI (PAW3395)",
                L"Ступени чувствительности сенсора (50–26 000 DPI, шаг 50). Выберите активную ступень или настройте значения.",
                dpiHeaderH, 170, true);
        pos(addStage_, x + available - inset - 148, y + 7, 148, 28);

        // Grid: [Radio 24px] [Dot 16px] [Slider 1fr] [NumberBox 104px] [Trash 30px]
        const int inner = available - 2 * inset;
        for (int i = 0; i < draft_.count; ++i) {
            const int rowTop = y + dpiHeaderH + 4 + i * rowH;
            const int ry = rowTop + (rowH - 36) / 2;
            const int rx = x + inset;
            if (place) page.stageRows[i] = rectAt(rx - 6, rowTop + 1, inner + 12, rowH - 2);
            pos(stages_[i].radio, rx, ry + 5, 24, 26);
            if (place) page.stageDots[i] = rectAt(rx + 28, ry + 14, 8, 8);
            const int sliderX = rx + 46;
            const int numW = 104;
            const int trashW = 30;
            const int sliderW = std::max(80, inner - (sliderX - rx) - numW - trashW - 22);
            pos(stages_[i].slider, sliderX, ry + 5, sliderW, 26);
            const int entryX = rx + inner - trashW - 10 - numW;
            if (place) page.entryBorders[i] = rectAt(entryX, ry + 4, numW, 28);
            pos(stages_[i].edit, entryX + 6, ry + 8, numW - 40, 19);
            pos(stages_[i].remove, rx + inner - trashW, ry + 4, trashW, 28);
        }
        y += dpiH + 14;

        // Block C: Sensor Parameters (clean heading + symmetric 6px padding)
        addHeading(x, y, available, L"Параметры сенсора");
        y += 26;
        const int sH = 42;
        const int sStep = sH + stackGap;

        // 1. LOD (Segmented: 1 мм | 2 мм)
        const int lodWellW = 112;
        addCard(x, y, available, sH, 8.0f, 8.0f, 2.0f, 2.0f,
                iconLod, L"Высота отрыва (LOD)",
                L"Lift-Off Distance — высота над поверхностью, на которой сенсор перестаёт отслеживать движение (1 мм или 2 мм).",
                sH, lodWellW + inset + 12);
        addWell(x + available - inset - lodWellW, y + 6, lodWellW, 30);
        pos(lodSeg_[0], x + available - inset - lodWellW + 2, y + 8, 53, 26);
        pos(lodSeg_[1], x + available - inset - lodWellW + 57, y + 8, 53, 26);

        // 2. Motion Sync
        addCard(x, y + sStep, available, sH, 2.0f, 2.0f, 2.0f, 2.0f,
                iconMotionSync, L"Motion Sync",
                L"Синхронизирует опрос сенсора PAW3395 с USB-интервалами ПК для более ровного трекинга без микрорывков.",
                sH, 74);
        pos(motion_, x + available - inset - 46, y + sStep + 6, 46, 30);

        // 3. Angle Snapping
        addCard(x, y + sStep * 2, available, sH, 2.0f, 2.0f, 2.0f, 2.0f,
                iconAngleSnap2, L"Угловая привязка (Angle Snapping)",
                L"Аппаратное выравнивание близких к прямым горизонтальных и вертикальных движений курсора.",
                sH, 74);
        pos(angle_, x + available - inset - 46, y + sStep * 2 + 6, 46, 30);

        // 4. Ripple Control
        addCard(x, y + sStep * 3, available, sH, 2.0f, 2.0f, 2.0f, 2.0f,
                iconRipple, L"Сглаживание (Ripple Control)",
                L"Фильтрация высокочастотного дрожания сенсора на высоких значениях DPI (свыше ~9000 DPI).",
                sH, 74);
        pos(ripple_, x + available - inset - 46, y + sStep * 3 + 6, 46, 30);

        // 5. Sensor Mode (Segmented: LP | HP)
        const int modeWellW = 100;
        const int modeY = y + sStep * 4;
        const bool corded = mouse::cordedMode(draft_.pollingIndex);
        constexpr int hintW = 200;
        addCard(x, modeY, available, sH, 2.0f, 2.0f, 8.0f, 8.0f,
                iconSensorMode, L"Режим сенсора",
                L"LP (Low Power) — экономия заряда; HP (High Performance) — максимальная скорость отклика и стабильность сенсора.",
                sH, (corded ? hintW : modeWellW) + inset + 12);
        if (!corded) addWell(x + available - inset - modeWellW, modeY + 6, modeWellW, 30);
        if (place) page.cordedHintRect = rectAt(x + available - inset - hintW, modeY + 6, hintW, 30);
        pos(sensorSeg_[0], x + available - inset - modeWellW + 2, modeY + 8, 47, 26);
        pos(sensorSeg_[1], x + available - inset - modeWellW + 51, modeY + 8, 47, 26);

        return y + sH * 5 + stackGap * 4 + 8;
    }

    if (tab == buttonsTab) {
        // Debounce Time SettingsCard with slider and numeric input.
        const int debH = 112;
        const int numW = 84;
        addCard(x, y, available, debH, 8.0f, 8.0f, 8.0f, 8.0f,
                iconDebounce, L"Время подавления дребезга (Debounce Time)",
                L"Минимальная пауза между повторными срабатываниями ЛКМ/ПКМ (0–20 мс). Ниже — быстрее отклик, выше — защита от даблклика.",
                52, numW + inset + 12, true);
        const int entryX = x + available - inset - numW;
        if (place) page.debounceEntryRect = rectAt(entryX, y + 10, numW, 32);
        pos(debounceEdit_, entryX + 8, y + 16, numW - 42, 20);

        pos(debounceSlider_, x + inset, y + 60, available - 2 * inset, 28);
        if (place) page.debounceTicksRect = rectAt(x + inset + 6, y + 88, available - 2 * inset - 12, 18);

        y += debH + 16;
        addHeading(x, y, available, L"Проверка кнопок");
        y += 28;
        constexpr int clickCardH = 168;
        constexpr int clickHeaderH = 46;
        constexpr int clickInset = 16;
        constexpr int resetWidth = 96;
        addCard(x, y, available, clickCardH, 8.0f, 8.0f, 8.0f, 8.0f,
                iconNavButtons, L"Тест клика", clickPadTip, clickHeaderH, resetWidth + clickInset + 12, true);
        pos(clickReset_, x + available - clickInset - resetWidth, y + 9, resetWidth, 28);
        pos(clickPad_, x + clickInset, y + clickHeaderH + 10, available - 2 * clickInset, 96);
        return y + clickCardH + 24;
    }

    if (tab == macroTab) {
        const int leftW = 200;
        const int gapX = 12;
        const int rightX = x + leftW + gapX;
        const int rightW = std::max(320, available - leftW - gapX);
        const int totalH = 544;

        // Left column: Macro slots list card
        addCard(x, y, leftW, totalH, 8.0f, 8.0f, 8.0f, 8.0f,
                iconLedSpeed, L"Макросы",
                L"Сохранённые макросы в памяти мыши (до 16 слотов). Выберите макрос для настройки и назначения на кнопку.",
                42, 16, true);
        pos(macroList_, x + 8, y + 48, leftW - 16, totalH - 96);
        pos(macroNew_, x + 8, y + totalH - 38, 92, 30);
        pos(macroDel_, x + leftW - 8 - 84, y + totalH - 38, 84, 30);

        // Right column Card 1: Button binding & repeat mode
        const int c1H = 96;
        addCard(rightX, y, rightW, c1H, 8.0f, 8.0f, 2.0f, 2.0f,
                0, nullptr,
                L"Выберите кнопку мыши, которая запускает этот макрос, и режим повторения.",
                c1H, 16);
        if (place) {
            page.macroLblBtnRect = rectAt(rightX + 14, y + 12, 128, 30);
            page.macroLblRepRect = rectAt(rightX + 14, y + 54, 128, 30);
        }
        const int ctrlX = rightX + 144;
        const int ctrlW = rightW - 158;
        pos(macroBtnCombo_, ctrlX, y + 12, ctrlW, 240);
        const int repComboW = ctrlW - 62;
        pos(macroRepeatCombo_, ctrlX, y + 54, repComboW, 240);
        if (place) page.macroRepeatBoxRect = rectAt(ctrlX + repComboW + 8, y + 54, 54, 30);
        pos(macroRepeatCount_, ctrlX + repComboW + 14, y + 60, 42, 18);

        // Right column Card 2: Name, Record button & Delay mode
        const int c2Y = y + c1H + stackGap;
        const int c2H = 96;
        addCard(rightX, c2Y, rightW, c2H, 2.0f, 2.0f, 2.0f, 2.0f,
                0, nullptr,
                L"Задайте название макроса, запишите нажатия клавиш (Esc — стоп) и выберите задержку между шагами.",
                c2H, 16);
        const int recW = 136;
        const int nameBoxW = rightW - 28 - recW - 10;
        if (place) page.macroNameBoxRect = rectAt(rightX + 14, c2Y + 12, nameBoxW, 30);
        pos(macroName_, rightX + 22, c2Y + 18, nameBoxW - 16, 18);
        pos(macroRec_, rightX + rightW - 14 - recW, c2Y + 12, recW, 30);

        if (place) page.macroLblDelayRect = rectAt(rightX + 14, c2Y + 54, 84, 30);
        const int delayWellX = rightX + 100;
        const int delayWellW = 172;
        addWell(delayWellX, c2Y + 54, delayWellW, 30);
        pos(macroDelaySeg_[0], delayWellX + 2, c2Y + 56, 84, 26);
        pos(macroDelaySeg_[1], delayWellX + 86, c2Y + 56, 84, 26);
        const int delayBoxX = delayWellX + delayWellW + 10;
        const int delayBoxW = rightX + rightW - 14 - delayBoxX;
        if (place) page.macroDelayBoxRect = rectAt(delayBoxX, c2Y + 54, delayBoxW, 30);
        pos(macroDelayMs_, delayBoxX + 8, c2Y + 60, std::max(24, delayBoxW - 36), 18);

        // Right column Card 3: Steps list
        const int c3Y = c2Y + c2H + stackGap;
        const int c3H = totalH - (c1H + c2H + stackGap * 2);
        addCard(rightX, c3Y, rightW, c3H, 2.0f, 2.0f, 8.0f, 8.0f,
                0, L"Шаги макроса",
                L"Последовательность нажатий и задержек (до 70 событий). Для применения запишите в мышь кнопкой «Применить».",
                42, 264, true);
        const int bY = c3Y + 7;
        int bx = rightX + rightW - 10;
        bx -= 74; pos(macroClearSteps_, bx, bY, 74, 28);
        bx -= 74; pos(macroDelStep_, bx, bY, 68, 28);
        bx -= 66; pos(macroAddRmb_, bx, bY, 60, 28);
        bx -= 66; pos(macroAddLmb_, bx, bY, 60, 28);
        pos(macroStepsList_, rightX + 10, c3Y + 48, rightW - 20, c3H - 56);
        if (place) page.macroStepsHintRect = rectAt(rightX + 24, c3Y + (c3H + 42) / 2 - 10, rightW - 48, 48);

        return y + totalH + 16;
    }

    if (tab == lightingTab) {
        addHeading(x, y, available, L"Основная подсветка");
        y += 26;
        const int rH = 48;
        const int step = rH + stackGap;

        // 1. LED Mode Segmented Control
        const int modeW[] = {43, 58, 68, 64, 46, 80, 52};
        int totalW = 4 + (mouse::ledModeCount - 1) * 2;
        for (int w : modeW) totalW += w;
        const int wellX = x + available - inset - totalW;
        addCard(x, y, available, rH, 8.0f, 8.0f, 2.0f, 2.0f,
                iconNavLighting, L"Режим подсветки",
                L"Для подсветки переведите нижний переключатель мыши в положение с подсветкой.",
                rH, totalW + inset + 12);
        addWell(wellX, y + 9, totalW, 30);
        int mx = wellX + 2;
        for (int i = 0; i < mouse::ledModeCount; ++i) {
            pos(ledModeSeg_[i], mx, y + 11, modeW[i], 26);
            mx += modeW[i] + 2;
        }

        // 2. LED Color
        constexpr int colorPickW = 140;
        addCard(x, y + step, available, rH, 2.0f, 2.0f, 2.0f, 2.0f,
                iconLedColor, L"Цвет подсветки",
                L"Выбор пользовательского RGB-цвета для статического и дышащего режимов.",
                rH, colorPickW + inset + 12);
        pos(ledColorBtn_, x + available - inset - colorPickW, y + step + 9, colorPickW, 30);

        // 3. Brightness (1..10)
        addCard(x, y + step * 2, available, rH, 2.0f, 2.0f, 2.0f, 2.0f,
                iconLedBrightness, L"Яркость",
                L"Интенсивность свечения подсветки корпуса (от 1 до 10).",
                rH, 236);
        pos(ledBriSlider_, x + available - inset - 218, y + step * 2 + 11, 166, 26);
        if (place) page.ledBriValRect = rectAt(x + available - inset - 46, y + step * 2 + 14, 46, 20);

        // 4. Speed (1..10)
        addCard(x, y + step * 3, available, rH, 2.0f, 2.0f, 2.0f, 2.0f,
                iconLedSpeed, L"Скорость эффекта",
                L"Скорость анимации динамических эффектов (от 1 до 10).",
                rH, 236);
        pos(ledSpdSlider_, x + available - inset - 218, y + step * 3 + 11, 166, 26);
        if (place) page.ledSpdValRect = rectAt(x + available - inset - 46, y + step * 3 + 14, 46, 20);

        // 5. Off when moving
        addCard(x, y + step * 4, available, rH, 2.0f, 2.0f, 8.0f, 8.0f,
                iconLedMoveOff, L"Гасить подсветку при движении",
                L"Отключает подсветку корпуса во время перемещения мыши для снижения расхода батареи.",
                rH, 74);
        pos(ledOffMov_, x + available - inset - 46, y + step * 4 + 9, 46, 30);

        // Section 2: DPI Stage LED Colors
        const int dpiColY = y + rH * 5 + stackGap * 4 + 16;
        addHeading(x, dpiColY, available, L"Цвета индикатора ступеней DPI");
        const int cardY = dpiColY + 26;
        const int dpiCardH = 56;
        addCard(x, cardY, available, dpiCardH, 8.0f, 8.0f, 0.0f, 0.0f,
                iconDpiColors, L"Цвет LED для каждой ступени",
                L"Нажмите на номер ступени, чтобы изменить цвет её светодиодного индикатора.",
                dpiCardH, 340);
        const int btnW = 46;
        const int btnGap = 6;
        const int totalBtnsW = draft_.count * btnW + std::max(0, draft_.count - 1) * btnGap;
        int bx = x + available - inset - totalBtnsW;
        for (int i = 0; i < draft_.count; ++i) {
            pos(dpiColorBtn_[i], bx, cardY + 13, btnW, 30);
            bx += btnW + btnGap;
        }
        const int effectY = cardY + dpiCardH + stackGap;
        addCard(x, effectY, available, rH, 0.0f, 0.0f, 8.0f, 8.0f, iconDpiIndicator, L"Режим индикатора DPI",
                L"Подсветка логотипа для активной ступени DPI.", rH, 232);
        const int effectX = x + available - inset - 220;
        addWell(effectX, effectY + 9, 220, 30);
        for (int i = 0; i < 3; ++i)
            pos(dpiEffectSeg_[i], effectX + 2 + i * 72, effectY + 11, 70, 26);
        return effectY + rH + 24;
    }

    // Section 5: System (PowerToys 2px stacked SettingsCards)
    const int rowH = 39;
    const int step = rowH + stackGap;
    const int ctrlOff = (rowH - 30) / 2;

    addCard(x, y, available, rowH, 8.0f, 8.0f, 2.0f, 2.0f,
            iconLedSleep, L"Отключение подсветки",
            L"Время бездействия, после которого подсветка мыши гаснет.",
            rowH, 160);
    pos(lightsTimerCombo_, x + available - inset - 132, y + ctrlOff, 132, 280);

    addCard(x, y + step, available, rowH, 2.0f, 2.0f, 8.0f, 8.0f,
            iconPeak, L"Максимальная производительность",
            L"Отдельный таймер сенсора в режиме Peak Performance.", rowH, 216);
    pos(peakEnabled_, x + available - inset - 46, y + step + ctrlOff, 46, 30);
    pos(peakTimerCombo_, x + available - inset - 188, y + step + ctrlOff, 132, 280);

    addHeading(x, y + step * 2 + 8, available, L"Поведение программы");
    y += 30;
    const auto preference = [&](int row, int icon, PCWSTR title, PCWSTR tip, HWND toggle) {
        const int top = y + step * row;
        const float radius = row == 2 ? 8.0f : 2.0f;
        const float bottom = row == 5 ? 8.0f : 2.0f;
        addCard(x, top, available, rowH, radius, radius, bottom, bottom, icon, title, tip, rowH, 74);
        pos(toggle, x + available - inset - 46, top + ctrlOff, 46, 30);
    };
    preference(2, iconTray, L"Сворачивать в трей при закрытии",
               L"Оставлять программу в области уведомлений Windows.", minimize_);
    preference(3, iconAutoStart, L"Запускать вместе с Windows",
               L"Запускать сразу в трее при входе в систему.", autostart_);
    preference(4, iconPeak, L"Уведомлять о низком заряде (< 15%)",
               L"Доступно при работе в трее. Повторное уведомление возможно после заряда выше 20%.", lowBattery_);
    preference(5, iconRefresh, L"Проверять обновления при запуске",
               L"Проверять последнюю версию на GitHub. Загрузка только по вашему выбору.", updatesToggle_);

    y += step * 2 + 8;
    addCard(x, y + step * 4, available, rowH, 8.0f, 8.0f, 8.0f, 8.0f,
            iconBackup, L"Резервная копия EEPROM (192 Б)",
            L"Настройки и назначения кнопок без макросов и параметров ресивера.",
            rowH, 232);
    pos(backupButton_, x + available - inset - 208, y + step * 4 + ctrlOff, 100, 30);
    pos(restoreButton_, x + available - inset - 100, y + step * 4 + ctrlOff, 100, 30);

    // 4K Receiver 2.4G group (compact 2-card stack)
    const int rxHeadY = y + step * 4 + rowH + 12;
    addHeading(x, rxHeadY, available, L"Ресивер 2.4G");
    const int rxY = rxHeadY + 22;
    addCard(x, rxY, available, rowH, 8.0f, 8.0f, 2.0f, 2.0f,
            iconPolling, L"Увеличенная дальность связи", rangeTip,
            rowH, 74);
    pos(longRange_, x + available - inset - 46, rxY + ctrlOff, 46, 30);

    const int ledY = rxY + step;
    addCard(x, ledY, available, rowH, 2.0f, 2.0f, 8.0f, 8.0f,
            iconDpiIndicator, L"Индикатор ресивера",
            L"Светодиод 4K-ресивера: Частота (цвет по Гц), Заряд (зелёный → красный) или Мин. заряд (мигает красным при разряде).",
            rowH, 274);
    const int ledWellW = 258;
    const int ledWellX = x + available - inset - ledWellW;
    addWell(ledWellX, ledY + ctrlOff, ledWellW, 30);
    pos(dongleLedSeg_[0], ledWellX + 2, ledY + ctrlOff + 2, 82, 26);
    pos(dongleLedSeg_[1], ledWellX + 84, ledY + ctrlOff + 2, 76, 26);
    pos(dongleLedSeg_[2], ledWellX + 160, ledY + ctrlOff + 2, 96, 26);

    constexpr int resetGap = 12;
    constexpr int actionButtonW = 112;
    const int actionX = x + available - inset - actionButtonW;
    const int actionReserve = inset + actionButtonW + 12;
    const int resetY = ledY + rowH + resetGap;
    addCard(x, resetY, available, rowH, 8.0f, 8.0f, 2.0f, 2.0f,
            iconReset, factoryResetTitle, factoryResetTip, rowH, actionReserve);
    pos(factoryReset_, actionX, resetY + ctrlOff, actionButtonW, 30);
    const int uninstallY = resetY + step;
    addCard(x, uninstallY, available, rowH, 2.0f, 2.0f, 8.0f, 8.0f,
            iconTrash, uninstallTitle, uninstallTip, rowH, actionReserve);
    pos(uninstall_, actionX, uninstallY + ctrlOff, actionButtonW, 30);

    const int techY = uninstallY + rowH + 10;
    if (place) page.technicalRect = rectAt(x + 2, techY, available - 4, 20);
    return techY + 24;
}

void App::layout(bool snapSegments) {
    if (setupMode_) {
        layoutSetup();
        return;
    }
    if (!pages_[selected_].window) return;
    RECT rect{};
    GetClientRect(window_, &rect);
    const int width = logical(rect.right), height = logical(rect.bottom);

    // Compact telemetry card Refresh button (24x24 top-right inside telemetry card at y=10..66)
    move(refresh_, kSidebarW - 8 - 8 - 24, 10 + 6, 24, 24);
    // NavigationView items below telemetry card (8px outer margin, 36px height, 2px gap)
    for (int i = 0; i < tabCount; ++i)
        move(navigation_[i], 8, 76 + i * 38, kSidebarW - 16, 36);

    const int normalWidth = std::max(1, width - kSidebarW);
    const int bottom = std::max(1, height - footerH);
    const int viewportHeight = bottom;
    footerRect_ = {scale(kSidebarW), scale(bottom), rect.right, rect.bottom};
    layoutNotices(bottom);
    move(cancelButton_, width - footerButtonSpace, bottom + 8, 104, 32);
    move(applyButton_, width - 20 - 116, bottom + 8, 116, 32);
    Page& page = pages_[selected_];
    const bool corded = mouse::cordedMode(draft_.pollingIndex);
    // Geometry is independent of hover, selected controls and live telemetry.
    if (page.layoutWidth != normalWidth || page.viewportHeight != viewportHeight ||
        page.layoutDpi != dpi_ || page.layoutCount != draft_.count || page.layoutCorded != corded) {
        page.layoutWidth = normalWidth;
        page.layoutDpi = dpi_;
        page.layoutCount = draft_.count;
        page.layoutCorded = corded;
        page.height = layoutPage(selected_, normalWidth, false);
        const bool scrollbar = page.height > viewportHeight;
        const int scrollWidth = logical(GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_));
        page.width = normalWidth - (scrollbar ? scrollWidth : 0);
        page.viewportHeight = viewportHeight;
        if (scrollbar) page.height = layoutPage(selected_, page.width, false);
        page.scroll = std::clamp(page.scroll, 0, std::max(0, page.height - viewportHeight));

        SetWindowPos(page.window, HWND_TOP, scale(kSidebarW), 0,
                     scale(normalWidth), scale(viewportHeight), SWP_NOACTIVATE);
        SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS};
        info.nMax = std::max(0, page.height - 1);
        info.nPage = static_cast<UINT>(std::max(0, viewportHeight));
        info.nPos = page.scroll;
        SetScrollInfo(page.window, SB_VERT, &info, TRUE);
        ShowScrollBar(page.window, SB_VERT, scrollbar);
        layoutPage(selected_, page.width, true);
        updatePageTooltips(selected_);
    }
    updateNavPill();
    updateSegments(snapSegments);
    if (overlayVisible_) {
        SetWindowPos(overlay_, HWND_TOP, 0, 0, rect.right, rect.bottom, SWP_NOACTIVATE);
    }
    InvalidateRect(window_, nullptr, FALSE);
    RedrawWindow(page.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    if (overlayVisible_) InvalidateRect(overlay_, nullptr, FALSE);
    ensureAnimTimer();
}

void App::scrollPage(Tab tab, int request, int delta) {
    if (tab != selected_) return;
    Page& page = pages_[tab];
    int position = page.scroll;
    switch (request) {
    case SB_LINEUP: position -= 36; break;
    case SB_LINEDOWN: position += 36; break;
    case SB_PAGEUP: position -= page.viewportHeight - 36; break;
    case SB_PAGEDOWN: position += page.viewportHeight - 36; break;
    case SB_TOP: position = 0; break;
    case SB_BOTTOM: position = page.height; break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: {
        SCROLLINFO info{sizeof(info), SIF_TRACKPOS};
        GetScrollInfo(page.window, SB_VERT, &info);
        position = info.nTrackPos;
        break;
    }
    default: position += delta; break;
    }
    position = std::clamp(position, 0, std::max(0, page.height - page.viewportHeight));
    if (position == page.scroll) return;
    page.scroll = position;
    setHoverHelp(nullptr);
    SetScrollPos(page.window, SB_VERT, position, TRUE);
    layoutPage(tab, page.width, true);
    updateSegments(true);
    updatePageTooltips(tab);
    RedrawWindow(page.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void App::revealFocus(HWND controlWindow) {
    Page& page = pages_[selected_];
    if (GetParent(controlWindow) != page.window) return;
    RECT rect{};
    GetWindowRect(controlWindow, &rect);
    MapWindowPoints(nullptr, page.window, reinterpret_cast<POINT*>(&rect), 2);
    const int top = logical(rect.top), bottom = logical(rect.bottom);
    const int lower = page.viewportHeight - 16;
    if (top < 16) scrollPage(selected_, -1, top - 16);
    else if (bottom > lower) scrollPage(selected_, -1, bottom - lower);
}

void App::switchTab(Tab tab, bool focusMenu) {
    if (selected_ == macroTab && tab != macroTab) stopMacroRecording();
    const Tab previous = selected_;
    const bool changed = previous != tab;
    selected_ = tab;
    if (tab == macroTab && !macrosReady_ && canEdit()) start(Job{Operation::refresh});
    hoverHelp_ = displayedHelp_ = nullptr;
    helpAlpha_.snap(0.0f);
    for (int i = 0; i < tabCount; ++i) {
        if (i != previous && i != tab) continue;
        Button_SetCheck(navigation_[i], i == tab ? BST_CHECKED : BST_UNCHECKED);
        ShowWindow(pages_[i].window, i == tab ? SW_SHOWNA : SW_HIDE);
        InvalidateRect(navigation_[i], nullptr, FALSE);
    }
    if (focusMenu) SetFocus(navigation_[tab]);
    layout();
    if (changed && motionEnabled()) {
        pageSlide_.snap(1.0f);
        pageSlide_.target = 0.0f;
    }
    ensureAnimTimer();
}

void App::setStageValue(int index, int dpi) {
    const int value = mouse::snapDpi(dpi);
    wchar_t text[12]{};
    text::write(text, value);
    const bool prevSync = syncing_;
    syncing_ = true;
    wchar_t current[12]{};
    GetWindowTextW(stages_[index].edit, current, static_cast<int>(std::size(current)));
    if (wcscmp(current, text) != 0) SetWindowTextW(stages_[index].edit, text);
    if (SendMessageW(stages_[index].slider, TBM_GETPOS, 0, 0) != value / mouse::dpiStep)
        SendMessageW(stages_[index].slider, TBM_SETPOS, TRUE, value / mouse::dpiStep);
    syncing_ = prevSync;
}

int App::stageValue(int index) const {
    wchar_t text[8]{};
    GetWindowTextW(stages_[index].edit, text, static_cast<int>(std::size(text)));
    return mouse::snapDpi(numericEditValue(text, draft_.dpi[index], mouse::minDpi, mouse::maxDpi));
}

void App::setDebounceDraft(int ms) {
    const int clamped = std::clamp(ms, 0, mouse::maxDebounce);
    wchar_t text[8]{};
    text::write(text, clamped);
    const bool prevSync = syncing_;
    syncing_ = true;
    wchar_t current[8]{};
    GetWindowTextW(debounceEdit_, current, static_cast<int>(std::size(current)));
    if (wcscmp(current, text) != 0) SetWindowTextW(debounceEdit_, text);
    if (SendMessageW(debounceSlider_, TBM_GETPOS, 0, 0) != clamped)
        SendMessageW(debounceSlider_, TBM_SETPOS, TRUE, clamped);
    syncing_ = prevSync;
}

int App::debounceEditValue() const {
    wchar_t text[8]{};
    GetWindowTextW(debounceEdit_, text, static_cast<int>(std::size(text)));
    return numericEditValue(text, draft_.debounceMs, 0, mouse::maxDebounce);
}

void App::commitStageDpiIfChanged(int index) {
    if (!canEdit() || index < 0 || index >= draft_.count) return;
    draft_.dpi[index] = stageValue(index);
    setStageValue(index, draft_.dpi[index]);
    updateDraftActions();
}

void App::commitDebounceIfChanged() {
    if (!canEdit()) return;
    draft_.debounceMs = debounceEditValue();
    setDebounceDraft(draft_.debounceMs);
    updateDraftActions();
}

void App::resetDraft() {
    draft_ = settings_;
    macroConflict_ = false;
    stageSources_ = mouse::originalStages;
    draftRecovery_ = false;
    activeStageEdited_ = false;
    showDeviceSettings();
}

void App::showDeviceSettings(bool preserveInput) {
    if (deferredPages_) return;
    syncing_ = true;
    const HWND focused = preserveInput ? GetFocus() : nullptr;
    const auto select = [](HWND button, bool checked) {
        const auto state = checked ? BST_CHECKED : BST_UNCHECKED;
        if (Button_GetCheck(button) != state) Button_SetCheck(button, state);
    };
    const auto position = [](HWND slider, int value) {
        if (SendMessageW(slider, TBM_GETPOS, 0, 0) != value)
            SendMessageW(slider, TBM_SETPOS, TRUE, value);
    };
    const bool corded = mouse::cordedMode(draft_.pollingIndex);
    for (int i = 0; i < 6; ++i)
        select(pollSeg_[i], draft_.pollingIndex == i);
    for (int i = 0; i < 2; ++i) {
        select(lodSeg_[i], draft_.lodMm - 1 == i);
        select(sensorSeg_[i], (draft_.highPerformance ? 1 : 0) == i);
        ShowWindow(sensorSeg_[i], corded ? SW_HIDE : SW_SHOWNA);
    }
    for (int i = 0; i < mouse::ledModeCount; ++i)
        select(ledModeSeg_[i], draft_.ledMode == i);
    for (int i = 0; i < 3; ++i)
        select(dpiEffectSeg_[i], draft_.dpiEffect == i);
    position(ledBriSlider_, draft_.ledBrightness);
    position(ledSpdSlider_, draft_.ledSpeed);
    select(ledOffMov_, draft_.ledOffWhenMoving);
    InvalidateRect(ledColorBtn_, nullptr, FALSE);
    select(motion_, draft_.motionSync);
    select(angle_, draft_.angleSnap);
    select(ripple_, draft_.rippleControl);
    select(peakEnabled_, draft_.peakEnabled);
    select(longRange_, draft_.longRangeMode);
    for (int i = 0; i < 3; ++i)
        select(dongleLedSeg_[i], draft_.dongleLedMode == i + 1);
    select(macroDelaySeg_[0], !macroFixedDelay_);
    select(macroDelaySeg_[1], macroFixedDelay_);
    syncPreferences();

    if (focused != debounceEdit_ || debounceEditValue() != draft_.debounceMs)
        setDebounceDraft(draft_.debounceMs);
    fillTimerCombo(lightsTimerCombo_, mouse::lightsPresets, draft_.lightsUnits);
    fillTimerCombo(peakTimerCombo_, mouse::peakPresets, draft_.peakUnits);

    for (int i = 0; i < mouse::slots; ++i) {
        StageControls& stage = stages_[i];
        for (const HWND child : {stage.radio, stage.slider, stage.edit, stage.remove, dpiColorBtn_[i]})
            ShowWindow(child, i < draft_.count ? SW_SHOWNA : SW_HIDE);
        select(stage.radio, i == draft_.active);
        if (focused != stage.edit || stageValue(i) != draft_.dpi[i])
            setStageValue(i, draft_.dpi[i]);
    }
    refreshMacroUI(preserveInput);
    syncing_ = false;
    updateEnabled();
    layout(false);
    updateActiveStage();
    ensureAnimTimer();
}

void App::updateNavPill() {
    const RECT item = rectIn(navigation_[selected_], window_);
    if (item.bottom <= item.top) return;
    navPillLeft_ = item.left + scale(2);
    navPillRight_ = item.left + scale(5);
    const LONG center = (item.top + item.bottom) / 2;
    const float top = static_cast<float>(center - scale(8));
    const float bottom = static_cast<float>(center + scale(8));
    if (!navPillReady_ || !motionEnabled()) {
        navPillTop_.snap(top);
        navPillBottom_.snap(bottom);
        navPillReady_ = true;
    } else if (navPillTop_.target != top || navPillBottom_.target != bottom) {
        const bool down = top + bottom >= navPillTop_.value + navPillBottom_.value;
        navPillTop_.stiffness = down ? 320.0f : 540.0f;
        navPillTop_.damping = down ? 28.0f : 34.0f;
        navPillBottom_.stiffness = down ? 540.0f : 320.0f;
        navPillBottom_.damping = down ? 34.0f : 28.0f;
        navPillTop_.target = top;
        navPillBottom_.target = bottom;
    }
}

RECT App::navPillRect() const {
    const LONG top = std::lround(navPillTop_.value);
    const LONG bottom = std::lround(navPillBottom_.value);
    return {navPillLeft_, top, navPillRight_, std::max(top + scale(3), bottom)};
}

void App::updateSegments(bool snap) {
    for (auto& group : segments_) {
        if (group.tab != selected_) continue;
        const auto active = std::ranges::find_if(group.buttons, [](HWND button) {
            return Button_GetCheck(button) == BST_CHECKED;
        });
        if (active == group.buttons.end()) continue;
        const RECT target = rectIn(*active, pages_[group.tab].window);
        if (target.right <= target.left || target.bottom <= target.top) continue;
        group.target = target;
        if (snap || !group.ready || !motionEnabled()) {
            group.left.snap(static_cast<float>(target.left));
            group.right.snap(static_cast<float>(target.right));
            group.ready = true;
        } else {
            group.left.target = static_cast<float>(target.left);
            group.right.target = static_cast<float>(target.right);
        }
    }
}

RECT App::segmentPillRect(const SegmentMotion& group, HWND target) const {
    RECT rect{std::lround(group.left.value), group.target.top,
              std::lround(group.right.value), group.target.bottom};
    if (target != pages_[group.tab].window)
        MapWindowPoints(pages_[group.tab].window, target, reinterpret_cast<POINT*>(&rect), 2);
    return rect;
}

void App::updateSliderPosition(HWND slider, bool tracking) {
    auto* entry = findWidgetMotion(slider);
    if (!entry || entry->style != sliderStyle) return;
    auto& motion = *entry;
    const auto minimum = SendMessageW(slider, TBM_GETRANGEMIN, 0, 0);
    const auto maximum = SendMessageW(slider, TBM_GETRANGEMAX, 0, 0);
    const auto position = SendMessageW(slider, TBM_GETPOS, 0, 0);
    const float target = static_cast<float>(position - minimum) /
        static_cast<float>(std::max<LRESULT>(1, maximum - minimum));
    if (!motion.sliderReady || tracking || !motionEnabled() || !IsWindowVisible(slider))
        motion.sliderPosition.snap(target);
    else
        motion.sliderPosition.target = target;
    motion.sliderReady = true;
    InvalidateRect(slider, nullptr, FALSE);
    ensureAnimTimer();
}

void App::updateWidgetMotion(HWND widget, WidgetMotion& motion, UINT message, LPARAM lParam) {
    const bool enabled = IsWindowEnabled(widget) != FALSE;
    const bool visible = IsWindowVisible(widget) != FALSE;
    const bool animate = motionEnabled() && visible;
    const auto set = [animate](auto& value, float target) {
        if (animate) value.target = target;
        else value.snap(target);
    };

    if (message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ||
        message == WM_LBUTTONUP) {
        RECT bounds{};
        GetClientRect(widget, &bounds);
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        set(motion.hover, enabled && PtInRect(&bounds, point) ? 1.0f : 0.0f);
    } else if (message == WM_MOUSELEAVE || !enabled || !visible) {
        set(motion.hover, 0.0f);
    }

    bool pressed = false;
    if (motion.style == sliderStyle) {
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) motion.sliderPressed = enabled;
        else if (message == WM_LBUTTONUP || message == WM_CAPTURECHANGED ||
                 message == WM_CANCELMODE || !enabled || !visible)
            motion.sliderPressed = false;
        pressed = motion.sliderPressed;
        set(motion.sliderRadius, pressed ? 4.3f : motion.hover.target > 0.0f ? 6.3f : 5.2f);
    } else if (motion.style == comboStyle) {
        pressed = SendMessageW(widget, CB_GETDROPPEDSTATE, 0, 0) != FALSE;
    } else {
        pressed = (SendMessageW(widget, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
    }
    set(motion.press, enabled && pressed ? 1.0f : 0.0f);

    if (motion.style == checkStyle || motion.style == radioStyle || motion.style == navStyle ||
        motion.style == segmentStyle)
        set(motion.selection, Button_GetCheck(widget) == BST_CHECKED ? 1.0f : 0.0f);
    ensureAnimTimer();
}

void App::readAnimationPreference() {
    BOOL enabled = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
    animationsEnabled_ = enabled != FALSE;
    if (!animationsEnabled_ && motionReady_) {
        stepAnimations(0.0f, true);
        stopAnimTimer();
    }
}

void App::refreshAnimationInterval() {
    monitor_ = MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    const PCWSTR device = GetMonitorInfoW(monitor_, &monitor) ? monitor.szDevice : nullptr;
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    const DWORD frequency = EnumDisplaySettingsW(device, ENUM_CURRENT_SETTINGS, &mode) &&
        mode.dmDisplayFrequency > 1 ? mode.dmDisplayFrequency : 60;
    animInterval_ = std::clamp<UINT>(1000u / frequency, 7u, 16u);
}

bool App::hasActiveAnimations() const {
    if (!motionEnabled()) return false;
    if (navPillTop_.active() || navPillBottom_.active() || pageSlide_.active() ||
        overlayAlpha_.active() || overlayScale_.active() || helpAlpha_.active() ||
        overlayBlocking_ || refreshRunning_ || refreshFinishT_ < 1.0f)
        return true;
    const auto pending = [](float seconds) { return seconds > 0.0f; };
    if (std::ranges::any_of(clickFlash_, pending) ||
        std::ranges::any_of(clickWaves_, [&](const ClickWave& wave) { return pending(wave.remaining); }) ||
        std::ranges::any_of(rowAlpha_, [](const anim::Tween& v) { return v.active(); }))
        return true;
    for (const auto& group : segments_)
        if (group.left.active() || group.right.active()) return true;
    for (size_t i = 0; i < controlCount_; ++i) {
        const auto& v = widgetMotion_[i];
        if (v.hover.active() || v.press.active() || v.selection.active() ||
            v.sliderRadius.active() || v.sliderPosition.active()) return true;
    }
    return false;
}

void App::stopAnimTimer() {
    if (!animTimerRunning_) return;
    KillTimer(window_, animTimer);
    animTimerRunning_ = false;
}

void App::ensureAnimTimer() {
    if (!window_ || !IsWindowVisible(window_) || IsIconic(window_) || !hasActiveAnimations()) {
        stopAnimTimer();
    } else if (!animTimerRunning_) {
        animTimerRunning_ = animFrequency_.QuadPart > 0 && QueryPerformanceCounter(&animCounter_) &&
                            SetTimer(window_, animTimer, animInterval_, nullptr) != 0;
        if (!animTimerRunning_) stepAnimations(0.0f, true);
    }
}

void App::animateFrame() {
    if (!animTimerRunning_) return;
    LARGE_INTEGER now{};
    if (!QueryPerformanceCounter(&now)) {
        stepAnimations(0.0f, true);
        stopAnimTimer();
        return;
    }
    const double seconds = static_cast<double>(now.QuadPart - animCounter_.QuadPart) /
        static_cast<double>(animFrequency_.QuadPart);
    animCounter_ = now;
    stepAnimations(static_cast<float>(std::clamp(seconds, 0.0, static_cast<double>(anim::maxFrameSeconds))));
    ensureAnimTimer();
}

void App::stepAnimations(float dt, bool settle) {
    const auto step = [dt, settle](auto& value, auto... args) {
        if (!settle) return value.step(dt, args...);
        const bool changed = value.value != value.target;
        value.snap(value.target);
        return changed;
    };

    const RECT oldNav = navPillRect();
    if (step(navPillTop_) | step(navPillBottom_)) {
        const RECT newNav = navPillRect();
        RECT damage{};
        UnionRect(&damage, &oldNav, &newNav);
        InvalidateRect(window_, &damage, FALSE);
        for (const HWND button : navigation_) {
            const RECT bounds = rectIn(button, window_);
            RECT intersection{};
            if (IntersectRect(&intersection, &damage, &bounds)) InvalidateRect(button, nullptr, FALSE);
        }
    }
    for (auto& group : segments_) {
        const HWND page = pages_[group.tab].window;
        const RECT oldPill = segmentPillRect(group, page);
        if (!(step(group.left) | step(group.right))) continue;
        const RECT newPill = segmentPillRect(group, page);
        RECT damage{};
        UnionRect(&damage, &oldPill, &newPill);
        InflateRect(&damage, 1, 1);
        InvalidateRect(page, &damage, FALSE);
        for (const HWND button : group.buttons) {
            const RECT bounds = rectIn(button, page);
            RECT intersection{};
            if (IntersectRect(&intersection, &damage, &bounds)) InvalidateRect(button, nullptr, FALSE);
        }
    }

    if (step(pageSlide_)) {
        const auto& page = pages_[selected_];
        RECT damage = page.titleRect;
        damage.bottom += scale(7);
        InvalidateRect(page.window, &damage, FALSE);
    }
    for (size_t i = 0; i < rowAlpha_.size(); ++i) {
        if (step(rowAlpha_[i])) {
            InvalidateRect(pages_[sensorTab].window, &pages_[sensorTab].stageRows[i], FALSE);
            for (const HWND child : {stages_[i].radio, stages_[i].slider, stages_[i].edit, stages_[i].remove})
                InvalidateRect(child, nullptr, FALSE);
        }
    }
    for (size_t i = 0; i < controlCount_; ++i) {
        auto& motion = widgetMotion_[i];
        if (!motion.style || motion.style == editStyle) continue;
        const bool changed = step(motion.hover) | step(motion.press, 24.0f) | step(motion.selection) |
            step(motion.sliderRadius) | step(motion.sliderPosition);
        if (changed) InvalidateRect(controls_[i], nullptr, FALSE);
    }

    if (refreshRunning_ && !settle) {
        refreshAngle_ = std::fmod(refreshAngle_ + 360.0f * dt, 360.0f);
        InvalidateRect(refresh_, nullptr, FALSE);
    } else if (refreshFinishT_ < 1.0f || refreshAngle_ != 0.0f) {
        const float duration = std::lerp(0.20f, 0.56f, (360.0f - refreshFinishFrom_) / 360.0f);
        refreshFinishT_ = settle ? 1.0f : std::min(1.0f, refreshFinishT_ + dt / duration);
        refreshAngle_ = refreshFinishT_ == 1.0f ? 0.0f :
            std::lerp(refreshFinishFrom_, 360.0f, anim::easeOut(refreshFinishT_));
        InvalidateRect(refresh_, nullptr, FALSE);
    }

    const bool overlayChanged = step(overlayAlpha_, overlayBlocking_ ? 35.0f : 26.0f,
                                     overlayBlocking_ ? 0.01f : 0.019f) | step(overlayScale_);
    if (overlayBlocking_) {
        spinnerAngle_ = settle ? 0.0f : std::fmod(spinnerAngle_ + 280.0f * dt, 360.0f);
        syncPhase_ = settle ? 0.0f : std::fmod(syncPhase_ + dt * 5.0f, 2.0f * std::numbers::pi_v<float>);
        InvalidateRect(pages_[selected_].window, &pages_[selected_].syncRect, FALSE);
    }
    if (overlayVisible_ && (overlayChanged || overlayBlocking_ || settle)) updateOverlayFrame();

    bool clickChanged = false;
    const auto countDown = [dt, settle, &clickChanged](float& remaining) {
        if (remaining <= 0.0f) return;
        remaining = settle ? 0.0f : std::max(0.0f, remaining - dt);
        clickChanged = true;
    };
    for (auto& wave : clickWaves_) countDown(wave.remaining);
    for (float& remaining : clickFlash_) countDown(remaining);
    if (clickChanged) InvalidateRect(clickPad_, nullptr, FALSE);

    if (settle) {
        displayedHelp_ = hoverHelp_;
        helpAlpha_.snap(hoverHelp_ ? 1.0f : 0.0f);
        invalidateHelp();
    } else if (step(helpAlpha_, 24.0f)) {
        if (helpAlpha_.value == 0.0f) {
            displayedHelp_ = hoverHelp_;
            helpAlpha_.target = hoverHelp_ ? 1.0f : 0.0f;
        }
        invalidateHelp();
    }
}

void App::updateOverlay() {
    if (!overlay_) return;
    const bool refreshing = busy_ &&
        (job_.operation == Operation::refresh || job_.operation == Operation::battery);
    if (refreshing != refreshRunning_) {
        if (refreshing) refreshFinishT_ = 1.0f;
        else if (motionEnabled() && (refreshAngle_ > 0.0f || refreshClicked_)) {
            refreshFinishFrom_ = refreshAngle_;
            refreshFinishT_ = 0.0f;
        }
        refreshRunning_ = refreshing;
    }
    if (!foregroundBusy() && !refreshing) refreshClicked_ = false;

    const bool show = foregroundBusy();
    if (show) {
        overlayCaption_ = L"Синхронизация…";
        if (job_.operation == Operation::refresh) overlayCaption_ = L"Чтение настроек…";
        else if (job_.operation == Operation::backup) overlayCaption_ = L"Экспорт EEPROM…";
        else if (job_.operation == Operation::restore) overlayCaption_ = L"Импорт EEPROM…";
        else if (job_.operation == Operation::factoryReset) overlayCaption_ = L"Сброс настроек…";
        else if (job_.operation == Operation::applyBatch || (pending_ && pending_->operation == Operation::applyBatch))
            overlayCaption_ = L"Применение настроек…";
    }
    if (show != overlayBlocking_) {
        overlayBlocking_ = show;
        const LONG_PTR overlayStyle = GetWindowLongPtrW(overlay_, GWL_EXSTYLE);
        SetWindowLongPtrW(overlay_, GWL_EXSTYLE, show ? overlayStyle & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT)
                                                   : overlayStyle | WS_EX_TRANSPARENT);
        if (show) {
            if (!overlayVisible_) {
                overlayScale_.snap(motionEnabled() ? 0.94f : 1.0f);
                spinnerAngle_ = syncPhase_ = 0.0f;
            }
            overlayScale_.target = 1.0f;
            if (motionEnabled()) overlayAlpha_.target = 1.0f;
            else overlayAlpha_.snap(1.0f);
            SendMessageW(lightsTimerCombo_, CB_SHOWDROPDOWN, FALSE, 0);
            SendMessageW(peakTimerCombo_, CB_SHOWDROPDOWN, FALSE, 0);
            if (const HWND capture = GetCapture(); capture && IsChild(window_, capture)) ReleaseCapture();
            overlayVisible_ = true;
            updateOverlayFrame();
            RECT r{};
            GetClientRect(window_, &r);
            SetWindowPos(overlay_, HWND_TOP, 0, 0, r.right, r.bottom, SWP_SHOWWINDOW | SWP_NOACTIVATE);
            InvalidateRect(overlay_, nullptr, FALSE);
        } else {
            if (motionEnabled()) overlayAlpha_.target = 0.0f;
            else overlayAlpha_.snap(0.0f);
            updateOverlayFrame();
        }
    } else if (show) {
        InvalidateRect(overlay_, nullptr, FALSE);
    }
    ensureAnimTimer();
}

void App::updateOverlayFrame() {
    if (!overlayVisible_) return;
    if (!overlayBlocking_ && overlayAlpha_.value < 0.02f) {
        overlayVisible_ = false;
        overlayOpacity_ = 0;
        overlayAlpha_.snap(0.0f);
        overlayScale_.snap(1.0f);
        ShowWindow(overlay_, SW_HIDE);
        RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME | RDW_UPDATENOW);
        return;
    }

    const BYTE alpha = std::max<BYTE>(1, scaledAlpha(theme_.dark ? 200 : 205, overlayAlpha_.value));
    // A nonzero alpha keeps the layered child hit-testable on its first frame.
    if (alpha != overlayOpacity_ && SetLayeredWindowAttributes(overlay_, 0, alpha, LWA_ALPHA))
        overlayOpacity_ = alpha;
    RECT bounds{};
    GetClientRect(overlay_, &bounds);
    const LONG midX = bounds.right / 2, midY = bounds.bottom / 2;
    const RECT damage{midX - scale(100), midY - scale(60), midX + scale(100), midY + scale(60)};
    InvalidateRect(overlay_, &damage, FALSE);
}

void App::recoverWindowPaint() {
    if (deferredPages_ || !IsWindowVisible(window_)) return;
    if (overlay_ && !overlayBlocking_ && (GetWindowLongPtrW(overlay_, GWL_STYLE) & WS_VISIBLE)) {
        overlayVisible_ = true;
        overlayAlpha_.snap(0.0f);
        updateOverlayFrame();
        return;
    }
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME | RDW_UPDATENOW);
}

void App::updateEnabled() {
    if (deferredPages_) return;
    // Keep controls visually enabled during foregroundBusy() so Edit boxes never flash white;
    // the translucent dim overlay blocks all mouse & keyboard input while busy!
    const bool ready = online_ && loaded_;
    EnableWindow(refresh_, TRUE);
    for (HWND h : pollSeg_) EnableWindow(h, ready);
    for (HWND h : lodSeg_) EnableWindow(h, ready);
    for (HWND h : sensorSeg_) EnableWindow(h, ready && !mouse::cordedMode(draft_.pollingIndex));
    for (HWND h : ledModeSeg_) EnableWindow(h, ready);
    for (HWND h : dpiEffectSeg_) EnableWindow(h, ready);
    for (HWND h : dpiColorBtn_) EnableWindow(h, ready);
    for (const HWND h : {debounceSlider_, debounceEdit_, motion_, angle_, ripple_,
                         ledOffMov_,
                         lightsTimerCombo_, peakEnabled_, backupButton_, restoreButton_, factoryReset_})
        EnableWindow(h, ready);
    EnableWindow(longRange_, ready && draft_.longRangeSupported);
    for (HWND h : dongleLedSeg_) EnableWindow(h, ready && draft_.dongleLedSupported);

    int macroCount = 0;
    for (const auto& m : draft_.macros) if (m.present) ++macroCount;
    const bool hasMacro = selectedMacro_ >= 0 && selectedMacro_ < mouse::macroSlots &&
                          draft_.macros[selectedMacro_].present;
    const bool macroEd = ready && macrosReady_ && hasMacro;
    const int boundBtn = hasMacro ? macroBoundButton(selectedMacro_) : -1;
    const auto repSel = static_cast<int>(SendMessageW(macroRepeatCombo_, CB_GETCURSEL, 0, 0));
    EnableWindow(macroList_, ready && macrosReady_ && !macroRecording_);
    EnableWindow(macroNew_, ready && macrosReady_ && !macroRecording_ && macroCount < mouse::macroSlots);
    EnableWindow(macroDel_, macroEd && !macroRecording_);
    EnableWindow(macroBtnCombo_, macroEd && !macroRecording_);
    EnableWindow(macroRepeatCombo_, macroEd && !macroRecording_ && boundBtn >= 0);
    EnableWindow(macroRepeatCount_, macroEd && !macroRecording_ && boundBtn >= 0 && repSel == 1);
    EnableWindow(macroName_, macroEd && !macroRecording_);
    EnableWindow(macroRec_, macroEd);
    for (HWND h : macroDelaySeg_) EnableWindow(h, macroEd && !macroRecording_);
    EnableWindow(macroDelayMs_, macroEd && !macroRecording_ && macroFixedDelay_);
    EnableWindow(macroStepsList_, macroEd);
    const int steps = hasMacro ? draft_.macros[selectedMacro_].count : 0;
    EnableWindow(macroAddLmb_, macroEd && !macroRecording_ && steps + 2 <= mouse::maxMacroEvents);
    EnableWindow(macroAddRmb_, macroEd && !macroRecording_ && steps + 2 <= mouse::maxMacroEvents);
    EnableWindow(macroDelStep_, macroEd && !macroRecording_ && steps > 0);
    EnableWindow(macroClearSteps_, macroEd && !macroRecording_ && steps > 0);
    EnableWindow(peakTimerCombo_, ready && draft_.peakEnabled);
    const int mode = draft_.ledMode;
    EnableWindow(ledBriSlider_, ready && mode > 0 && mode < mouse::ledModeCount);
    EnableWindow(ledSpdSlider_, ready && (mode == 1 || mode == 2 || mode == 4 || mode == 5));
    EnableWindow(ledColorBtn_, ready && (mode == 2 || mode == 3));
    for (const StageControls& stage : stages_) {
        for (const HWND child : {stage.radio, stage.slider, stage.edit})
            EnableWindow(child, ready);
        EnableWindow(stage.remove, ready && draft_.count > 1);
    }
    EnableWindow(addStage_, ready && draft_.count < mouse::maxEnabledStages);
    updateDraftActions();
    updateOverlay();
}

void App::updateDraftActions() {
    const bool pending = hasPendingChanges();
    const bool enabled = canEdit() && pending;
    EnableWindow(cancelButton_, pending && !foregroundBusy() && !exitPending_);
    EnableWindow(applyButton_, enabled && (macrosReady_ || !dirtyMacros()));
    if (pendingAppearance_ == pending) return;
    pendingAppearance_ = pending;
    invalidateHelp();
    const auto& page = pages_[selected_];
    if (page.window) InvalidateRect(page.window, &page.syncRect, FALSE);
}

void App::updateActiveStage() {
    for (size_t i = 0; i < rowAlpha_.size(); ++i) {
        const float target = static_cast<int>(i) == draft_.active ? 1.0f : 0.0f;
        if (motionEnabled() && selected_ == sensorTab && IsWindowVisible(pages_[sensorTab].window))
            rowAlpha_[i].target = target;
        else
            rowAlpha_[i].snap(target);
    }
    ensureAnimTimer();
}

void App::updateStatus() {
    if (!deferredPages_) updateActiveStage();
    if (trayAdded_) {
        if (demo_) wcscpy_s(tray_.szTip, L"Phantom PRO · Демо");
        else if (online_) {
            wchar_t battery[40]{}, stage[40]{};
            if (percent_ >= 0)
                text::write(battery, percent_, charging_ ? L"% · Заряжается" : L"%");
            else wcscpy_s(battery, charging_ ? L"Заряжается" : L"Заряд неизвестен");
            if (loaded_) text::write(stage, L" | ", settings_.dpi[settings_.active], L" DPI");
            text::write(tray_.szTip, L"Ardor Phantom PRO: ", battery, stage);
        }
        else if (statusKnown_) wcscpy_s(tray_.szTip, L"Phantom PRO · Спит");
        else wcscpy_s(tray_.szTip, L"Phantom PRO · Нет связи");
        tray_.uFlags = NIF_TIP | NIF_SHOWTIP;
        Shell_NotifyIconW(NIM_MODIFY, &tray_);
    }
    updateBatteryAlert();
    if (deferredPages_) return;
    InvalidateRect(window_, nullptr, FALSE);
    if (pages_[selected_].window)
        InvalidateRect(pages_[selected_].window, nullptr, FALSE);
}

void App::refreshTheme() {
    if (deferredPages_) return;
    theme_.update(window_, demoTheme_);
    const HICON nextSmall = static_cast<HICON>(LoadImageW(
        instance_, MAKEINTRESOURCEW(1), IMAGE_ICON, scale(16), scale(16), LR_DEFAULTCOLOR));
    const HICON nextLarge = static_cast<HICON>(LoadImageW(
        instance_, MAKEINTRESOURCEW(1), IMAGE_ICON, scale(32), scale(32), LR_DEFAULTCOLOR));
    if (nextSmall) {
        SendMessageW(window_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(nextSmall));
        if (iconSmall_) DestroyIcon(iconSmall_);
        iconSmall_ = nextSmall;
    }
    if (nextLarge) {
        SendMessageW(window_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(nextLarge));
        if (iconLarge_) DestroyIcon(iconLarge_);
        iconLarge_ = nextLarge;
    }
    if (trayAdded_ && iconSmall_) {
        tray_.hIcon = iconSmall_;
        tray_.uFlags = NIF_ICON;
        Shell_NotifyIconW(NIM_MODIFY, &tray_);
    }
    for (const Page& page : pages_)
        applyControlTheme(page.window, theme_.dark, false);
    applyControlTheme(lightsTimerCombo_, theme_.dark, true);
    applyControlTheme(peakTimerCombo_, theme_.dark, true);
    applyControlTheme(macroBtnCombo_, theme_.dark, true);
    applyControlTheme(macroRepeatCombo_, theme_.dark, true);
    applyControlTheme(macroList_, theme_.dark, false);
    applyControlTheme(macroStepsList_, theme_.dark, false);
    applyControlTheme(tooltip_, theme_.dark, false);
    updateOverlayFrame();
    recoverWindowPaint();
}

void App::paintWindow(HDC targetDc) {
    RECT client{};
    GetClientRect(window_, &client);
    DoubleBuffer buffer(targetDc, client);
    HDC dc = buffer.dc();

    if (!theme_.micaActive) fillRectA(dc, client, fromColorRef(theme_.background, 255));

    // Compact sidebar telemetry card (56px tall, 8px outer margin, 6px radius)
    const RECT card = scaledRect(8, 10, kSidebarW - 16, 56);
    fillRoundRectA(dc, card, scalef(6.0f), theme_.telemetryFill, theme_.cardBorder, 1.0f);

    // Row 1: Phantom PRO Nordic (13px SemiBold, #FFF) + Refresh icon top-right
    const RECT nameR = scaledRect(20, 17, kSidebarW - 56, 20);
    drawTextA(dc, kFontText, scalef(13.0f), true, L"Phantom PRO Nordic", nameR,
              theme_.textPrimary, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);

    // Row 2: [Battery + %] on the bottom-left, [dot + 2.4G] on the bottom-right
    const bool isUp = demo_ || online_;
    if (isUp) {
        const RECT batR{scale(20), scale(43), scale(40), scale(54)};
        drawBatteryA(dc, batR, percent_, charging_, true, theme_);
        wchar_t pct[12]{};
        if (percent_ >= 0) text::write(pct, percent_, charging_ ? L"%⚡" : L"%");
        else wcscpy_s(pct, charging_ ? L"—⚡" : L"—");
        const RECT pctR{batR.right + scale(5), scale(40), scale(110), scale(56)};
        drawTextA(dc, kFontText, scalef(12.0f), false, pct, pctR,
                  theme_.textSecondary, DT_SINGLELINE | DT_LEFT | DT_VCENTER);
    }

    const ColorA dotCol = fromColorRef(
        isUp ? theme_.statusOk : statusKnown_ ? theme_.statusWarn : theme_.statusErr, 255);
    PCWSTR linkStr = demo_ ? L"Демо" : online_ ? L"2.4G" : statusKnown_ ? L"Спит" : L"Нет связи";
    const int linkW = measureTextWidthA(dc, kFontText, scalef(12.0f), false, linkStr);
    const int linkRight = scale(kSidebarW - 20);
    const RECT linkR{linkRight - linkW - scale(2), scale(40), linkRight, scale(56)};
    drawTextA(dc, kFontText, scalef(12.0f), false, linkStr, linkR,
              theme_.textSecondary, DT_SINGLELINE | DT_RIGHT | DT_VCENTER);
    fillCircleA(dc, static_cast<float>(linkR.left - scale(5)), scalef(48.0f), scalef(3.0f), dotCol);
    if (!setupMode_ && navPillReady_)
        fillRoundRectA(dc, navPillRect(), scalef(1.5f), fromColorRef(theme_.accent));

    if (!setupMode_ && RectVisible(targetDc, &footerRect_)) {
        fillRectA(dc, footerRect_, theme_.contentFrameFill);
        drawDividerA(dc, footerRect_.left, footerRect_.right, footerRect_.top, theme_.dividerColor);
        constexpr UINT format = DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS;
        const int left = footerRect_.left + scale(release_.tag.empty() ? 20 : showUpgrade() ? 228 : 140);
        const RECT label{left, footerRect_.top, footerRect_.right - scale(footerButtonSpace + 6), footerRect_.bottom};
        if (noticeError_ || (selected_ == macroTab && loaded_ && !macrosReady_)) {
            drawTextA(dc, kFontText, scalef(12.0f), false,
                noticeError_ && notice_[0] ? notice_ : L"Повторите чтение кнопкой «Обновить»",
                label, fromColorRef(theme_.statusErr), format);
        } else if (showUpgrade()) {
            drawTextA(dc, kFontText, scalef(13.0f), true, (L"Доступна " + release_.tag).c_str(),
                      label, theme_.textPrimary, format);
        } else if (hasPendingChanges()) {
            drawTextA(dc, kFontText, scalef(12.0f), false, L"Есть несохранённые изменения",
                      label, theme_.textSecondary, format);
        }
    }
}

void App::layoutSetup() {
    if (!setupPage_) return;
    RECT client{};
    GetClientRect(window_, &client);
    const int width = logical(client.right);
    const int height = logical(client.bottom);
    SetWindowPos(setupPage_, HWND_TOP, 0, 0, client.right, client.bottom, SWP_NOACTIVATE);

    constexpr int leftW = 240;
    constexpr int leftPad = 20;
    const int brandW = leftW - leftPad * 2;

    // Left Brand Showcase (pure Mica, centered)
    constexpr int brandBlockH = 68 + 14 + 26 + 26 + 6 + 18; // 158px
    const int brandY = std::max(24, (height - brandBlockH) / 2 - 4);
    setupHeroIcon_ = scaledRect((leftW - 68) / 2, brandY, 68, 68);
    setupBrandTitle1_ = scaledRect(leftPad, brandY + 82, brandW, 26);
    setupBrandTitle2_ = scaledRect(leftPad, brandY + 108, brandW, 26);
    setupBrandSubR_ = scaledRect(leftPad, brandY + 140, brandW, 18);

    // Right Setup Surface (WinUI 3 elevated Content Frame + docked footer)
    constexpr int setupFooterH = 58;
    setupFrameR_ = scaledRect(leftW, 0, std::max(1, width - leftW), height);
    setupFooterR_ = scaledRect(leftW, std::max(0, height - setupFooterH), std::max(1, width - leftW), setupFooterH);

    constexpr int rightPad = 24;
    const int rx = leftW + rightPad;
    const int rw = std::max(300, width - leftW - rightPad * 2);
    const int contentH = std::max(240, height - setupFooterH);

    constexpr int card0H = 86;
    constexpr int card1H = 52;
    constexpr int card2H = 52;
    constexpr int gap = 2;
    constexpr int stackH = card0H + gap + card1H + gap + card2H;
    constexpr int totalBlockH = 28 + 14 + stackH;
    const int blockY = std::max(20, (contentH - totalBlockH) / 2 - 2);

    setupTitleR_ = scaledRect(rx, blockY, rw, 28);

    // Unified 3-card stack
    const int card0Y = blockY + 42;
    setupCards_[0] = scaledRect(rx, card0Y, rw, card0H);
    setupPathR_ = scaledRect(rx + 14, card0Y + 46, rw - 28, 28);
    move(setupBrowse_, rx + rw - 14 - 92, card0Y + 9, 92, 30);

    const int card1Y = card0Y + card0H + gap;
    const int card2Y = card1Y + card1H + gap;
    setupCards_[1] = scaledRect(rx, card1Y, rw, card1H);
    setupCards_[2] = scaledRect(rx, card2Y, rw, card2H);
    move(setupAutoStart_, rx + rw - 14 - 46, card1Y + (card1H - 30) / 2, 46, 30);
    move(setupShortcut_, rx + rw - 14 - 46, card2Y + (card2H - 30) / 2, 46, 30);

    // Docked footer buttons: Left = portable, Right = primary Accent Install CTA
    const int btnY = std::max(card2Y + card2H + 12, height - setupFooterH + (setupFooterH - 34) / 2);
    move(setupSkip_, rx, btnY, 132, 34);
    move(setupNext_, rx + rw - 132, btnY, 132, 34);

    InvalidateRect(setupPage_, nullptr, FALSE);
    RedrawWindow(setupPage_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void App::paintSetup(HDC targetDc) {
    RECT bounds{};
    GetClientRect(setupPage_, &bounds);
    DoubleBuffer buffer(targetDc, bounds);
    HDC dc = buffer.dc();

    if (!theme_.micaActive) fillRectA(dc, bounds, fromColorRef(theme_.background, 255));

    // --- Left Brand Showcase Panel (pure Mica) ---
    const ColorA tileFill = theme_.dark ? rgba(255, 255, 255, 14) : rgba(255, 255, 255, 225);
    const ColorA tileBorder = theme_.dark ? rgba(255, 255, 255, 28) : rgba(0, 0, 0, 22);
    fillRoundRectA(dc, setupHeroIcon_, scalef(16.0f), tileFill, tileBorder, 1.0f);
    drawIconResA(dc, iconAppLogo, setupHeroIcon_, scalef(42.0f), theme_.dark ? rgba(255, 255, 255) : rgba(0, 134, 154));

    drawTextA(dc, kFontDisplay, scalef(20.0f), true, L"Ardor Phantom", setupBrandTitle1_,
              theme_.textPrimary, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    drawTextA(dc, kFontDisplay, scalef(20.0f), true, L"PRO Nordic", setupBrandTitle2_,
              theme_.textPrimary, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    drawTextA(dc, kFontText, scalef(11.5f), false, L"Advanced Driver · Unofficial", setupBrandSubR_,
              theme_.textTertiary, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);

    // --- Right Setup Surface (WinUI 3 Content Frame) ---
    fillContentFrameA(dc, setupFrameR_, scalef(10.0f), theme_.contentFrameFill, theme_.contentFrameBorder);

    drawTextA(dc, kFontDisplay, scalef(20.0f), true, L"Установка", setupTitleR_,
              theme_.textPrimary, DT_SINGLELINE | DT_LEFT | DT_VCENTER);

    // Card 0: Install folder + recessed path well (top rounded 8, bottom 2)
    {
        const RECT& c = setupCards_[0];
        fillRoundRectCornersA(dc, c, scalef(8.0f), scalef(8.0f), scalef(2.0f), scalef(2.0f),
                              theme_.cardFill, theme_.cardBorder, 1.0f);
        const RECT iconR{c.left + scale(14), c.top + scale(9), c.left + scale(40), c.top + scale(39)};
        drawIconResA(dc, iconFolder, iconR, scalef(17.5f), theme_.textPrimary);
        const RECT titleR{c.left + scale(44), c.top + scale(9), c.right - scale(116), c.top + scale(39)};
        drawTextA(dc, kFontText, scalef(14.0f), false, L"Папка установки", titleR,
                  theme_.textPrimary, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);

        fillRoundRectA(dc, setupPathR_, scalef(4.0f), theme_.segmentWellFill, theme_.segmentWellBorder, 1.0f);
        RECT pathText = setupPathR_;
        pathText.left += scale(10);
        pathText.right -= scale(10);
        drawTextA(dc, kFontText, scalef(12.0f), false, setupDir_.c_str(), pathText,
                  theme_.textSecondary, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_PATH_ELLIPSIS);
    }

    // Cards 1 & 2: Single-line PowerToys stack rows (middle 2/2/2/2, bottom 2/2/8/8)
    struct ToggleCardMeta {
        int iconRes;
        PCWSTR title;
        float rTL, rTR, rBR, rBL;
    };
    constexpr ToggleCardMeta toggles[2] = {
        {iconAutoStart, L"Запускать вместе с Windows", 2.0f, 2.0f, 2.0f, 2.0f},
        {iconShortcut,  L"Ярлык в меню «Пуск»",       2.0f, 2.0f, 8.0f, 8.0f}
    };
    for (int i = 0; i < 2; ++i) {
        const RECT& c = setupCards_[i + 1];
        const auto& m = toggles[i];
        fillRoundRectCornersA(dc, c, scalef(m.rTL), scalef(m.rTR), scalef(m.rBR), scalef(m.rBL),
                              theme_.cardFill, theme_.cardBorder, 1.0f);
        const RECT iconR{c.left + scale(14), c.top, c.left + scale(40), c.bottom};
        drawIconResA(dc, m.iconRes, iconR, scalef(17.5f), theme_.textPrimary);
        const RECT titleR{c.left + scale(44), c.top, c.right - scale(72), c.bottom};
        drawTextA(dc, kFontText, scalef(14.0f), false, m.title, titleR,
                  theme_.textPrimary, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    }

    // Docked Footer divider
    drawDividerA(dc, setupFooterR_.left + 1, setupFooterR_.right, setupFooterR_.top, theme_.dividerColor);
}

LRESULT CALLBACK App::setupProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                UINT_PTR, DWORD_PTR context) {
    auto& app = *reinterpret_cast<App*>(context);
    switch (message) {
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT paint{};
        const HDC dc = message == WM_PAINT ? BeginPaint(window, &paint)
                                            : reinterpret_cast<HDC>(wParam);
        if (dc) app.paintSetup(dc);
        if (message == WM_PAINT) EndPaint(window, &paint);
        return 0;
    }
    case WM_ERASEBKGND:
        return TRUE;
    case WM_COMMAND:
        app.command(LOWORD(wParam), HIWORD(wParam), reinterpret_cast<HWND>(lParam));
        return 0;
    default:
        return DefSubclassProc(window, message, wParam, lParam);
    }
}

void App::resizeWindowForMode(bool setup) {
    if (!window_) return;
    int targetW = scale(setup ? kSetupWinW : kMainWinW);
    int targetH = scale(setup ? kSetupWinH : kMainWinH);
    RECT rc{};
    GetWindowRect(window_, &rc);
    if (rc.left <= -5000 || rc.top <= -5000) {
        SetWindowPos(window_, nullptr, 0, 0, targetW, targetH, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    int x = (rc.left + rc.right - targetW) / 2;
    int y = (rc.top + rc.bottom - targetH) / 2;
    if (const HMONITOR mon = MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST)) {
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(mon, &mi)) {
            targetW = std::min<int>(targetW, mi.rcWork.right - mi.rcWork.left);
            targetH = std::min<int>(targetH, mi.rcWork.bottom - mi.rcWork.top);
            x = std::clamp<int>(x, mi.rcWork.left, std::max<int>(mi.rcWork.left, mi.rcWork.right - targetW));
            y = std::clamp<int>(y, mi.rcWork.top, std::max<int>(mi.rcWork.top, mi.rcWork.bottom - targetH));
        }
    }
    if (rc.left == x && rc.top == y && rc.right - x == targetW && rc.bottom - y == targetH) return;
    SetWindowPos(window_, nullptr, x, y, targetW, targetH, SWP_NOZORDER | SWP_NOACTIVATE);
}

void App::enterSetupMode() {
    stopMacroRecording();
    setupRequested_ = false;
    setupMode_ = true;
    KillTimer(window_, batteryTimer);
    pollInterval_ = 0;
    setupDir_ = demo_ ? install::defaultInstallDir() : install::setupInstallDir();
    Button_SetCheck(setupAutoStart_, autoStart_
                    ? BST_CHECKED : BST_UNCHECKED);
    counted_ = false;
    for (HWND h : {github_, star_, starMenu_, upgrade_, defer_}) ShowWindow(h, SW_HIDE);
    ShowWindow(refresh_, SW_HIDE);
    ShowWindow(cancelButton_, SW_HIDE);
    ShowWindow(applyButton_, SW_HIDE);
    for (HWND nav : navigation_) ShowWindow(nav, SW_HIDE);
    for (const Page& page : pages_) ShowWindow(page.window, SW_HIDE);
    resizeWindowForMode(true);
    ShowWindow(setupPage_, SW_SHOWNA);
    layoutSetup();
    SetFocus(setupBrowse_);
}

void App::enterMainMode() {
    setupMode_ = false;
    ShowWindow(setupPage_, SW_HIDE);
    resizeWindowForMode(false);
    ShowWindow(refresh_, SW_SHOW);
    ShowWindow(cancelButton_, SW_SHOWNA);
    ShowWindow(applyButton_, SW_SHOWNA);
    for (HWND nav : navigation_) ShowWindow(nav, SW_SHOW);
    switchTab(sensorTab, true);
    if (autoStart_) {
        minimizeToTray_ = true;
        saveNumber(trayPreference, 1);
    }
    syncPreferences();
    if (!trayAdded_) addTrayIcon();
    trackOpening(IsWindowVisible(window_) && !IsIconic(window_));
    startUpdateCheck();
    layout();
    start(Job{Operation::refresh});
    schedulePoll();
}

void App::runSetupInstall(bool keepCurrentLocation) {
    const bool wantAutoStart = Button_GetCheck(setupAutoStart_) == BST_CHECKED;
    const bool wantShortcut = Button_GetCheck(setupShortcut_) == BST_CHECKED;
    if (demo_) {
        autoStart_ = wantAutoStart;
        enterMainMode();
        return;
    }
    install::InstallOptions opts{};
    opts.targetDir = setupDir_;
    opts.autoStart = wantAutoStart;
    opts.startMenuShortcut = wantShortcut;
    opts.keepCurrentLocation = keepCurrentLocation;
    dialogOpen_ = true;
    const install::InstallResult res = install::performInstall(opts);
    if (!res.ok) {
        MessageBoxW(window_, res.error.empty() ? L"Не удалось выполнить установку." : res.error.c_str(),
                    L"Ardor Phantom Pro Nordic", MB_OK | MB_ICONERROR);
        dialogOpen_ = false;
        return;
    }
    if (!res.warning.empty())
        MessageBoxW(window_, res.warning.c_str(), L"Ardor Phantom Pro Nordic", MB_OK | MB_ICONWARNING);
    dialogOpen_ = false;
    if (res.relaunched) {
        // New process started in targetDir and will delete the old executable once we exit
        DestroyWindow(window_);
        return;
    }
    autoStart_ = install::isAutoStartEnabled();
    enterMainMode();
}

void App::paintOverlay(HDC targetDc) {
    RECT bounds{};
    GetClientRect(overlay_, &bounds);
    if (!bounds.right || !bounds.bottom) return;

    DoubleBuffer buffer(targetDc, bounds);
    HDC dc = buffer.dc();

    // The layered child composites this scrim over the live page and its native controls.
    fillRectA(dc, bounds, theme_.dark ? rgba(16, 16, 18) : rgba(242, 242, 246));

    const int boxW = static_cast<int>(std::lround(scalef(184.0f) * overlayScale_.value));
    const int boxH = static_cast<int>(std::lround(scalef(108.0f) * overlayScale_.value));
    const RECT box{(bounds.right - boxW) / 2, (bounds.bottom - boxH) / 2,
                   (bounds.right + boxW) / 2, (bounds.bottom + boxH) / 2};
    fillRoundRectA(dc, box, scalef(8.0f), fromColorRef(theme_.card, 246), theme_.cardBorder, 1.0f);

    const float cx = static_cast<float>(box.left + box.right) * 0.5f;
    const float cy = static_cast<float>(box.top) + scalef(42.0f) * overlayScale_.value;
    const float wave = (1.0f - std::cos(spinnerAngle_ * std::numbers::pi_v<float> / 180.0f)) * 0.5f;
    const float sweepDeg = 70.0f + wave * 155.0f;
    const ColorA trackCol = theme_.dark ? rgba(255, 255, 255, 28) : rgba(0, 0, 0, 24);
    drawProgressRingA(dc, cx, cy, scalef(16.0f) * overlayScale_.value, scalef(3.0f),
                      spinnerAngle_, sweepDeg, trackCol, fromColorRef(theme_.accent));

    const RECT textR{box.left + scale(12), box.bottom - scale(36), box.right - scale(12), box.bottom - scale(12)};
    drawTextA(dc, kFontText, scalef(13.0f), false, overlayCaption_, textR, theme_.textSecondary,
              DT_SINGLELINE | DT_CENTER | DT_VCENTER);
}

LRESULT CALLBACK App::overlayProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                  UINT_PTR, DWORD_PTR context) {
    auto& app = *reinterpret_cast<App*>(context);
    switch (message) {
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT paint{};
        const HDC dc = message == WM_PAINT ? BeginPaint(window, &paint)
                                            : reinterpret_cast<HDC>(wParam);
        if (dc) app.paintOverlay(dc);
        if (message == WM_PAINT) EndPaint(window, &paint);
        return 0;
    }
    case WM_ERASEBKGND:
        return TRUE;
    case WM_SETCURSOR:
        if (!app.overlayBlocking_) break;
        SetCursor(LoadCursorW(nullptr, IDC_APPSTARTING));
        return TRUE;
    case WM_NCHITTEST:
        return app.overlayBlocking_ ? HTCLIENT : HTTRANSPARENT;
    // Absorb all mouse & wheel events while loading!
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MBUTTONDOWN:
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        return 0;
    default:
        break;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

void App::paintPage(Tab tab, HDC targetDc) {
    const Page& page = pages_[tab];
    RECT bounds{};
    GetClientRect(page.window, &bounds);
    DoubleBuffer buffer(targetDc, bounds);
    HDC dc = buffer.dc();

    if (!theme_.micaActive) fillRectA(dc, bounds, fromColorRef(theme_.background, 255));

    // Classic WinUI 3 NavigationView Content Frame: 2.5% white tint, top-left 8px radius, 1px top/left border
    fillContentFrameA(dc, bounds, scalef(8.0f), theme_.contentFrameFill, theme_.contentFrameBorder);

    // Move the heading while the card surfaces and HWND hit targets stay aligned.
    const float slide = tab == selected_ ? std::clamp(pageSlide_.value, 0.0f, 1.0f) : 0.0f;
    const float entrance = 1.0f - 0.35f * slide;
    RECT title = page.titleRect;
    OffsetRect(&title, 0, std::lround(scalef(6.0f) * slide));
    if (RectVisible(targetDc, &title))
        drawTextA(dc, kFontDisplay, scalef(22.0f), true, pageNames[tab], title,
                  opacity(theme_.textPrimary, entrance), DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);

    ColorA syncDot = fromColorRef(theme_.statusOk, 255);
    PCWSTR syncText = L"Синхронизировано";
    if (foregroundBusy()) {
        syncDot = fromColorRef(theme_.accent, 255);
        syncText = job_.operation == Operation::refresh ? L"Чтение…" : L"Запись…";
    } else if (noticeError_ || (tab == macroTab && !macrosReady_ && loaded_)) {
        syncDot = fromColorRef(theme_.statusErr);
        syncText = L"Проверьте данные";
    } else if (hasPendingChanges()) {
        syncDot = fromColorRef(theme_.statusWarn);
        syncText = L"Не применено";
    } else if (!demo_ && !online_) {
        syncDot = fromColorRef(statusKnown_ ? theme_.statusWarn : theme_.statusErr, 255);
        syncText = statusKnown_ ? L"Сон" : L"Нет связи";
    }
    const int syncW = measureTextWidthA(dc, kFontText, scalef(12.0f), false, syncText);
    RECT statusLabel = page.syncRect;
    statusLabel.right -= scale(10);
    statusLabel.left = std::max(statusLabel.left + scale(21), statusLabel.right - syncW - scale(2));
    const int dotX = statusLabel.left - scale(8);
    const RECT badge{dotX - scale(11), page.syncRect.top + scale(1),
                     page.syncRect.right, page.syncRect.bottom - scale(1)};
    if (!theme_.contrast)
        fillRoundRectA(dc, badge, scalef(11.0f), opacity(syncDot, theme_.dark ? 0.10f : 0.08f));
    const int dotY = (page.syncRect.top + page.syncRect.bottom) / 2;
    const float pulse = foregroundBusy() && motionEnabled() ? (1.0f + std::sin(syncPhase_)) * 0.5f : 1.0f;
    fillCircleA(dc, static_cast<float>(dotX), static_cast<float>(dotY), scalef(2.6f + 0.4f * pulse),
                opacity(syncDot, 0.6f + 0.4f * pulse));
    drawTextA(dc, kFontText, scalef(12.0f), false, syncText, statusLabel,
              theme_.textSecondary, DT_END_ELLIPSIS | DT_SINGLELINE | DT_RIGHT | DT_VCENTER);

    // Section Headings (13px SemiBold)
    for (size_t i = 0; i < page.headingCount; ++i) {
        const auto& heading = page.headings[i];
        if (!RectVisible(targetDc, &heading.rect)) continue;
        drawTextA(dc, kFontText, scalef(13.0f), true, heading.text, heading.rect,
                  theme_.textSecondary, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    }

    // SettingsCards (5% white, clean 1px 7% border without top specular reflection!)
    for (size_t i = 0; i < page.cardCount; ++i) {
        const CardVisual& c = page.cards[i];
        if (!RectVisible(targetDc, &c.rect)) continue;
        fillRoundRectCornersA(dc, c.rect, scalef(c.rTL), scalef(c.rTR), scalef(c.rBR), scalef(c.rBL),
                              theme_.cardFill, theme_.cardBorder, 1.0f);
        const int headerH = c.headerHeight > 0 ? c.headerHeight : (c.rect.bottom - c.rect.top);
        if (c.dividerBelowHeader)
            drawDividerA(dc, c.rect.left + 1, c.rect.right - 1, c.rect.top + headerH, theme_.dividerColor);
        if (c.iconRes > 0) {
            const RECT iconR{c.rect.left + scale(16), c.rect.top, c.rect.left + scale(42), c.rect.top + headerH};
            drawIconResA(dc, c.iconRes, iconR, scalef(17.0f), theme_.textSecondary);
        }
        if (c.title) {
            const int textLeft = c.iconRes > 0 ? c.rect.left + scale(48) : c.rect.left + scale(16);
            const RECT tR{textLeft, c.rect.top, c.rect.right - c.rightReserve, c.rect.top + headerH};
            drawTextA(dc, kFontText, scalef(14.0f), false, c.title, tR,
                      theme_.textPrimary, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
        }
    }

    // Segmented Control wells (rgba(0,0,0,0.22), 6px radius, 1px border)
    for (size_t i = 0; i < page.segWellCount; ++i) {
        if (!RectVisible(targetDc, &page.segWells[i])) continue;
        fillRoundRectA(dc, page.segWells[i], scalef(6.0f), theme_.segmentWellFill, theme_.segmentWellBorder, 1.0f);
    }

    for (const auto& group : segments_) {
        if (group.tab == tab && group.ready && (GetWindowLongPtrW(group.buttons.front(), GWL_STYLE) & WS_VISIBLE))
            fillRoundRectA(dc, segmentPillRect(group, page.window), scalef(4.0f),
                           theme_.segmentActiveFill, theme_.segmentActiveBorder, 1.0f);
    }

    // Paint the same selection tint behind the row and its independently buffered children.
    if (tab == sensorTab) {
        if (mouse::cordedMode(draft_.pollingIndex) && RectVisible(targetDc, &page.cordedHintRect))
            drawTextA(dc, kFontText, scalef(12.0f), false, L"Недоступно при 2000+ Гц", page.cordedHintRect,
                      theme_.textTertiary, DT_SINGLELINE | DT_RIGHT | DT_VCENTER);

        const HWND focused = GetFocus();
        for (int i = 0; i < draft_.count; ++i) {
            if (!RectVisible(targetDc, &page.stageRows[i])) continue;
            const ColorA rowHl = theme_.selectedRow;
            fillRoundRectA(dc, page.stageRows[i], scalef(6.0f), opacity(rowHl, rowAlpha_[i].value));
            const RECT& dot = page.stageDots[i];
            fillCircleA(dc,
                        static_cast<float>(dot.left + dot.right) * 0.5f,
                        static_cast<float>(dot.top + dot.bottom) * 0.5f,
                        scalef(4.0f),
                        fromColorRef(draft_.colors[i], 255),
                        theme_.dark ? rgba(255, 255, 255, 110) : rgba(0, 0, 0, 45),
                        0.75f);
            const RECT& entry = page.entryBorders[i];
            const bool isFocused = focused == stages_[i].edit;
            const ColorA entryFill = isFocused ? fromColorRef(theme_.fill, 255) : theme_.controlFill;
            const ColorA entryBorder = isFocused ? theme_.controlBorder : theme_.cardBorder;
            fillRoundRectA(dc, entry, scalef(5.0f), entryFill, entryBorder, 1.0f);
            const int lineH = isFocused ? scale(2) : 1;
            fillRectA(dc, {entry.left + scale(4), entry.bottom - lineH, entry.right - scale(4), entry.bottom},
                      isFocused ? fromColorRef(theme_.accent, 255) : theme_.inputUnderline);
            const RECT suffix{entry.right - scale(32), entry.top, entry.right - scale(8), entry.bottom};
            drawTextA(dc, kFontText, scalef(11.5f), false, L"DPI", suffix, theme_.textTertiary,
                      DT_SINGLELINE | DT_RIGHT | DT_VCENTER);
        }
    }

    if (tab == macroTab) {
        drawTextA(dc, kFontText, scalef(13.0f), false, L"Кнопка мыши", page.macroLblBtnRect,
                  theme_.textSecondary, DT_SINGLELINE | DT_LEFT | DT_VCENTER);
        drawTextA(dc, kFontText, scalef(13.0f), false, L"Режим повтора", page.macroLblRepRect,
                  theme_.textSecondary, DT_SINGLELINE | DT_LEFT | DT_VCENTER);
        drawTextA(dc, kFontText, scalef(13.0f), false, L"Задержка", page.macroLblDelayRect,
                  theme_.textSecondary, DT_SINGLELINE | DT_LEFT | DT_VCENTER);

        const HWND focused = GetFocus();
        const auto drawEntryFrame = [&](const RECT& entry, HWND editCtrl, PCWSTR suffixText) {
            const bool isFocused = focused == editCtrl;
            const ColorA entryFill = isFocused ? fromColorRef(theme_.fill, 255) : theme_.controlFill;
            const ColorA entryBorder = isFocused ? theme_.controlBorder : theme_.cardBorder;
            fillRoundRectA(dc, entry, scalef(5.0f), entryFill, entryBorder, 1.0f);
            const int lineH = isFocused ? scale(2) : 1;
            fillRectA(dc, {entry.left + scale(4), entry.bottom - lineH, entry.right - scale(4), entry.bottom},
                      isFocused ? fromColorRef(theme_.accent, 255) : theme_.inputUnderline);
            if (suffixText) {
                const RECT suffix{entry.right - scale(28), entry.top, entry.right - scale(8), entry.bottom};
                drawTextA(dc, kFontText, scalef(11.5f), false, suffixText, suffix, theme_.textTertiary,
                          DT_SINGLELINE | DT_RIGHT | DT_VCENTER);
            }
        };
        drawEntryFrame(page.macroNameBoxRect, macroName_, nullptr);
        drawEntryFrame(page.macroRepeatBoxRect, macroRepeatCount_, nullptr);
        drawEntryFrame(page.macroDelayBoxRect, macroDelayMs_, L"мс");

        const bool hasMacro = selectedMacro_ >= 0 && selectedMacro_ < mouse::macroSlots &&
                              draft_.macros[selectedMacro_].present;
        if (!hasMacro || draft_.macros[selectedMacro_].count == 0) {
            PCWSTR hint = !macrosReady_ ? L"Макросы не загружены. Нажмите «Обновить»."
                : !hasMacro
                ? L"Создайте макрос кнопкой «+ Новый»"
                : (macroRecording_
                   ? L"Запись идёт… Нажимайте клавиши. Esc — остановить."
                   : L"Нажмите «● Записать» и нажимайте клавиши,\nлибо добавьте клик кнопками «+ ЛКМ» / «+ ПКМ».");
            RECT hintIcon = page.macroStepsHintRect;
            hintIcon.bottom = hintIcon.top - scale(6);
            hintIcon.top = hintIcon.bottom - scale(28);
            drawIconResA(dc, iconLedSpeed, hintIcon, scalef(24.0f),
                         macroRecording_ ? fromColorRef(theme_.statusErr) : theme_.textTertiary);
            drawTextA(dc, kFontText, scalef(12.5f), false, hint, page.macroStepsHintRect,
                      theme_.textTertiary, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
        }
    }

    // Buttons tab Debounce NumberBox + clean 0 / 10 / 20 мс ticks
    if (tab == buttonsTab && page.debounceEntryRect.right > page.debounceEntryRect.left) {
        const RECT& entry = page.debounceEntryRect;
        const bool isFocused = GetFocus() == debounceEdit_;
        const ColorA entryFill = isFocused ? fromColorRef(theme_.fill, 255) : theme_.controlFill;
        const ColorA entryBorder = isFocused ? theme_.controlBorder : theme_.cardBorder;
        fillRoundRectA(dc, entry, scalef(5.0f), entryFill, entryBorder, 1.0f);
        const int lineH = isFocused ? scale(2) : 1;
        fillRectA(dc, {entry.left + scale(4), entry.bottom - lineH, entry.right - scale(4), entry.bottom},
                  isFocused ? fromColorRef(theme_.accent, 255) : theme_.inputUnderline);
        const RECT suffix{entry.right - scale(30), entry.top, entry.right - scale(8), entry.bottom};
        drawTextA(dc, kFontText, scalef(11.5f), false, L"мс", suffix, theme_.textTertiary,
                  DT_SINGLELINE | DT_RIGHT | DT_VCENTER);

        constexpr PCWSTR marks[5] = {L"0 мс", L"5 мс", L"10 мс", L"15 мс", L"20 мс"};
        const int span = page.debounceTicksRect.right - page.debounceTicksRect.left;
        for (int i = 0; i < 5; ++i) {
            const int cx = page.debounceTicksRect.left + MulDiv(span, i, 4);
            const UINT align = i == 0 ? DT_LEFT : i == 4 ? DT_RIGHT : DT_CENTER;
            const RECT r{i == 0 ? cx : i == 4 ? cx - scale(48) : cx - scale(28),
                         page.debounceTicksRect.top,
                         i == 0 ? cx + scale(48) : i == 4 ? cx : cx + scale(28),
                         page.debounceTicksRect.bottom};
            drawTextA(dc, kFontText, scalef(11.5f), false, marks[i], r, theme_.textTertiary,
                      DT_SINGLELINE | DT_VCENTER | align);
        }
    }

    // Lighting slider readouts
    if (tab == lightingTab) {
        wchar_t val[16]{};
        text::write(val, draft_.ledBrightness, L" / 10");
        drawTextA(dc, kFontText, scalef(12.5f), false, val, page.ledBriValRect,
                  theme_.textSecondary, DT_SINGLELINE | DT_RIGHT | DT_VCENTER);
        text::write(val, draft_.ledSpeed, L" / 10");
        drawTextA(dc, kFontText, scalef(12.5f), false, val, page.ledSpdValRect,
                  theme_.textSecondary, DT_SINGLELINE | DT_RIGHT | DT_VCENTER);
    }

    // System tab compact technical metadata
    if (tab == systemTab && page.technicalRect.right > page.technicalRect.left) {
        drawTextA(dc, kFontText, scalef(12.0f), false,
                  L"Неофициальный драйвер · Продукт никак не связан с Ardor Gaming",
                  page.technicalRect, theme_.textTertiary, DT_SINGLELINE | DT_LEFT | DT_VCENTER);
    }

}

constexpr float clickWaveSeconds = 0.340f;
constexpr float clickFlashSeconds = 0.220f;

void App::recordClick(size_t buttonIndex, POINT point) {
    ClickStats& stats = clickStats_[buttonIndex];
    LARGE_INTEGER now{};
    if (clickFrequency_.QuadPart > 0 && QueryPerformanceCounter(&now)) {
        if (stats.lastQpc) {
            const double ms = static_cast<double>(now.QuadPart - stats.lastQpc) * 1000.0 /
                static_cast<double>(clickFrequency_.QuadPart);
            if (!stats.minMs || ms < *stats.minMs) stats.minMs = ms;
        }
        stats.lastQpc = now.QuadPart;
    }
    ++stats.count;
    if (motionEnabled()) {
        clickWaves_[nextWave_] = {point, clickWaveSeconds};
        nextWave_ = (nextWave_ + 1) % clickWaves_.size();
        clickFlash_[buttonIndex] = clickFlashSeconds;
        ensureAnimTimer();
    }
    InvalidateRect(clickPad_, nullptr, FALSE);
}

void App::paintClickPad(HDC targetDc) {
    RECT bounds{};
    GetClientRect(clickPad_, &bounds);
    DoubleBuffer buffer(targetDc, bounds);
    const HDC dc = buffer.dc();
    if (!theme_.micaActive) fillRectA(dc, bounds, fromColorRef(theme_.background));
    fillRectA(dc, bounds, theme_.contentFrameFill);
    fillRectA(dc, bounds, theme_.cardFill);
    fillRoundRectA(dc, bounds, scalef(6.0f), theme_.segmentWellFill, theme_.segmentWellBorder, 1.0f);

    constexpr UINT centered = DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS;
    if (std::ranges::none_of(clickStats_, [](const ClickStats& stats) { return stats.count != 0; })) {
        const int centerY = bounds.bottom / 2;
        const RECT pointer{0, centerY - scale(25), bounds.right, centerY};
        const RECT caption{0, centerY + scale(3), bounds.right, centerY + scale(25)};
        drawIconResA(dc, iconNavButtons, pointer, scalef(21.0f), theme_.textSecondary);
        drawTextA(dc, kFontText, scalef(13.0f), false, L"Кликайте в этой области", caption,
                  theme_.textTertiary, centered);
        return;
    }

    for (const auto& wave : clickWaves_) {
        if (wave.remaining <= 0.0f) continue;
        const float t = anim::easeOut(1.0f - wave.remaining / clickWaveSeconds);
        fillCircleA(dc, static_cast<float>(wave.point.x), static_cast<float>(wave.point.y),
                    scalef(std::lerp(4.0f, 48.0f, t)), transparent,
                    fromColorRef(theme_.accent, scaledAlpha(90, 1.0f - t)), scalef(1.25f));
    }

    constexpr PCWSTR labels[] = {L"ЛКМ", L"ПКМ", L"СКМ"};
    constexpr double bounceThresholdMs = 20.0;
    for (int i = 0; i < static_cast<int>(clickStats_.size()); ++i) {
        const ClickStats& stats = clickStats_[i];
        const int left = MulDiv(bounds.right, i, 3);
        const int right = MulDiv(bounds.right, i + 1, 3);
        const RECT labelRect{left, scale(12), right, scale(32)};
        const RECT countRect{left, scale(30), right, scale(62)};
        const RECT intervalRect{left, scale(62), right, scale(84)};
        drawTextA(dc, kFontText, scalef(12.0f), false, labels[i], labelRect, theme_.textTertiary, centered);
        wchar_t count[21];
        text::write(count, stats.count);
        drawTextA(dc, kFontText, scalef(20.0f), true, count, countRect,
                  mixColor(theme_.textPrimary, fromColorRef(theme_.accent), clickFlash_[i] / clickFlashSeconds),
                  centered);

        wchar_t interval[64] = L"—";
        const bool bounce = stats.minMs && *stats.minMs < bounceThresholdMs;
        if (stats.minMs)
            text::write(interval, bounce ? L"дребезг? " : L"мин. интервал ",
                        static_cast<std::uint64_t>(std::max(0.0, *stats.minMs)), L" мс");
        drawTextA(dc, kFontText, scalef(12.0f), false, interval, intervalRect,
                  bounce ? fromColorRef(theme_.statusWarn, 255) : theme_.textSecondary, centered);
    }
}

void App::paintWidget(HWND widget, HDC targetDc, const WidgetMotion& motion) {
    RECT bounds{};
    GetClientRect(widget, &bounds);
    if (!bounds.right || !bounds.bottom) return;

    DoubleBuffer buffer(targetDc, bounds);
    HDC dc = buffer.dc();

    const bool focused = GetFocus() == widget;
    const bool enabled = IsWindowEnabled(widget) != FALSE;
    const int id = GetDlgCtrlID(widget);
    const WidgetStyle style = motion.style;
    const float hover = enabled ? motion.hover.value : 0.0f;
    const float press = enabled ? motion.press.value : 0.0f;
    const auto interaction = [hover, press](ColorA base, ColorA hovered, ColorA pressed) {
        return mixColor(mixColor(base, hovered, hover), pressed, press);
    };
    const ColorA accent = fromColorRef(theme_.accent);
    const ColorA smartAccent = interaction(accent, fromColorRef(theme_.accentHover),
                                          fromColorRef(theme_.accentPressed));
    const ColorA body = interaction(theme_.controlFill, theme_.controlHover, theme_.controlPressed);
    const ColorA border = mixColor(theme_.controlBorder, theme_.textTertiary, 0.25f * hover + 0.35f * press);
    const ColorA ink = enabled ? mixColor(theme_.textPrimary, accent, 0.10f * hover + 0.18f * press)
                               : theme_.textDisabled;

    // Seamless translucent layer matching behind each control
    if (id == githubId || id == starId || id == starMenuId) {
        if (!theme_.micaActive) fillRectA(dc, bounds, fromColorRef(theme_.background));
    } else if (id == upgradeId || id == deferId || id == applyChangesId || id == cancelChangesId || id == setupSkipId || id == setupNextId) {
        if (!theme_.micaActive) fillRectA(dc, bounds, fromColorRef(theme_.background));
        fillRectA(dc, bounds, theme_.contentFrameFill);
    } else if (!theme_.micaActive) {
        fillRectA(dc, bounds, fromColorRef(
            (style == navStyle || style == iconBtnStyle) ? theme_.background : theme_.card, 255));
    } else if (style == iconBtnStyle) {
        fillRectA(dc, bounds, theme_.telemetryFill);
    } else if (style == segmentStyle) {
        fillRectA(dc, bounds, theme_.contentFrameFill);
        fillRectA(dc, bounds, theme_.cardFill);
        fillRectA(dc, bounds, theme_.segmentWellFill);
    } else if (style != navStyle) {
        fillRectA(dc, bounds, theme_.contentFrameFill);
        fillRectA(dc, bounds, theme_.cardFill);
    }
    if (GetParent(widget) == pages_[sensorTab].window) {
        for (size_t i = 0; i < stages_.size(); ++i) {
            if (widget == stages_[i].radio || widget == stages_[i].slider || widget == stages_[i].remove) {
                const ColorA row = theme_.selectedRow;
                fillRectA(dc, bounds, opacity(row, rowAlpha_[i].value));
                break;
            }
        }
    }

    constexpr UINT centered = DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS;
    constexpr UINT leftAligned = DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS;
    wchar_t text[128]{};

    if (style == iconBtnStyle) {
        const ColorA iconFill = interaction(transparent, theme_.controlHover, theme_.controlPressed);
        if (iconFill.a || focused)
            fillRoundRectA(dc, bounds, scalef(4.0f), iconFill, focused ? accent : transparent);
        drawIconResA(dc, iconRefresh, bounds, scalef(13.0f),
                     enabled ? mixColor(theme_.textSecondary, theme_.textPrimary, std::max(hover, press))
                             : theme_.textDisabled,
                     refreshAngle_);
        return;
    }

    if (style == sliderStyle) {
        RECT channel{}, thumb{};
        SendMessageW(widget, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&channel));
        SendMessageW(widget, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
        const float nativeCenter = static_cast<float>(thumb.left + thumb.right) * 0.5f;
        const float travel = static_cast<float>(std::max<LONG>(0, channel.right - channel.left));
        const float center = std::clamp(nativeCenter + (motion.sliderPosition.value -
            motion.sliderPosition.target) * travel, static_cast<float>(channel.left),
            static_cast<float>(std::max(channel.left, channel.right)));
        const int middle = bounds.bottom / 2;
        const int trackHalf = std::max(scale(4) / 2, 1);
        const RECT track{channel.left, middle - trackHalf, channel.right, middle + trackHalf};
        const ColorA trackBg = theme_.dark ? rgba(255, 255, 255, 78) : rgba(0, 0, 0, 70);
        fillRoundRectA(dc, track, static_cast<float>(trackHalf), trackBg);

        const ColorA active = enabled ? fromColorRef(theme_.accent, 255) : theme_.textDisabled;
        const RECT filled{channel.left, middle - trackHalf, std::lround(center), middle + trackHalf};
        if (filled.right > filled.left)
            fillRoundRectA(dc, filled, static_cast<float>(trackHalf), active);

        // WinUI 3 Slider Thumb: light outer ring (#454545 + subtle light rim) + solid accent center
        const float outerR = scalef(8.5f);
        const float innerR = scalef(motion.sliderRadius.value);
        const ColorA thumbOuter = theme_.dark ? rgba(69, 69, 72, 255) : rgba(255, 255, 255, 255);
        const ColorA thumbRim = focused ? fromColorRef(theme_.accent, 255)
            : (theme_.dark ? rgba(255, 255, 255, 55) : rgba(0, 0, 0, 45));
        fillCircleA(dc, center, static_cast<float>(middle), outerR, thumbOuter, thumbRim, 1.2f);
        fillCircleA(dc, center, static_cast<float>(middle), innerR, active);
        return;
    }

    if (style == comboStyle) {
        const int index = static_cast<int>(SendMessageW(widget, CB_GETCURSEL, 0, 0));
        const LRESULT length = SendMessageW(widget, CB_GETLBTEXTLEN, index, 0);
        if (length >= 0 && length < static_cast<LRESULT>(std::size(text)))
            SendMessageW(widget, CB_GETLBTEXT, index, reinterpret_cast<LPARAM>(text));
        fillRoundRectA(dc, bounds, scalef(4.0f), body, focused ? accent : border, 1.0f);
        const RECT caption{scale(10), 0, bounds.right - scale(26), bounds.bottom};
        drawTextA(dc, kFontText, scalef(13.5f), false, text, caption, ink, leftAligned);
        const RECT chevron{bounds.right - scale(24), 0, bounds.right - scale(6), bounds.bottom};
        drawTextA(dc, kFontIcons, scalef(11.0f), false, L"\uE70D", chevron, theme_.textSecondary, centered);
        return;
    }

    GetWindowTextW(widget, text, static_cast<int>(std::size(text)));
    const float selection = std::clamp(motion.selection.value, 0.0f, 1.0f);
    const int h = bounds.bottom;

    if (style == accentBtnStyle) {
        const ColorA textCol = enabled ? opacity(fromColorRef(theme_.onAccent), 1.0f - 0.08f * press)
                                       : theme_.textDisabled;
        fillRoundRectA(dc, bounds, scalef(5.0f), enabled ? smartAccent : theme_.controlFill,
                       enabled ? transparent : theme_.controlBorder, 1.0f);
        drawTextA(dc, kFontText, scalef(13.5f), true, text, bounds, textCol, centered);
    } else if (style == colorPickStyle) {
        fillRoundRectA(dc, bounds, scalef(5.0f), body, border, 1.0f);
        const int swatchSize = scale(18);
        const int swatchTop = (h - swatchSize) / 2;
        const RECT swatch{scale(8), swatchTop, scale(8) + swatchSize, swatchTop + swatchSize};
        fillRoundRectA(dc, swatch, scalef(4.0f), fromColorRef(draft_.ledColor, enabled ? 255 : 90),
                       theme_.controlBorder, 1.0f);
        wchar_t hex[8]{};
        text::write(hex, L"#", text::HexByte{GetRValue(draft_.ledColor)},
                    text::HexByte{GetGValue(draft_.ledColor)}, text::HexByte{GetBValue(draft_.ledColor)});
        const RECT caption{scale(34), 0, bounds.right - scale(28), h};
        drawTextA(dc, kFontText, scalef(12.5f), false, hex, caption, ink, leftAligned);
        const RECT chevron{bounds.right - scale(24), 0, bounds.right - scale(6), h};
        drawTextA(dc, kFontIcons, scalef(11.0f), false, L"\uE70D", chevron,
                  enabled ? theme_.textSecondary : theme_.textDisabled, centered);
    } else if (style == colorBtnStyle) {
        const int idx = id - dpiColorBtnId;
        const COLORREF col = (idx >= 0 && idx < mouse::slots) ? draft_.colors[idx] : RGB(255, 255, 255);
        fillRoundRectA(dc, bounds, scalef(5.0f), body, border, 1.0f);
        fillCircleA(dc, scalef(12.0f), static_cast<float>(h) * 0.5f, scalef(4.5f),
                    fromColorRef(col, 255), theme_.controlBorder, 0.8f);
        const RECT capR{scale(20), 0, bounds.right - scale(4), h};
        drawTextA(dc, kFontText, scalef(12.0f), false, text, capR, ink, leftAligned);
    } else if (style == segmentStyle) {
        const ColorA highlight = interaction(transparent, theme_.navHoverFill, theme_.controlPressed);
        const auto group = std::ranges::find_if(segments_, [widget](const auto& candidate) {
            return std::ranges::find(candidate.buttons, widget) != candidate.buttons.end();
        });
        if (group != segments_.end() && group->ready) {
            const RECT pill = segmentPillRect(*group, widget);
            RECT overlap{};
            if (IntersectRect(&overlap, &pill, &bounds))
                fillRoundRectA(dc, pill, scalef(4.0f), theme_.segmentActiveFill,
                               theme_.segmentActiveBorder, 1.0f);
        } else if (motion.selection.target == 1.0f) {
            fillRoundRectA(dc, bounds, scalef(4.0f), theme_.segmentActiveFill, theme_.segmentActiveBorder, 1.0f);
        }
        if (highlight.a) fillRoundRectA(dc, bounds, scalef(4.0f), opacity(highlight, 1.0f - 0.7f * selection));
        drawTextA(dc, kFontText, scalef(12.5f), motion.selection.target == 1.0f, text, bounds,
                  enabled ? mixColor(theme_.textSecondary, theme_.textPrimary, selection) : theme_.textDisabled,
                  centered);
    } else if (style == navStyle) {
        const ColorA navFill = mixColor(
            mixColor(opacity(theme_.navHoverFill, hover), theme_.navActiveFill, selection),
            theme_.navPressedFill, press);
        if (navFill.a) fillRoundRectA(dc, bounds, scalef(6.0f), navFill);
        if (navPillReady_) {
            RECT pill = navPillRect(), overlap{};
            MapWindowPoints(window_, widget, reinterpret_cast<POINT*>(&pill), 2);
            if (IntersectRect(&overlap, &pill, &bounds))
                fillRoundRectA(dc, pill, scalef(1.5f), accent);
        }
        const ColorA label = mixColor(theme_.textSecondary, theme_.textPrimary, selection);
        const RECT icon{scale(12), 0, scale(30), h};
        drawIconResA(dc, navIcons[id - navigationId], icon, scalef(17.5f), theme_.contrast ? label : mixColor(label, accent, selection));
        const RECT title{scale(40), 0, bounds.right - scale(8), h};
        drawTextA(dc, kFontText, scalef(14.0f), motion.selection.target == 1.0f, text, title, enabled ? label : ink, leftAligned);
    } else if (style == checkStyle) {
        const int toggleW = scale(40);
        const int toggleH = scale(20);
        const RECT toggle{bounds.right - toggleW - scale(2), (h - toggleH) / 2,
                          bounds.right - scale(2), (h + toggleH) / 2};
        const float on = enabled ? selection : 0.0f;
        const ColorA trackFill = mixColor(opacity(theme_.controlHover, hover), smartAccent, on);
        const ColorA trackBorder = mixColor(theme_.textSecondary, smartAccent, on);
        fillRoundRectA(dc, toggle, static_cast<float>(toggleH) * 0.5f, trackFill, trackBorder, 1.2f);
        const float knobR = scalef(5.0f + hover);
        const float knobX = std::lerp(static_cast<float>(toggle.left + scale(10)),
                                     static_cast<float>(toggle.right - scale(10)), selection);
        const float extension = scalef(4.0f) * press;
        const ColorA knobColor = enabled ? mixColor(theme_.textSecondary, fromColorRef(theme_.onAccent), on)
                                         : theme_.textDisabled;
        const float knobLeft = knobX - knobR - extension * selection;
        fillCapsuleA(dc, knobLeft, static_cast<float>(h) * 0.5f - knobR,
                     2.0f * knobR + extension, 2.0f * knobR, knobColor);
    } else if (style == radioStyle) {
        const float on = enabled ? selection : 0.0f;
        const float cx = static_cast<float>(bounds.right) * 0.5f;
        const float cy = static_cast<float>(h) * 0.5f;
        const ColorA ring = enabled ? theme_.textSecondary : theme_.textDisabled;
        fillCircleA(dc, cx, cy, scalef(7.0f), mixColor(opacity(theme_.controlHover, hover), smartAccent, on),
                    opacity(ring, 1.0f - on), 1.1f);
        fillCircleA(dc, cx, cy, scalef(3.2f) * std::clamp(motion.selection.value, 0.0f, 1.15f),
                    opacity(fromColorRef(theme_.onAccent), on));
    } else {
        if (id == starId || id == starMenuId) {
            fillRoundRectA(dc, bounds, scalef(5.0f), interaction(transparent, theme_.navHoverFill, theme_.controlPressed));
            if (id == starId) {
                const RECT glyph{scale(9), 0, scale(33), h};
                const RECT title{scale(42), h / 2 - scale(15), bounds.right, h / 2 + scale(1)};
                const RECT sub{title.left, h / 2 + scale(1), bounds.right, h / 2 + scale(15)};
                drawTextA(dc, kFontIcons, scalef(16.0f), false, L"\uE734", glyph, smartAccent, centered);
                drawTextA(dc, kFontText, scalef(12.0f), false, text, title,
                          mixColor(theme_.textSecondary, theme_.textPrimary, hover), leftAligned);
                drawTextA(dc, kFontText, scalef(10.5f), false, L"бесплатно", sub,
                          mixColor(theme_.textTertiary, theme_.textSecondary, hover), leftAligned);
            } else {
                drawTextA(dc, kFontIcons, scalef(15.0f), false, L"\uE712", bounds, theme_.textSecondary, centered);
            }
        } else if (id == githubId) {
            fillRoundRectA(dc, bounds, scalef(6.0f), interaction(transparent, theme_.navHoverFill, theme_.controlPressed));
            const RECT logo{scale(10), 0, scale(34), h};
            drawIconResA(dc, iconAppLogo, logo, scalef(22.0f),
                         theme_.dark ? rgba(255, 255, 255) : rgba(0, 134, 154));
            const RECT title{scale(42), h / 2 - scale(16), bounds.right - scale(31), h / 2};
            const RECT version{title.left, h / 2, title.right, h / 2 + scale(16)};
            const RECT arrow{bounds.right - scale(30), 0, bounds.right - scale(6), h};
            drawTextA(dc, kFontText, scalef(12.0f), true, L"Advanced Driver", title,
                      mixColor(theme_.textSecondary, theme_.textPrimary, hover), leftAligned);
            drawTextA(dc, kFontText, scalef(11.0f), false, L"Unofficial · " ARDOR_TAG, version,
                      mixColor(theme_.textTertiary, theme_.textSecondary, hover), leftAligned);
            drawTextA(dc, kFontIcons, scalef(12.0f), false, L"\uE8A7", arrow,
                      mixColor(theme_.textTertiary, smartAccent, hover), centered);
        } else if (id >= removeId && id < removeId + mouse::slots) {
            const float danger = std::max(hover, press);
            fillRoundRectA(dc, bounds, scalef(4.0f), opacity(theme_.dangerHoverFill, danger),
                           opacity(theme_.dangerHoverBorder, danger), 1.0f);
            drawIconResA(dc, iconTrash, bounds, scalef(15.0f),
                         enabled ? mixColor(theme_.textSecondary, fromColorRef(theme_.statusErr), danger)
                                 : theme_.textDisabled);
        } else if (id == factoryResetId || id == uninstallId) {
            const float danger = std::max(hover, press);
            fillRoundRectA(dc, bounds, scalef(4.0f), mixColor(body, theme_.dangerHoverFill, danger),
                           mixColor(border, theme_.dangerHoverBorder, danger), 1.0f);
            drawTextA(dc, kFontText, scalef(13.0f), false, text, bounds,
                      mixColor(ink, fromColorRef(theme_.statusErr), danger), centered);
        } else {
            fillRoundRectA(dc, bounds, scalef(5.0f), body, border, 1.0f);
            PCWSTR leadingIcon = nullptr;
            if (id == addId) leadingIcon = L"\uE710";
            else if (id == backupId) leadingIcon = L"\uE74E";
            else if (id == restoreId) leadingIcon = L"\uE777";
            if (leadingIcon) {
                const int textW = measureTextWidthA(dc, kFontText, scalef(13.0f), false, text);
                const int iconW = scale(16);
                const int gapPx = scale(6);
                const int totalW = iconW + gapPx + textW;
                const int startX = std::max<int>(scale(8), (bounds.right - totalW) / 2);
                const RECT iconR{startX, 0, startX + iconW, h};
                drawTextA(dc, kFontIcons, scalef(13.0f), false, leadingIcon, iconR, ink, centered);
                const RECT capR{startX + iconW + gapPx, 0, bounds.right - scale(6), h};
                drawTextA(dc, kFontText, scalef(13.0f), false, text, capR, ink, leftAligned);
            } else {
                drawTextA(dc, kFontText, scalef(13.0f), false, text, bounds, ink, centered);
            }
        }
    }

    if (focused && !(SendMessageW(widget, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        RECT focus = bounds;
        InflateRect(&focus, -scale(1), -scale(1));
        if (theme_.contrast) DrawFocusRect(dc, &focus);
        else strokeRoundRectA(dc, focus, scalef(style == navStyle ? 6.0f : 4.0f),
                              theme_.textPrimary, scalef(2.0f));
    }
}

bool App::saveNumber(PCWSTR key, DWORD value) const {
    return demo_ || RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, key, REG_DWORD,
                                    &value, sizeof(value)) == ERROR_SUCCESS;
}

void App::readPreferences() {
    if (demo_) return;
    const auto number = [](PCWSTR name, DWORD fallback = 0) {
        DWORD value{}, size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, settingsKey, name, RRF_RT_REG_DWORD,
                            nullptr, &value, &size) == ERROR_SUCCESS ? value : fallback;
    };
    autoStart_ = install::isAutoStartEnabled();
    const bool savedTray = number(trayPreference) != 0;
    minimizeToTray_ = startMinimized_ || autoStart_ || savedTray;
    if (autoStart_ && !savedTray) saveNumber(trayPreference, 1);
    lowAlert_ = number(L"LowBatteryAlert") != 0;
    warned_ = number(L"LowBatteryNotified") != 0;
    checkUpdates_ = number(L"CheckUpdates", 1) != 0;
    opens_ = number(L"open_count");
    starDone_ = number(L"star_prompt_done") != 0;
    wchar_t tag[32]{};
    DWORD size = sizeof(tag);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"dismissed_update_version", RRF_RT_REG_SZ,
                     nullptr, tag, &size) == ERROR_SUCCESS) dismissed_ = tag;
}

void App::syncPreferences() {
    Button_SetCheck(minimize_, minimizeToTray_ ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(autostart_, autoStart_ ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(lowBattery_, lowAlert_ ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(updatesToggle_, checkUpdates_ ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(lowBattery_, minimizeToTray_);
}

void App::changePreference(int id, bool enabled) {
    bool ok = true;
    if (id == minimizeId || id == autostartId) {
        const bool tray = id == minimizeId ? enabled : enabled || minimizeToTray_;
        const bool autorun = id == autostartId ? enabled : enabled && autoStart_;
        ok = saveNumber(trayPreference, tray);
        if (ok && autorun != autoStart_ && !demo_ &&
            !install::setAutoStart(autorun, install::currentExePath())) {
            saveNumber(trayPreference, minimizeToTray_);
            ok = false;
        }
        if (ok) {
            minimizeToTray_ = tray;
            autoStart_ = autorun;
            if (tray) addTrayIcon();
            else {
                KillTimer(window_, trayRetryTimer);
                if (trayAdded_) Shell_NotifyIconW(NIM_DELETE, &tray_);
                trayAdded_ = false;
            }
        }
    } else if (id == lowBatteryId && minimizeToTray_) {
        ok = saveNumber(L"LowBatteryAlert", enabled);
        if (ok) lowAlert_ = enabled;
        updateBatteryAlert();
    } else if (id == updatesId) {
        ok = saveNumber(L"CheckUpdates", enabled);
        if (ok) checkUpdates_ = enabled;
    }
    syncPreferences();
    if (!ok) MessageBoxW(window_, L"Не удалось сохранить настройки программы.",
                         windowTitle, MB_OK | MB_ICONWARNING);
}

constexpr bool shouldNotify(int percent, bool warned) {
    return percent >= 0 && percent < 15 && !warned;
}

void App::updateBatteryAlert() {
    if (!online_ || percent_ < 0 || percent_ > 100) return;
    if (percent_ > 20 && warned_) {
        warned_ = false;
        saveNumber(L"LowBatteryNotified", 0);
    }
    if (!shouldNotify(percent_, warned_) || !lowAlert_ || !trayAdded_ || !minimizeToTray_) return;
    auto info = tray_;
    info.uFlags = NIF_INFO;
    info.dwInfoFlags = NIIF_WARNING;
    wcscpy_s(info.szInfoTitle, L"Низкий заряд Ardor Phantom PRO");
    text::write(info.szInfo, L"Заряд мыши — ", percent_, L"%. Подключите кабель для зарядки.");
    if (Shell_NotifyIconW(NIM_MODIFY, &info)) {
        warned_ = true;
        saveNumber(L"LowBatteryNotified", 1);
    }
}

void App::trackOpening(bool visible) {
    if (setupMode_ || !visible) { counted_ = false; return; }
    if (counted_ || starDone_) return;
    counted_ = true;
    if (opens_ < MAXDWORD) ++opens_;
    saveNumber(L"open_count", opens_);
    if (showStar() && !IsIconic(window_)) layout();
}

void App::starChoice(bool done) {
    if (done) {
        starDone_ = true;
        saveNumber(L"star_prompt_done", 1);
    } else {
        opens_ = 0;
        saveNumber(L"open_count", 0);
    }
    layout();
}

void App::startUpdateCheck() {
    if (checkStarted_ || demo_ || !checkUpdates_) return;
    checkStarted_ = true;
    check_ = updates::check();
    checkDeadline_ = GetTickCount64() + 4500;
    if (check_ && !SetTimer(window_, releaseTimer, 150, nullptr)) check_.reset();
}

void App::receiveRelease(updates::Release release) {
    if (!checkUpdates_ || release.tag.empty()) return;
    release_ = std::move(release);
    if (!setupMode_ && !IsIconic(window_)) layout();
}

void App::deferRelease() {
    dismissed_ = release_.tag;
    if (!demo_) RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"dismissed_update_version", REG_SZ,
        dismissed_.c_str(), static_cast<DWORD>((dismissed_.size() + 1) * sizeof(wchar_t)));
    layout();
}

void App::layoutNotices(int bottom) {
    const int left = kSidebarW + 20;
    move(github_, 8, bottom + 3, kSidebarW - 16, footerH - 6);
    ShowWindow(github_, SW_SHOWNA);
    move(upgrade_, left, bottom + 8, 108, 32);
    move(defer_, left + 116, bottom + 8, 80, 32);
    ShowWindow(upgrade_, release_.tag.empty() ? SW_HIDE : SW_SHOWNA);
    ShowWindow(defer_, showUpgrade() ? SW_SHOWNA : SW_HIDE);
    const bool visible = showStar();
    if (visible) {
        move(star_, 8, bottom - 44, kSidebarW - 50, 40);
        move(starMenu_, kSidebarW - 40, bottom - 40, 32, 32);
    } else if (GetFocus() == star_ || GetFocus() == starMenu_) {
        SetFocus(github_);
    }
    ShowWindow(star_, visible ? SW_SHOWNA : SW_HIDE);
    ShowWindow(starMenu_, visible ? SW_SHOWNA : SW_HIDE);
}

void App::openStarMenu() {
    if (!showStar()) return;
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    constexpr UINT later = 1, never = 2;
    AppendMenuW(menu, MF_STRING, later, L"Напомнить позже");
    AppendMenuW(menu, MF_STRING, never, L"Больше не показывать");
    RECT anchor{};
    GetWindowRect(starMenu_, &anchor);
    const int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN,
                                      anchor.left, anchor.top, 0, window_, nullptr);
    DestroyMenu(menu);
    if (choice == later || choice == never) starChoice(choice == never);
}

void App::addTrayIcon() {
    if (demo_ || !minimizeToTray_ || trayAdded_ || setupMode_) return;
    tray_ = {};
    tray_.cbSize = sizeof(tray_);
    tray_.hWnd = window_;
    tray_.uID = 1;
    tray_.uCallbackMessage = trayMessage;
    tray_.hIcon = iconSmall_ ? iconSmall_ : LoadIconW(nullptr, IDI_APPLICATION);
    tray_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    wcscpy_s(tray_.szTip, L"Ardor Phantom PRO");
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &tray_) != FALSE;
    trayVersion4_ = false;
    if (trayAdded_) {
        KillTimer(window_, trayRetryTimer);
        tray_.uVersion = NOTIFYICON_VERSION_4;
        trayVersion4_ = Shell_NotifyIconW(NIM_SETVERSION, &tray_) != FALSE;
    } else {
        SetTimer(window_, trayRetryTimer, 3000, nullptr);
    }
    updateStatus();
}

bool App::ensurePages() {
    if (!deferredPages_) return true;
    deferredPages_ = false;
    dpi_ = GetDpiForWindow(window_);
    readAnimationPreference();
    return createPages();
}

void App::showWindow() {
    if (!ensurePages()) {
        MessageBoxW(window_, L"Не удалось создать интерфейс.", windowTitle, MB_OK | MB_ICONERROR);
        DestroyWindow(window_);
        return;
    }
    if (dialogOpen_ && !IsWindowEnabled(window_)) {
        SetForegroundWindow(GetLastActivePopup(window_));
        return;
    }
    if (IsIconic(window_)) ShowWindow(window_, SW_RESTORE);
    else SetWindowPos(window_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(window_);
}

void App::openTrayMenu(POINT cursor) {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, openTrayId, L"Открыть");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const bool ready = online_ && loaded_ && !foregroundBusy() && !exitPending_ && !setupMode_;
    for (const int index : {3, 5}) {
        UINT flags = MF_STRING;
        if (!ready) flags |= MF_GRAYED;
        if (settings_.pollingIndex == index) flags |= MF_CHECKED;
        AppendMenuW(menu, flags, static_cast<UINT_PTR>(rateTrayId + index), index == 3 ? L"1000 Гц" : L"4000 Гц");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (int i = 0; i < static_cast<int>(std::size(trayDebouncePresets)); ++i) {
        wchar_t labelText[40]{};
        text::write(labelText, L"Debounce · ", trayDebouncePresets[i], L" мс");
        UINT flags = MF_STRING;
        if (!ready) flags |= MF_GRAYED;
        if (settings_.debounceMs == trayDebouncePresets[i]) flags |= MF_CHECKED;
        AppendMenuW(menu, flags, static_cast<UINT_PTR>(presetTrayId + i), labelText);
    }
    if (const HMENU stages = CreatePopupMenu()) {
        if (loaded_) {
            for (int i = 0; i < settings_.count; ++i) {
                wchar_t label[40]{};
                text::write(label, i + 1, L" · ", settings_.dpi[i], L" DPI");
                AppendMenuW(stages, MF_STRING | (i == settings_.active ? MF_CHECKED : 0),
                            static_cast<UINT_PTR>(dpiTrayId + i), label);
            }
        }
        if (!AppendMenuW(menu, MF_POPUP | (ready ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(stages), L"Ступень DPI"))
            DestroyMenu(stages);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, exitTrayId, L"Выход");
    if (cursor.x == -1 && cursor.y == -1) GetCursorPos(&cursor);
    SetForegroundWindow(window_);
    const int id = static_cast<int>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
        cursor.x, cursor.y, 0, window_, nullptr));
    DestroyMenu(menu);
    PostMessageW(window_, WM_NULL, 0, 0);
    if (id) command(id, BN_CLICKED, nullptr);
}

unsigned __stdcall App::worker(void* context) {
    auto& app = *static_cast<App*>(context);
    app.device_.run(app.job_);
    PostMessageW(app.window_, workComplete, 0, 0);
    return 0;
}

bool App::foregroundBusy() const {
    return pending_.has_value() || (busy_ && job_.operation != Operation::battery);
}

void App::schedulePoll() {
    if (setupMode_) return;
    const UINT interval = online_ && loaded_ ? onlinePollMs : reconnectPollMs;
    if (interval != pollInterval_ && SetTimer(window_, batteryTimer, interval, nullptr))
        pollInterval_ = interval;
}

void App::pollDevice() {
    if (setupMode_ || busy_ || dialogOpen_ || exitPending_ || macroRecording_) return;
    Job poll{Operation::battery};
    poll.forceFullRead = pollNeedsFullRead_;
    start(poll);
    if (busy_) pollNeedsFullRead_ = false;
}

void App::start(Job job) {
    if (foregroundBusy() || exitPending_) return;
    if (job.operation != Operation::battery) stopMacroRecording();
    if (busy_) {
        if (job.operation != Operation::battery) {
            pending_ = job;
            noticeError_ = false;
            updateEnabled();
            updateStatus();
        }
        return;
    }
    job.loadMacros = (selected_ == macroTab || dirtyMacros()) &&
        (job.operation != Operation::battery || !loaded_ || job.forceFullRead);
    job_ = job;
    busy_ = true;
    worker_ = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, worker, this, 0, nullptr));
    if (!worker_) {
        busy_ = false;
        noticeError_ = true;
        wcscpy_s(notice_, L"Не удалось запустить операцию.");
    } else if (job.operation != Operation::battery) {
        noticeError_ = false;
    }
    if (busy_ && job.operation == Operation::battery) return;
    updateEnabled();
    updateStatus();
}

void App::finish() {
    if (!worker_) return;
    WaitForSingleObject(worker_, INFINITE);
    CloseHandle(worker_);
    worker_ = nullptr;
    busy_ = false;
    const bool closing = exitPending_;
    if (job_.operation == Operation::battery && !closing && !pending_ && !setupRequested_ &&
        !pollNeedsFullRead_ && !noticeError_ && job_.successful && job_.online && loaded_ &&
        job_.hasSettings && job_.settings == settings_ && job_.percent == percent_ &&
        job_.charging == charging_ && job_.macrosReady == macrosReady_ &&
        job_.settings.longRangeSupported == settings_.longRangeSupported &&
        job_.settings.dongleLedSupported == settings_.dongleLedSupported &&
        job_.settings.dongleLedColors == settings_.dongleLedColors) return;
    exitPending_ = false;
    const Job result = job_;
    if (result.statusChecked) {
        statusKnown_ = result.statusKnown;
        online_ = result.online;
        if (!online_) { percent_ = -1; charging_ = false; loaded_ = false; }
    }
    if (result.operation == Operation::battery || result.operation == Operation::refresh) {
        percent_ = result.percent;
        charging_ = result.charging;
    }
    if (!result.successful || !result.online) macrosReady_ = false;
    if (result.hasImage && result.successful) {
        macrosReady_ = result.macrosReady;
        const auto previous = settings_;
        settings_ = result.hasSettings ? result.settings : mouse::decode(result.image);
        loaded_ = true;
        if (macrosReady_) {
            const auto conflicts = [](const auto& base, const auto& edited, const auto& live) {
                for (size_t i = 0; i < base.size(); ++i)
                    if (base[i] != edited[i] && base[i] != live[i] && edited[i] != live[i]) return true;
                return false;
            };
            macroConflict_ |= conflicts(previous.macros, draft_.macros, settings_.macros) ||
                              conflicts(previous.buttons, draft_.buttons, settings_.buttons);
        }
        if (result.operation == Operation::applyBatch || result.operation == Operation::restore ||
            result.operation == Operation::factoryReset) {
            resetDraft();
        } else if (draftRecovery_) {
            // A partial write may already have moved records. Keep the requested values for retry.
            draftRecovery_ = false;
            stageSources_ = mouse::originalStages;
            activeStageEdited_ = draft_.active != settings_.active;
        } else {
            const auto priorDraft = draft_;
            draft_ = priorDraft != previous ? mouse::rebaseChanges(
                previous, priorDraft, settings_, stageSources_, !activeStageEdited_) : settings_;
            if (draft_ == settings_) {
                macroConflict_ = false;
                stageSources_ = mouse::originalStages;
                activeStageEdited_ = false;
            }
            if (draft_ != priorDraft || draft_.longRangeSupported != priorDraft.longRangeSupported ||
                draft_.dongleLedSupported != priorDraft.dongleLedSupported) showDeviceSettings(true);
        }
    }

    if (!result.successful) {
        noticeError_ = true;
        text::write(notice_, result.error, result.possiblyChanged
            ? L" Обновите состояние устройства." : L"");
        if (result.possiblyChanged || result.operation == Operation::refresh ||
            result.operation == Operation::battery) loaded_ = false;
        if (result.possiblyChanged) draftRecovery_ = hasPendingChanges();
        if (result.operation != Operation::battery && result.operation != Operation::refresh) {
            const bool previousDialog = dialogOpen_;
            dialogOpen_ = true;
            MessageBoxW(window_, notice_, L"Phantom PRO Nordic", MB_OK | MB_ICONWARNING);
            dialogOpen_ = previousDialog;
        }
    } else {
        noticeError_ = false;
        notice_[0] = L'\0';
    }
    updateEnabled();
    updateStatus();
    schedulePoll();
    if (closing && !result.successful && !pending_) {
        if (!IsWindowVisible(window_)) showWindow();
        return;
    }
    if (!closing && !pending_ && setupRequested_ && !dialogOpen_) {
        updateOverlay();
        enterSetupMode();
        return;
    }
    if (pending_) {
        const Job next = *pending_;
        pending_.reset();
        if (next.operation == Operation::refresh || (online_ && loaded_)) {
            start(next);
            exitPending_ = closing && busy_;
        }
        else {
            noticeError_ = true;
            wcscpy_s(notice_, L"Нет связи. Разбудите мышь и повторите операцию.");
            if (!IsWindowVisible(window_)) showWindow();
            dialogOpen_ = true;
            MessageBoxW(window_, notice_, windowTitle, MB_OK | MB_ICONWARNING);
            dialogOpen_ = false;
            updateEnabled();
            updateStatus();
        }
    } else if (closing) {
        command(exitTrayId, BN_CLICKED, nullptr);
    } else if (pollNeedsFullRead_) {
        pollDevice();
    }
}

bool App::pickColor(COLORREF initial, COLORREF& chosen) {
    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = window_;
    cc.lpCustColors = customColors_;
    cc.rgbResult = initial;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    dialogOpen_ = true;
    const BOOL picked = ChooseColorW(&cc);
    dialogOpen_ = false;
    if (!picked) return false;
    chosen = cc.rgbResult;
    return true;
}

void App::invalidateHelp() const {
    if (setupMode_ || IsRectEmpty(&footerRect_)) return;
    RECT rect = footerRect_;
    rect.right -= scale(footerButtonSpace);
    InvalidateRect(window_, &rect, FALSE);
}

void App::setHoverHelp(PCWSTR text) {
    if (hoverHelp_ == text) return;
    hoverHelp_ = text;
    if (!motionEnabled()) {
        displayedHelp_ = text;
        helpAlpha_.snap(text ? 1.0f : 0.0f);
    } else {
        if (helpAlpha_.value == 0.0f) displayedHelp_ = text;
        helpAlpha_.target = text && displayedHelp_ == text ? 1.0f : 0.0f;
    }
    invalidateHelp();
    ensureAnimTimer();
}

void App::updateHoverHelp(HWND source, POINT point) {
    const Page& page = pages_[selected_];
    MapWindowPoints(source, page.window, &point, 1);
    RECT bounds{};
    GetClientRect(page.window, &bounds);
    if (PtInRect(&bounds, point)) {
        for (size_t i = 0; i < page.cardCount; ++i) {
            const auto& card = page.cards[i];
            if (card.tooltip && PtInRect(&card.rect, point)) {
                setHoverHelp(card.tooltip);
                return;
            }
        }
    }
    setHoverHelp(nullptr);
}

void App::editStageCount(int removeIndex) {
    if (removeIndex < 0) {
        if (draft_.count >= mouse::maxEnabledStages) return;
        const int i = draft_.count++;
        const bool available = i >= settings_.count &&
            std::find(stageSources_.begin(), stageSources_.begin() + i, i) == stageSources_.begin() + i;
        stageSources_[i] = available ? i : -1;
        draft_.dpi[i] = available ? settings_.dpi[i] : 800;
        draft_.colors[i] = settings_.colors[i];
    } else {
        if (draft_.count <= 1 || removeIndex >= draft_.count) return;
        --draft_.count;
        for (int i = removeIndex; i < draft_.count; ++i) {
            draft_.dpi[i] = draft_.dpi[i + 1];
            draft_.colors[i] = draft_.colors[i + 1];
            stageSources_[i] = stageSources_[i + 1];
        }
        draft_.active = std::min(draft_.active - (removeIndex < draft_.active ? 1 : 0), draft_.count - 1);
    }
    showDeviceSettings();
}

void App::backupDialog(bool save) {
    if (!loaded_ || !online_ || foregroundBusy()) return;
    Job job{save ? Operation::backup : Operation::restore};
    wcscpy_s(job.path, L"eeprom_backup.bin");
    constexpr wchar_t filter[] = L"EEPROM Dump (*.bin)\0*.bin\0All Files\0*.*\0";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window_;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = job.path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(job.path));
    dialog.lpstrDefExt = L"bin";
    dialog.lpstrTitle = save ? L"Экспорт EEPROM (192 Б)" : L"Импорт EEPROM (192 Б)";
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
        (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    dialogOpen_ = true;
    bool chosen = (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)) != FALSE;
    if (chosen && !save)
        chosen = MessageBoxW(window_, L"Перезаписать настройки и назначения кнопок?\n\nМакросы и настройки ресивера не входят в файл. Кнопки будут запускать макросы из текущих слотов мыши.\nНесохранённые изменения будут потеряны.",
            L"Импорт EEPROM", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
    dialogOpen_ = false;
    if (chosen) start(job);
}

void App::uninstallDriver() {
    if (dialogOpen_ || exitPending_) return;
    dialogOpen_ = true;
    const int confirmed = MessageBoxW(window_,
        L"Полностью удалить Ardor Phantom Pro Nordic с этого компьютера?\n\n"
        L"Будут удалены:\n• автозапуск и ярлык в меню «Пуск»;\n"
        L"• настройки программы в реестре Windows;\n• исполняемый файл драйвера.\n\n"
        L"Настройки в памяти мыши (EEPROM) останутся без изменений.",
        uninstallTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
    if (confirmed == IDYES && !demo_) {
        const bool hadTray = trayAdded_;
        if (hadTray) {
            Shell_NotifyIconW(NIM_DELETE, &tray_);
            trayAdded_ = false;
        }
        const auto result = install::performUninstall(GetCurrentProcessId(), install::currentExePath());
        if (!result.ok) {
            if (hadTray) addTrayIcon();
            autoStart_ = install::isAutoStartEnabled();
            Button_SetCheck(autostart_, autoStart_ ? BST_CHECKED : BST_UNCHECKED);
            MessageBoxW(window_, result.error.c_str(), uninstallTitle, MB_OK | MB_ICONERROR);
            dialogOpen_ = false;
            return;
        }
    }
    dialogOpen_ = false;
    if (confirmed == IDYES) {
        exitPending_ = true;
        DestroyWindow(window_);
    }
}

int App::macroBoundButton(int slot) const {
    if (slot < 0 || slot >= mouse::macroSlots) return -1;
    for (int btn : macroAssignableButtons) {
        const auto& b = draft_.buttons[btn];
        if (b.type == mouse::keyTypeMacro && b.param1 == static_cast<mouse::Byte>(slot)) return btn;
    }
    return -1;
}

mouse::Byte App::macroRepeatByte(int slot) const {
    const int btn = macroBoundButton(slot);
    if (btn < 0) return 1;
    return draft_.buttons[btn].param2 ? draft_.buttons[btn].param2 : mouse::Byte{1};
}

void App::bindMacroToButton(int slot, int buttonIndex, mouse::Byte repeatByte) {
    if (slot < 0 || slot >= mouse::macroSlots) return;
    for (int btn : macroAssignableButtons) {
        auto& b = draft_.buttons[btn];
        if (b.type == mouse::keyTypeMacro && b.param1 == static_cast<mouse::Byte>(slot))
            b = mouse::defaultButtonBinding(btn);
    }
    if (buttonIndex >= 0 && buttonIndex < mouse::buttonCount) {
        if (slot != buttonIndex) {
            // Ardor's editor loads a bound macro from the physical button's slot.
            std::swap(draft_.macros[slot], draft_.macros[buttonIndex]);
            for (auto& binding : draft_.buttons) {
                if (binding.type != mouse::keyTypeMacro) continue;
                if (binding.param1 == static_cast<mouse::Byte>(slot))
                    binding.param1 = static_cast<mouse::Byte>(buttonIndex);
                else if (binding.param1 == static_cast<mouse::Byte>(buttonIndex))
                    binding.param1 = static_cast<mouse::Byte>(slot);
            }
            if (selectedMacro_ == slot) selectedMacro_ = buttonIndex;
        }
        draft_.buttons[buttonIndex] = {
            mouse::keyTypeMacro,
            static_cast<mouse::Byte>(buttonIndex),
            repeatByte ? repeatByte : mouse::Byte{1}
        };
    }
}

void App::refreshMacroUI(bool preserveNameFocus) {
    if (!macroList_) return;
    const bool prevSync = syncing_;
    syncing_ = true;
    const HWND focused = preserveNameFocus ? GetFocus() : nullptr;

    if (selectedMacro_ < 0 || selectedMacro_ >= mouse::macroSlots || !draft_.macros[selectedMacro_].present) {
        selectedMacro_ = -1;
        for (int i = 0; i < mouse::macroSlots; ++i) {
            if (draft_.macros[i].present) { selectedMacro_ = i; break; }
        }
    }

    SendMessageW(macroList_, LB_RESETCONTENT, 0, 0);
    int listSel = -1;
    for (int i = 0; i < mouse::macroSlots; ++i) {
        if (!draft_.macros[i].present) continue;
        std::wstring nm = macroNameToWide(draft_.macros[i].name);
        if (nm.empty()) {
            wchar_t def[32]{};
            text::write(def, L"Макрос ", i + 1);
            nm = def;
        }
        const int idx = static_cast<int>(SendMessageW(macroList_, LB_ADDSTRING, 0,
                                                      reinterpret_cast<LPARAM>(nm.c_str())));
        if (idx >= 0) {
            SendMessageW(macroList_, LB_SETITEMDATA, static_cast<WPARAM>(idx), static_cast<LPARAM>(i));
            if (i == selectedMacro_) listSel = idx;
        }
    }
    if (listSel >= 0) SendMessageW(macroList_, LB_SETCURSEL, static_cast<WPARAM>(listSel), 0);

    const bool hasMacro = selectedMacro_ >= 0 && selectedMacro_ < mouse::macroSlots &&
                          draft_.macros[selectedMacro_].present;
    if (hasMacro) {
        const auto& m = draft_.macros[selectedMacro_];
        if (focused != macroName_) {
            const std::wstring nm = macroNameToWide(m.name);
            SetWindowTextW(macroName_, nm.c_str());
        }
        const int bound = macroBoundButton(selectedMacro_);
        int comboIdx = 0;
        for (int i = 0; i < static_cast<int>(std::size(macroAssignableButtons)); ++i)
            if (macroAssignableButtons[i] == bound) comboIdx = i + 1;
        SendMessageW(macroBtnCombo_, CB_SETCURSEL, static_cast<WPARAM>(comboIdx), 0);

        const mouse::Byte rep = macroRepeatByte(selectedMacro_);
        int repIdx = 0;
        if (rep == mouse::macroRepeatUntilRelease) repIdx = 2;
        else if (rep == mouse::macroRepeatToggle) repIdx = 3;
        else if (rep == mouse::macroRepeatUntilAnyKey) repIdx = 4;
        else if (rep == 1) repIdx = 0;
        else { repIdx = 1; macroRepeatCountVal_ = rep; }
        SendMessageW(macroRepeatCombo_, CB_SETCURSEL, static_cast<WPARAM>(repIdx), 0);
        if (focused != macroRepeatCount_) {
            wchar_t cntBuf[12]{};
            text::write(cntBuf, macroRepeatCountVal_);
            SetWindowTextW(macroRepeatCount_, cntBuf);
        }

        const int prevStepSel = static_cast<int>(SendMessageW(macroStepsList_, LB_GETCURSEL, 0, 0));
        SendMessageW(macroStepsList_, LB_RESETCONTENT, 0, 0);
        for (int k = 0; k < m.count; ++k) {
            wchar_t item[64]{};
            formatMacroKeyName(m.events[k], item);
            SendMessageW(macroStepsList_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
        }
        if (prevStepSel >= 0 && prevStepSel < m.count)
            SendMessageW(macroStepsList_, LB_SETCURSEL, static_cast<WPARAM>(prevStepSel), 0);
        ShowWindow(macroStepsList_, m.count > 0 ? SW_SHOWNA : SW_HIDE);
    } else {
        if (focused != macroName_) SetWindowTextW(macroName_, L"");
        SendMessageW(macroBtnCombo_, CB_SETCURSEL, 0, 0);
        SendMessageW(macroRepeatCombo_, CB_SETCURSEL, 0, 0);
        SendMessageW(macroStepsList_, LB_RESETCONTENT, 0, 0);
        ShowWindow(macroStepsList_, SW_HIDE);
    }

    if (focused != macroDelayMs_) {
        wchar_t msBuf[12]{};
        text::write(msBuf, macroFixedDelayMs_);
        SetWindowTextW(macroDelayMs_, msBuf);
    }
    SetWindowTextW(macroRec_, macroRecording_ ? L"■ Стоп (Esc)" : L"● Записать");
    syncing_ = prevSync;
    if (pages_[macroTab].window)
        RedrawWindow(pages_[macroTab].window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

LRESULT CALLBACK App::macroHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && gMacroRecorderApp && gMacroRecorderApp->macroRecording_ &&
        GetForegroundWindow() == gMacroRecorderApp->window_) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (kb && (kb->flags & LLKHF_INJECTED) == 0) {
            const bool down = wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN;
            const bool up = wParam == WM_KEYUP || wParam == WM_SYSKEYUP;
            if (down && kb->vkCode == VK_ESCAPE) {
                PostMessageW(gMacroRecorderApp->window_, WM_COMMAND,
                             MAKEWPARAM(macroRecId, BN_CLICKED),
                             reinterpret_cast<LPARAM>(gMacroRecorderApp->macroRec_));
                return 1;
            }
            if ((down || up) && kb->vkCode < 256) {
                if (down == gMacroRecorderApp->macroKeyDown_[kb->vkCode])
                    return CallNextHookEx(gMacroHook, nCode, wParam, lParam);
                gMacroRecorderApp->macroKeyDown_[kb->vkCode] = down;
                mouse::Byte type{}, code{};
                if (vkToHidUsage(kb->vkCode, type, code))
                    gMacroRecorderApp->recordMacroKey(down, type, code);
            }
        }
    }
    return CallNextHookEx(gMacroHook, nCode, wParam, lParam);
}

void App::startMacroRecording() {
    if (macroRecording_ || !canEdit()) return;
    if (selectedMacro_ < 0 || selectedMacro_ >= mouse::macroSlots || !draft_.macros[selectedMacro_].present) return;
    macroRecording_ = true;
    macroLastTick_ = GetTickCount64();
    macroKeyDown_.fill(false);
    gMacroRecorderApp = this;
    gMacroHook = SetWindowsHookExW(WH_KEYBOARD_LL, macroHookProc, instance_, 0);
    if (!gMacroHook) {
        macroRecording_ = false;
        gMacroRecorderApp = nullptr;
        return;
    }
    refreshMacroUI();
    updateEnabled();
}

void App::stopMacroRecording() {
    if (!macroRecording_) return;
    macroRecording_ = false;
    if (gMacroHook) {
        UnhookWindowsHookEx(gMacroHook);
        gMacroHook = nullptr;
    }
    if (gMacroRecorderApp == this) gMacroRecorderApp = nullptr;
    if (std::ranges::any_of(macroKeyDown_, [](bool held) { return held; })) {
        noticeError_ = true;
        wcscpy_s(notice_, L"Запись остановлена. Проверьте отпускания клавиш.");
        InvalidateRect(window_, &footerRect_, FALSE);
    }
    macroKeyDown_.fill(false);
    refreshMacroUI();
    updateEnabled();
}

void App::recordMacroKey(bool down, mouse::Byte type, mouse::Byte code) {
    if (selectedMacro_ < 0 || selectedMacro_ >= mouse::macroSlots) return;
    auto& m = draft_.macros[selectedMacro_];
    if (!m.present || m.count >= mouse::maxMacroEvents) {
        stopMacroRecording();
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const uint16_t delay = macroFixedDelay_
        ? static_cast<uint16_t>(std::clamp(macroFixedDelayMs_, 1, 65535))
        : static_cast<uint16_t>(std::clamp<ULONGLONG>(m.count == 0 ? 10 : std::max<ULONGLONG>(1, now - macroLastTick_), 1, 65535));
    if (m.count > 0) m.events[m.count - 1].delayMs = delay;
    m.events[m.count++] = {down, type, code, 0, static_cast<uint16_t>(std::clamp(macroFixedDelayMs_, 1, 65535))};
    macroLastTick_ = now;
    refreshMacroUI();
    updateDraftActions();
    if (m.count >= mouse::maxMacroEvents) stopMacroRecording();
}

void App::addMacroMouseClick(mouse::Byte mouseMask) {
    if (!canEdit() || selectedMacro_ < 0 || selectedMacro_ >= mouse::macroSlots) return;
    auto& m = draft_.macros[selectedMacro_];
    if (!m.present || m.count + 2 > mouse::maxMacroEvents) return;
    const uint16_t delay = static_cast<uint16_t>(std::clamp(macroFixedDelayMs_, 1, 65535));
    m.events[m.count++] = {true, mouse::macroActionMouse, mouseMask, 0, delay};
    m.events[m.count++] = {false, mouse::macroActionMouse, mouseMask, 0, delay};
    refreshMacroUI();
    updateEnabled();
    updateDraftActions();
}

LRESULT CALLBACK App::macroListProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                    UINT_PTR, DWORD_PTR context) {
    auto& app = *reinterpret_cast<App*>(context);
    if (message == WM_ERASEBKGND) {
        const HDC dc = reinterpret_cast<HDC>(wParam);
        if (dc) {
            RECT r{};
            GetClientRect(window, &r);
            DoubleBuffer buf(dc, r);
            if (!app.theme_.micaActive) fillRectA(buf.dc(), r, fromColorRef(app.theme_.background, 255));
            fillRectA(buf.dc(), r, app.theme_.contentFrameFill);
            fillRectA(buf.dc(), r, app.theme_.cardFill);
            if (!app.theme_.micaActive) buf.makeOpaque();
        }
        return TRUE;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

void App::drawMacroListItem(const DRAWITEMSTRUCT& dis) const {
    if (dis.itemID == static_cast<UINT>(-1)) return;
    const int slot = static_cast<int>(SendMessageW(macroList_, LB_GETITEMDATA, dis.itemID, 0));
    if (slot < 0 || slot >= mouse::macroSlots) return;
    const auto& m = draft_.macros[slot];
    const RECT& r = dis.rcItem;
    const bool sel = (dis.itemState & ODS_SELECTED) != 0;

    DoubleBuffer buf(dis.hDC, r);
    HDC dc = buf.dc();
    if (!theme_.micaActive) fillRectA(dc, r, fromColorRef(theme_.background, 255));
    fillRectA(dc, r, theme_.contentFrameFill);
    fillRectA(dc, r, theme_.cardFill);
    RECT card = r;
    InflateRect(&card, -scale(2), -scale(2));
    const ColorA bg = sel ? theme_.navActiveFill : theme_.controlFill;
    const ColorA border = sel ? fromColorRef(theme_.accent, 160) : theme_.cardBorder;
    fillRoundRectA(dc, card, scalef(6.0f), bg, border, 1.0f);
    if (sel) {
        const int pillH = scale(16);
        const int pillY = (card.top + card.bottom - pillH) / 2;
        fillRoundRectA(dc, {card.left + scale(3), pillY, card.left + scale(6), pillY + pillH},
                       scalef(1.5f), fromColorRef(theme_.accent, 255));
    }

    std::wstring name = macroNameToWide(m.name);
    if (name.empty()) {
        wchar_t def[32]{};
        text::write(def, L"Макрос ", slot + 1);
        name = def;
    }
    const int bound = macroBoundButton(slot);
    wchar_t sub[64]{};
    text::write(sub, bound >= 0 ? macroButtonShort[bound] : L"Не назначен", L" · ", m.count, L" шаг.");

    const RECT titleR{card.left + scale(12), card.top + scale(4), card.right - scale(8), card.top + scale(22)};
    const RECT subR{card.left + scale(12), card.top + scale(21), card.right - scale(8), card.bottom - scale(3)};
    drawTextA(dc, kFontText, scalef(13.0f), sel, name.c_str(), titleR,
              theme_.textPrimary, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    drawTextA(dc, kFontText, scalef(11.0f), false, sub, subR,
              bound >= 0 ? fromColorRef(theme_.accent, 235) : theme_.textSecondary,
              DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    if (!theme_.micaActive) buf.makeOpaque();
}

void App::drawMacroStepItem(const DRAWITEMSTRUCT& dis) const {
    if (dis.itemID == static_cast<UINT>(-1)) return;
    if (selectedMacro_ < 0 || selectedMacro_ >= mouse::macroSlots) return;
    const auto& m = draft_.macros[selectedMacro_];
    const int idx = static_cast<int>(dis.itemID);
    if (idx < 0 || idx >= m.count) return;
    const auto& ev = m.events[idx];
    const RECT& r = dis.rcItem;
    const bool sel = (dis.itemState & ODS_SELECTED) != 0;

    DoubleBuffer buf(dis.hDC, r);
    HDC dc = buf.dc();
    if (!theme_.micaActive) fillRectA(dc, r, fromColorRef(theme_.background, 255));
    fillRectA(dc, r, theme_.contentFrameFill);
    fillRectA(dc, r, theme_.cardFill);
    RECT row = r;
    InflateRect(&row, -scale(2), -scale(1));
    if (sel) fillRoundRectA(dc, row, scalef(4.0f), theme_.navActiveFill, theme_.cardBorder, 1.0f);
    else if (idx % 2 == 1) fillRoundRectA(dc, row, scalef(4.0f), theme_.telemetryFill);

    wchar_t num[12]{}, keyName[64]{}, delayStr[24]{};
    text::write(num, idx + 1, L".");
    formatMacroKeyName(ev, keyName);
    text::write(delayStr, ev.delayMs, L" мс");

    const RECT numR{row.left + scale(8), row.top, row.left + scale(34), row.bottom};
    const RECT dirR{row.left + scale(36), row.top, row.left + scale(54), row.bottom};
    const RECT keyR{row.left + scale(56), row.top, row.right - scale(72), row.bottom};
    const RECT delR{row.right - scale(70), row.top, row.right - scale(10), row.bottom};

    drawTextA(dc, kFontText, scalef(11.5f), false, num, numR, theme_.textSecondary,
              DT_SINGLELINE | DT_LEFT | DT_VCENTER);
    drawTextA(dc, kFontText, scalef(13.0f), true, ev.neutral ? L"·" : (ev.down ? L"↓" : L"↑"), dirR,
              ev.down ? fromColorRef(theme_.statusOk, 255) : fromColorRef(theme_.accent, 255),
              DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    drawTextA(dc, kFontText, scalef(12.5f), false, keyName, keyR, theme_.textPrimary,
              DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    drawTextA(dc, kFontText, scalef(11.5f), false, delayStr, delR, theme_.textSecondary,
              DT_SINGLELINE | DT_RIGHT | DT_VCENTER);
    if (!theme_.micaActive) buf.makeOpaque();
}

void App::command(int id, int notification, HWND source) {
    if (syncing_ || (foregroundBusy() && id != openTrayId && id != exitTrayId)) return;
    if (source && (notification == BN_SETFOCUS || notification == EN_SETFOCUS ||
                   notification == CBN_SETFOCUS)) revealFocus(source);

    if (id >= editId && id < editId + mouse::slots) {
        const int index = id - editId;
        if (notification == EN_SETFOCUS) {
            InvalidateRect(pages_[sensorTab].window, &pages_[sensorTab].entryBorders[index], FALSE);
        } else if (notification == EN_KILLFOCUS) {
            InvalidateRect(pages_[sensorTab].window, &pages_[sensorTab].entryBorders[index], FALSE);
            commitStageDpiIfChanged(index);
        } else if (notification == EN_CHANGE && canEdit() && index < draft_.count) {
            draft_.dpi[index] = stageValue(index);
            SendMessageW(stages_[index].slider, TBM_SETPOS, TRUE, draft_.dpi[index] / mouse::dpiStep);
            updateDraftActions();
        }
        return;
    }

    if (id == debounceEditId) {
        if (notification == EN_SETFOCUS) {
            InvalidateRect(pages_[buttonsTab].window, &pages_[buttonsTab].debounceEntryRect, FALSE);
        } else if (notification == EN_KILLFOCUS) {
            InvalidateRect(pages_[buttonsTab].window, &pages_[buttonsTab].debounceEntryRect, FALSE);
            commitDebounceIfChanged();
        } else if (notification == EN_CHANGE && canEdit()) {
            draft_.debounceMs = debounceEditValue();
            SendMessageW(debounceSlider_, TBM_SETPOS, TRUE, draft_.debounceMs);
            updateDraftActions();
        }
        return;
    }

    if (id == macroNameId) {
        if (notification == EN_SETFOCUS || notification == EN_KILLFOCUS) {
            InvalidateRect(pages_[macroTab].window, &pages_[macroTab].macroNameBoxRect, FALSE);
        } else if (notification == EN_CHANGE && canEdit() && selectedMacro_ >= 0 &&
                   selectedMacro_ < mouse::macroSlots && draft_.macros[selectedMacro_].present) {
            wchar_t buf[48]{};
            GetWindowTextW(macroName_, buf, static_cast<int>(std::size(buf)));
            wideToMacroName(buf, draft_.macros[selectedMacro_].name, mouse::maxMacroNameLen);
            const auto saved = macroNameToWide(draft_.macros[selectedMacro_].name);
            if (saved != buf) {
                syncing_ = true;
                SetWindowTextW(macroName_, saved.c_str());
                SendMessageW(macroName_, EM_SETSEL, saved.size(), saved.size());
                syncing_ = false;
                EDITBALLOONTIP tip{sizeof(tip), L"Имя макроса", L"В памяти мыши доступно 30 байт.", TTI_INFO};
                SendMessageW(macroName_, EM_SHOWBALLOONTIP, 0, reinterpret_cast<LPARAM>(&tip));
            }
            refreshMacroUI(true);
            updateDraftActions();
        }
        return;
    }

    if (id == macroRepeatCountId) {
        if (notification == EN_SETFOCUS || notification == EN_KILLFOCUS) {
            InvalidateRect(pages_[macroTab].window, &pages_[macroTab].macroRepeatBoxRect, FALSE);
        } else if (notification == EN_CHANGE && canEdit() && selectedMacro_ >= 0) {
            wchar_t buf[12]{};
            GetWindowTextW(macroRepeatCount_, buf, static_cast<int>(std::size(buf)));
            macroRepeatCountVal_ = numericEditValue(buf, macroRepeatCountVal_, 1, 252);
            const int btn = macroBoundButton(selectedMacro_);
            if (btn >= 0 && SendMessageW(macroRepeatCombo_, CB_GETCURSEL, 0, 0) == 1) {
                bindMacroToButton(selectedMacro_, btn, static_cast<mouse::Byte>(macroRepeatCountVal_));
                updateDraftActions();
            }
        }
        return;
    }

    if (id == macroDelayMsId) {
        if (notification == EN_SETFOCUS || notification == EN_KILLFOCUS) {
            InvalidateRect(pages_[macroTab].window, &pages_[macroTab].macroDelayBoxRect, FALSE);
        } else if (notification == EN_CHANGE) {
            wchar_t buf[12]{};
            GetWindowTextW(macroDelayMs_, buf, static_cast<int>(std::size(buf)));
            macroFixedDelayMs_ = numericEditValue(buf, macroFixedDelayMs_, 1, 10000);
        }
        return;
    }

    if (id == macroListId && notification == LBN_SELCHANGE) {
        const auto idx = SendMessageW(macroList_, LB_GETCURSEL, 0, 0);
        if (idx != LB_ERR) {
            selectedMacro_ = static_cast<int>(SendMessageW(macroList_, LB_GETITEMDATA, static_cast<WPARAM>(idx), 0));
            refreshMacroUI();
            updateEnabled();
        }
        return;
    }

    if (notification == CBN_SELCHANGE && source && (id == macroBtnComboId || id == macroRepeatComboId)) {
        if (!canEdit() || selectedMacro_ < 0 || selectedMacro_ >= mouse::macroSlots ||
            !draft_.macros[selectedMacro_].present) return;
        const int btnSel = static_cast<int>(SendMessageW(macroBtnCombo_, CB_GETCURSEL, 0, 0));
        const int targetBtn = (btnSel >= 1 && btnSel <= static_cast<int>(std::size(macroAssignableButtons)))
            ? macroAssignableButtons[btnSel - 1] : -1;
        const int repSel = static_cast<int>(SendMessageW(macroRepeatCombo_, CB_GETCURSEL, 0, 0));
        mouse::Byte rep = 1;
        if (repSel == 1) rep = static_cast<mouse::Byte>(std::clamp(macroRepeatCountVal_, 1, 252));
        else if (repSel == 2) rep = mouse::macroRepeatUntilRelease;
        else if (repSel == 3) rep = mouse::macroRepeatToggle;
        else if (repSel == 4) rep = mouse::macroRepeatUntilAnyKey;
        bindMacroToButton(selectedMacro_, targetBtn, rep);
        refreshMacroUI();
        updateEnabled();
        updateDraftActions();
        return;
    }

    if (notification == CBN_SELCHANGE && source && (id == sleepId || id == peakTimerId)) {
        const auto index = SendMessageW(source, CB_GETCURSEL, 0, 0);
        if (canEdit() && index != CB_ERR) {
            const auto value = SendMessageW(source, CB_GETITEMDATA, static_cast<WPARAM>(index), 0);
            if (value >= 1 && value <= 255) {
                (id == sleepId ? draft_.lightsUnits : draft_.peakUnits) = static_cast<int>(value);
                updateDraftActions();
            }
        }
        return;
    }

    if (notification != BN_CLICKED) return;
    if (id >= navigationId && id < navigationId + static_cast<int>(tabCount))
        switchTab(static_cast<Tab>(id - navigationId));
    else if (id == rateTrayId + 3 || id == rateTrayId + 5) {
        const int index = id - rateTrayId;
        if (canEdit() && index != settings_.pollingIndex)
            start(Job{Operation::setting, mouse::polling, mouse::pollingCodes[index]});
    }
    else if (id >= presetTrayId && id < presetTrayId + static_cast<int>(std::size(trayDebouncePresets))) {
        const int next = trayDebouncePresets[id - presetTrayId];
        if (canEdit() && next != settings_.debounceMs) start(Job{Operation::setting, mouse::debounce, next});
    }
    else if (id >= dpiTrayId && id < dpiTrayId + mouse::slots) {
        const int stage = id - dpiTrayId;
        if (canEdit() && stage < settings_.count && stage != settings_.active)
            start(Job{Operation::setting, mouse::activeStage, stage});
    }
    else switch (id) {
    case refreshId:
        refreshClicked_ = motionEnabled();
        start(Job{Operation::refresh});
        break;
    case clickResetId:
        clickStats_ = {};
        clickWaves_ = {};
        clickFlash_ = {};
        nextWave_ = 0;
        ensureAnimTimer();
        InvalidateRect(clickPad_, nullptr, FALSE);
        break;
    case cancelChangesId:
        stopMacroRecording();
        if (hasPendingChanges() && !exitPending_) resetDraft();
        break;
    case applyChangesId:
        stopMacroRecording();
        if (canEdit() && hasPendingChanges() && (macrosReady_ || !dirtyMacros())) {
            if (macroConflict_ && dirtyMacros()) {
                dialogOpen_ = true;
                const int answer = MessageBoxW(window_,
                    L"На мыши изменились макросы или назначения кнопок. Перезаписать их вашими правками?",
                    windowTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
                dialogOpen_ = false;
                if (answer != IDYES || !canEdit()) break;
            }
            Job job{Operation::applyBatch};
            job.baseSettings = settings_;
            job.targetSettings = draft_;
            job.stageSources = stageSources_;
            job.followActiveStage = !activeStageEdited_;
            start(job);
        }
        break;
    case minimizeId: case autostartId: case lowBatteryId: case updatesId:
        if (source) changePreference(id, Button_GetCheck(source) == BST_CHECKED);
        break;
    case githubId:
        ShellExecuteW(window_, L"open", updates::repository, nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case starId: {
        if (dialogOpen_ || setupMode_ || exitPending_) break;
        stopMacroRecording();
        dialogOpen_ = true;
        const auto result = guide::show(window_, demoTheme_);
        dialogOpen_ = false;
        if (result == guide::Result::later || result == guide::Result::done)
            starChoice(result == guide::Result::done);
        else if (result == guide::Result::failed)
            MessageBoxW(window_, L"Не удалось открыть инструкцию. Перейти на GitHub можно по ссылке Advanced Driver.",
                        windowTitle, MB_OK | MB_ICONWARNING);
        break;
    }
    case starMenuId: openStarMenu(); break;
    case upgradeId:
        if (!release_.url.empty() && reinterpret_cast<INT_PTR>(ShellExecuteW(window_, L"open",
            release_.url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32 && showUpgrade()) {
            dismissed_ = release_.tag;
            layout();
        }
        break;
    case deferId: deferRelease(); break;
    case setupBrowseId: {
        std::wstring chosen;
        dialogOpen_ = true;
        const bool picked = install::pickInstallFolder(window_, setupDir_, chosen);
        dialogOpen_ = false;
        if (picked && !chosen.empty()) {
            setupDir_ = chosen;
            InvalidateRect(setupPage_, nullptr, FALSE);
        }
        break;
    }
    case setupSkipId: runSetupInstall(true); break;
    case setupNextId: runSetupInstall(false); break;
    case backupId: backupDialog(true); break;
    case restoreId: backupDialog(false); break;
    case factoryResetId: {
        if (source != factoryReset_ || !online_ || !loaded_ || dialogOpen_ || exitPending_) break;
        dialogOpen_ = true;
        const int confirmed = MessageBoxW(window_,
            L"Сбросить все настройки Ardor Phantom PRO Nordic до заводских значений?\n\n"
            L"Текущие профили DPI, частота опроса, Debounce Time и параметры сенсора в памяти мыши будут перезаписаны.\n\n"
            L"Сохраните копию EEPROM заранее. Она не включает макросы и параметры ресивера.",
            factoryResetTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
        dialogOpen_ = false;
        if (confirmed == IDYES && online_ && loaded_) start(Job{Operation::factoryReset});
        break;
    }
    case uninstallId:
        if (source == uninstall_) uninstallDriver();
        break;
    case openTrayId: showWindow(); break;
    case exitTrayId:
        if (dialogOpen_) break;
        stopMacroRecording();
        if (busy_) { exitPending_ = true; updateStatus(); break; }
        if (hasPendingChanges()) {
            showWindow();
            dialogOpen_ = true;
            const int answer = MessageBoxW(window_, L"Выйти без сохранения изменений?",
                windowTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
            dialogOpen_ = false;
            if (answer != IDYES) break;
        }
        DestroyWindow(window_);
        break;
    default:
        if (!canEdit() || (selected_ == macroTab && !macrosReady_)) break;
        if (id == addId) editStageCount(-1);
        else if (id >= removeId && id < removeId + mouse::slots) editStageCount(id - removeId);
        else {
            if (id >= pollSegId && id < pollSegId + 6) draft_.pollingIndex = id - pollSegId;
            else if (id >= lodSegId && id < lodSegId + 2) draft_.lodMm = id - lodSegId + 1;
            else if (id >= sensorSegId && id < sensorSegId + 2 && !mouse::cordedMode(draft_.pollingIndex))
                draft_.highPerformance = id != sensorSegId;
            else if (id >= ledModeSegId && id < ledModeSegId + mouse::ledModeCount)
                draft_.ledMode = id - ledModeSegId;
            else if (id >= dpiEffectId && id < dpiEffectId + 3) draft_.dpiEffect = id - dpiEffectId;
            else if (id >= radioId && id < radioId + draft_.count) {
                draft_.active = id - radioId;
                activeStageEdited_ = stageSources_[draft_.active] != settings_.active;
            }
            else if (id >= dpiColorBtnId && id < dpiColorBtnId + draft_.count) {
                auto& color = draft_.colors[id - dpiColorBtnId];
                pickColor(color, color);
            } else if (id == ledColorBtnId) pickColor(draft_.ledColor, draft_.ledColor);
            else if (id == motionId) draft_.motionSync = Button_GetCheck(motion_) == BST_CHECKED;
            else if (id == angleId) draft_.angleSnap = Button_GetCheck(angle_) == BST_CHECKED;
            else if (id == rippleId) draft_.rippleControl = Button_GetCheck(ripple_) == BST_CHECKED;
            else if (id == peakEnableId) draft_.peakEnabled = Button_GetCheck(peakEnabled_) == BST_CHECKED;
            else if (id == ledOffMovId) draft_.ledOffWhenMoving = Button_GetCheck(ledOffMov_) == BST_CHECKED;
            else if (id == longRangeId) draft_.longRangeMode = Button_GetCheck(longRange_) == BST_CHECKED;
            else if (id >= dongleLedSegId && id < dongleLedSegId + 3)
                draft_.dongleLedMode = (id - dongleLedSegId) + 1;
            else if (id >= macroDelaySegId && id < macroDelaySegId + 2) {
                macroFixedDelay_ = (id - macroDelaySegId) == 1;
                showDeviceSettings(true);
                break;
            } else if (id == macroNewId) {
                for (int i = 0; i < mouse::macroSlots; ++i) {
                    if (!draft_.macros[i].present) {
                        draft_.macros[i] = mouse::MacroSlot{};
                        draft_.macros[i].present = true;
                        wchar_t defName[32]{};
                        text::write(defName, L"Макрос ", i + 1);
                        wideToMacroName(defName, draft_.macros[i].name, mouse::maxMacroNameLen);
                        selectedMacro_ = i;
                        break;
                    }
                }
            } else if (id == macroDelId) {
                if (selectedMacro_ >= 0 && selectedMacro_ < mouse::macroSlots && draft_.macros[selectedMacro_].present) {
                    bindMacroToButton(selectedMacro_, -1, 1);
                    draft_.macros[selectedMacro_] = mouse::MacroSlot{};
                    selectedMacro_ = -1;
                }
            } else if (id == macroRecId) {
                if (macroRecording_) stopMacroRecording();
                else startMacroRecording();
                break;
            } else if (id == macroAddLmbId) {
                addMacroMouseClick(0x01);
                break;
            } else if (id == macroAddRmbId) {
                addMacroMouseClick(0x02);
                break;
            } else if (id == macroDelStepId) {
                if (selectedMacro_ >= 0 && selectedMacro_ < mouse::macroSlots && draft_.macros[selectedMacro_].present) {
                    auto& m = draft_.macros[selectedMacro_];
                    int sel = static_cast<int>(SendMessageW(macroStepsList_, LB_GETCURSEL, 0, 0));
                    if (sel < 0 || sel >= m.count) sel = m.count - 1;
                    if (sel >= 0) {
                        for (int k = sel; k + 1 < m.count; ++k) m.events[k] = m.events[k + 1];
                        --m.count;
                    }
                }
            } else if (id == macroClearStepsId) {
                if (selectedMacro_ >= 0 && selectedMacro_ < mouse::macroSlots && draft_.macros[selectedMacro_].present)
                    draft_.macros[selectedMacro_].count = 0;
            } else break;
            showDeviceSettings();
        }
        break;
    }
}

LRESULT CALLBACK App::clickPadProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                   UINT_PTR, DWORD_PTR context) {
    auto& app = *reinterpret_cast<App*>(context);
    switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        app.recordClick(0, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        app.recordClick(1, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK:
        app.recordClick(2, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT paint{};
        const HDC dc = message == WM_PAINT ? BeginPaint(window, &paint) : reinterpret_cast<HDC>(wParam);
        if (dc) app.paintClickPad(dc);
        if (message == WM_PAINT) EndPaint(window, &paint);
        return 0;
    }
    case WM_ERASEBKGND:
        return TRUE;
    default:
        return DefSubclassProc(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK App::widgetProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                 UINT_PTR slot, DWORD_PTR context) {
    auto& app = *reinterpret_cast<App*>(context);
    auto& motion = app.widgetMotion_[slot];
    const WidgetStyle style = motion.style;
    if (message == WM_SETCURSOR && window == app.github_ && LOWORD(lParam) == HTCLIENT) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
    }
    if (message == WM_MOUSEMOVE && IsChild(app.pages_[app.selected_].window, window)) {
        app.updateHoverHelp(window, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        if (style == editStyle) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
        }
    } else if (message == WM_MOUSELEAVE) {
        POINT cursor{};
        if (GetCursorPos(&cursor)) app.updateHoverHelp(nullptr, cursor);
    }
    if (style == editStyle) {
        if (message == WM_GETDLGCODE && editWantsEnter(lParam))
            return DefSubclassProc(window, message, wParam, lParam) | DLGC_WANTMESSAGE;
        if (message == WM_CHAR && wParam == VK_RETURN) return 0;
        if (message == WM_KEYDOWN && wParam == VK_RETURN) {
            const int id = GetDlgCtrlID(window);
            if (id == debounceEditId) app.commitDebounceIfChanged();
            else if (id >= editId && id < editId + mouse::slots)
                app.commitStageDpiIfChanged(id - editId);
            return 0;
        }
        if (message == WM_SETFOCUS || message == WM_KILLFOCUS) {
            const LRESULT res = DefSubclassProc(window, message, wParam, lParam);
            InvalidateRect(window, nullptr, FALSE);
            return res;
        }
        if (message == WM_SETTEXT && GetFocus() != window) {
            const LRESULT res = DefSubclassProc(window, message, wParam, lParam);
            InvalidateRect(window, nullptr, FALSE);
            return res;
        }
        if (message == WM_ERASEBKGND && GetFocus() != window) return TRUE;
        if (message == WM_PAINT || message == WM_PRINTCLIENT) {
            PAINTSTRUCT paint{};
            const HDC dc = message == WM_PAINT ? BeginPaint(window, &paint) : reinterpret_cast<HDC>(wParam);
            if (dc) {
                RECT r{};
                GetClientRect(window, &r);
                if (GetFocus() == window) {
                    DoubleBuffer buf(dc, r);
                    fillRectA(buf.dc(), r, fromColorRef(app.theme_.fill));
                    DefSubclassProc(window, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(buf.dc()), PRF_CLIENT);
                    buf.makeOpaque();
                } else {
                    DoubleBuffer buf(dc, r);
                    if (!app.theme_.micaActive) fillRectA(buf.dc(), r, fromColorRef(app.theme_.background));
                    fillRectA(buf.dc(), r, app.theme_.contentFrameFill);
                    fillRectA(buf.dc(), r, app.theme_.cardFill);
                    const int stage = GetDlgCtrlID(window) - editId;
                    if (stage >= 0 && stage < mouse::slots) {
                        const ColorA row = app.theme_.selectedRow;
                        fillRectA(buf.dc(), r, opacity(row, app.rowAlpha_[stage].value));
                    }
                    fillRectA(buf.dc(), r, app.theme_.controlFill);
                    wchar_t val[48]{};
                    GetWindowTextW(window, val, static_cast<int>(std::size(val)));
                    const bool enabled = IsWindowEnabled(window) != FALSE;
                    const ColorA ink = enabled ? app.theme_.textPrimary : app.theme_.textDisabled;
                    const UINT align = GetDlgCtrlID(window) == macroNameId ? DT_LEFT : DT_RIGHT;
                    drawTextA(buf.dc(), kFontText, app.scalef(13.5f), false, val, r, ink,
                              DT_SINGLELINE | align | DT_VCENTER | DT_END_ELLIPSIS);
                }
            }
            if (message == WM_PAINT) EndPaint(window, &paint);
            return 0;
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }

    if (message == WM_PAINT || message == WM_PRINTCLIENT) {
        PAINTSTRUCT paint{};
        const HDC dc = message == WM_PAINT ? BeginPaint(window, &paint)
                                            : reinterpret_cast<HDC>(wParam);
        if (dc) app.paintWidget(window, dc, motion);
        if (message == WM_PAINT) EndPaint(window, &paint);
        return 0;
    }
    if (message == WM_ERASEBKGND) return TRUE;
    if (message == WM_GETDLGCODE && style == navStyle) {
        const auto* key = reinterpret_cast<const MSG*>(lParam);
        if (key && (key->wParam == VK_UP || key->wParam == VK_DOWN || key->wParam == VK_RETURN))
            return DLGC_WANTMESSAGE;
    }
    if (message == WM_KEYDOWN && style == navStyle) {
        const int position = GetDlgCtrlID(window) - navigationId;
        if (wParam == VK_DOWN || wParam == VK_UP || wParam == VK_RETURN) {
            const int step = wParam == VK_DOWN ? 1 : wParam == VK_UP ? -1 : 0;
            SendMessageW(app.window_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
            app.switchTab(static_cast<Tab>((position + step + tabCount) % tabCount), true);
            return 0;
        }
    }
    if (message == WM_LBUTTONDOWN && style == navStyle)
        SendMessageW(app.window_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
    if (message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
        TrackMouseEvent(&track);
    }
    const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
    switch (message) {
    case WM_MOUSEMOVE: case WM_MOUSELEAVE: case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_LBUTTONUP:
    case WM_ENABLE: case WM_SHOWWINDOW: case WM_KEYDOWN: case WM_KEYUP: case WM_CANCELMODE:
    case WM_CAPTURECHANGED: case BM_SETCHECK: case BM_SETSTATE: case CB_SHOWDROPDOWN:
        app.updateWidgetMotion(window, motion, message, lParam);
        InvalidateRect(window, nullptr, FALSE);
        break;
    case TBM_SETPOS: case TBM_SETPOSNOTIFY: case TBM_SETRANGE:
        if (style == sliderStyle) app.updateSliderPosition(window, false);
        break;
    case WM_SETTEXT: case WM_SETFOCUS: case WM_KILLFOCUS: case WM_UPDATEUISTATE:
    case WM_MOUSEWHEEL: case CB_SETCURSEL:
        InvalidateRect(window, nullptr, FALSE);
        break;
    default: break;
    }
    return result;
}

LRESULT CALLBACK App::pageProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                               UINT_PTR pageIndex, DWORD_PTR context) {
    auto& app = *reinterpret_cast<App*>(context);
    const auto tab = static_cast<Tab>(pageIndex);
    switch (message) {
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT paint{};
        const HDC dc = message == WM_PAINT ? BeginPaint(window, &paint)
                                            : reinterpret_cast<HDC>(wParam);
        if (dc) app.paintPage(tab, dc);
        if (message == WM_PAINT) EndPaint(window, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        const HWND lb = reinterpret_cast<HWND>(lParam);
        if (lb == app.macroList_ || lb == app.macroStepsList_) {
            const HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkColor(dc, app.theme_.card);
            SetTextColor(dc, app.theme_.text);
            SetDCBrushColor(dc, app.theme_.card);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        SetBkColor(reinterpret_cast<HDC>(wParam), app.theme_.fill);
        SetTextColor(reinterpret_cast<HDC>(wParam), app.theme_.text);
        return reinterpret_cast<LRESULT>(app.theme_.fillBrush);
    }
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
        TrackMouseEvent(&track);
        app.updateHoverHelp(window, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return DefSubclassProc(window, message, wParam, lParam);
    }
    case WM_MOUSELEAVE: {
        POINT cursor{};
        if (GetCursorPos(&cursor)) app.updateHoverHelp(nullptr, cursor);
        return DefSubclassProc(window, message, wParam, lParam);
    }
    case WM_ERASEBKGND:
        return TRUE;
    case WM_VSCROLL:
        app.scrollPage(tab, LOWORD(wParam));
        return 0;
    case WM_MOUSEWHEEL:
        app.scrollPage(tab, -1, -MulDiv(GET_WHEEL_DELTA_WPARAM(wParam), 90, WHEEL_DELTA));
        return 0;
    case WM_MEASUREITEM: {
        auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
        if (mis && mis->CtlID == macroListId) {
            mis->itemHeight = static_cast<UINT>(app.scale(44));
            return TRUE;
        }
        if (mis && mis->CtlID == macroStepsListId) {
            mis->itemHeight = static_cast<UINT>(app.scale(28));
            return TRUE;
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }
    case WM_DRAWITEM: {
        const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (dis && dis->CtlID == macroListId) {
            app.drawMacroListItem(*dis);
            return TRUE;
        }
        if (dis && dis->CtlID == macroStepsListId) {
            app.drawMacroStepItem(*dis);
            return TRUE;
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }
    case WM_COMMAND: case WM_HSCROLL:
        return SendMessageW(app.window_, message, wParam, lParam);
    default: return DefSubclassProc(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK App::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        app->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return app ? app->message(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT App::message(UINT messageId, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreated_ && messageId == taskbarCreated_) {
        trayAdded_ = false;
        if (!setupMode_) addTrayIcon();
        return 0;
    }
    switch (messageId) {
    case WM_CREATE:
        dpi_ = GetDpiForWindow(window_);
        QueryPerformanceFrequency(&animFrequency_);
        refreshAnimationInterval();
        if (demo_ && !SetPropW(window_, demoProperty, reinterpret_cast<HANDLE>(1))) return -1;
        deferredPages_ = startMinimized_ && !setupMode_ && (minimizeToTray_ || demo_);
        if (!deferredPages_ && !createPages()) return -1;
        return demo_ || SetPropW(window_, instanceProperty, reinterpret_cast<HANDLE>(1)) ? 0 : -1;
    case WM_SIZE:
        if (deferredPages_) return 0;
        if (wParam == SIZE_MINIMIZED) stopMacroRecording();
        trackOpening(wParam != SIZE_MINIMIZED && IsWindowVisible(window_));
        if (wParam != SIZE_MINIMIZED) {
            layout();
            recoverWindowPaint();
        }
        else {
            stepAnimations(0.0f, true);
            stopAnimTimer();
        }
        return 0;
    case WM_SHOWWINDOW:
        if (deferredPages_ && !wParam) return 0;
        if (!wParam) stopMacroRecording();
        trackOpening(wParam && !IsIconic(window_));
        if (!wParam) {
            stepAnimations(0.0f, true);
            stopAnimTimer();
        } else recoverWindowPaint();
        return DefWindowProcW(window_, messageId, wParam, lParam);
    case WM_ACTIVATE: case WM_ACTIVATEAPP: case WM_EXITSIZEMOVE:
        if ((messageId == WM_ACTIVATE && LOWORD(wParam) == WA_INACTIVE) ||
            (messageId == WM_ACTIVATEAPP && !wParam)) {
            stopMacroRecording();
            setHoverHelp(nullptr);
        }
        recoverWindowPaint();
        return DefWindowProcW(window_, messageId, wParam, lParam);
    case WM_WINDOWPOSCHANGED: {
        const LRESULT result = DefWindowProcW(window_, messageId, wParam, lParam);
        const auto& position = *reinterpret_cast<const WINDOWPOS*>(lParam);
        if (position.flags & (SWP_SHOWWINDOW | SWP_HIDEWINDOW))
            trackOpening(IsWindowVisible(window_) && !IsIconic(window_));
        if (!(position.flags & SWP_NOMOVE) &&
            MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST) != monitor_) {
            stopAnimTimer();
            refreshAnimationInterval();
        }
        if ((position.flags & (SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER)) !=
            (SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER) || (position.flags & SWP_SHOWWINDOW))
            recoverWindowPaint();
        ensureAnimTimer();
        return result;
    }
    case WM_DISPLAYCHANGE:
        if (!IsIconic(window_)) resizeWindowForMode(setupMode_);
        stopAnimTimer();
        refreshAnimationInterval();
        recoverWindowPaint();
        ensureAnimTimer();
        return 0;
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wParam);
        navPillReady_ = false;
        if (!deferredPages_) updateFonts();
        if (tooltip_) SendMessageW(tooltip_, TTM_SETMAXTIPWIDTH, 0, scale(320));
        const auto& rect = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window_, nullptr, rect.left, rect.top, rect.right - rect.left,
                     rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
        resizeWindowForMode(setupMode_);
        refreshTheme();
        layout();
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (wParam == SPI_SETWORKAREA && !IsIconic(window_)) resizeWindowForMode(setupMode_);
        readAnimationPreference();
        ensureAnimTimer();
        [[fallthrough]];
    case WM_THEMECHANGED: case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED: case WM_DWMCOMPOSITIONCHANGED:
        refreshTheme();
        return 0;
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT paint{};
        if (deferredPages_) return DefWindowProcW(window_, messageId, wParam, lParam);
        const HDC dc = messageId == WM_PAINT ? BeginPaint(window_, &paint)
                                              : reinterpret_cast<HDC>(wParam);
        if (dc) paintWindow(dc);
        if (messageId == WM_PAINT) EndPaint(window_, &paint);
        return 0;
    }
    case WM_ERASEBKGND:
        return TRUE;
    case WM_COMMAND:
        command(LOWORD(wParam), HIWORD(wParam), reinterpret_cast<HWND>(lParam));
        return 0;
    case WM_HSCROLL: {
        const HWND slider = reinterpret_cast<HWND>(lParam);
        if (!slider || syncing_ || !canEdit()) return 0;
        const WORD code = LOWORD(wParam);
        updateSliderPosition(slider, code == TB_THUMBTRACK || code == TB_THUMBPOSITION);
        const int position = static_cast<int>(SendMessageW(slider, TBM_GETPOS, 0, 0));
        if (slider == debounceSlider_) {
            draft_.debounceMs = position;
            setDebounceDraft(position);
        } else if (slider == ledBriSlider_) {
            draft_.ledBrightness = std::clamp(position, 1, 10);
            InvalidateRect(pages_[lightingTab].window, &pages_[lightingTab].ledBriValRect, FALSE);
        } else if (slider == ledSpdSlider_) {
            draft_.ledSpeed = std::clamp(position, 1, 10);
            InvalidateRect(pages_[lightingTab].window, &pages_[lightingTab].ledSpdValRect, FALSE);
        } else {
            for (int i = 0; i < draft_.count; ++i) {
                if (stages_[i].slider == slider) {
                    draft_.dpi[i] = mouse::snapDpi(position * mouse::dpiStep);
                    setStageValue(i, draft_.dpi[i]);
                    break;
                }
            }
        }
        updateDraftActions();
        return 0;
    }
    case WM_TIMER:
        if (wParam == releaseTimer && check_) {
            if (GetTickCount64() >= checkDeadline_) {
                KillTimer(window_, releaseTimer);
                check_.reset();
            } else if (check_->ready.load(std::memory_order_acquire)) {
                KillTimer(window_, releaseTimer);
                auto completed = std::move(check_);
                receiveRelease(std::move(completed->release));
            }
        }
        else if (wParam == trayRetryTimer && !trayAdded_) addTrayIcon();
        else if (wParam == batteryTimer) pollDevice();
        else if (wParam == animTimer) animateFrame();
        return 0;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMRESUMEAUTOMATIC && !setupMode_) {
            pollNeedsFullRead_ = true;
            pollDevice();
        }
        return TRUE;
    case workComplete: finish(); return 0;
    case activateInstance:
        if (exitPending_) return 0;
        if (wParam && !setupMode_) setupRequested_ = true;
        showWindow();
        return 0;
    case exitForUpdate:
        if (!dialogOpen_) command(exitTrayId, BN_CLICKED, nullptr);
        return 0;
    case trayMessage: {
        if (dialogOpen_ && !IsWindowEnabled(window_)) { showWindow(); return 0; }
        const UINT event = trayVersion4_ ? LOWORD(lParam) : static_cast<UINT>(lParam);
        if (event == NIN_SELECT || event == NIN_KEYSELECT || event == WM_LBUTTONDBLCLK ||
            (!trayVersion4_ && event == WM_LBUTTONUP)) showWindow();
        else if (event == WM_CONTEXTMENU || (!trayVersion4_ && event == WM_RBUTTONUP))
            openTrayMenu(trayVersion4_ ? POINT{GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam)} : POINT{-1, -1});
        return 0;
    }
    case WM_CLOSE:
        if (!setupMode_ && minimizeToTray_ && trayAdded_) ShowWindow(window_, SW_HIDE);
        else command(exitTrayId, BN_CLICKED, nullptr);
        return 0;
    case WM_DESTROY:
        stopMacroRecording();
        RemovePropW(window_, demo_ ? demoProperty : instanceProperty);
        KillTimer(window_, batteryTimer);
        KillTimer(window_, releaseTimer);
        stopAnimTimer();
        KillTimer(window_, trayRetryTimer);
        if (trayAdded_) Shell_NotifyIconW(NIM_DELETE, &tray_);
        if (tooltip_) DestroyWindow(tooltip_);
        if (iconSmall_) SendMessageW(window_, WM_SETICON, ICON_SMALL, 0);
        if (iconLarge_) SendMessageW(window_, WM_SETICON, ICON_BIG, 0);
        if (iconSmall_) DestroyIcon(iconSmall_);
        if (iconLarge_) DestroyIcon(iconLarge_);
        for (size_t i = 0; i < controlCount_; ++i)
            if (controls_[i]) SendMessageW(controls_[i], WM_SETFONT, 0, FALSE);
        if (editFont_) DeleteObject(editFont_);
        PostQuitMessage(0);
        return 0;
    default: return DefWindowProcW(window_, messageId, wParam, lParam);
    }
}

int App::createWindow() {
    INITCOMMONCONTROLSEX libraries{sizeof(libraries), ICC_BAR_CLASSES | ICC_WIN95_CLASSES};
    if (!InitCommonControlsEx(&libraries)) return 1;
    readPreferences();
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSEXW type{sizeof(type)};
    type.hInstance = instance_;
    type.lpfnWndProc = windowProc;
    type.lpszClassName = windowClass;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(1));
    type.hbrBackground = nullptr;
    if (!RegisterClassExW(&type)) return 2;
    const int initW = setupMode_ ? kSetupWinW : kMainWinW;
    const int initH = setupMode_ ? kSetupWinH : kMainWinH;
    const HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, windowClass, windowTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT,
        MulDiv(initW, static_cast<int>(GetDpiForSystem()), 96),
        MulDiv(initH, static_cast<int>(GetDpiForSystem()), 96), nullptr, nullptr, instance_, this);
    if (!window) return 3;
    SendMessageW(window_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
    resizeWindowForMode(setupMode_);
    return 0;
}

void App::dispatchMessage(MSG& message) {
    if (foregroundBusy() && message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST) return;
    if (!setupMode_ && message.message == WM_KEYDOWN && message.wParam == VK_TAB &&
        (GetKeyState(VK_CONTROL) & 0x8000)) {
        const int step = (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1;
        SendMessageW(window_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
        switchTab(static_cast<Tab>((selected_ + tabCount + step) % tabCount), true);
        return;
    }
    const HWND previous = GetFocus();
    if (!IsDialogMessageW(window_, &message)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    const HWND current = GetFocus();
    if (!setupMode_ && current && current != previous) revealFocus(current);
    if (setupRequested_ && !busy_ && !dialogOpen_ && !exitPending_) enterSetupMode();
}

int App::run(int show) {
    readAnimationPreference();
    GdiplusSession gdiplus;
    const int creation = createWindow();
    if (creation) return creation;
    if (!setupMode_) {
        addTrayIcon();
        startUpdateCheck();
    }
    // Explorer may not have created its notification area yet. The retry timer owns registration.
    const bool hideInTray = !setupMode_ && startMinimized_ && minimizeToTray_ && !demo_;
    if (hideInTray) SetWindowPos(window_, nullptr, 0, 0, 0, 0,
        SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    else ShowWindow(window_, startMinimized_ ? SW_SHOWNORMAL : show);
    if (!hideInTray && GetActiveWindow() == window_) SetFocus(setupMode_ ? setupBrowse_ : navigation_[selected_]);
    if (!setupMode_) {
        start(Job{Operation::refresh});
        schedulePoll();
    }
    MSG message{};
    int result{};
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) dispatchMessage(message);
    if (worker_) {
        WaitForSingleObject(worker_, INFINITE);
        CloseHandle(worker_);
        worker_ = nullptr;
    }
    if (IsWindow(window_)) DestroyWindow(window_);
    return result < 0 ? 4 : static_cast<int>(message.wParam);
}

bool App::testControlInput() {
    // The offscreen window exercises native capture without moving the desktop pointer.
    const auto mouseMessage = [this](HWND control, UINT type, WPARAM buttons, LPARAM point) {
        if (!PostMessageW(control, type, buttons, point)) return false;
        MSG message{};
        if (GetMessageW(&message, control, type, type) <= 0) return false;
        dispatchMessage(message);
        return true;
    };
    const auto click = [&](HWND button) {
        RECT rect{};
        GetClientRect(button, &rect);
        const LPARAM center = MAKELPARAM(rect.right / 2, rect.bottom / 2);
        return mouseMessage(button, WM_LBUTTONDOWN, MK_LBUTTON, center) &&
            mouseMessage(button, WM_LBUTTONUP, 0, center) && GetCapture() == nullptr;
    };
    const auto toggle = [&](HWND button, const bool& draftValue) {
        const bool expected = !draftValue;
        return click(button) && draftValue == expected &&
            Button_GetCheck(button) == (expected ? BST_CHECKED : BST_UNCHECKED);
    };
    const auto drag = [&](HWND slider, const int& value, int units = 1) {
        RECT thumb{}, channel{};
        SendMessageW(slider, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
        SendMessageW(slider, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&channel));
        const LONG x = (thumb.left + thumb.right) / 2, y = (thumb.top + thumb.bottom) / 2;
        const LONG end = x < (channel.left + channel.right) / 2 ? channel.right : channel.left;
        const LPARAM start = MAKELPARAM(x, y), finish = MAKELPARAM(end, y);
        const int before = value;
        if (!mouseMessage(slider, WM_LBUTTONDOWN, MK_LBUTTON, start)) return false;
        const auto* motion = findWidgetMotion(slider);
        const bool captured = GetCapture() == slider && motion && motion->sliderPressed;
        return mouseMessage(slider, WM_MOUSEMOVE, MK_LBUTTON, finish) &&
            mouseMessage(slider, WM_LBUTTONUP, 0, finish) && captured && GetCapture() == nullptr &&
            !motion->sliderPressed && value != before &&
            value == SendMessageW(slider, TBM_GETPOS, 0, 0) * units;
    };

    for (const bool animate : {false, true}) {
        animationsEnabled_ = animate;
        switchTab(sensorTab);
        if (!toggle(motion_, draft_.motionSync) || !toggle(angle_, draft_.angleSnap) ||
            !toggle(ripple_, draft_.rippleControl) || !toggle(motion_, draft_.motionSync) ||
            !toggle(motion_, draft_.motionSync)) return false;
        if (!drag(stages_[0].slider, draft_.dpi[0], mouse::dpiStep) ||
            !drag(stages_[1].slider, draft_.dpi[1], mouse::dpiStep)) return false;
        if (!click(navigation_[buttonsTab]) || selected_ != buttonsTab ||
            !drag(debounceSlider_, draft_.debounceMs)) return false;
        if (!click(navigation_[lightingTab]) || selected_ != lightingTab ||
            !click(ledModeSeg_[1]) || draft_.ledMode != 1 ||
            !drag(ledBriSlider_, draft_.ledBrightness) || !drag(ledSpdSlider_, draft_.ledSpeed)) return false;
    }
    return true;
}

int App::smokeTest(HINSTANCE instance) {
    GdiplusSession gdiplus;
    App app(instance, true, 0, false, true);
    if (app.createWindow()) return 40;
    app.start(Job{Operation::refresh});
    app.finish();
    const bool ready = app.loaded_ && app.deferredPages_ && !app.macrosReady_ && !app.navigation_[0];
    const bool created = app.ensurePages();
    if (created) {
        app.switchTab(macroTab);
        app.finish();
    }
    const bool ok = ready && created && app.macrosReady_ && IsWindowEnabled(app.macroNew_);
    DestroyWindow(app.window_);
    return ok ? 0 : 159;
}

int App::selfTest(HINSTANCE instance) {
    anim::Spring spring;
    spring.target = 1.0f;
    for (int i = 0; i < 120 && spring.active(); ++i) spring.step(1.0f / 60.0f);
    if (spring.active() || spring.value != 1.0f || spring.velocity != 0.0f) return 74;
    spring.target = -20.0f;
    for (int i = 0; i < 60 && spring.active(); ++i) {
        spring.step(1.0f);
        if (!std::isfinite(spring.value) || std::abs(spring.value) > 24.0f) return 75;
    }
    if (spring.active() || spring.value != -20.0f) return 75;
    spring.target = 5.0f;
    spring.step(0.008f);
    spring.snap(2.0f);
    if (spring.value != 2.0f || spring.target != 2.0f || spring.velocity != 0.0f ||
        spring.active() || spring.step(0.016f)) return 76;

    if (const int lockResult = testInstanceLock()) return lockResult;
    wchar_t eventName[64]{};
    formatMacroKeyName({true, mouse::macroActionMove, 0x80, 0x7F, 10, true}, eventName);
    if (wcscmp(eventName, L"Движение (-128, 127)") != 0) return 125;
    formatMacroKeyName({true, mouse::macroActionKey, 4}, eventName);
    if (wcscmp(eventName, L"Клавиша A") != 0) return 126;
    formatMacroKeyName({true, 0xFE, 0x07, 0xBF}, eventName);
    if (wcscmp(eventName, L"Код 0xBF07") != 0) return 127;
    if (!testInstanceActivation(instance)) return 73;
    GdiplusSession gdiplus;
    App app(instance, true, 0);
    app.animationsEnabled_ = false;
    if (app.createWindow()) return 40;
    const int result = [&]() {
        wchar_t title[96]{};
        GetWindowTextW(app.window_, title, static_cast<int>(std::size(title)));
        if (wcscmp(title, windowTitle) != 0) return 40;
        if (!(SendMessageW(app.window_, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) return 59;
        if (IsWindowEnabled(app.factoryReset_) || !IsWindowEnabled(app.uninstall_)) return 69;
        app.start(Job{Operation::refresh});
        app.finish();
        if (!app.loaded_ || !app.online_ || app.foregroundBusy() || app.macrosReady_) return 41;
        app.draft_.debounceMs = 3;
        app.online_ = false;
        app.updateEnabled();
        if (!IsWindowEnabled(app.cancelButton_) || IsWindowEnabled(app.applyButton_)) return 160;
        app.command(cancelChangesId, BN_CLICKED, app.cancelButton_);
        if (app.hasPendingChanges()) return 161;
        app.online_ = true;
        app.updateEnabled();
        if (!IsWindowEnabled(app.factoryReset_) || !IsWindowEnabled(app.uninstall_)) return 69;
        app.online_ = false;
        app.updateEnabled();
        if (IsWindowEnabled(app.factoryReset_) || !IsWindowEnabled(app.uninstall_)) return 69;
        app.online_ = true;
        app.updateEnabled();
        const auto initial = app.settings_;
        const auto idleActions = [&] {
            return !app.hasPendingChanges() && !IsWindowEnabled(app.applyButton_) &&
                !IsWindowEnabled(app.cancelButton_);
        };
        const auto noScroll = [&] {
            for (int i = 0; i < tabCount; ++i) {
                app.switchTab(static_cast<Tab>(i));
                if (app.busy_) app.finish();
                const auto& page = app.pages_[i];
                if (page.height > page.viewportHeight || (GetWindowLongPtrW(page.window, GWL_STYLE) & WS_VSCROLL))
                    return false;
            }
            return true;
        };
        if (!idleActions() || !noScroll() || !app.macrosReady_) return 85;
        app.switchTab(systemTab);
        const Page& system = app.pages_[systemTab];
        if (system.height > system.viewportHeight || system.cardCount != 11 ||
            system.cards[7].iconRes != iconPolling || system.cards[8].iconRes != iconDpiIndicator ||
            system.cards[9].iconRes != iconReset || system.cards[10].iconRes != iconTrash ||
            std::abs(system.cards[10].rect.top - system.cards[9].rect.bottom - app.scale(2)) > 1 ||
            system.technicalRect.top <= system.cards[10].rect.bottom) return 70;
        app.draft_.macros[0].present = true;
        strcpy_s(app.draft_.macros[0].name, "DPI");
        app.draft_.macros[5].present = true;
        strcpy_s(app.draft_.macros[5].name, "Existing");
        app.selectedMacro_ = 0;
        app.bindMacroToButton(0, 5, mouse::macroRepeatUntilRelease);
        if (app.selectedMacro_ != 5 || app.macroBoundButton(5) != 5 ||
            app.draft_.buttons[5].param1 != 5 || std::strcmp(app.draft_.macros[5].name, "DPI") != 0 ||
            std::strcmp(app.draft_.macros[0].name, "Existing") != 0) return 89;
        app.draft_ = initial;
        app.selectedMacro_ = -1;
        app.switchTab(sensorTab);

        for (int i = 0; i < 6; ++i) {
            SendMessageW(app.pollSeg_[i], BM_CLICK, 0, 0);
            if (app.draft_.pollingIndex != i || app.busy_) return 164;
        }
        app.resetDraft();
        const HWND dpiEdit = app.stages_[0].edit;
        MSG enter{};
        enter.hwnd = dpiEdit;
        enter.message = WM_KEYDOWN;
        enter.wParam = VK_RETURN;
        if (!(SendMessageW(dpiEdit, WM_GETDLGCODE, VK_RETURN, reinterpret_cast<LPARAM>(&enter)) &
              DLGC_WANTMESSAGE)) return 42;
        SetWindowTextW(dpiEdit, L"99999");
        SendMessageW(dpiEdit, WM_KEYDOWN, VK_RETURN, 0);
        if (app.busy_ || app.overlayVisible_ || app.settings_ != initial ||
            app.draft_.dpi[0] != mouse::maxDpi || !IsWindowEnabled(app.applyButton_) ||
            !IsWindowEnabled(app.cancelButton_)) return 43;
        SetWindowTextW(dpiEdit, L"5x");
        app.command(editId, EN_KILLFOCUS, dpiEdit);
        if (app.busy_ || app.stageValue(0) != mouse::maxDpi) return 46;
        SendMessageW(app.cancelButton_, BM_CLICK, 0, 0);
        if (!idleActions() || app.busy_ || app.stageValue(0) != initial.dpi[0]) return 44;

        SetWindowTextW(dpiEdit, L"16001");
        SendMessageW(dpiEdit, WM_KEYDOWN, VK_RETURN, 0);
        SetWindowTextW(app.debounceEdit_, L"100");
        app.command(debounceEditId, EN_KILLFOCUS, app.debounceEdit_);
        if (app.busy_ || app.draft_.debounceMs != mouse::maxDebounce) return 47;
        SendMessageW(app.debounceSlider_, TBM_SETPOS, TRUE, 7);
        app.message(WM_HSCROLL, TB_THUMBTRACK, reinterpret_cast<LPARAM>(app.debounceSlider_));
        if (app.foregroundBusy() || app.debounceEditValue() != 7) return 48;
        app.message(WM_HSCROLL, TB_ENDTRACK, reinterpret_cast<LPARAM>(app.debounceSlider_));
        app.command(addId, BN_CLICKED, app.addStage_);
        app.command(addId, BN_CLICKED, app.addStage_);
        if (app.draft_.count != mouse::maxEnabledStages || !noScroll()) return 85;
        app.command(removeId + 4, BN_CLICKED, app.stages_[4].remove);
        app.command(pollSegId + 5, BN_CLICKED, app.pollSeg_[5]);
        if (!mouse::cordedMode(app.draft_.pollingIndex)) return 52;
        for (const HWND segment : app.sensorSeg_)
            if (IsWindowEnabled(segment) || (GetWindowLongPtrW(segment, GWL_STYLE) & WS_VISIBLE)) return 52;
        app.command(ledModeSegId + 2, BN_CLICKED, app.ledModeSeg_[2]);
        if (!IsWindowEnabled(app.ledBriSlider_) || !IsWindowEnabled(app.ledSpdSlider_) ||
            !IsWindowEnabled(app.ledColorBtn_)) return 86;
        SendMessageW(app.ledBriSlider_, TBM_SETPOS, TRUE, 3);
        app.message(WM_HSCROLL, TB_THUMBTRACK, reinterpret_cast<LPARAM>(app.ledBriSlider_));
        SendMessageW(app.lightsTimerCombo_, CB_SETCURSEL, std::size(mouse::lightsPresets) - 1, 0);
        app.command(sleepId, CBN_SELCHANGE, app.lightsTimerCombo_);
        Button_SetCheck(app.peakEnabled_, BST_UNCHECKED);
        app.command(peakEnableId, BN_CLICKED, app.peakEnabled_);
        if (IsWindowEnabled(app.peakTimerCombo_) || app.settings_ != initial || app.busy_ ||
            app.overlayVisible_ || app.draft_.lightsUnits != 240) return 54;
        const auto desired = app.draft_;
        app.start(Job{Operation::battery});
        app.finish();
        if (app.settings_ != initial || app.draft_ != desired || app.job_.image != mouse::demoImage()) return 87;
        app.switchTab(sensorTab);
        SendMessageW(app.applyButton_, BM_CLICK, 0, 0);
        if (!app.foregroundBusy() || !app.overlayVisible_ || app.job_.operation != Operation::applyBatch ||
            SendMessageW(app.overlay_, WM_NCHITTEST, 0, 0) != HTCLIENT) return 45;
        app.command(navigationId + static_cast<int>(buttonsTab), BN_CLICKED, app.navigation_[buttonsTab]);
        if (app.selected_ != sensorTab) return 44;
        app.finish();
        if (!idleActions() || app.settings_ != desired || app.overlayVisible_ ||
            mouse::decode(app.job_.image) != desired) return 49;

        SendMessageW(app.navigation_[sensorTab], WM_KEYDOWN, VK_DOWN, 0);
        if (app.selected_ != buttonsTab ||
            (SendMessageW(app.navigation_[buttonsTab], WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) return 59;
        const HWND focusBeforeClick = GetFocus();
        SendMessageW(app.clickPad_, WM_LBUTTONDOWN, MK_LBUTTON, 0);
        Sleep(1);
        SendMessageW(app.clickPad_, WM_LBUTTONDOWN, MK_LBUTTON, 0);
        SendMessageW(app.clickPad_, WM_RBUTTONDBLCLK, MK_RBUTTON, 0);
        SendMessageW(app.clickPad_, WM_MBUTTONDBLCLK, MK_MBUTTON, 0);
        if (app.clickStats_[0].count != 2 || !app.clickStats_[0].minMs ||
            app.clickStats_[1].count != 1 || app.clickStats_[2].count != 1 ||
            GetFocus() != focusBeforeClick || (GetWindowLongPtrW(app.clickPad_, GWL_STYLE) & WS_TABSTOP) ||
            app.busy_) return 60;
        app.command(clickResetId, BN_CLICKED, app.clickReset_);
        if (std::ranges::any_of(app.clickStats_, [](const ClickStats& stats) {
                return stats.count || stats.lastQpc || stats.minMs.has_value();
            }) || app.busy_) return 60;
        app.switchTab(sensorTab);

        SetWindowTextW(dpiEdit, L"400");
        app.start(Job{Operation::battery});
        app.command(presetTrayId + 3, BN_CLICKED, nullptr);
        if (!app.pending_ || !app.foregroundBusy()) return 50;
        app.finish();
        app.finish();
        for (const int index : {5, 3}) {
            app.command(rateTrayId + index, BN_CLICKED, nullptr);
            app.finish();
            if (app.settings_.pollingIndex != index || app.draft_.pollingIndex != index ||
                app.draft_.dpi[0] != 400) return 114;
        }
        if (app.settings_.debounceMs != 12 || app.draft_.debounceMs != 12 ||
            app.draft_.dpi[0] != 400 || app.foregroundBusy()) return 51;
        SendMessageW(app.cancelButton_, BM_CLICK, 0, 0);
        if (SendMessageW(app.lightsTimerCombo_, CB_GETCURSEL, 0, 0) !=
            static_cast<LRESULT>(std::size(mouse::lightsPresets) - 1)) return 53;
        app.start(Job{Operation::setting, mouse::lightsDormancy, 246});
        app.finish();
        if (SendMessageW(app.lightsTimerCombo_, CB_GETCOUNT, 0, 0) !=
                static_cast<LRESULT>(std::size(mouse::lightsPresets) + 1) ||
            SendMessageW(app.peakTimerCombo_, CB_GETCOUNT, 0, 0) !=
                static_cast<LRESULT>(std::size(mouse::peakPresets)) ||
            IsWindowEnabled(app.peakTimerCombo_)) return 53;
        if (IsWindowEnabled(app.peakTimerCombo_) || app.settings_.lightsUnits != 246) return 54;

        app.command(dpiTrayId + app.settings_.count, BN_CLICKED, nullptr);
        if (app.busy_) return 56;
        app.start(Job{Operation::battery});
        app.command(dpiTrayId + 3, BN_CLICKED, nullptr);
        if (!app.pending_ || app.pending_->address != mouse::activeStage) return 56;
        app.finish();
        app.finish();
        if (app.settings_.active != 3 || Button_GetCheck(app.stages_[3].radio) != BST_CHECKED ||
            app.pollInterval_ != onlinePollMs) return 56;
        app.command(dpiTrayId + 3, BN_CLICKED, nullptr);
        if (app.busy_) return 56;
        app.message(WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
        if (!app.busy_ || !app.job_.forceFullRead) return 56;
        app.finish();
        if (!app.job_.successful || !app.job_.fullImage) return 56;

        app.start(Job{Operation::factoryReset});
        app.finish();
        const auto defaults = mouse::demoImage();
        const auto settings = mouse::decode(defaults);
        if (!app.job_.successful || !app.job_.fullImage || app.job_.image != defaults ||
            app.stageValue(0) != settings.dpi[0] || app.debounceEditValue() != settings.debounceMs ||
            Button_GetCheck(app.pollSeg_[settings.pollingIndex]) != BST_CHECKED) return 71;

        SetWindowPos(app.window_, nullptr, -10000, -10000, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        const auto paintsContent = [](HWND child) {
            RECT bounds{};
            GetClientRect(child, &bounds);
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(info.bmiHeader);
            info.bmiHeader.biWidth = bounds.right;
            info.bmiHeader.biHeight = -bounds.bottom;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            HDC dc = CreateCompatibleDC(nullptr);
            if (!dc) return false;
            void* data{};
            const HBITMAP image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
            const HGDIOBJ previous = image ? SelectObject(dc, image) : nullptr;
            bool painted = false;
            if (previous && previous != HGDI_ERROR) {
                SendMessageW(child, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
                GdiFlush();
                const auto* pixels = static_cast<const DWORD*>(data);
                const auto count = static_cast<size_t>(bounds.right) * bounds.bottom;
                painted = count && std::any_of(pixels + 1, pixels + count, [first = pixels[0]](DWORD pixel) {
                    return (pixel >> 24) > 160 && pixel != first;
                });
                SelectObject(dc, previous);
            }
            if (image) DeleteObject(image);
            DeleteDC(dc);
            return painted;
        };
        const auto controlsSurvived = [&] {
            for (const HWND child : {app.addStage_, app.pollSeg_[0], app.lodSeg_[0], app.sensorSeg_[0],
                                     app.stages_[0].radio, app.stages_[0].slider, dpiEdit, app.stages_[0].remove})
                if (!IsWindowVisible(child) || !(GetWindowLongPtrW(child, GWL_STYLE) & WS_CLIPSIBLINGS))
                    return false;
            return !app.overlayVisible_ && !(GetWindowLongPtrW(app.overlay_, GWL_STYLE) & WS_VISIBLE) &&
                paintsContent(app.pollSeg_[0]) && paintsContent(dpiEdit) && paintsContent(app.stages_[0].remove);
        };
        ShowWindow(app.overlay_, SW_SHOWNA);
        SendMessageW(app.window_, WM_ACTIVATE, WA_INACTIVE, 0);
        if (!controlsSurvived()) return 88;
        RECT resized{-10000, -10000, -8850, -9110};
        ShowWindow(app.overlay_, SW_SHOWNA);
        app.message(WM_DPICHANGED, MAKEWPARAM(120, 120), reinterpret_cast<LPARAM>(&resized));
        const int maxW = GetSystemMetrics(SM_CXMAXTRACK);
        const int maxH = GetSystemMetrics(SM_CYMAXTRACK);
        const int expectedW = maxW > 0 ? std::min(1150, maxW) : 1150;
        const int expectedH = maxH > 0 ? std::min(890, maxH) : 890;
        if (!controlsSurvived() || (expectedW == 1150 && expectedH == 890 && !noScroll())) return 89;
        RECT actual{};
        GetWindowRect(app.window_, &actual);
        ICONINFO image{};
        if (app.dpi_ != 120 || actual.right - actual.left != expectedW || actual.bottom - actual.top != expectedH ||
            !GetIconInfo(app.iconSmall_, &image)) return 57;
        BITMAP bitmap{};
        const bool gotBitmap = GetObjectW(image.hbmColor, sizeof(bitmap), &bitmap) == sizeof(bitmap);
        if (image.hbmColor) DeleteObject(image.hbmColor);
        if (image.hbmMask) DeleteObject(image.hbmMask);
        if (!gotBitmap || bitmap.bmWidth != 20) return 57;
        if (!app.opens_ || !app.counted_) return 115;
        const DWORD beforeMinimize = app.opens_;
        ShowWindow(app.window_, SW_SHOWMINNOACTIVE);
        if (app.counted_) return 116;
        ShowWindow(app.window_, SW_SHOWNOACTIVATE);
        if (!app.counted_ || app.opens_ != beforeMinimize + 1) return 117;
        if (app.minimizeToTray_ || app.autoStart_ || !app.checkUpdates_ || IsWindowEnabled(app.lowBattery_))
            return 102;
        SendMessageW(app.autostart_, BM_CLICK, 0, 0);
        if (!app.autoStart_ || !app.minimizeToTray_ || !IsWindowEnabled(app.lowBattery_)) return 103;
        SendMessageW(app.lowBattery_, BM_CLICK, 0, 0);
        SendMessageW(app.minimize_, BM_CLICK, 0, 0);
        if (app.autoStart_ || app.minimizeToTray_ || !app.lowAlert_ || IsWindowEnabled(app.lowBattery_))
            return 104;
        if (shouldNotify(-1, false) || !shouldNotify(0, false) || !shouldNotify(14, false) ||
            shouldNotify(15, false) || shouldNotify(14, true)) return 105;
        app.warned_ = true;
        app.percent_ = 20;
        app.updateBatteryAlert();
        if (!app.warned_) return 106;
        app.percent_ = 21;
        app.updateBatteryAlert();
        if (app.warned_) return 107;

        const int initialViewport = app.pages_[app.selected_].viewportHeight;
        app.opens_ = 0;
        for (DWORD i = 1; i <= 5; ++i) {
            ShowWindow(app.window_, SW_HIDE);
            ShowWindow(app.window_, SW_SHOWNA);
            ShowWindow(app.window_, SW_SHOWNA);
            if (app.opens_ != i || !!IsWindowVisible(app.star_) != (i == 5)) return 108;
        }
        RECT brandRect{};
        GetWindowRect(app.github_, &brandRect);
        MapWindowPoints(nullptr, app.window_, reinterpret_cast<POINT*>(&brandRect), 2);
        for (const int offset : {-8, 8}) {
            POINT pt{app.scale(60), (app.footerRect_.top + app.footerRect_.bottom) / 2 + app.scale(offset)};
            if (!PtInRect(&brandRect, pt) || ChildWindowFromPointEx(app.window_, pt, CWP_SKIPINVISIBLE) != app.github_)
                return 122;
        }
        const auto* brandMotion = app.findWidgetMotion(app.github_);
        SendMessageW(app.github_, WM_MOUSEMOVE, 0, MAKELPARAM(12, 12));
        if (!brandMotion || brandMotion->hover.target != 1.0f) return 123;
        SendMessageW(app.github_, WM_MOUSELEAVE, 0, 0);
        if (brandMotion->hover.target != 0.0f) return 124;
        RECT starRect{}, menuRect{};
        GetWindowRect(app.star_, &starRect);
        GetWindowRect(app.starMenu_, &menuRect);
        MapWindowPoints(nullptr, app.window_, reinterpret_cast<POINT*>(&starRect), 2);
        MapWindowPoints(nullptr, app.window_, reinterpret_cast<POINT*>(&menuRect), 2);
        if (!IsWindowVisible(app.starMenu_) || starRect.right > menuRect.left ||
            menuRect.right > app.footerRect_.left || starRect.bottom > app.footerRect_.top ||
            app.pages_[app.selected_].viewportHeight != initialViewport) return 121;
        if (!guide::selfTest(app.window_) || !IsWindowEnabled(app.window_) || app.starDone_) return 128;
        if (IsWindowVisible(app.upgrade_) || IsWindowVisible(app.defer_)) return 118;
        const updates::Release newer{L"v1.2.0", L""};
        app.receiveRelease(newer);
        if (IsWindowVisible(app.star_) || !IsWindowVisible(app.upgrade_) ||
            !IsWindowVisible(app.defer_)) return 109;
        RECT updateRect{};
        GetWindowRect(app.upgrade_, &updateRect);
        MapWindowPoints(nullptr, app.window_, reinterpret_cast<POINT*>(&updateRect), 2);
        if (updateRect.left != app.footerRect_.left + app.scale(20) ||
            updateRect.top < app.footerRect_.top || updateRect.bottom > app.footerRect_.bottom) return 119;
        SendMessageW(app.defer_, BM_CLICK, 0, 0);
        app.receiveRelease(newer);
        if (app.dismissed_ != newer.tag || !IsWindowVisible(app.upgrade_) ||
            !IsWindowVisible(app.star_) || IsWindowVisible(app.defer_)) return 110;
        app.starChoice(false);
        if (app.opens_ || app.starDone_ || IsWindowVisible(app.star_) || IsWindowVisible(app.starMenu_)) return 111;
        app.opens_ = 4;
        app.trackOpening(false);
        app.trackOpening(true);
        app.starChoice(true);
        app.trackOpening(false);
        app.trackOpening(true);
        if (!app.starDone_ || app.opens_ != 5 || IsWindowVisible(app.star_)) return 112;
        app.receiveRelease({L"v1.3.0", L""});
        if (!IsWindowVisible(app.upgrade_) || !IsWindowVisible(app.defer_)) return 113;
        app.release_ = {};
        app.layout();
        if (IsWindowVisible(app.upgrade_) || IsWindowVisible(app.defer_)) return 120;
        if (app.taskbarCreated_) app.message(app.taskbarCreated_, 0, 0);
        if (app.trayAdded_ || existingWindow() == app.window_) return 58;
        app.enterSetupMode();
        if (!app.setupMode_ || app.pollInterval_ || Button_GetCheck(app.setupAutoStart_) != BST_UNCHECKED ||
            IsWindowVisible(app.github_) || IsWindowVisible(app.cancelButton_) || IsWindowVisible(app.applyButton_) ||
            GetNextDlgTabItem(app.setupPage_, app.setupBrowse_, FALSE) != app.setupAutoStart_) return 58;
        app.command(setupSkipId, BN_CLICKED, app.setupSkip_);
        app.finish();
        if (app.setupMode_ || app.autoStart_ || !app.loaded_) return 58;
        if (app.hasActiveAnimations() || app.animTimerRunning_ ||
            app.navPillTop_.value != app.navPillTop_.target || app.helpAlpha_.active()) return 77;

        // Verify the live timer and hit testing with an offscreen demo window.
        SetWindowPos(app.window_, nullptr, -10000, -10000, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        app.animationsEnabled_ = true;
        const HWND activePoll = app.pollSeg_[app.settings_.pollingIndex];
        Button_SetCheck(activePoll, BST_UNCHECKED);
        Button_SetCheck(app.pollSeg_[5], BST_CHECKED);
        app.updateSegments(false);
        const auto& poll = app.segments_[0];
        if (!poll.left.active() || !poll.right.active() ||
            poll.right.target - poll.left.target <= poll.right.value - poll.left.value) return 83;
        app.updateSegments(true);
        if (poll.left.active() || poll.right.active()) return 83;

        auto& slider = *app.findWidgetMotion(app.stages_[0].slider);
        SendMessageW(app.stages_[0].slider, TBM_SETPOS, TRUE, mouse::maxDpi / mouse::dpiStep);
        if (!slider.sliderPosition.active()) return 84;
        app.updateSliderPosition(app.stages_[0].slider, true);
        if (slider.sliderPosition.active() || slider.sliderPosition.value != 1.0f) return 84;

        app.switchTab(buttonsTab);
        if (!app.hasActiveAnimations() || !app.animTimerRunning_ || !app.navPillTop_.active()) return 78;
        app.recordClick(1, {12, 14});
        if (app.clickWaves_[0].remaining <= 0.0f || app.clickWaves_[0].point.x != 12) return 79;
        app.job_.operation = Operation::refresh;
        app.busy_ = true;
        app.updateOverlay();
        app.stepAnimations(0.033f);
        BYTE overlayOpacity{};
        DWORD layerFlags{};
        if (!app.overlayVisible_ || app.spinnerAngle_ <= 0.0f || app.refreshAngle_ <= 0.0f ||
            !GetLayeredWindowAttributes(app.overlay_, nullptr, &overlayOpacity, &layerFlags) ||
            !(layerFlags & LWA_ALPHA) || !overlayOpacity ||
            SendMessageW(app.overlay_, WM_NCHITTEST, 0, 0) != HTCLIENT) return 80;
        app.busy_ = false;
        app.updateOverlay();
        if (!app.overlayVisible_ || SendMessageW(app.overlay_, WM_NCHITTEST, 0, 0) != HTTRANSPARENT)
            return 81;
        for (int i = 0; i < 120 && app.hasActiveAnimations(); ++i) app.stepAnimations(1.0f / 60.0f);
        app.ensureAnimTimer();
        if (app.hasActiveAnimations() || app.animTimerRunning_ || app.overlayVisible_ ||
            app.refreshAngle_ != 0.0f) return 82;
        if (!app.testControlInput()) return 88;
        if (!app.tooltip_ || SendMessageW(app.tooltip_, WM_NCHITTEST, 0, 0) != HTTRANSPARENT ||
            SendMessageW(app.tooltip_, WM_MOUSEACTIVATE, reinterpret_cast<WPARAM>(app.window_),
                         MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)) != MA_NOACTIVATE) return 89;
        app.resetDraft();
        app.draft_.debounceMs = app.settings_.debounceMs == 1 ? 2 : 1;
        app.start(Job{Operation::battery});
        app.command(applyChangesId, BN_CLICKED, app.applyButton_);
        if (!app.pending_) return 156;
        app.message(WM_CLOSE, 0, 0);
        app.finish();
        if (!app.busy_ || !app.exitPending_ || app.job_.operation != Operation::applyBatch) return 157;
        app.finish();
        if (IsWindow(app.window_) || !app.job_.successful || app.hasPendingChanges()) return 158;
        return 0;
    }();
    if (app.worker_) app.finish();
    if (IsWindow(app.window_)) DestroyWindow(app.window_);
    return result;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int show) {
    const install::LaunchArgs args = install::parseCommandLine(commandLine);
    if (args.selfTest) {
#ifndef ARDOR_FULL_TESTS
        return App::smokeTest(instance);
#else
        if (!updates::selfTest()) return 101;
        if (const int installResult = install::selfTest()) return installResult;
        if (const int protocolResult = mouse::selfTest()) return protocolResult;
        return App::selfTest(instance);
#endif
    }
    if (args.checkHid) {
        mouse::Device device(false, true);
        Job check{Operation::refresh};
        device.run(check);
        if (check.successful && check.hasImage) return 0;
        if (check.successful && !check.online) return 21;
        return check.statusKnown ? 22 : 20;
    }
    InstanceLock lock(args.demo ? nullptr : instanceMutex);
    if (!args.demo) {
        if (!install::waitForPreviousProcess(args.waitPid)) return 5;
        const bool checkUpdate = !args.waitPid && !args.forceSetup && !args.minimized;
        InstanceLock startup(checkUpdate ? startupMutex : nullptr);
        StartupUpdate update;
        if (checkUpdate) {
            if (startup.acquire(15000) != WAIT_OBJECT_0) {
                MessageBoxW(nullptr, L"Дождитесь завершения запуска другой сборки.",
                            ARDOR_WIDE_BUILD_LABEL, MB_OK | MB_ICONWARNING);
                return 8;
            }
            update = planStartupUpdate();
            if (update.forwarded) return 0;
            if (!update.error.empty()) {
                MessageBoxW(nullptr, update.error.c_str(), ARDOR_WIDE_BUILD_LABEL, MB_OK | MB_ICONWARNING);
                return 8;
            }
        }
        constexpr ULONGLONG activationTimeoutMs = 3000;
        const ULONGLONG deadline = GetTickCount64() + activationTimeoutMs;
        DWORD state;
        for (;;) {
            state = lock.acquire();
            if (state != WAIT_TIMEOUT) break;
            if (args.minimized || activateExisting(args.forceSetup)) return 0;
            if (GetTickCount64() >= deadline) {
                MessageBoxW(nullptr, L"Драйвер уже запущен.", L"Ardor Phantom Pro Nordic",
                            MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            Sleep(50);
        }
        if (state != WAIT_OBJECT_0) return 6;
        // Builds predating the mutex can still be running under the same window class.
        if (args.minimized ? existingWindow() != nullptr : activateExisting(args.forceSetup)) return 0;
        if (!update.target.empty()) {
            const auto result = install::updateInstalledExecutable(update.target);
            if (result.ok) return 0;
            MessageBoxW(nullptr, result.error.c_str(), ARDOR_WIDE_BUILD_LABEL, MB_OK | MB_ICONWARNING);
            return 8;
        }
        if (args.waitPid) install::cleanupOldCopy(args.deleteOldExe);
        if (!install::syncAutoStart())
            MessageBoxW(nullptr, L"Не удалось обновить путь автозапуска Windows.",
                        L"Ardor Phantom Pro Nordic", MB_OK | MB_ICONWARNING);
    }
    const bool showSetup = args.forceSetup || (!args.demo && !args.minimized && install::needsFirstRunSetup());
    App app(instance, args.demo, args.forcedTheme, showSetup, args.minimized);
    const int result = app.run(show);
    if (result) MessageBoxW(nullptr, L"Не удалось запустить приложение.", L"Ardor Phantom PRO",
                            MB_OK | MB_ICONERROR);
    return result;
}
