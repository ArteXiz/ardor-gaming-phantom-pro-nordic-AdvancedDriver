#include "install.hpp"
#include "build_number.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <string_view>
#include <vector>

namespace install {
namespace {

using Microsoft::WRL::ComPtr;

constexpr wchar_t productKey[] = L"Software\\ArdorPhantomPro";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t productName[] = L"ArdorPhantomPro";
constexpr wchar_t exeName[] = L"ArdorPhantomPro.exe";
constexpr wchar_t shortcutName[] = L"Ardor Phantom Pro Nordic.lnk";

class Handle {
public:
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() { if (valid()) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    bool valid() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return value_; }

private:
    HANDLE value_;
};

class ComApartment {
public:
    ComApartment() = default;
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;
    ~ComApartment() {
        if (SUCCEEDED(status_)) CoUninitialize();
    }

    bool usable() const { return SUCCEEDED(status_) || status_ == RPC_E_CHANGED_MODE; }

private:
    HRESULT status_ = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
};

std::wstring fullPath(const std::wstring& path) {
    if (path.empty() || path.find(L'\0') != std::wstring::npos) return {};
    const DWORD required = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!required) return {};
    std::wstring result(required, L'\0');
    const DWORD written = GetFullPathNameW(path.c_str(), required, result.data(), nullptr);
    if (!written || written >= required) return {};
    result.resize(written);
    for (wchar_t& ch : result) {
        if (ch == L'/') ch = L'\\';
    }
    const auto rootLength = std::filesystem::path(result).root_path().native().size();
    while (result.size() > rootLength && result.back() == L'\\') result.pop_back();
    return result;
}

bool ordinalEqual(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

std::wstring joinPath(const std::wstring& dir, PCWSTR name) {
    return (std::filesystem::path(dir) / name).native();
}

std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    const HRESULT status = SHGetKnownFolderPath(id, 0, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
    return SUCCEEDED(status) && path ? path.get() : L"";
}

bool isDirectory(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// File IDs detect hard links and alternate names for the running image.
bool fileInfo(const std::wstring& path, BY_HANDLE_FILE_INFORMATION& info) {
    const HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const BOOL ok = GetFileInformationByHandle(file, &info);
    CloseHandle(file);
    return ok != FALSE;
}

bool sameFile(const BY_HANDLE_FILE_INFORMATION& a, const BY_HANDLE_FILE_INFORMATION& b) {
    return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
           a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
}

bool sameContents(HANDLE first, HANDLE second) {
    std::array<BYTE, 16384> a{}, b{};
    DWORD aSize{}, bSize{};
    do {
        if (!ReadFile(first, a.data(), static_cast<DWORD>(a.size()), &aSize, nullptr) ||
            !ReadFile(second, b.data(), static_cast<DWORD>(b.size()), &bSize, nullptr) ||
            aSize != bSize || std::memcmp(a.data(), b.data(), aSize) != 0) return false;
    } while (aSize);
    return true;
}

DWORD parsePid(std::wstring_view value) {
    DWORD pid = 0;
    for (const wchar_t ch : value) {
        if (ch < L'0' || ch > L'9') return 0;
        const auto digit = static_cast<DWORD>(ch - L'0');
        if (pid > ((std::numeric_limits<DWORD>::max)() - digit) / 10) return 0;
        pid = pid * 10 + digit;
    }
    return pid;
}

LSTATUS writeString(HKEY key, PCWSTR name, const std::wstring& value) {
    const auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes);
}

std::wstring readString(PCWSTR key, PCWSTR name) {
    DWORD bytes{};
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS ||
        bytes < sizeof(wchar_t) || bytes > 32768 * sizeof(wchar_t) || bytes % sizeof(wchar_t)) return {};
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) != ERROR_SUCCESS)
        return {};
    value.resize(wcslen(value.c_str()));
    return value;
}

std::wstring autoStartPath(PCWSTR command) {
    if (!command || !*command) return {};
    int count{};
    const std::unique_ptr<PWSTR, decltype(&LocalFree)> tokens(CommandLineToArgvW(command, &count), LocalFree);
    if (!tokens || count != 2 || std::wstring_view(tokens.get()[1]) != L"--minimized" ||
        !std::filesystem::path(tokens.get()[0]).is_absolute()) return {};
    return tokens.get()[0];
}

bool autoStartNeedsRepair(DWORD attributes, DWORD error) {
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

LSTATUS saveSetupState(const std::wstring& dir, const std::wstring& exe) {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, productKey, 0, nullptr, 0,
                                     KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) return status;
    status = writeString(key, L"InstallDir", dir);
    if (status == ERROR_SUCCESS) status = writeString(key, L"InstallExe", exe);
    if (status == ERROR_SUCCESS) {
        const DWORD done = 1;
        status = RegSetValueExW(key, L"SetupDone", 0, REG_DWORD,
                                reinterpret_cast<const BYTE*>(&done), sizeof(done));
    }
    RegCloseKey(key);
    return status;
}

