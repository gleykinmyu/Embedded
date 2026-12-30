#pragma once
#include <stdint.h>
#ifdef __AVR__
#include <util/atomic.h>
#else
#include <atomic>
#endif

namespace boot {
// Protocol operations have a single writer. Other tasks or ISRs may observe.
class UpdateOwner {
#ifdef __AVR__
    volatile uint32_t id_{};
public:
    uint32_t load() const noexcept {
        uint32_t value;
        ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { value=id_; }
        return value;
    }
    void store(uint32_t value) noexcept {
        ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { id_=value; }
    }
#else
    std::atomic<uint32_t> id_{0};
public:
    uint32_t load() const noexcept {return id_.load(std::memory_order_acquire);}
    void store(uint32_t value) noexcept {id_.store(value,std::memory_order_release);}
#endif
};
}
