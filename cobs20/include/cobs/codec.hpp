#pragma once
#include <misc/result.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace cobs {
using Input = std::span<const std::byte>;
using Output = std::span<std::byte>;
enum class Status : std::uint8_t { Ok, NoSpace, Malformed, Overflow, NeedMore, Frame, TooLarge };
using Result = misc::Result<std::size_t, Status>;

namespace detail {
constexpr std::size_t runLimit = 254;
constexpr Result bound(std::size_t n, std::size_t overhead) noexcept {
    const auto extra = n / runLimit + overhead;
    if (n > (std::numeric_limits<std::size_t>::max)() - extra)
        return {Status::Overflow, 0};
    return {Status::Ok, n + extra};
}
} // namespace detail

constexpr Result maxEncodedSize(std::size_t n) noexcept {
    return detail::bound(n, 1);
}
constexpr Result maxFrameSize(std::size_t n) noexcept {
    return detail::bound(n, 2);
}

namespace detail {
constexpr Result pack(Input input, Output out, bool framed) noexcept {
    const auto limit = bound(input.size(), framed ? 2 : 1);
    if (!limit)
        return limit;
    // A tight destination may fit despite being smaller than the upper bound.
    if (out.size() < limit.value) {
        std::size_t needed = input.size() + (framed ? 2 : 1);
        unsigned run = 0;
        for (auto b : input) {
            if (b == std::byte{})
                run = 0;
            else if (++run == runLimit) {
                ++needed;
                run = 0;
            }
        }
        if (out.size() < needed)
            return {Status::NoSpace, 0};
    }
    std::size_t code = 0, next = 1;
    for (auto b : input) {
        if (b != std::byte{}) {
            out[next++] = b;
            if (next - code <= runLimit)
                continue;
        }
        out[code] = static_cast<std::byte>(next - code);
        code = next++;
    }
    out[code] = static_cast<std::byte>(next - code);
    if (framed)
        out[next++] = std::byte{};
    return {Status::Ok, next};
}
} // namespace detail

// All buffer operations require disjoint input and output. Failure leaves output intact.
constexpr Result encode(Input input, Output out) noexcept {
    return detail::pack(input, out, false);
}
constexpr Result encodeFrame(Input input, Output out) noexcept {
    return detail::pack(input, out, true);
}

constexpr Result decode(Input body, Output out) noexcept {
    if (body.empty())
        return {Status::Malformed, 0};
    std::size_t needed = 0;
    for (std::size_t i = 0; i < body.size();) {
        const auto code = std::to_integer<unsigned>(body[i++]);
        if (!code || code - 1 > body.size() - i)
            return {Status::Malformed, 0};
        for (unsigned j = 1; j < code; ++j)
            if (body[i++] == std::byte{})
                return {Status::Malformed, 0};
        needed += code - 1;
        if (code != 255 && i < body.size())
            ++needed;
    }
    if (needed > out.size())
        return {Status::NoSpace, 0};
    std::size_t n = 0;
    for (std::size_t i = 0; i < body.size();) {
        const auto code = std::to_integer<unsigned>(body[i++]);
        for (unsigned j = 1; j < code; ++j)
            out[n++] = body[i++];
        if (code != 255 && i < body.size())
            out[n++] = std::byte{};
    }
    return {Status::Ok, n};
}

struct [[nodiscard]] Event {
    std::size_t consumed;
    Status status;
    Input payload;
};

template<std::size_t MaxPayload>
class Receiver {
    std::array<std::byte, MaxPayload> data_{};
    std::size_t size_{};
    std::uint8_t remaining_{};
    bool started_{}, zero_{}, dropping_{};

public:
    constexpr void reset() noexcept {
        size_ = remaining_ = 0;
        started_ = zero_ = dropping_ = false;
    }
    constexpr void discardUntilDelimiter() noexcept {
        reset();
        dropping_ = true;
    }

    // Frame borrows data_ until the next feed, reset or discard on this receiver.
    constexpr Event feed(Input chunk) noexcept {
        std::size_t used = 0;
        for (auto b : chunk) {
            ++used;
            if (b == std::byte{}) {
                if (!started_) {
                    reset();
                    continue;
                }
                const auto status = remaining_ ? Status::Malformed : Status::Frame;
                const auto length = remaining_ ? 0 : size_;
                reset();
                return {used, status, Input{data_}.first(length)};
            }
            if (dropping_)
                continue;
            if (remaining_ || zero_) {
                if (size_ == MaxPayload) {
                    discardUntilDelimiter();
                    return {used, Status::TooLarge, {}};
                }
                if (remaining_) {
                    data_[size_++] = b;
                    --remaining_;
                    continue;
                }
                // Only a following code confirms the preceding implicit zero.
                data_[size_++] = std::byte{};
            }
            started_ = true;
            remaining_ = std::to_integer<std::uint8_t>(b) - 1;
            zero_ = b != std::byte{0xff};
        }
        return {used, Status::NeedMore, {}};
    }
};
} // namespace cobs
