#pragma once
#include <span>
#include <type_traits>
#include <cstdint>
namespace mem {
template<class T>
class SplitSpan {
public:
    using element_type = T;
    using size_type = std::size_t;

private:
    using S = std::span<T>;
    S a_{}, b_{};

public:
    constexpr SplitSpan() noexcept = default;
    // Precondition: disjoint ranges, combined byte count fits size_t.
    constexpr explicit SplitSpan(S a, S b = {}) noexcept
        : a_(a.empty() ? b : a), b_(a.empty() ? S{} : b) {}
    template<class U>
        requires std::is_convertible_v<U (*)[], T (*)[]>
    constexpr SplitSpan(SplitSpan<U> x) noexcept : a_(x.first()), b_(x.second()) {}
    constexpr S first() const noexcept { return a_; }
    constexpr S second() const noexcept { return b_; }
    constexpr std::size_t size() const noexcept { return a_.size() + b_.size(); }
    constexpr std::size_t size_bytes() const noexcept { return size() * sizeof(T); }
    constexpr bool empty() const noexcept { return a_.empty(); }
    constexpr bool contiguous() const noexcept { return b_.empty(); }
    constexpr T& operator[](std::size_t i) const noexcept {
        return i < a_.size() ? a_[i] : b_[i - a_.size()];
    }
    // Same bounds preconditions as std::span::subspan.
    [[nodiscard]] constexpr SplitSpan subspan(std::size_t pos,
                                              std::size_t n = std::dynamic_extent) const noexcept {
        if (n == std::dynamic_extent)
            n = size() - pos;
        if (pos >= a_.size())
            return SplitSpan(b_.subspan(pos - a_.size(), n));
        auto k = a_.size() - pos;
        if (n <= k)
            return SplitSpan(a_.subspan(pos, n));
        return SplitSpan(a_.subspan(pos), b_.first(n - k));
    }
};
}
