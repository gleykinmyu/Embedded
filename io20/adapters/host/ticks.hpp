#pragma once
#include <limits>
#include <timing/timestamp.hpp>

namespace io::fs::detail {
constexpr timing::Timestamp fromTicks(std::uint64_t ticks) noexcept {
    constexpr auto kEpoch = 11644473600ULL;
    const auto seconds = ticks / 10000000ULL;
    if (seconds < kEpoch || seconds - kEpoch > (std::numeric_limits<timing::Timestamp>::max)())
        return timing::kUnknownTime;
    return timing::Timestamp(seconds - kEpoch);
}
} // namespace io::fs::detail
