#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <span>
#include <type_traits>

namespace mem {

// Borrows one homogeneous array. Index the actual element type before upcasting.
template<class Base>
class PolySpan {
    static_assert(std::is_class_v<Base> && !std::is_volatile_v<Base>);
    template<class>
    friend class PolySpan;

    using Raw = std::remove_const_t<Base>;
    using Access = const Raw* (*)(const void*, std::size_t) noexcept;

    template<class D>
    static constexpr bool compatible =
        std::derived_from<D, Raw> && std::is_convertible_v<D*, Base*>;

    template<class D>
    static const Raw* access(const void* data, std::size_t i) noexcept {
        return static_cast<const D*>(data) + i;
    }

    static Base* element(const void* data, Access get, std::size_t i) noexcept {
        // Mutable views can only be built from mutable elements. The shared
        // const accessor lets a read-only view reuse the same dispatch function.
        return const_cast<Base*>(get(data, i));
    }

public:
    using element_type = Base;
    using value_type = Raw;
    using size_type = std::size_t;
    static constexpr size_type extent = std::dynamic_extent;

    constexpr PolySpan() noexcept = default;

    template<class D, size_type N>
        requires compatible<D>
    constexpr PolySpan(std::span<D, N> items) noexcept
        : data_(items.data()), size_(items.size()), get_(&access<D>) {}

    template<class D, size_type N>
        requires compatible<D>
    constexpr PolySpan(D (&items)[N]) noexcept : PolySpan(std::span{items}) {}

    template<class D, size_type N>
        requires compatible<D>
    constexpr PolySpan(std::array<D, N>& items) noexcept : PolySpan(std::span{items}) {}

    template<class D, size_type N>
        requires compatible<const D>
    constexpr PolySpan(const std::array<D, N>& items) noexcept : PolySpan(std::span{items}) {}

    template<class D, size_type N>
    PolySpan(const std::array<D, N>&&) = delete;

    template<class D>
        requires(std::is_const_v<Base> && std::is_same_v<D, Raw>)
    constexpr PolySpan(const PolySpan<D>& other) noexcept
        : data_(other.data_), size_(other.size_), get_(other.get_) {}

    [[nodiscard]] constexpr size_type size() const noexcept { return size_; }
    [[nodiscard]] constexpr bool empty() const noexcept { return size_ == 0; }

    [[nodiscard]] Base& operator[](size_type i) const noexcept { return *element(data_, get_, i); }

    [[nodiscard]] Base* tryAt(size_type i) const noexcept {
        return i < size_ ? element(data_, get_, i) : nullptr;
    }

    // Iterators borrow the array directly and survive destruction of the view.
    class iterator {
        friend class PolySpan;
        const void* data_{};
        Access get_{};
        size_type index_{};

        constexpr iterator(const PolySpan& view, size_type i) noexcept
            : data_(view.data_), get_(view.get_), index_(i) {}

    public:
        using iterator_category = std::forward_iterator_tag;
        using difference_type = std::ptrdiff_t;
        using value_type = Raw;
        using pointer = Base*;
        using reference = Base&;

        constexpr iterator() noexcept = default;
        reference operator*() const noexcept { return *operator->(); }
        pointer operator->() const noexcept { return element(data_, get_, index_); }
        iterator& operator++() noexcept {
            ++index_;
            return *this;
        }
        iterator operator++(int) noexcept {
            auto old = *this;
            ++*this;
            return old;
        }
        bool operator==(const iterator&) const = default;
    };

    [[nodiscard]] constexpr iterator begin() const noexcept { return {*this, 0}; }
    [[nodiscard]] constexpr iterator end() const noexcept { return {*this, size_}; }

private:
    const void* data_{};
    size_type size_{};
    Access get_{};
};

} // namespace mem
