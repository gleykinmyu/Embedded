#pragma once
#include <modbus/register_access.hpp>

namespace modbus {

// A single reader selects a physical slot. The producer never changes its snapshot.
template<size_t N>
class EventHistoryBank {
public:
    static constexpr size_t kAreaCount = 2, kEventCount = 0, capacity = N;
    static constexpr uint16_t defaultBase = 800, wordCount = 12;

private:
    static_assert(N && N <= 32768 && !(N & (N - 1)));
    struct Event {
        uint32_t ms;
        uint16_t channel, value;
    };
    Event slots[N]{};
    uint16_t words[wordCount]{}; // session, next sequence, count, snapshot
    uint32_t next = 0;
    bool initialized = false, attached = false;

    void put32(size_t i, uint32_t value) {
        words[i] = uint16_t(value >> 16);
        words[i + 1] = uint16_t(value);
    }

    static Result select(void* ctx, uint16_t, uint16_t, const uint16_t* src) {
        auto& h = *static_cast<EventHistoryBank*>(ctx);
        const auto slot = *src;
        if (slot >= h.words[4])
            return Result::IllegalValue;
        const auto& event = h.slots[slot];
        // The newest sequence with these low bits owns this slot, even
        // across uint32_t rollover. No sequence field is needed per event.
        const uint32_t last = h.next - 1u;
        const uint32_t sequence = last - ((last - slot) & uint32_t(N - 1));
        h.words[5] = slot;
        h.put32(6, sequence);
        h.put32(8, event.ms);
        h.words[10] = event.channel;
        h.words[11] = event.value;
        return Result::Ok;
    }

public:
    EventHistoryBank() = default;
    EventHistoryBank(const EventHistoryBank&) = delete;
    EventHistoryBank& operator=(const EventHistoryBank&) = delete;

    bool init(uint32_t session) {
        if (initialized)
            return false;
        put32(0, session);
        words[5] = 0xffff;
        initialized = true;
        return true;
    }

    bool register_mb(RegisterAccess& regs, Addresses a) {
        if (!initialized || attached || a.discrete != Addresses::none || a.coils != Addresses::none)
            return false;
        const auto base = a.holding == Addresses::none ? defaultBase : a.holding;
        if (base >= Addresses::none)
            return false;
        const auto input = a.input == Addresses::none ? base + 2 : a.input;
        if (input > Addresses::none - wordCount)
            return false;
        AreaSpec specs[] = {
            {AreaType::Holding, uint16_t(base), 1, words + 5, nullptr, this, select},
            {AreaType::Input, uint16_t(input), wordCount, words}
        };
        attached = regs.add_areas(specs, kAreaCount);
        return attached;
    }

    // Like direct Bank mutations, call inside map.update() when sharing the map.
    bool push(uint32_t ms, uint16_t channel, uint16_t value) {
        if (!initialized)
            return false;
        slots[next & (N - 1)] = {ms, channel, value};
        put32(2, ++next);
        if (words[4] < N)
            ++words[4];
        return true;
    }
};
} // namespace modbus
