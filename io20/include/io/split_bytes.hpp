#pragma once
#include <mem/split_span.hpp>
#include <cstdint>

namespace io {
using SplitBytes = mem::SplitSpan<std::uint8_t>;
using ConstSplitBytes = mem::SplitSpan<const std::uint8_t>;
} // namespace io