LSTATUS writeAutoStartCommand(const std::wstring& command) {
    HKEY key = nullptr;
    if (command.empty()) {
        const LSTATUS opened = RegOpenKeyExW(HKEY_CURRENT_USER, runKey, 0, KEY_SET_VALUE, &key);
        if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) return ERROR_SUCCESS;
        if (opened != ERROR_SUCCESS) return opened;
        const LSTATUS status = RegDeleteValueW(key, productName);
        RegCloseKey(key);
        return status == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : status;
    }
    // The Windows Run key documents a 260-character command-line limit.
    if (command.size() >= MAX_PATH) return ERROR_FILENAME_EXCED_RANGE;
    const LSTATUS opened = RegCreateKeyExW(HKEY_CURRENT_USER, runKey, 0, nullptr, 0,
                                           KEY_SET_VALUE, nullptr, &key, nullptr);
    if (opened != ERROR_SUCCESS) return opened;
    const LSTATUS status = writeString(key, productName, command);
    RegCloseKey(key);
    return status;
}

LSTATUS updateAutoStart(bool enabled, const std::wstring& exePath) {
    if (!enabled) return writeAutoStartCommand({});
    if (exePath.empty() || exePath.find(L'"') != std::wstring::npos ||
        exePath.find(L'\0') != std::wstring::npos) return ERROR_INVALID_NAME;
    return writeAutoStartCommand(L"\"" + exePath + L"\" --minimized");
}

std::wstring shortcutPath() {
    const auto programs = knownFolder(FOLDERID_Programs);
    return programs.empty() ? std::wstring{} : joinPath(programs, shortcutName);
}

bool configureShortcut(bool enabled, const std::wstring& exe, const std::wstring& dir) {
    const auto path = shortcutPath();
    if (path.empty()) return false;
    if (!enabled) return DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND ||
        GetLastError() == ERROR_PATH_NOT_FOUND;
    const ComApartment apartment;
    if (!apartment.usable()) return false;
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(link.GetAddressOf())))) return false;
    if (FAILED(link->SetPath(exe.c_str())) || FAILED(link->SetWorkingDirectory(dir.c_str())) ||
        FAILED(link->SetDescription(L"Ardor Phantom Pro Nordic - Advanced Driver (Unofficial)"))) return false;
    ComPtr<IPersistFile> file;
    return SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save(path.c_str(), TRUE));
}

std::wstring shortcutTarget() {
    const auto path = shortcutPath();
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return {};
    const ComApartment apartment;
    if (!apartment.usable()) return {};
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(link.GetAddressOf())))) return {};
    ComPtr<IPersistFile> file;
    if (FAILED(link.As(&file)) || FAILED(file->Load(path.c_str(), STGM_READ))) return {};
    wchar_t target[MAX_PATH]{};
    return SUCCEEDED(link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH)) ? target : L"";
}

DWORD startApplication(const std::wstring& exe, std::wstring_view args, PROCESS_INFORMATION& process) {
    std::wstring command = L"\"" + exe + L"\"";
    if (!args.empty()) {
        command += L' ';
        command += args;
    }
    const auto dir = std::filesystem::path(exe).parent_path().native();
    STARTUPINFOW startup{sizeof(startup)};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, dir.c_str(), &startup, &process)) return GetLastError();
    return ERROR_SUCCESS;
}

std::wstring windowsError(PCWSTR message, DWORD code) {
    return std::wstring(message) + L" (код Windows " + std::to_wstring(code) + L").";
}

InstallResult installError(PCWSTR message, DWORD code) {
    return {false, false, {}, windowsError(message, code), {}};
}

LSTATUS deleteSettingsTree(PCWSTR key) {
    const LSTATUS status = RegDeleteTreeW(HKEY_CURRENT_USER, key);
    return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND ? ERROR_SUCCESS : status;
}

bool ordinaryAbsolutePath(const std::wstring& path) {
    const std::filesystem::path file(path);
    return file.is_absolute() && path.find_first_of(L"\"*?<>|") == std::wstring::npos &&
        !path.starts_with(L"\\\\.\\") && file.relative_path().native().find(L':') == std::wstring::npos;
}

