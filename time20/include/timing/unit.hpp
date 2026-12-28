#pragma once
#include <stdint.h>
#if __has_include(<cstdint>)
#include <cstdint>
#endif

namespace timing {
enum class Unit { Milliseconds, Microseconds };
} // namespace timing
