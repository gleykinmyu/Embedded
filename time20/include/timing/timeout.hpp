#pragma once
#include <cstdint>

namespace timing {
// Poll a monotonic millisecond clock. Bit 31 marks an armed timer.
// Both duration and polling lateness must fit in kMaxDuration. Expiry
// leaves the timer armed until stop() or an explicit restart.
class Timeout {
    static constexpr std::uint32_t kActive = std::uint32_t{1} << 31;
    static constexpr std::uint32_t kMask = kActive - 1;
    static constexpr std::uint32_t kHalfRange = kActive >> 1;

    std::uint32_t value_{};

public:
    static constexpr std::uint32_t kStopped = 0;
    static constexpr std::uint32_t kMaxDuration = kHalfRange - 1;

    constexpr Timeout() noexcept = default;
    constexpr Timeout(std::uint32_t now, std::uint32_t duration) noexcept {
        start(now, duration);
    }

    [[nodiscard]] constexpr bool isRunning() const noexcept {
        return (value_ & kActive) != 0;
    }
    constexpr void stop() noexcept { value_ = kStopped; }

    // Saturate oversized durations. Zero expires immediately, even at tick zero.
    constexpr void start(std::uint32_t now, std::uint32_t duration) noexcept {
        if (duration > kMaxDuration) duration = kMaxDuration;
        value_ = (now + duration) | kActive;
    }
    constexpr void startOnce(std::uint32_t now, std::uint32_t duration) noexcept {
        if (!isRunning()) start(now, duration);
    }
    [[nodiscard]] constexpr bool timedOut(std::uint32_t now) const noexcept {
        return isRunning() && ((now - value_) & kMask) < kHalfRange;
    }
    [[nodiscard]] constexpr std::uint32_t remaining(std::uint32_t now) const noexcept {
        return isRunning() && !timedOut(now) ? (value_ - now) & kMask : 0;
    }
};
} // namespace timing
