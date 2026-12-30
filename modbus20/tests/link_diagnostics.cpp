#include <modbus/link_diagnostics.hpp>
#include <modbus/wirenboard.hpp>
#include <cassert>

using namespace modbus;

int main() {
    Statistics stats{};
    LinkRxCounters rx{};
    LinkDiagnosticsBank bank;
    WirenBoardBank wb;
    UnifiedMap<WirenBoardBank, LinkDiagnosticsBank> map;
    assert(wb.init({"test", "test", 42, {}}, {}));
    assert(map.add(wb, {}));
    assert(!map.add(bank, {}));
    assert(bank.init(stats, rx));
    assert(!map.add(bank, {.holding = 750}));
    assert(!map.add(bank, {.input = 270}));
    assert(!map.add(bank, {.input = 65507}));
    assert(map.add(bank, {}) && !map.add(bank, {.input = 900}));
    assert(!bank.init(stats, rx));
    assert(map.freeze() && !map.registeredEvents());

    // Change both sources after registration and check all word positions.
    rx = {0x10010, 0x20020};
    stats.crcErrors = 0x30030;
    stats.frameErrors = 0x40040;
    stats.ioErrors = 0x50050;
    stats.requests = 0x60060;
    stats.responses = 0x70070;
    stats.eventPolls = 0x80080;
    stats.eventPackets = 0x90090;
    stats.eventAcks = 0xa00a0;
    stats.arbitrationWon = 0xb00b0;
    stats.arbitrationLost = 0xc00c0;
    stats.arbitrationLate = 0xd00d0;
    stats.maxLatenessUs = 0xe00e0;
    stats.lastBadHeader = 0xf00f0;
    uint16_t words[30]{};
    auto& r = map.access();
    assert(r.input(750, 30, words) == Result::Ok);
    for (unsigned i = 0; i < 30; ++i)
        assert(words[i] == (1 + i / 2) * (i % 2 ? 16 : 1));
    rx.bytes = 0x12345678;
    assert(r.holding(751, 2, words) == Result::Ok && words[0] == 0x5678 && words[1] == 2);
    assert(r.input(779, 2, words) == Result::IllegalAddress);
    assert(r.writeHolding(750, 1, words) == Result::IllegalAddress);

    StaticMap<LinkDiagnosticsBank> separate;
    LinkDiagnosticsBank other;
    assert(other.init(stats, rx) && separate.add(other, {.input = 65506}));
    assert(separate.access().input(65506, 1, words) == Result::Ok && words[0] == 0x1234);
    assert(separate.access().input(65535, 1, words) == Result::Ok && words[0] == 0xf0);
    assert(separate.access().holding(65506, 1, words) == Result::IllegalAddress);
    assert(separate.access().input(750, 1, words) == Result::IllegalAddress);
}
