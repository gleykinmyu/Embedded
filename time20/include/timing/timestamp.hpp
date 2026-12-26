#pragma once

#include <cstdint>

namespace timing {

#ifdef TIME20_TIMESTAMP64
using Timestamp = std::uint64_t;
#else
using Timestamp = std::uint32_t;
#endif
inline constexpr Timestamp kUnknownTime = 0;

} // namespace timing