std::wstring removableInstallDir(const std::wstring& exePath, const std::wstring& savedDir,
                                 const std::wstring& defaultDir) {
    const auto dir = std::filesystem::path(exePath).parent_path().native();
    if (!ordinaryAbsolutePath(dir) || (!pathsEqual(dir, savedDir) && !pathsEqual(dir, defaultDir))) return {};

    wchar_t volume[MAX_PATH]{};
    if (!GetVolumePathNameW(dir.c_str(), volume, MAX_PATH) || pathsEqual(dir, volume)) return {};
    const DWORD attributes = GetFileAttributesW(dir.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & (FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_REPARSE_POINT))) return {};

    // Reject aliases through parent junctions and compare the normalized spelling to protected paths.
    const Handle directory(CreateFileW(dir.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!directory.valid()) return {};
    wchar_t resolved[MAX_PATH]{};
    const DWORD length = GetFinalPathNameByHandleW(directory.get(), resolved, MAX_PATH, FILE_NAME_NORMALIZED);
    if (!length || length >= MAX_PATH) return {};
    const std::wstring_view finalPath(resolved, length);
    if (!finalPath.starts_with(L"\\\\?\\")) return {};
    const auto normalized = finalPath.starts_with(L"\\\\?\\UNC\\")
        ? L"\\\\" + std::wstring(finalPath.substr(8)) : std::wstring(finalPath.substr(4));
    wchar_t longBuf[MAX_PATH]{};
    const DWORD longLen = GetLongPathNameW(dir.c_str(), longBuf, MAX_PATH);
    const std::wstring longDir = (longLen && longLen < MAX_PATH) ? std::wstring(longBuf, longLen) : dir;
    if (!pathsEqual(longDir, normalized)) return {};

    const auto windows = knownFolder(FOLDERID_Windows);
    if (windows.empty() || pathsEqual(longDir, windows) ||
        (longDir.size() > windows.size() && longDir[windows.size()] == L'\\' &&
         CompareStringOrdinal(longDir.c_str(), static_cast<int>(windows.size()),
                              windows.c_str(), static_cast<int>(windows.size()), TRUE) == CSTR_EQUAL))
        return {};
    const KNOWNFOLDERID* const protectedFolders[] = {
        &FOLDERID_Desktop, &FOLDERID_Downloads, &FOLDERID_PublicDesktop, &FOLDERID_PublicDownloads,
        &FOLDERID_Profile, &FOLDERID_Public, &FOLDERID_ProgramData, &FOLDERID_ProgramFiles,
        &FOLDERID_ProgramFilesX86, &FOLDERID_LocalAppData, &FOLDERID_RoamingAppData
    };
    for (const auto* folder : protectedFolders)
        if (pathsEqual(longDir, knownFolder(*folder))) return {};
    return longDir;
}

DWORD startFileCleanup(const std::wstring& exePath, const std::wstring& dir, DWORD flags,
                       PROCESS_INFORMATION& cleanup) {
    wchar_t systemDir[MAX_PATH]{};
    const UINT length = GetSystemDirectoryW(systemDir, MAX_PATH);
    if (!length) return GetLastError();
    if (length >= MAX_PATH) return ERROR_FILENAME_EXCED_RANGE;
    const auto cmd = joinPath(systemDir, L"cmd.exe");
    const auto ping = joinPath(systemDir, L"ping.exe");
    const auto windows = std::filesystem::path(systemDir).parent_path().native();

    // Expand paths after cmd parses operators, keeping characters in filenames literal.
    std::wstring environment;
    for (const auto& entry : {L"ARDOR_DIR=" + dir, L"ARDOR_EXE=" + exePath,
                              L"ARDOR_PING=" + ping, L"SystemRoot=" + windows}) {
        environment.append(entry);
        environment.push_back(L'\0');
    }
    std::wstring command = L"cmd.exe /d /e:on /v:on /s /c \""
        L"(for /l %i in (1,1,10) do @("
        L"(if exist \"!ARDOR_EXE!\\\" exit /b 1) & "
        L"del /f /q /a \"!ARDOR_EXE!\" >nul 2>nul & "
        L"(if not exist \"!ARDOR_EXE!\" ((if not \"!ARDOR_DIR!\"==\"\" rmdir \"!ARDOR_DIR!\" 2>nul) & exit /b 0)) & "
        L"if not %i==10 \"!ARDOR_PING!\" -n 2 127.0.0.1 >nul 2>nul)) & exit /b 1\"";
    STARTUPINFOW startup{sizeof(startup)};
    if (!CreateProcessW(cmd.c_str(), command.data(), nullptr, nullptr, FALSE,
                        flags | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                        environment.data(), systemDir, &startup, &cleanup)) return GetLastError();
    return ERROR_SUCCESS;
}

class StagedCopy {
public:
    StagedCopy(const std::wstring& directory, const std::wstring& target) : directory_(directory), target_(target) {}
    ~StagedCopy() {
        if (staged_[0]) DeleteFileW(staged_);
        if (previous_[0]) DeleteFileW(previous_);
    }

    DWORD deploy(const std::wstring& source) {
        if (!GetTempFileNameW(directory_.c_str(), L"apn", 0, staged_) ||
            !CopyFileW(source.c_str(), staged_, FALSE)) return GetLastError();
        const DWORD attributes = GetFileAttributesW(target_.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES) {
            if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return ERROR_INVALID_NAME;
            if (!GetTempFileNameW(directory_.c_str(), L"apn", 0, previous_) ||
                !CopyFileW(target_.c_str(), previous_, FALSE)) return GetLastError();
        } else if (GetLastError() != ERROR_FILE_NOT_FOUND) return GetLastError();
        const DWORD flags = MOVEFILE_WRITE_THROUGH | (previous_[0] ? MOVEFILE_REPLACE_EXISTING : 0);
        if (!MoveFileExW(staged_, target_.c_str(), flags)) return GetLastError();
        staged_[0] = L'\0';
        return ERROR_SUCCESS;
    }

