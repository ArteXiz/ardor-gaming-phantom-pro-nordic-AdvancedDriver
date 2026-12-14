#pragma once
#include <atomic>
#include <memory>
#include <string>

namespace updates {
inline constexpr wchar_t repository[] =
    L"https://github.com/ArteXiz/ardor-gaming-phantom-pro-nordic-AdvancedDriver";
struct Release {
    std::wstring tag, url;
};
struct Check {
    std::atomic<bool> ready{};
    Release release;
};
std::shared_ptr<Check> check() noexcept;
bool selfTest() noexcept;
}
