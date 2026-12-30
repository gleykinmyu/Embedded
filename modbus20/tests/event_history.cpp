#include <modbus/event_history.hpp>
#include <modbus/link_diagnostics.hpp>
#include <modbus/wirenboard.hpp>
#include <array>
#include <cassert>

using namespace modbus;
int main() {
    using History = EventHistoryBank<4>;
    History history;
    UnifiedMap<History> map;
    auto& regs = map.access();
    assert(!map.add(history, {}) && !history.push(0, 0, 0));
    assert(history.init(0x12345678));
    assert(!map.add(history, {.holding = 65523}));
    assert(!map.add(history, {.input = 65525}));
    assert(!map.add(history, {.coils = 0}));
    assert(!map.add(history, {.holding = 100, .input = 101}));
    assert(!regs.size());
    assert(map.add(history, {.holding = 100}) && !history.init(42));
    StaticMap<History> other;
    assert(!other.add(history, {}));
    assert(map.freeze() && !map.registeredEvents());
    NanoBackend slave(regs, 17);
    assert(slave.ok());
    uint8_t response[64]{};
    auto choose = [&](uint16_t slot, bool valid = true) {
        uint8_t q[]{6, 0, 100, uint8_t(slot >> 8), uint8_t(slot)};
        auto n = slave.process(q, sizeof q, response, sizeof response);
        if (valid)
            assert(n == sizeof q && !memcmp(q, response, n));
        else
            assert(n == 2 && response[0] == 0x86 && response[1] == 3);
    };
    using Words = std::array<uint16_t, 12>;
    auto read = [&]() {
        uint8_t q[]{4, 0, 102, 0, 12};
        assert(slave.process(q, sizeof q, response, sizeof response) == 26);
        assert(response[0] == 4 && response[1] == 24);
        Words w{};
        for (unsigned i = 0; i < w.size(); ++i)
            w[i] = fast::be(response + 2 + 2 * i);
        return w;
    };
    choose(0, false);
    assert(read()[5] == 0xffff);
    history.push(0x10203040, 7, 1);
    history.push(0x10203041, 7, 0);
    choose(2, false);
    choose(1);
    assert((read() == Words{0x1234, 0x5678, 0, 2, 2, 1, 0, 1, 0x1020, 0x3041, 7, 0}));
    choose(0);
    for (unsigned i = 2; i <= 5; ++i)
        history.push(i, 8, 0);
    auto frozen = read();
    assert((frozen == Words{0x1234, 0x5678, 0, 6, 4, 0, 0, 0, 0x1020, 0x3040, 7, 1}));
    choose(4, false);
    assert(read() == frozen);
    uint8_t bad[]{6, 0, 100, 0, 1, 0};
    assert(slave.process(bad, sizeof bad, response, sizeof response) == 2);
    assert(response[0] == 0x86 && read() == frozen);
    choose(0);
    assert(read()[7] == 4);
    for (uint32_t i = 6; i <= 65537; ++i)
        history.push(i, 9, uint16_t(i));
    for (uint32_t i = 65534; i <= 65537; ++i) {
        choose(i % 4);
        auto w = read();
        assert(w[2] == 1 && w[3] == 2 && w[4] == 4);
        assert(w[5] == i % 4 && (uint32_t(w[6]) << 16 | w[7]) == i);
        assert(w[8] == w[6] && w[9] == w[7] && w[10] == 9 && w[11] == uint16_t(i));
    }
    uint16_t word{};
    assert(regs.holding(100, 1, &word) == Result::Ok && word == 1);
    assert(regs.holding(113, 1, &word) == Result::Ok && word == 1);
    assert(regs.writeHolding(107, 1, &word) == Result::IllegalAddress);

    EventHistoryBank<1> small;
    StaticMap<decltype(small)> separate;
    assert(small.init(42) && separate.add(small, {.holding = 65535, .input = 65524}));
    separate.update([&] { assert(small.push(1, 2, 3)); });
    auto& access = separate.access();
    assert(access.holding(65524, 1, &word) == Result::IllegalAddress);
    word = 0;
    assert(access.writeHolding(65535, 1, &word) == Result::Ok);
    assert(small.push(4, 5, 6));
    assert(access.input(65535, 1, &word) == Result::Ok && word == 3);

    Statistics stats{};
    LinkRxCounters rx{};
    LinkDiagnosticsBank diagnostics;
    WirenBoardBank wb;
    History log;
    UnifiedMap<WirenBoardBank, LinkDiagnosticsBank, History> combined;
    assert(wb.init({"test", "test", 42, {}}, {}) && combined.add(wb, {}));
    assert(diagnostics.init(stats, rx) && combined.add(diagnostics, {}));
    assert(log.init(7) && combined.add(log, {}) && combined.freeze());
    assert(combined.access().input(807, 1, &word) == Result::Ok && word == 0xffff);
    assert(combined.access().holding(800, 1, &word) == Result::Ok && word == 0xffff);
}
