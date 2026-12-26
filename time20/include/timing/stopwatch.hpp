#pragma once
#include <cstdint>

namespace timing {

// While running, value_ is the start tick. While stopped it holds the result.
// Durations are modulo 2^32 milliseconds.
class Stopwatch {
    std::uint32_t value_{};
    bool running_{};

public:
    [[nodiscard]] constexpr bool isRunning() const noexcept { return running_; }

    constexpr void start(std::uint32_t now) noexcept {
        value_ = now;
        running_ = true;
    }

    [[nodiscard]] constexpr std::uint32_t elapsed(std::uint32_t now) const noexcept {
        return running_ ? now - value_ : value_;
    }

    constexpr std::uint32_t stop(std::uint32_t now) noexcept {
        value_ = elapsed(now);
        running_ = false;
        return value_;
    }

    constexpr void reset() noexcept { *this = {}; }
};

} // namespace timing
