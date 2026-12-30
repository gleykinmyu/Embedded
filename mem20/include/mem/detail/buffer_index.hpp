#pragma once
#include <cstdint>
#ifdef __AVR__
#include <util/atomic.h>
#else
#include <atomic>
#endif

namespace mem {
struct Local {};
// Single Producer, Single Consumer. Exactly one writer and one reader.
struct Spsc {};

namespace detail {
template<class I, class Mode>
class BufferIndex;

template<class I>
class BufferIndex<I, Local> {
    I value{};

public:
    I load() const noexcept { return value; }
    void store(I x) noexcept { value = x; }
};

template<class I>
class BufferIndex<I, Spsc> {
#ifdef __AVR__
    // Single-core main/ISR handoff. Byte accesses are indivisible, but the
    // payload must still stay on the correct side of index publication.
    volatile I value{};

public:
    I load() const noexcept {
        I result;
        if constexpr (sizeof(I) == 1)
            result = value;
        else {
            ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
                result = value;
            }
        }
        asm volatile("" ::: "memory");
        return result;
    }
    void store(I x) noexcept {
        asm volatile("" ::: "memory");
        if constexpr (sizeof(I) == 1)
            value = x;
        else {
            ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
                value = x;
            }
        }
    }
#else
    static_assert(std::atomic<I>::is_always_lock_free);
    std::atomic<I> value{};

public:
    I load() const noexcept { return value.load(std::memory_order_acquire); }
    void store(I x) noexcept { value.store(x, std::memory_order_release); }
#endif
};
}
}
