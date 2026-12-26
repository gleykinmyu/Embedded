#pragma once

#include <array>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace mem {

// Invoke factory(index) in ascending order. Each prvalue initializes its final slot.
template<std::size_t N, class Factory>
[[nodiscard]] constexpr auto makeArray(Factory&& factory)
    noexcept(noexcept(factory(std::size_t{})))
{
    using T = decltype(factory(std::size_t{}));
    static_assert(std::is_object_v<T> && !std::is_array_v<T>,
                  "makeArray requires a factory returning an object by value");

    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return std::array<T, N>{factory(std::size_t{I})...};
    }(std::make_index_sequence<N>{});
}

} // namespace mem
