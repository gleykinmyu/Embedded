#pragma once
#include <cstdint>

namespace misc {

using Millis = std::uint32_t;
using Micros = std::uint32_t;

// Monotonic counters, wrapping modulo 2^32. Use one clock per deadline.
using MillisFn = Millis (*)() noexcept;
using MicrosFn = Micros (*)() noexcept;

// Zero returns immediately. Positive delays wait at least the requested
// duration and may overshoot due to scheduling or hardware resolution.
using DelayMsFn = void (*)(Millis) noexcept;
using DelayUsFn = void (*)(Micros) noexcept;

// Supply both callbacks. Drivers needing only one can take it directly.
struct TimeFunctions {
    MillisFn millis;
    DelayMsFn delayMs;
};

} // namespace misc
