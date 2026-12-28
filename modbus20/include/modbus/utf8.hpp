#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace modbus {
// Standalone C++11 field for small targets. Capacity is in UTF-8 bytes.
// The first byte occupies bits 15..8. A zero byte starts zero padding.
template<size_t Bytes>
struct Utf8String {
    static_assert(Bytes > 0 && Bytes < SIZE_MAX, "invalid UTF-8 capacity");
    static constexpr size_t kBytes = Bytes;
    static constexpr size_t kWidth = (Bytes + 1) / 2;
    static constexpr bool kPerItem = true;
    struct Value {
        char text[Bytes + 1];
        const char* c_str() const { return text; }
    };

private:
    static uint8_t byte(const uint16_t* words, size_t i) {
        return uint8_t(words[i / 2] >> (i % 2 ? 0 : 8));
    }
    // Validate without a temporary character buffer or 32-bit code points.
    template<class Read>
    static bool valid(size_t n, Read read) {
        uint8_t left = 0, lo = 0x80, hi = 0xbf;
        bool padding = false;
        for (size_t i = 0; i < n; ++i) {
            const uint8_t c = read(i);
            if (left) {
                if (c < lo || c > hi)
                    return false;
                --left;
                lo = 0x80;
                hi = 0xbf;
            } else if (!c) {
                padding = true;
            } else if (padding || i >= Bytes) {
                return false;
            } else if (c >= 0x80) {
                if (c < 0xc2 || c > 0xf4)
                    return false;
                left = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
                if (c == 0xe0) lo = 0xa0;
                if (c == 0xed) hi = 0x9f;
                if (c == 0xf0) lo = 0x90;
                if (c == 0xf4) hi = 0x8f;
            }
        }
        return left == 0;
    }

public:
    static bool encode(uint16_t* dst, const char* text, size_t n) {
        if (n > Bytes || (!text && n) || (n && memchr(text, 0, n)) ||
            !valid(n, [text](size_t i) { return uint8_t(text[i]); }))
            return false;
        for (size_t w = 0; w < kWidth; ++w) {
            const size_t i = w * 2;
            uint16_t word = i < n ? uint16_t(uint8_t(text[i])) << 8 : 0;
            if (i + 1 < n)
                word |= uint8_t(text[i + 1]);
            dst[w] = word;
        }
        return true;
    }
    static bool replace(uint16_t* dst, const uint16_t* src, size_t count) {
        if (!count || count > kWidth ||
            !valid(count * 2, [src](size_t i) { return byte(src, i); }))
            return false;
        memmove(dst, src, count * sizeof(uint16_t));
        memset(dst + count, 0, (kWidth - count) * sizeof(uint16_t));
        return true;
    }
    static Value decode(const uint16_t* src) {
        Value out{};
        for (size_t i = 0; i < Bytes; ++i)
            out.text[i] = char(byte(src, i));
        return out;
    }
};
} // namespace modbus
