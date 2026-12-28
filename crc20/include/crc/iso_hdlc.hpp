#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace crc {
class Crc32IsoHdlc {
    static constexpr std::uint32_t initial = 0xffffffffu;
    static constexpr std::uint32_t reflected = 0xedb88320u;
    std::uint32_t state_ = initial;

public:
    constexpr void reset() noexcept { state_ = initial; }
    constexpr void update(std::span<const std::byte> bytes) noexcept {
        for (auto b : bytes) {
            state_ ^= std::to_integer<std::uint32_t>(b);
            for (unsigned i = 0; i < 8; ++i)
                state_ = (state_ >> 1) ^ ((state_ & 1u) ? reflected : 0u);
        }
    }
    [[nodiscard]] constexpr std::uint32_t value() const noexcept { return state_ ^ initial; }
};

[[nodiscard]] constexpr std::uint32_t crc32IsoHdlc(std::span<const std::byte> bytes) noexcept {
    Crc32IsoHdlc crc;
    crc.update(bytes);
    return crc.value();
}
} // namespace crc