    bool rollback() {
        if (!previous_[0]) return DeleteFileW(target_.c_str()) != FALSE;
        const bool restored = MoveFileExW(previous_, target_.c_str(),
                                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
        // Keep the previous image on disk if restoring the destination itself failed.
        previous_[0] = L'\0';
        return restored;
    }

    void preservePreviousCopy() { previous_[0] = L'\0'; }

private:
    const std::wstring& directory_;
    const std::wstring& target_;
    wchar_t staged_[MAX_PATH]{}, previous_[MAX_PATH]{};
};

} // namespace

LaunchArgs parseCommandLine(PCWSTR commandLine) {
    LaunchArgs args;
    if (!commandLine || !*commandLine) return args;
    const std::wstring full = std::wstring(L"app.exe ") + commandLine;
    int count = 0;
    const std::unique_ptr<PWSTR, decltype(&LocalFree)> tokens(
        CommandLineToArgvW(full.c_str(), &count), LocalFree);
    if (!tokens) return args;

    for (int i = 1; i < count; ++i) {
        const std::wstring_view token(tokens.get()[i]);
        if (token == L"--self-test") args.selfTest = true;
        else if (token == L"--check-hid") args.checkHid = true;
        else if (token == L"--demo") args.demo = true;
        else if (token == L"--demo-light" || token == L"--demo-dark") {
            args.demo = true;
            args.forcedTheme = token == L"--demo-light" ? 0 : 1;
        } else if (token == L"--minimized") args.minimized = true;
        else if (token == L"--force-setup") args.forceSetup = true;
        else if (i + 1 < count) {
            const std::wstring_view value(tokens.get()[i + 1]);
            if (value.starts_with(L"--")) continue;
            if (token == L"--wait-pid") {
                args.waitPid = parsePid(value);
                ++i;
            } else if (token == L"--cleanup-old") {
                args.deleteOldExe = value;
                ++i;
            }
        }
    }
    return args;
}

bool waitForPreviousProcess(DWORD pid) {
    if (!pid) return true;
    if (pid == GetCurrentProcessId()) return false;
    const Handle process(OpenProcess(SYNCHRONIZE, FALSE, pid));
    if (!process.valid()) return GetLastError() == ERROR_INVALID_PARAMETER;
    return WaitForSingleObject(process.get(), 15000) == WAIT_OBJECT_0;
}

