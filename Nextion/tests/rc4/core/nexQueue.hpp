#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace nex::detail {
// Single-owner FIFO. SlidingLog needs two writable runs without copying.
template<class T, std::size_t N>
class Queue {
    static_assert(N > 0);
    std::array<T, N> data_{};
    std::size_t first_{}, count_{};

public:
    struct Linear { T* data; std::size_t n; };
    std::size_t size() const noexcept { return count_; }
    std::size_t space() const noexcept { return N - count_; }
    bool empty() const noexcept { return count_ == 0; }
    bool push(const T& value) noexcept {
        if (!space()) return false;
        data_[(first_ + count_) % N] = value;
        ++count_;
        return true;
    }
    void drop(std::size_t n) noexcept {
        if (n > count_) n = count_;
        first_ = (first_ + n) % N;
        count_ -= n;
    }
    bool pop(T& value) noexcept {
        if (empty()) return false;
        value = data_[first_];
        drop(1);
        return true;
    }
    std::uint8_t peekLinear(Linear (&out)[2]) noexcept {
        if (empty()) return 0;
        const auto available = N - first_;
        out[0] = {data_.data() + first_, count_ < available ? count_ : available};
        if (count_ <= available) return 1;
        out[1] = {data_.data(), count_ - available};
        return 2;
    }
};
} // namespace nex::detail
