#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <mem/split_span.hpp>

namespace crc {
class Crc32IsoHdlc {
    static constexpr std::uint32_t initial = 0xffffffffu;
    static constexpr std::uint32_t reflected = 0xedb88320u;
    std::uint32_t state_ = initial;

public:
    constexpr void reset() noexcept { state_ = initial; }
    constexpr void update(std::span<const std::uint8_t> bytes) noexcept {
        for (auto b : bytes) {
            state_ ^= b;
            for (unsigned i = 0; i < 8; ++i)
                state_ = (state_ >> 1) ^ ((state_ & 1u) ? reflected : 0u);
        }
    }
    template<class T>
    constexpr void update(const mem::SplitSpan<T>& bytes) noexcept {
        update(bytes.first());
        update(bytes.second());
    }
    [[nodiscard]] constexpr std::uint32_t value() const noexcept { return state_ ^ initial; }
};

[[nodiscard]] constexpr std::uint32_t crc32IsoHdlc(std::span<const std::uint8_t> bytes) noexcept {
    Crc32IsoHdlc crc;
    crc.update(bytes);
    return crc.value();
}
template<class T>
[[nodiscard]] constexpr std::uint32_t crc32IsoHdlc(const mem::SplitSpan<T>& bytes) noexcept {
    Crc32IsoHdlc crc;
    crc.update(bytes);
    return crc.value();
}
} // namespace crc