void cleanupOldCopy(const std::wstring& oldExePath) {
    if (oldExePath.empty()) return;
    const auto self = currentExePath();
    const auto old = fullPath(oldExePath);
    if (self.empty() || old.empty() || pathsEqual(self, old)) return;
    const std::filesystem::path oldFile(old);
    if (!ordinalEqual(oldFile.extension().native(), L".exe") ||
        oldFile.relative_path().native().find(L':') != std::wstring::npos) return;

    const Handle current(CreateFileW(self.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    const Handle candidate(CreateFileW(old.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT |
                                      FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    BY_HANDLE_FILE_INFORMATION a{}, b{};
    if (!current.valid() || !candidate.valid() || !GetFileInformationByHandle(current.get(), &a) ||
        !GetFileInformationByHandle(candidate.get(), &b) || sameFile(a, b) ||
        (b.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        a.nFileSizeHigh != b.nFileSizeHigh || a.nFileSizeLow != b.nFileSizeLow ||
        !sameContents(current.get(), candidate.get())) return;

    // Apply disposition to the file verified above, even if a parent directory was renamed.
    FILE_DISPOSITION_INFO remove{TRUE};
    SetFileInformationByHandle(candidate.get(), FileDispositionInfo, &remove, sizeof(remove));
}

std::wstring currentExePath() {
    constexpr DWORD maxCapacity = 32768;
    for (DWORD capacity = MAX_PATH; ; capacity *= 2) {
        if (capacity > maxCapacity) capacity = maxCapacity;
        std::wstring path(capacity, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), capacity);
        if (!length) return {};
        if (length < capacity) {
            path.resize(length);
            return path;
        }
        if (capacity == maxCapacity) return {};
    }
}

std::wstring defaultInstallDir() {
    auto dir = knownFolder(FOLDERID_LocalAppData);
    if (dir.empty()) {
        const DWORD required = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
        if (!required) return {};
        dir.resize(required);
        const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", dir.data(), required);
        if (!length || length >= required) return {};
        dir.resize(length);
    }
    return joinPath(dir, productName);
}

std::wstring setupInstallDir() {
    const auto saved = readString(productKey, L"InstallDir");
    return isDirectory(saved) ? saved : defaultInstallDir();
}

bool pathsEqual(const std::wstring& a, const std::wstring& b) {
    const auto first = fullPath(a);
    const auto second = fullPath(b);
    return !first.empty() && !second.empty() && ordinalEqual(first, second);
}

std::optional<DWORD> applicationBuild(const std::wstring& exe) {
    if (exe.empty()) return std::nullopt;
    const HMODULE image = LoadLibraryExW(exe.c_str(), nullptr,
        LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!image) return std::nullopt;
    const HRSRC manifest = FindResourceW(image, MAKEINTRESOURCEW(1), RT_MANIFEST);
    const auto* data = manifest ? static_cast<const char*>(LockResource(LoadResource(image, manifest))) : nullptr;
    const bool isArdor = data && std::string_view(data, SizeofResource(image, manifest)).find(
        "name=\"Ardor.PhantomPro\"") != std::string_view::npos;
    FreeLibrary(image);
    if (!isArdor) return std::nullopt;

    DWORD unused{};
    const DWORD size = GetFileVersionInfoSizeW(exe.c_str(), &unused);
    if (!size) return 0; // Builds distributed before the embedded build number.
    if (size > 65536) return std::nullopt;
    std::vector<unsigned char> dataBlock(size);
    if (!GetFileVersionInfoW(exe.c_str(), 0, size, dataBlock.data())) return std::nullopt;
    void* raw{};
    UINT bytes{};
    if (!VerQueryValueW(dataBlock.data(), L"\\", &raw, &bytes) || !raw ||
        bytes < sizeof(VS_FIXEDFILEINFO)) return std::nullopt;
    const auto& version = *static_cast<const VS_FIXEDFILEINFO*>(raw);
    if (version.dwSignature != VS_FFI_SIGNATURE || version.dwFileVersionMS != 0 ||
        HIWORD(version.dwFileVersionLS) != 0) return std::nullopt;
    return LOWORD(version.dwFileVersionLS);
}

std::wstring installedExecutable(const std::wstring& runningExe) {
    if (needsFirstRunSetup()) return {};
    const auto dir = readString(productKey, L"InstallDir");
    if (dir.empty()) return {};
    const auto verified = [&](const std::wstring& path) {
        return !path.empty() && pathsEqual(std::filesystem::path(path).parent_path().native(), dir) &&
            applicationBuild(path).has_value();
    };
    for (const auto& candidate : {readString(productKey, L"InstallExe"),
                                  autoStartPath(readString(runKey, productName).c_str()),
                                  joinPath(dir, exeName), runningExe}) {
        if (verified(candidate)) return fullPath(candidate);
    }
    const auto shortcut = shortcutTarget();
    return verified(shortcut) ? fullPath(shortcut) : std::wstring{};
}

bool launchInstalledExecutable(const std::wstring& exe) {
    PROCESS_INFORMATION process{};
    if (startApplication(exe, {}, process) != ERROR_SUCCESS) return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

InstallResult updateInstalledExecutable(const std::wstring& exe) {
    const auto source = currentExePath();
    const auto sourceBuild = applicationBuild(source), targetBuild = applicationBuild(exe);
    if (!sourceBuild || !targetBuild || *sourceBuild <= *targetBuild || pathsEqual(source, exe))
        return installError(L"Не удалось подтвердить, что файл является более новой сборкой", ERROR_INVALID_DATA);
    const auto directory = std::filesystem::path(exe).parent_path().native();
    StagedCopy copy(directory, exe);
    const DWORD deployed = copy.deploy(source);
    if (deployed != ERROR_SUCCESS) return installError(L"Не удалось обновить установленный файл", deployed);

    PROCESS_INFORMATION process{};
    const auto args = L"--wait-pid " + std::to_wstring(GetCurrentProcessId());
    const DWORD launched = startApplication(exe, args, process);
    if (launched != ERROR_SUCCESS) {
        auto result = installError(L"Не удалось запустить обновлённую сборку", launched);
        if (!copy.rollback()) result.error += L" Не удалось восстановить предыдущий файл.";
        return result;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return {true, true, exe, {}, {}};
}

bool needsFirstRunSetup() {
    DWORD done = 0;
    DWORD size = sizeof(done);
    return RegGetValueW(HKEY_CURRENT_USER, productKey, L"SetupDone",
                        RRF_RT_REG_DWORD, nullptr, &done, &size) != ERROR_SUCCESS || done != 1;
}

bool isAutoStartEnabled() {
    return !autoStartPath(readString(runKey, productName).c_str()).empty();
}

bool setAutoStart(bool enabled, const std::wstring& exePath) {
    return updateAutoStart(enabled, exePath) == ERROR_SUCCESS;
}

bool syncAutoStart() {
    const auto registered = autoStartPath(readString(runKey, productName).c_str());
    if (registered.empty()) return true;
    const DWORD attributes = GetFileAttributesW(registered.c_str());
    const DWORD error = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
    if (!autoStartNeedsRepair(attributes, error)) return true;
    const auto exe = currentExePath();
    if (!setAutoStart(true, exe)) return false;
    const auto oldDirectory = std::filesystem::path(registered).parent_path().native();
    if (!needsFirstRunSetup() && pathsEqual(oldDirectory, readString(productKey, L"InstallDir"))) {
        const auto directory = std::filesystem::path(exe).parent_path().native();
        return saveSetupState(directory, exe) == ERROR_SUCCESS;
    }
    return true;
}

bool pickInstallFolder(HWND owner, const std::wstring& initialDir, std::wstring& outDir) {
    const ComApartment apartment;
    if (!apartment.usable()) return false;
    ComPtr<IFileDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.GetAddressOf())))) return false;

    FILEOPENDIALOGOPTIONS flags{};
    if (FAILED(dialog->GetOptions(&flags)) ||
        FAILED(dialog->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST)) ||
        FAILED(dialog->SetTitle(L"Выберите папку установки"))) return false;

    auto folder = fullPath(initialDir);
    if (!folder.empty() && !isDirectory(folder)) {
        folder = std::filesystem::path(folder).parent_path().native();
    }
    ComPtr<IShellItem> initial;
    if (!folder.empty() && SUCCEEDED(SHCreateItemFromParsingName(
            folder.c_str(), nullptr, IID_PPV_ARGS(initial.GetAddressOf())))) {
        dialog->SetFolder(initial.Get());
    }
    ComPtr<IShellItem> chosen;
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResult(chosen.GetAddressOf()))) return false;
    PWSTR raw = nullptr;
    const HRESULT status = chosen->GetDisplayName(SIGDN_FILESYSPATH, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
    if (FAILED(status) || !path) return false;
    outDir = path.get();
    return true;
}

