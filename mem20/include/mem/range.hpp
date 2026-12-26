#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace mem {

// Offset and length in elements. The canonical empty descriptor is {0, 0}.
template<class Index = std::uint16_t>
struct Range {
    static_assert(std::is_unsigned_v<Index> && std::is_integral_v<Index>
                  && !std::is_same_v<Index, bool> && sizeof(Index) <= sizeof(std::size_t));

    Index first{};
    Index count{};

    [[nodiscard]] constexpr bool empty() const noexcept { return count == 0; }

    // Only use end() after checking the bounds of untrusted descriptors.
    [[nodiscard]] constexpr std::size_t end() const noexcept
    {
        return std::size_t{first} + count;
    }

    [[nodiscard]] constexpr bool fits(std::size_t capacity) const noexcept
    {
        return first <= capacity && count <= capacity - first;
    }

    constexpr bool operator==(const Range&) const = default;
};

static_assert(sizeof(Range<>) == 4);
static_assert(std::is_trivially_copyable_v<Range<>>);

} // namespace mem
