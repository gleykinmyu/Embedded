#pragma once
#include <modbus/slave.hpp>

namespace modbus {

// Driver-owned counters, updated by the polling task (not by an ISR).
struct LinkRxCounters {
    uint32_t bytes{}, errors{};
};

// One read-only input area. Bind the sources before registering the bank.
// Both sources must outlive the bank. Reads run under the map lock.
class LinkDiagnosticsBank {
public:
    static constexpr size_t kAreaCount = 1, kEventCount = 0;
    static constexpr uint16_t defaultBase = 750, wordCount = 30;

    LinkDiagnosticsBank() = default;
    LinkDiagnosticsBank(const LinkDiagnosticsBank&) = delete;
    LinkDiagnosticsBank& operator=(const LinkDiagnosticsBank&) = delete;

    bool init(const Statistics& stats, const LinkRxCounters& rx) {
        if (attached)
            return false;
        stats_ = &stats;
        rx_ = &rx;
        return true;
    }
    bool init(Statistics&&, const LinkRxCounters&) = delete;
    bool init(const Statistics&, LinkRxCounters&&) = delete;

    bool register_mb(RegisterAccess& regs, Addresses a) {
        if (!stats_ || attached || a.holding != Addresses::none ||
            a.discrete != Addresses::none || a.coils != Addresses::none)
            return false;
        const auto base = a.input == Addresses::none ? defaultBase : a.input;
        if (base > Addresses::none - wordCount)
            return false;
        AreaSpec area{AreaType::Input, uint16_t(base), wordCount, nullptr, nullptr,
                      this, nullptr, read};
        attached = regs.add_areas(&area, kAreaCount);
        return attached;
    }

private:
    const Statistics* stats_ = nullptr;
    const LinkRxCounters* rx_ = nullptr;
    bool attached = false;

    static Result read(void* ctx, uint16_t offset, uint16_t count, uint16_t* dst) {
        const auto& bank = *static_cast<const LinkDiagnosticsBank*>(ctx);
        const auto& s = *bank.stats_;
        const auto& rx = *bank.rx_;
        const uint32_t values[] = {
            rx.bytes, rx.errors, s.crcErrors, s.frameErrors, s.ioErrors,
            s.requests, s.responses, s.eventPolls, s.eventPackets, s.eventAcks,
            s.arbitrationWon, s.arbitrationLost, s.arbitrationLate,
            s.maxLatenessUs, s.lastBadHeader
        };
        static_assert(sizeof(values) == wordCount * sizeof(uint16_t));
        // RegisterAccess has already validated the range. Odd offsets and
        // single-word reads are valid. One snapshot per request.
        for (uint16_t i = 0; i < count; ++i) {
            const auto word = offset + i;
            const auto value = values[word / 2];
            dst[i] = uint16_t(word & 1 ? value : value >> 16);
        }
        return Result::Ok;
    }
};
} // namespace modbus
