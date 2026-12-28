#pragma once
#include <modbus/bank.hpp>
#include <modbus/register_access.hpp>
#include <modbus/fast/device.hpp>
#include <array>

namespace modbus {
template<size_t N>
struct Areas {
    static constexpr size_t count = N;
};
template<size_t N>
struct Events {
    static constexpr size_t count = N;
};

// One non-owning entry per event-producing bank, not per field or register.
// Registration is single-threaded and must finish before the first request.
template<class A = Areas<16>, class E = Events<16>, size_t Sources = A::count,
         RegisterLayout Layout = RegisterLayout::Separate>
class RegisterMap {
public:
    static constexpr size_t areaCount = A::count, eventCount = E::count;
    static_assert(areaCount > 0 && eventCount <= 126);
    using Device = fast::Device<eventCount + 1>;

private:
    struct Source {
        void* bank;
        Addresses addr;
        bool (*bind)(Device&, Addresses);
        void (*drain)(void*, Device&, unsigned);
        unsigned base;
    };
    std::array<AreaSpec, areaCount> storage{};
    RegisterAccess regs;
    [[no_unique_address]] std::array<Source, eventCount ? Sources : 0> sources{};
    size_t used = 0, slots = 0;

public:
    explicit RegisterMap(LockRef lock = {}) : regs(storage.data(), areaCount, lock, Layout) {}
    RegisterMap(const RegisterMap&) = delete;
    RegisterMap& operator=(const RegisterMap&) = delete;
    RegisterAccess& access() noexcept { return regs; }
    auto lock() { return regs.lock(); }
    template<class Fn>
    void update(Fn&& fn) {
        auto guard = lock();
        fn();
    }
    bool freeze() { return regs.size() && (regs.frozen() || regs.freeze()); }
    size_t registeredEvents() const noexcept { return slots; }

    template<class B>
    bool add(B& b, Addresses a) {
        if (regs.frozen())
            return false;
        if constexpr (B::kEventCount) {
            if (used >= sources.size() || B::kEventCount > eventCount - slots)
                return false;
            for (size_t i = 0; i < used; ++i)
                if (sources[i].bank == &b)
                    return false;
        }
        if (!b.register_mb(regs, a))
            return false;
        if constexpr (B::kEventCount) {
            b.clearChanges();
            sources[used++] = {
                &b, a,
                [](Device& d, Addresses addr) {
                    bool ok = true;
                    B::describe(addr, [&](unsigned type, unsigned start, size_t n, unsigned bytes) {
                        for (size_t i = 0; i < n; ++i)
                            if (!d.bind(type, uint16_t(start + i), bytes))
                                ok = false;
                    });
                    return ok;
                },
                [](void* p, Device& d, unsigned base) {
                    static_cast<B*>(p)->drain(
                        [&](size_t i, uint16_t value) { d.changeAt(base + i, value); });
                },
                unsigned(slots)};
            slots += B::kEventCount;
        }
        return true;
    }

    bool bind(Device& device) const {
        for (size_t i = 0; i < used; ++i)
            if (!sources[i].bind(device, sources[i].addr))
                return false;
        return true;
    }
    // The drain is the linearization point for a subscription change.
    // Processing the PDU and serial transmission run outside the model lock.
    void drain(Device& device) {
        auto guard = lock();
        for (size_t i = 0; i < used; ++i) {
            auto& s = sources[i];
            s.drain(s.bank, device, s.base);
        }
    }
};
template<class... Banks>
using StaticMap = RegisterMap<Areas<(Banks::kAreaCount + ...)>, Events<(Banks::kEventCount + ...)>,
                              (size_t(Banks::kEventCount != 0) + ...)>;
template<class A, class E, size_t Sources = A::count>
using UnifiedRegisterMap = RegisterMap<A, E, Sources, RegisterLayout::Unified>;

template<class... Banks>
using UnifiedMap =
    UnifiedRegisterMap<Areas<(Banks::kAreaCount + ...)>, Events<(Banks::kEventCount + ...)>,
                       (size_t(Banks::kEventCount != 0) + ...)>;
} // namespace modbus