InstallResult performInstall(const InstallOptions& opts) {
    const auto src = currentExePath();
    if (src.empty()) return installError(L"Не удалось определить путь приложения", GetLastError());
    const auto dir = opts.keepCurrentLocation ? std::filesystem::path(src).parent_path().native() : fullPath(opts.targetDir);
    if (dir.empty()) return installError(L"Укажите папку установки", ERROR_INVALID_NAME);
    const auto target = opts.keepCurrentLocation ? src : joinPath(dir, exeName);
    const int created = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (created != ERROR_SUCCESS && created != ERROR_ALREADY_EXISTS && created != ERROR_FILE_EXISTS) {
        return installError(L"Не удалось создать папку установки", static_cast<DWORD>(created));
    }
    if (!isDirectory(dir)) return installError(L"Путь установки не является папкой", ERROR_DIRECTORY);

    BY_HANDLE_FILE_INFORMATION sourceInfo{};
    BY_HANDLE_FILE_INFORMATION targetInfo{};
    const bool alreadyInstalled = pathsEqual(src, target);
    if (!alreadyInstalled && fileInfo(src, sourceInfo) && fileInfo(target, targetInfo) &&
        sameFile(sourceInfo, targetInfo)) {
        return installError(L"Файл назначения указывает на запущенное приложение", ERROR_ALREADY_EXISTS);
    }

    const auto previousAutoStart = readString(runKey, productName);
    const auto previousDir = readString(productKey, L"InstallDir");
    const auto previousExe = readString(productKey, L"InstallExe");
    StagedCopy copy(dir, target);
    PROCESS_INFORMATION process{};
    if (!alreadyInstalled) {
        const DWORD deployed = copy.deploy(src);
        if (deployed != ERROR_SUCCESS) return installError(L"Не удалось скопировать приложение", deployed);
        const auto args = L"--wait-pid " + std::to_wstring(GetCurrentProcessId()) + L" --cleanup-old \"" + src + L"\"";
        // The child waits for this process to exit before taking the instance lock.
        const DWORD launched = startApplication(target, args, process);
        if (launched != ERROR_SUCCESS) {
            auto result = installError(L"Не удалось запустить установленное приложение", launched);
            if (!copy.rollback()) result.error += L" Не удалось восстановить файл назначения.";
            return result;
        }
    }
    const Handle child(process.hProcess), thread(process.hThread);

    InstallResult result;
    const LSTATUS autoStart = updateAutoStart(opts.autoStart, target);
    if (autoStart != ERROR_SUCCESS) {
        result = installError(L"Не удалось настроить автозапуск", static_cast<DWORD>(autoStart));
    } else {
        const LSTATUS setup = saveSetupState(dir, target);
        if (setup != ERROR_SUCCESS) {
            result = installError(L"Не удалось сохранить параметры установки", static_cast<DWORD>(setup));
            const LSTATUS restoredDir = !previousDir.empty()
                ? RegSetKeyValueW(HKEY_CURRENT_USER, productKey, L"InstallDir", REG_SZ, previousDir.c_str(),
                                  static_cast<DWORD>((previousDir.size() + 1) * sizeof(wchar_t)))
                : RegDeleteKeyValueW(HKEY_CURRENT_USER, productKey, L"InstallDir");
            const LSTATUS restoredExe = !previousExe.empty()
                ? RegSetKeyValueW(HKEY_CURRENT_USER, productKey, L"InstallExe", REG_SZ, previousExe.c_str(),
                                  static_cast<DWORD>((previousExe.size() + 1) * sizeof(wchar_t)))
                : RegDeleteKeyValueW(HKEY_CURRENT_USER, productKey, L"InstallExe");
            if (writeAutoStartCommand(previousAutoStart) != ERROR_SUCCESS ||
                (restoredDir != ERROR_SUCCESS && restoredDir != ERROR_FILE_NOT_FOUND) ||
                (restoredExe != ERROR_SUCCESS && restoredExe != ERROR_FILE_NOT_FOUND))
                result.error += L" Не удалось восстановить предыдущие параметры.";
        } else {
            result = {true, child.valid(), target, {}, {}};
            if (!configureShortcut(opts.startMenuShortcut, target, dir))
                result.warning = L"Не удалось обновить ярлык приложения в меню «Пуск».";
        }
    }
    if (child.valid() && !result.ok) {
        TerminateProcess(child.get(), ERROR_INSTALL_FAILURE);
        const bool stopped = WaitForSingleObject(child.get(), 5000) == WAIT_OBJECT_0;
        if (!stopped) copy.preservePreviousCopy();
        if (!stopped || !copy.rollback())
            result.error += L" Не удалось восстановить файл назначения.";
    }
    return result;
}

