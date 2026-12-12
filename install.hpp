#pragma once

#include <windows.h>
#include <optional>
#include <string>

namespace install {

struct LaunchArgs {
    bool selfTest{};
    bool checkHid{};
    bool demo{};
    int forcedTheme{-1}; // -1 auto, 0 light, 1 dark
    bool minimized{};
    bool forceSetup{};
    DWORD waitPid{};
    std::wstring deleteOldExe{};
};

struct InstallOptions {
    std::wstring targetDir;
    bool autoStart{true};
    bool startMenuShortcut{true};
    bool keepCurrentLocation{};
};

struct InstallResult {
    bool ok{};
    bool relaunched{};
    std::wstring installedExe;
    std::wstring error, warning;
};

struct UninstallResult {
    bool ok{};
    std::wstring error;
};

LaunchArgs parseCommandLine(PCWSTR commandLine);
bool waitForPreviousProcess(DWORD pid);
void cleanupOldCopy(const std::wstring& oldExePath);

std::wstring currentExePath();
std::wstring defaultInstallDir();
std::wstring setupInstallDir();
bool pathsEqual(const std::wstring& a, const std::wstring& b);
std::optional<DWORD> applicationBuild(const std::wstring& exe);
std::wstring installedExecutable(const std::wstring& runningExe);
InstallResult updateInstalledExecutable(const std::wstring& exe);
bool launchInstalledExecutable(const std::wstring& exe);

bool needsFirstRunSetup();

bool isAutoStartEnabled();
bool setAutoStart(bool enabled, const std::wstring& exePath);
bool syncAutoStart();

bool pickInstallFolder(HWND owner, const std::wstring& initialDir, std::wstring& outDir);
InstallResult performInstall(const InstallOptions& opts);
UninstallResult performUninstall(DWORD waitPid, const std::wstring& exePath);
int selfTest();

} // namespace install
