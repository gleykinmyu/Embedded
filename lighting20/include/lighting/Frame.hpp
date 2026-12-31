#pragma once
#include "DmxBuffer.hpp"
#include <mem/algorithm.hpp>
#include <misc/result.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

namespace lighting {
using dmx::Status;
template<class T> using Result = misc::Result<T, Status>;

// A view borrows the valid prefix of a buffer until its next resize/assignment.
template<class Byte>
class Slots {
    using Owner = std::conditional_t<std::is_const_v<Byte>, const dmx::DmxBuffer, dmx::DmxBuffer>;
    std::span<Byte> bytes_;
public:
    explicit constexpr Slots(Owner& buffer) noexcept : bytes_{buffer.values()} {}
    Slots(Owner&&) = delete;
    [[nodiscard]] constexpr Result<uint8_t> read(std::size_t address) const noexcept {
        if (!address || address > dmx::kMaxSlots)
            return {Status::InvalidArgument, 0};
        const auto* p = mem::tryAt(bytes_, address - 1);
        if (!p) return {Status::Unavailable, 0};
        return {Status::Ok, *p};
    }
    [[nodiscard]] constexpr Result<std::span<Byte>> range(
            std::size_t address, std::size_t count) const noexcept {
        if (!address || !count || address > dmx::kMaxSlots || count > dmx::kMaxSlots - address + 1)
            return {Status::InvalidArgument, {}};
        if (address - 1 + count > bytes_.size())
            return {Status::Unavailable, {}};
        return {Status::Ok, bytes_.subspan(address - 1, count)};
    }
    [[nodiscard]] Status write(std::size_t address, std::span<const uint8_t> data) const noexcept
        requires (!std::is_const_v<Byte>) {
        auto dest = range(address, data.size());
        if (dest) std::memmove(dest.value.data(), data.data(), data.size());
        return dest.status;
    }
    [[nodiscard]] constexpr Status write(std::size_t address, uint8_t value) const noexcept
        requires (!std::is_const_v<Byte>) {
        auto dest = range(address, 1);
        if (dest) dest.value.front() = value;
        return dest.status;
    }
    constexpr void zero() const noexcept requires (!std::is_const_v<Byte>) {
        std::fill(bytes_.begin(), bytes_.end(), uint8_t{});
    }
    template<class Other>
    [[nodiscard]] constexpr bool operator==(Slots<Other> other) const noexcept {
        return std::ranges::equal(bytes_, other.bytes_);
    }
    template<class> friend class Slots;
};
inline auto slots(dmx::DmxBuffer& b) noexcept { return Slots<uint8_t>{b}; }
inline auto slots(const dmx::DmxBuffer& b) noexcept { return Slots<const uint8_t>{b}; }
void slots(const dmx::DmxBuffer&&) = delete;

enum class RxError : uint8_t { None, Framing, Overflow, InvalidLength, Driver };
struct Frame {
    uint64_t timestampUs{};
    uint32_t sequence{}; // receiver-local only
    uint32_t breakUs{}, mabUs{}; // zero means unavailable
    uint8_t startCode{};
    dmx::DmxBuffer buffer{};
    [[nodiscard]] bool hasBreak() const { return breakUs != 0; }
    [[nodiscard]] bool hasMab() const { return mabUs != 0; }
    // Call only for a completed, error-free driver packet including start code.
    [[nodiscard]] RxError capture(std::span<const uint8_t> packet, uint64_t nowUs,
                                  uint32_t localSequence, uint32_t brk = 0, uint32_t mab = 0) {
        if (packet.empty() || packet.size() > dmx::kMaxSlots + 1 ||
            (!packet.front() && packet.size() == 1))
            return RxError::InvalidLength;
        const auto code = packet.front();
        if (buffer.assign(packet.subspan(1)) != Status::Ok) return RxError::InvalidLength;
        timestampUs = nowUs;
        sequence = localSequence;
        breakUs = brk;
        mabUs = mab;
        startCode = code;
        return RxError::None;
    }
};
}