UninstallResult performUninstall(DWORD waitPid, const std::wstring& exePath) {
    const auto exe = fullPath(exePath);
    if (waitPid != GetCurrentProcessId() || !ordinaryAbsolutePath(exe) ||
        !pathsEqual(exe, currentExePath()) || !ordinalEqual(std::filesystem::path(exe).extension().native(), L".exe"))
        return {false, L"Не удалось определить исполняемый файл драйвера."};

    const auto savedDir = readString(productKey, L"InstallDir");
    const auto dir = removableInstallDir(exe, savedDir, defaultInstallDir());
    PROCESS_INFORMATION cleanup{};
    const DWORD started = startFileCleanup(exe, dir, CREATE_SUSPENDED, cleanup);
    if (started != ERROR_SUCCESS)
        return {false, windowsError(L"Не удалось запустить удаление файла драйвера", started)};
    const Handle process(cleanup.hProcess), thread(cleanup.hThread);

    // Keep the worker suspended until the registrations are removed. A failed cleanup can be retried.
    UninstallResult result;
    if (!setAutoStart(false, exe)) result.error = L"Не удалось отключить автозапуск драйвера.";
    else if (!configureShortcut(false, exe, dir)) result.error = L"Не удалось удалить ярлык из меню «Пуск».";
    else if (const LSTATUS status = deleteSettingsTree(productKey); status != ERROR_SUCCESS)
        result.error = windowsError(L"Не удалось удалить настройки программы", static_cast<DWORD>(status));
    else if (ResumeThread(thread.get()) == static_cast<DWORD>(-1))
        result.error = windowsError(L"Не удалось запустить удаление файла драйвера", GetLastError());
    else result.ok = true;

    if (!result.ok) TerminateProcess(process.get(), 1);
    return result;
}

namespace {

bool testUninstall(PCWSTR tempDir) {
    wchar_t temporary[MAX_PATH]{};
    if (!GetTempFileNameW(tempDir, L"apn", 0, temporary) || !DeleteFileW(temporary) ||
        !CreateDirectoryW(temporary, nullptr)) return false;
    wchar_t longTemp[MAX_PATH]{};
    const DWORD longTempLen = GetLongPathNameW(temporary, longTemp, MAX_PATH);
    const std::wstring dir = (longTempLen && longTempLen < MAX_PATH)
        ? std::wstring(longTemp, longTempLen) : std::wstring(temporary);
    const auto exe = joinPath(dir, L"Driver & 100% !.exe");
    const auto neighbor = joinPath(dir, L"keep.txt");
    const auto createFile = [](const std::wstring& path) {
        const Handle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        return file.valid();
    };
    const auto missing = [](const std::wstring& path) {
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    };
    const auto runCleanup = [&](bool holdFile) {
        PROCESS_INFORMATION cleanup{};
        bool retried = true;
        {
            const Handle locked(holdFile ? CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) : nullptr);
            if (holdFile && !locked.valid()) return false;
            if (startFileCleanup(exe, removableInstallDir(exe, dir, {}), 0, cleanup) != ERROR_SUCCESS) return false;
            if (holdFile) retried = WaitForSingleObject(cleanup.hProcess, 250) == WAIT_TIMEOUT;
        }
        const Handle process(cleanup.hProcess), thread(cleanup.hThread);
        if (WaitForSingleObject(process.get(), 20000) != WAIT_OBJECT_0) {
            TerminateProcess(process.get(), 1);
            return false;
        }
        DWORD status{};
        return retried && GetExitCodeProcess(process.get(), &status) && status == 0 && missing(exe);
    };
    const bool disk = createFile(exe) && createFile(neighbor) &&
        removableInstallDir(exe, {}, {}).empty() && runCleanup(false) && isDirectory(dir) && !missing(neighbor) &&
        DeleteFileW(neighbor.c_str()) && createFile(exe) && runCleanup(true) && missing(dir);
    DeleteFileW(exe.c_str());
    DeleteFileW(neighbor.c_str());
    RemoveDirectoryW(dir.c_str());

    const auto key = std::wstring(productKey) + L".SelfTest." + std::to_wstring(GetCurrentProcessId()) +
        L"." + std::filesystem::path(dir).filename().native();
    const auto child = key + L"\\Nested";
    HKEY fixture{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, child.c_str(), 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &fixture, nullptr) != ERROR_SUCCESS) return false;
    const bool written = writeString(fixture, L"InstallDir", dir) == ERROR_SUCCESS;
    RegCloseKey(fixture);
    const bool stored = written && readString(child.c_str(), L"InstallDir") == dir;
    const bool deleted = deleteSettingsTree(key.c_str()) == ERROR_SUCCESS;
    const LSTATUS opened = RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_READ, &fixture);
    if (opened == ERROR_SUCCESS) RegCloseKey(fixture);
    return disk && stored && deleted && opened == ERROR_FILE_NOT_FOUND;
}

} // namespace

