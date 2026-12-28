#pragma once
#include "unit.hpp"

namespace timing {

// While running, value_ is the start tick. While stopped it holds the result.
// Durations are modulo 2^32 ticks.
template<Unit U>
class BasicStopwatch {
    uint32_t value_{};
    bool running_{};

public:
    static constexpr Unit unit = U;
    [[nodiscard]] constexpr bool isRunning() const noexcept { return running_; }

    constexpr void start(uint32_t now) noexcept {
        value_ = now;
        running_ = true;
    }

    [[nodiscard]] constexpr uint32_t elapsed(uint32_t now) const noexcept {
        return running_ ? now - value_ : value_;
    }

    constexpr uint32_t stop(uint32_t now) noexcept {
        value_ = elapsed(now);
        running_ = false;
        return value_;
    }

    constexpr void reset() noexcept { *this = {}; }
};

using Stopwatch = BasicStopwatch<Unit::Milliseconds>;
using StopwatchUs = BasicStopwatch<Unit::Microseconds>;
} // namespace timing
