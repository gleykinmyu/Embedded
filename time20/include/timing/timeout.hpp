#pragma once
#include "unit.hpp"

namespace timing {
// Poll a monotonic tick counter. Bit 31 marks an armed timer.
// Both duration and polling lateness must fit in kMaxDuration. Expiry
// leaves the timer armed until stop() or an explicit restart.
template<Unit U>
class BasicTimeout {
    static constexpr uint32_t kActive = uint32_t{1} << 31;
    static constexpr uint32_t kMask = kActive - 1;
    static constexpr uint32_t kHalfRange = kActive >> 1;

    uint32_t value_{};

public:
    static constexpr Unit unit = U;
    static constexpr uint32_t kStopped = 0;
    static constexpr uint32_t kMaxDuration = kHalfRange - 1;

    constexpr BasicTimeout() noexcept = default;
    constexpr BasicTimeout(uint32_t now, uint32_t duration) noexcept { start(now, duration); }

    [[nodiscard]] constexpr bool isRunning() const noexcept { return (value_ & kActive) != 0; }
    constexpr void stop() noexcept { value_ = kStopped; }

    // Saturate oversized durations. Zero expires immediately, even at tick zero.
    constexpr void start(uint32_t now, uint32_t duration) noexcept {
        if (duration > kMaxDuration)
            duration = kMaxDuration;
        value_ = (now + duration) | kActive;
    }
    constexpr void startOnce(uint32_t now, uint32_t duration) noexcept {
        if (!isRunning())
            start(now, duration);
    }
    [[nodiscard]] constexpr bool timedOut(uint32_t now) const noexcept {
        return isRunning() && ((now - value_) & kMask) < kHalfRange;
    }
    [[nodiscard]] constexpr uint32_t remaining(uint32_t now) const noexcept {
        return isRunning() && !timedOut(now) ? (value_ - now) & kMask : 0;
    }
};
using Timeout = BasicTimeout<Unit::Milliseconds>;
using TimeoutUs = BasicTimeout<Unit::Microseconds>;
} // namespace timing
