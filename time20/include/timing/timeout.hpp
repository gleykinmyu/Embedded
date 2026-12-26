#pragma once
#include <cstdint>

namespace timing {
// Poll a monotonic uint32_t millisecond clock. Delay and lateness < 2^31 ms.
// Zero is reserved for stopped. A deadline at tick zero moves to tick one.
// Expiry does not disarm the timer: repeated polling and startOnce are safe.
class Timeout {
    std::uint32_t expires_{};
public:
    static constexpr std::uint32_t kStopped = 0;
    [[nodiscard]] constexpr bool isRunning() const noexcept { return expires_ != kStopped; }
    constexpr void stop() noexcept { expires_ = kStopped; }
    constexpr void start(std::uint32_t now, std::uint32_t duration) noexcept {
        expires_ = now + duration;
        if (!isRunning()) ++expires_;
    }
    constexpr void startOnce(std::uint32_t now, std::uint32_t duration) noexcept {
        if (!isRunning()) start(now, duration);
    }
    [[nodiscard]] constexpr bool timedOut(std::uint32_t now) const noexcept {
        return isRunning() && (now - expires_) < (std::uint32_t{1} << 31);
    }
    // Remaining milliseconds to the stored deadline, including the tick-zero
    // adjustment made by start(). Stopped and expired timers have no budget.
    [[nodiscard]] constexpr std::uint32_t remaining(std::uint32_t now) const noexcept {
        return isRunning() && !timedOut(now) ? expires_ - now : 0;
    }
};
} // namespace timing
