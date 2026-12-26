#pragma once
#include <cstdint>
#include <span>

namespace io {
using Bytes = std::span<std::uint8_t>;
using ConstBytes = std::span<const std::uint8_t>;
} // namespace io
