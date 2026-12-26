#pragma once

#include <timing/clock.hpp>
#include <atomic>
#include <limits>

namespace timing {

class SoftwareClock final : public IAdjustableClock {
    static_assert(std::atomic<Timestamp>::is_always_lock_free,
                  "SoftwareClock requires lock-free Timestamp loads and stores");

public:
    [[nodiscard]] Timestamp now() const noexcept override
    {
        return _time.load(std::memory_order_relaxed);
    }

    [[nodiscard]] bool set(Timestamp timestamp) noexcept override
    {
        _remainder = 0;
        _time.store(timestamp, std::memory_order_relaxed);
        return true;
    }

    [[nodiscard]] bool set(Timestamp timestamp, std::uint32_t nowMs) noexcept
    {
        _last = nowMs;
        _started = true;
        return set(timestamp);
    }

    void process(std::uint32_t nowMs) noexcept
    {
        const std::uint32_t elapsed = nowMs - _last;
        _last = nowMs;
        if (!_started) {
            _started = true;
            return;
        }
        const auto current = now();
        if (!current)
            return;

        // Split first so even UINT32_MAX + 999 ms is handled exactly.
        const auto fraction = elapsed % 1000 + _remainder;
        const auto advance = elapsed / 1000 + fraction / 1000;
        _remainder = fraction % 1000;
        if (advance > (std::numeric_limits<Timestamp>::max)() - current)
            (void)set(kUnknownTime);
        else if (advance)
            _time.store(current + advance, std::memory_order_relaxed);
    }

private:
    std::atomic<Timestamp> _time{kUnknownTime};
    std::uint32_t _last = 0;
    std::uint16_t _remainder = 0;
    bool _started = false;
};

} // namespace timing
