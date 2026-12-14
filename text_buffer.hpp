#pragma once

#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstdint>

namespace text {

struct HexByte {
    std::uint8_t value;
};

class Buffer {
public:
    Buffer(wchar_t* first, std::size_t capacity) : next_(first), limit_(first + capacity - 1) {}

    void append(const wchar_t* value) {
        while (*value && next_ < limit_) *next_++ = *value++;
    }

    void append(wchar_t value) {
        if (next_ < limit_) *next_++ = value;
    }

    template <std::integral Integer>
    void append(Integer value) {
        static_assert(sizeof(Integer) <= sizeof(std::uint64_t));
        char digits[20];
        const auto result = std::to_chars(digits, digits + sizeof(digits), value);
        for (auto digit = digits; digit != result.ptr && next_ < limit_; ++digit)
            *next_++ = static_cast<wchar_t>(*digit);
    }

    void append(HexByte byte) {
        constexpr wchar_t digits[] = L"0123456789ABCDEF";
        const wchar_t value[]{digits[byte.value >> 4], digits[byte.value & 15], L'\0'};
        append(value);
    }

    void terminate() { *next_ = L'\0'; }

private:
    wchar_t* next_;
    const wchar_t* limit_;
};

template <std::size_t N, typename... Parts>
void write(wchar_t (&destination)[N], Parts... parts) {
    Buffer buffer(destination, N);
    (buffer.append(parts), ...);
    buffer.terminate();
}

} // namespace text
