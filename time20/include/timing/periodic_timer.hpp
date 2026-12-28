#pragma once
#include "unit.hpp"

namespace timing {

// Caller-driven periodic timer. The first event is one period after start.
// Poll before a full uint32_t wrap since the last accounted boundary.
template<Unit U>
class BasicPeriodicTimer {
    uint32_t boundary_{};
    uint32_t period_{};

public:
    static constexpr Unit unit = U;
    [[nodiscard]] constexpr bool isRunning() const noexcept { return period_ != 0; }
    constexpr void stop() noexcept { period_ = 0; }

    // Zero disables the timer, even if it was running.
    constexpr bool start(uint32_t now, uint32_t period) noexcept {
        boundary_ = now;
        period_ = period;
        return isRunning();
    }

    // Consume all elapsed periods in O(1), keeping the original phase.
    [[nodiscard]] constexpr uint32_t poll(uint32_t now) noexcept {
        const uint32_t delta = now - boundary_;
        if (!period_ || delta < period_)
            return 0;
        const auto periods = delta / period_;
        boundary_ += periods * period_;
        return periods;
    }
};

using PeriodicTimer = BasicPeriodicTimer<Unit::Milliseconds>;
using PeriodicTimerUs = BasicPeriodicTimer<Unit::Microseconds>;
} // namespace timing
