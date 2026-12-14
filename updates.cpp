#include "updates.hpp"
#include "build_number.h"

#include <windows.h>
#include <winhttp.h>
#include <windows.data.json.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>
#include <array>
#include <memory>

namespace updates {
namespace {
constexpr wchar_t endpoint[] =
    L"/repos/ArteXiz/ardor-gaming-phantom-pro-nordic-AdvancedDriver/releases/latest";
constexpr int timeoutMs = 4000;
constexpr size_t maxBytes = 512 * 1024;
using Handle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
using Version = std::array<unsigned, 3>;

bool parse(std::wstring_view tag, Version& out) {
    if (tag.starts_with(L'v')) tag.remove_prefix(1);
    for (size_t i = 0; i < out.size(); ++i) {
        const auto end = tag.find(L'.');
        if ((end == tag.npos) != (i == out.size() - 1)) return false;
        const auto part = tag.substr(0, end);
        if (part.empty() || part.size() > 5 || (part.size() > 1 && part.front() == L'0')) return false;
        unsigned n = 0;
        for (const auto c : part) {
            if (c < L'0' || c > L'9') return false;
            n = n * 10 + (c - L'0');
        }
        out[i] = n;
        if (end != tag.npos) tag.remove_prefix(end + 1);
    }
    return true;
}

Release decode(std::string_view bytes) {
    using Microsoft::WRL::ComPtr;
    using namespace Microsoft::WRL::Wrappers;
    using namespace ABI::Windows::Data::Json;
    if (bytes.empty() || bytes.size() > maxBytes) return {};
    RoInitializeWrapper apartment(RO_INIT_MULTITHREADED);
    if (FAILED(apartment)) return {};
    ComPtr<IJsonObjectStatics> parser;
    if (FAILED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Data_Json_JsonObject).Get(),
                                      IID_PPV_ARGS(parser.GetAddressOf())))) return {};

    // UTF-16 never needs more code units than the input has UTF-8 bytes.
    std::wstring input(bytes.size(), L'\0');
    const int size = static_cast<int>(bytes.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), size, input.data(), size);
    if (!length) return {};
    input.resize(length);
    ComPtr<IJsonObject> json;
    boolean parsed{};
    HStringReference source(input.c_str(), static_cast<unsigned>(length));
    if (FAILED(parser->TryParse(source.Get(), json.GetAddressOf(), &parsed)) || !parsed || !json) return {};

    HString tag, url;
    if (FAILED(json->GetNamedString(HStringReference(L"tag_name").Get(), tag.GetAddressOf())) ||
        FAILED(json->GetNamedString(HStringReference(L"html_url").Get(), url.GetAddressOf()))) return {};
    Release result{std::wstring(tag.GetRawBuffer(nullptr), tag.Length()),
                   std::wstring(url.GetRawBuffer(nullptr), url.Length())};
    Version local{}, remote{};
    if (!parse(ARDOR_TAG, local) || !parse(result.tag, remote) || remote <= local ||
        result.url != std::wstring(repository) + L"/releases/tag/" + result.tag) return {};
    return result;
}

Release fetch() {
    const auto deadline = GetTickCount64() + timeoutMs;
    Handle session(WinHttpOpen(L"ArdorAdvancedDriver/" ARDOR_WIDEN(ARDOR_VERSION),
        WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0), WinHttpCloseHandle);
    if (!session || !WinHttpSetTimeouts(session.get(), timeoutMs, timeoutMs, timeoutMs, timeoutMs)) return {};
    Handle connection(WinHttpConnect(session.get(), L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0),
                      WinHttpCloseHandle);
    if (!connection) return {};
    Handle request(WinHttpOpenRequest(connection.get(), L"GET", endpoint, nullptr, nullptr, nullptr,
        WINHTTP_FLAG_SECURE), WinHttpCloseHandle);
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!request || !WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) ||
        !WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) ||
        GetTickCount64() >= deadline || !WinHttpReceiveResponse(request.get(), nullptr)) return {};
    DWORD status{}, size = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr, &status, &size, nullptr) || status != 200) return {};
    std::string body;
    while (GetTickCount64() < deadline) {
        char chunk[8192];
        DWORD count{};
        if (!WinHttpReadData(request.get(), chunk, sizeof(chunk), &count) || body.size() + count > maxBytes)
            return {};
        if (!count) return decode(body);
        body.append(chunk, count);
    }
    return {};
}

// The UI can drop its reference on timeout without waiting for DNS or touching the worker.
using LoadRelease = Release (*)();
struct Request {
    std::shared_ptr<Check> result;
    LoadRelease load;
};

void CALLBACK runCheck(PTP_CALLBACK_INSTANCE, void* context) noexcept {
    const std::unique_ptr<Request> request(static_cast<Request*>(context));
    try { request->result->release = request->load(); } catch (...) {}
    request->result->ready.store(true, std::memory_order_release);
}

std::shared_ptr<Check> submit(LoadRelease load) noexcept {
    try {
        auto result = std::make_shared<Check>();
        auto request = std::make_unique<Request>(result, load);
        if (!TrySubmitThreadpoolCallback(runCheck, request.get(), nullptr)) return {};
        request.release();
        return result;
    } catch (...) { return {}; }
}
} // namespace

std::shared_ptr<Check> check() noexcept {
    return submit(fetch);
}

bool selfTest() noexcept {
    try {
        Version a{}, b{};
        if (!parse(L"v1.10.0", a) || !parse(L"1.9.9", b) || a <= b ||
            parse(L"v1.2", a) || parse(L"v2.0.0-beta", a) || parse(L"v2.0.0.1", a)) return false;
        static constexpr auto sample = [](std::string tag) {
            return decode("{\"author\":{\"html_url\":\"ignored\"},\"tag_name\":\"" + tag +
                "\",\"html_url\":\"https://github.com/ArteXiz/ardor-gaming-phantom-pro-nordic-AdvancedDriver/releases/tag/" +
                tag + "\"}");
        };
        auto test = submit([] { return sample("v1.10.0"); });
        if (!test) return false;
        const auto deadline = GetTickCount64() + timeoutMs;
        while (!test->ready.load(std::memory_order_acquire)) {
            if (GetTickCount64() >= deadline) return false;
            Sleep(1);
        }
        return test->release.tag == L"v1.10.0" && sample("v" ARDOR_VERSION).tag.empty() &&
            sample("v1.0.0").tag.empty() && decode("{").tag.empty() &&
            decode(R"({"tag_name":2})").tag.empty() && decode("\xFF").tag.empty() &&
            decode(R"({"tag_name":"v3.0.0","html_url":"file:///bad"})").tag.empty();
    } catch (...) { return false; }
}
}
