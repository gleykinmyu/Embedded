#pragma once

#include "detail/visit.hpp"

#include <array>
#include <bitset>
#include <cstddef>
#include <span>
#include <utility>

namespace mem {

template<class Base>
class PolySpan;

namespace detail {
template<class Storage>
constexpr auto indexedView(Storage&& items) {
    return std::span{std::forward<Storage>(items)};
}

template<class Base>
constexpr auto indexedView(PolySpan<Base> items) noexcept {
    return items;
}
} // namespace detail

template<class Base>
[[nodiscard]] Base* tryAt(PolySpan<Base> items, std::size_t index) noexcept {
    return items.tryAt(index);
}

// Borrow lvalue storage or a span. Never return a pointer into a temporary array.
template<class T, std::size_t N>
[[nodiscard]] constexpr T* tryAt(std::span<T, N> items, std::size_t index) noexcept {
    return index < items.size() ? items.data() + index : nullptr;
}

template<class Storage>
[[nodiscard]] constexpr auto tryAt(Storage& items,
                                   std::size_t index) noexcept(noexcept(std::span{items})) {
    return tryAt(std::span{items}, index);
}

// Search is read-only. The one-past-end index means no match.
template<class Storage, class Predicate>
[[nodiscard]] constexpr std::size_t findIndex(const Storage& items, Predicate&& predicate) {
    const auto view = detail::indexedView(items);
    for (std::size_t i = 0; i < view.size(); ++i) {
        if (predicate(std::as_const(view[i])))
            return i;
    }
    return view.size();
}

template<class Storage, class Fn>
constexpr void forEachIndexed(Storage&& items, Fn&& fn) {
    auto view = detail::indexedView(std::forward<Storage>(items));
    for (std::size_t i = 0; i < view.size(); ++i)
        if (detail::visit(fn, view[i], std::size_t{i}))
            break;
}

// A dynamic extent mismatch fails before any callback. Fixed extents must match.
template<class Storage, std::size_t N, class Fn>
[[nodiscard]] bool forEachSelected(Storage&& items, const std::bitset<N>& mask, Fn&& fn) {
    auto view = detail::indexedView(std::forward<Storage>(items));
    static_assert(decltype(view)::extent == std::dynamic_extent || decltype(view)::extent == N,
                  "mask size must match the number of slots");
    if (view.size() != N)
        return false;

    for (std::size_t i = 0; i < N; ++i) {
        if (mask[i] && detail::visit(fn, view[i], std::size_t{i}))
            break;
    }
    return true;
}

} // namespace mem
