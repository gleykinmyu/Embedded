#pragma once
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace modbus {
// Dirty notifications may be consumed outside the bank lock. Prefer narrow
// atomic words on targets without native 32-bit atomics.
template<std::size_t N>
class DirtyMask {
    static_assert(N > 0);
    using Word = std::conditional_t<std::atomic<std::uint32_t>::is_always_lock_free, std::uint32_t,
                                    std::uint8_t>;
    static constexpr std::size_t width = sizeof(Word) * 8;

public:
    static constexpr std::size_t kWords = 1 + (N - 1) / width;

    void mark(std::size_t i) { mark_range(i, 1); }

    void mark_range(std::size_t first, std::size_t count) {
        if (first >= N)
            return;
        if (count > N - first)
            count = N - first;
        while (count) {
            const auto shift = first % width;
            const auto run = count < width - shift ? count : width - shift;
            const auto mask = run == width ? Word(~Word{0}) : Word(((Word{1} << run) - 1) << shift);
            words_[first / width].fetch_or(mask, std::memory_order_release);
            first += run;
            count -= run;
        }
    }
    void mark_all() { mark_range(0, N); }
    void clear() {
        for (auto& w : words_)
            w.store(0, std::memory_order_release);
    }
    bool any() const {
        for (const auto& w : words_)
            if (w.load(std::memory_order_acquire))
                return true;
        return false;
    }
    template<class Fn>
    void take(Fn&& fn) {
        for (std::size_t i = 0; i < kWords; ++i) {
            Word bits = words_[i].exchange(0, std::memory_order_acq_rel);
            while (bits) {
                fn(i * width + std::countr_zero(bits));
                bits &= bits - 1;
            }
        }
    }

private:
    std::array<std::atomic<Word>, kWords> words_{};
};
} // namespace modbus