int selfTest() {
    constexpr wchar_t oldPath[] = L"C:\\Made Up Folder\\Old Driver.exe";
    const auto args = parseCommandLine(L"--self-test --check-hid --demo --demo-light --minimized "
                                       L"--force-setup --wait-pid 12345 --cleanup-old "
                                       L"\"C:\\Made Up Folder\\Old Driver.exe\"");
    const auto dark = parseCommandLine(L"--demo-dark");
    const auto demo = parseCommandLine(L"--demo");
    if (!args.selfTest || !args.checkHid || !args.demo || args.forcedTheme != 0 ||
        !args.minimized || !args.forceSetup || args.waitPid != 12345 || args.deleteOldExe != oldPath ||
        !dark.demo || dark.forcedTheme != 1 || !demo.demo || demo.forcedTheme != -1) return 1;
    if (parseCommandLine(nullptr).forcedTheme != -1 || parseCommandLine(L"").selfTest ||
        parseCommandLine(L"--wait-pid 4294967296").waitPid != 0 ||
        parseCommandLine(L"--wait-pid --minimized").waitPid != 0 ||
        !parseCommandLine(L"--wait-pid --minimized").minimized) return 2;
    if (!pathsEqual(L".\\TeSt/Folder\\", L"./test\\folder") ||
        pathsEqual(L".\\test", L".\\other") || pathsEqual(L"", L"")) return 3;
    const auto dir = defaultInstallDir();
    if (dir.empty() || std::filesystem::path(dir).filename() != productName) return 4;

    wchar_t tempDir[MAX_PATH]{};
    const DWORD tempLength = GetTempPathW(MAX_PATH, tempDir);
    if (!tempLength || tempLength >= MAX_PATH) return 5;
    wchar_t dummy[MAX_PATH]{};
    if (!GetTempFileNameW(tempDir, L"apn", 0, dummy)) return 5;
    const auto self = currentExePath();
    if (applicationBuild(self) != static_cast<DWORD>(ARDOR_BUILD_NUMBER) || applicationBuild(std::wstring(dummy))) {
        DeleteFileW(dummy);
        return 11;
    }
    const std::wstring candidate = std::wstring(dummy) + L".exe";
    const bool renamed = MoveFileExW(dummy, candidate.c_str(), 0) != FALSE;
    if (!renamed) { DeleteFileW(dummy); return 5; }
    cleanupOldCopy(candidate);
    const bool preserved = DeleteFileW(candidate.c_str()) != FALSE;
    if (!preserved || !CopyFileW(self.c_str(), candidate.c_str(), TRUE)) return 6;
    cleanupOldCopy(candidate);
    const bool removed = GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES &&
        GetLastError() == ERROR_FILE_NOT_FOUND;
    if (!removed) { DeleteFileW(candidate.c_str()); return 6; }
    cleanupOldCopy(self);
    if (self.empty() || GetFileAttributesW(self.c_str()) == INVALID_FILE_ATTRIBUTES ||
        waitForPreviousProcess(GetCurrentProcessId()) || !waitForPreviousProcess(0)) return 7;
    if (autoStartPath(L"\"C:\\Moved Folder\\Driver.exe\" --minimized") != L"C:\\Moved Folder\\Driver.exe" ||
        !autoStartPath(L"relative.exe --minimized").empty() ||
        !autoStartPath(L"C:\\App.exe --demo").empty() ||
        !autoStartNeedsRepair(INVALID_FILE_ATTRIBUTES, ERROR_FILE_NOT_FOUND) ||
        !autoStartNeedsRepair(FILE_ATTRIBUTE_DIRECTORY, ERROR_SUCCESS) ||
        autoStartNeedsRepair(INVALID_FILE_ATTRIBUTES, ERROR_ACCESS_DENIED) ||
        autoStartNeedsRepair(FILE_ATTRIBUTE_NORMAL, ERROR_SUCCESS)) return 8;

    if (!GetTempFileNameW(tempDir, L"apn", 0, dummy)) return 9;
    const std::wstring testDirectory(tempDir), testTarget(dummy);
    StagedCopy replacement(testDirectory, testTarget);
    BY_HANDLE_FILE_INFORMATION installed{}, restored{};
    const bool deployed = replacement.deploy(self) == ERROR_SUCCESS;
    const bool replaced = deployed && fileInfo(testTarget, installed) && installed.nFileSizeLow != 0;
    const bool rolledBack = deployed && replacement.rollback() && fileInfo(testTarget, restored) &&
        restored.nFileSizeLow == 0 && restored.nFileSizeHigh == 0;
    DeleteFileW(testTarget.c_str());
    if (!replaced || !rolledBack) return 9;
    return testUninstall(tempDir) ? 0 : 10;
}

} // namespace install
