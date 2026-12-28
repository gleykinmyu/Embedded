#include "../examples/wb/panel.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <serial/simulator.hpp>
#include <vector>

using namespace wb;
using Bytes = std::vector<uint8_t>;
using S = io::Status;
struct Line {
    bool begin() { return true; }
    fast::Line activity() { return fast::Line::Quiet; }
    bool dominant() { return true; }
    void end() {}
};
struct Hardware : serial::Simulator {
    S next = S::Ok;
    S apply(const serial::Config& c) noexcept {
        if (next != S::Ok)
            return std::exchange(next, S::Ok);
        return Simulator::apply(c);
    }
};
uint32_t now = UINT32_MAX - 1000;
static void identity() {
    char model[21] = "DO24";
    char signature[4] = {'D', 'O', '2', '4'};
    WirenBoardBank service;
    assert(!service.init({"", "sig", 42, {}}, {}));
    assert(!service.init({"model", "", 42, {}}, {}));
    assert(!service.init({"123456789012345678901", "sig", 42, {}}, {}));
    assert(!service.init({"model", "1234567890123", 42, {}}, {}));
    assert(!service.init({"model", "sig", 42, {}, "12345678901234567890123456"}, {}));
    assert(!service.init({"model", "sig", 42, {}, "bad\n"}, {}));
    assert(service.init({model,
                         signature,
                         0x56789abc,
                         {255, 255, 255, 99},
                         MODBUS_WB_FLASH("1234567890123456789012345"),
                         0x1234abcd0011ffffULL},
                        {}));
    UnifiedMap<WirenBoardBank> map;
    assert(map.add(service, {}));
    auto& regs = map.access();
    std::array<uint16_t, 8> words{};
    words[4] = 0xffff;
    assert(regs.holding(200, 5, words.data()) == Result::Ok);
    assert((words == std::array<uint16_t, 8>{'D', 'O', '2', '4', 0}));
    words = {0, 0, 0, 0, 0xffff};
    assert(regs.input(290, 5, words.data()) == Result::Ok);
    assert((words == std::array<uint16_t, 8>{'D', 'O', '2', '4', 0}));
    assert(regs.holding(219, 3, words.data()) == Result::Ok);
    assert(words[0] == 0 && words[1] == '1' && words[2] == '2');
    assert(regs.input(244, 1, words.data()) == Result::Ok && words[0] == '5');
    assert(regs.input(244, 2, words.data()) == Result::IllegalAddress);
    assert(regs.holding(264, 8, words.data()) == Result::Ok);
    assert(
        (words == std::array<uint16_t, 8>{'9', '9', 0x1234, 0xabcd, 0x11, 0xffff, 0x5678, 0x9abc}));
}

int main() {
    identity();
    Hardware hw;
    serial::BufferedPort<Hardware, 256, 2> uart(hw);
    assert(uart.open({.baud = 115200, .stopBits = serial::StopBits::Two}) == S::Ok);
    Model m;
    assert(m.init());
    Workspace<> w;
    Line line;
    FastModbus link(line, 115200, 11, 12);
    Slave slave({uart, []() noexcept { return now; }}, m.map, w, link);
    assert(
        slave.begin({uint8_t(m.service.settings().address), m.service.serialNumber(), 0, 3000000}));
    unsigned round = 0;
    auto transact = [&](Bytes q, bool bad = false, S outcome = S::Ok) {
        ++round;
        auto before = hw.settings;
        uint32_t old = hw.settings.baud;
        auto end = now;
        std::copy(q.begin(), q.end(), w.rx.begin());
        auto n = fast::seal(w.rx.data(), uint16_t(q.size()));
        if (bad)
            w.rx[n - 1] ^= 1;
        auto s = slave.submit({n, end});
        if (m.service.awaitingApply() && slave.busy()) {
            assert(m.service.finish(slave, uart, link, S::Ok) == S::WouldBlock);
            assert(hw.settings == before);
        }
        bool scan = q[0] == 253 && (q[2] == 1 || q[2] == 2);
        bool event = q[0] == 253 && q[2] == 16;
        if ((scan || event) && slave.busy()) {
            fast::Arbitration a{0, uint8_t(scan ? 32 : 12), q[1] == 96};
            assert(slave.nextDeadline() == end + a.deadline(old, 0, m.service.settings().bits()));
        }
        Bytes out;
        unsigned steps = 0;
        while (slave.busy()) {
            assert(++steps < 512);
            if (int32_t(slave.nextDeadline() - now) > 0)
                now = slave.nextDeadline();
            s = slave.poll();
            uart.irq();
            uint8_t byte;
            if (hw.finish(byte)) {
                assert(hw.settings == before);
                out.push_back(byte);
                now += (1000000UL * m.service.settings().bits() + old - 1) / old;
            }
            assert(hw.settings == before);
        }
        assert(uart.txIdle());
        auto result = m.service.finish(slave, uart, link, s);
        if (result == S::WouldBlock) {
            assert(hw.settings == before);
            result = m.service.finish(slave, uart, link, s);
        }
        assert(result == outcome);
        assert(hw.settings.baud == 100UL * m.service.settings().baud);
        assert(hw.settings == m.service.settings().config());
        if (!out.empty()) {
            assert(out.size() >= 5 && fast::crc(out.data(), uint16_t(out.size())) == 0);
            out.resize(out.size() - 2);
        }
        now += 50000;
        return out;
    };
    auto write = [](uint16_t code) {
        return Bytes{17, 6, 0, 110, uint8_t(code >> 8), uint8_t(code)};
    };
    auto read = [&](uint16_t code) {
        assert(transact({17, 3, 0, 110, 0, 1}) ==
               Bytes({17, 3, 2, uint8_t(code >> 8), uint8_t(code)}));
    };
    read(1152);
    assert(transact({17, 70, 24, 5, 4, 1, 244, 1, 2}) == Bytes({17, 70, 24, 1, 1}));
    const Bytes poll{253, 70, 16, 0, 248, 0, 0};
    auto boot = transact(poll);
    assert(boot.at(7) == 15);
    assert(transact({253, 70, 16, 0, 248, 17, boot[3]}) == Bytes({253, 70, 18}));
    m.buttons.set<Clicks>(0, 23);
    auto event = transact(poll);
    assert(event.at(10) == 23);
    for (auto code : codes) {
        auto request = write(code);
        assert(transact(request) == request);
        read(code);
        assert(transact(poll) == event);
        for (uint8_t fc : {70, 96})
            assert(transact({253, fc, 1}) == Bytes({253, fc, 3, 13, 0, 92, 168, 17}));
    }
    assert(transact({253, 70, 16, 0, 248, 17, event[3]}) == Bytes({253, 70, 18}));
    assert(transact(write(1152)) == write(1152));
    assert(transact(write(123)) == Bytes({17, 134, 3}));
    assert(transact(write(96), true, S::DataError).empty());
    assert(transact({17, 16, 0, 110, 0, 2, 4, 0, 96, 0, 3}) == Bytes({17, 144, 3}));
    assert(transact({17, 16, 0, 108, 0, 4, 8, 0, 1, 0, 2, 0, 96, 0, 4}) == Bytes({17, 144, 2}));
    read(1152);
    hw.next = S::IoError;
    transact(write(96), false, S::IoError);
    read(1152);
    hw.next = S::WouldBlock;
    assert(transact({17, 16, 0, 110, 0, 1, 2, 0, 96}) == Bytes({17, 16, 0, 110, 0, 1}));
    read(96);
    assert(transact({253, 70, 8, 13, 0, 92, 168, 6, 0, 110, 1, 128}) ==
           Bytes({253, 70, 9, 13, 0, 92, 168, 6, 0, 110, 1, 128}));
    read(384);
    assert(transact({0, 6, 0, 110, 4, 128}).empty());
    read(1152);
    auto q = write(96);
    std::copy(q.begin(), q.end(), w.rx.begin());
    assert(slave.submit({fast::seal(w.rx.data(), 6), now}) == S::WouldBlock);
    slave.cancel();
    assert(m.service.finish(slave, uart, link, S::Timeout) == S::Timeout);
    read(1152);
    assert(transact({17, 3, 0, 110, 0, 3}) == Bytes({17, 3, 6, 4, 128, 0, 0, 0, 2}));
    assert(transact({17, 16, 0, 110, 0, 3, 6, 0, 96, 0, 1, 0, 1}) == Bytes({17, 16, 0, 110, 0, 3}));
    assert(hw.settings.parity == serial::Parity::Odd &&
           hw.settings.stopBits == serial::StopBits::One);
    assert(transact({17, 6, 0, 111, 0, 2}) == Bytes({17, 6, 0, 111, 0, 2}));
    assert(hw.settings.parity == serial::Parity::Even);
    assert(transact({17, 6, 0, 112, 0, 2}) == Bytes({17, 6, 0, 112, 0, 2}));
    assert(m.service.settings().bits() == 12 && transact(poll) == Bytes({253, 70, 18}));
    assert(transact({17, 16, 0, 111, 0, 2, 4, 0, 0, 0, 1}) == Bytes({17, 16, 0, 111, 0, 2}));
    assert(m.service.settings().bits() == 10 && transact(poll) == Bytes({253, 70, 18}));
    assert(transact({17, 6, 0, 112, 0, 0}) == Bytes({17, 134, 3}));
    assert(transact({17, 16, 0, 110, 0, 3, 6, 4, 128, 0, 0, 0, 2}) ==
           Bytes({17, 16, 0, 110, 0, 3}));
    assert(transact({17, 6, 0, 128, 0, 0}) == Bytes({17, 134, 3}));
    assert(transact({17, 6, 0, 128, 0, 248}) == Bytes({17, 134, 3}));
    m.buttons.set<Clicks>(0, 24);
    auto snapshot = transact(poll);
    assert(snapshot.at(10) == 24);
    assert(transact({17, 6, 0, 128, 0, 29}) == Bytes({17, 6, 0, 128, 0, 29}));
    assert(transact({17, 3, 0, 128, 0, 1}).empty());
    assert(transact({29, 3, 0, 128, 0, 1}) == Bytes({29, 3, 2, 0, 29}));
    assert(transact({253, 70, 1}) == Bytes({253, 70, 3, 13, 0, 92, 168, 29}));
    snapshot[0] = 29;
    assert(transact(poll) == snapshot);
    assert(transact({253, 70, 16, 0, 248, 29, snapshot[3]}) == Bytes({253, 70, 18}));
    assert(transact({253, 70, 8, 13, 0, 92, 168, 6, 0, 128, 0, 17}) ==
           Bytes({253, 70, 9, 13, 0, 92, 168, 6, 0, 128, 0, 17}));
    m.service.setUptime(0x10002);
    assert(transact({17, 4, 0, 104, 0, 2}) == Bytes({17, 4, 4, 0, 1, 0, 2}));
    assert(transact({17, 4, 0, 200, 0, 20}).size() == 43);
    assert(transact({17, 4, 0, 200, 0, 2}) == Bytes({17, 4, 4, 0, 'L', 0, 'V'}));
    assert(transact({17, 4, 0, 250, 0, 4}) == Bytes({17, 4, 8, 0, '0', 0, '.', 0, '1', 0, '.'}));
    assert(transact({17, 4, 1, 14, 0, 2}) == Bytes({17, 4, 4, 13, 0, 92, 168}));
    assert(transact({17, 4, 1, 34, 0, 12}).size() == 27);
    assert(transact({17, 4, 1, 64, 0, 8}) ==
           Bytes({17, 4, 16, 0, 0, 0, 1, 0, 0, 255, 255, 0, 0, 0, 1, 0, 1, 0, 0}));
    assert(transact({17, 6, 0, 120, 0, 1}) == Bytes({17, 134, 2}));
    assert(transact({17, 4, 1, 244, 0, 1}) == Bytes({17, 4, 2, 0, 24}));
    for (uint8_t fc : {3, 4}) {
        assert(transact({17, fc, 0, 110, 0, 3}) == Bytes({17, fc, 6, 4, 128, 0, 0, 0, 2}));
        auto model = transact({17, fc, 0, 200, 0, 20});
        assert(model.size() == 43);
        for (unsigned i = 0; i < 20; ++i)
            assert(!model[3 + 2 * i] && model[4 + 2 * i] == "LVGLPanelTeaching-r6"[i]);
        assert(transact({17, fc, 1, 34, 0, 2}) == Bytes({17, fc, 4, 0, 'p', 0, '2'}));
    }
    assert(transact({17, 6, 0, 200, 0, 1}) == Bytes({17, 134, 2}));
    assert(transact({17, 16, 1, 14, 0, 1, 2, 0, 1}) == Bytes({17, 144, 2}));
    assert(transact({17, 3, 1, 14, 0, 2}) == Bytes({17, 3, 4, 13, 0, 92, 168}));
    AreaSpec storage[2]{};
    uint16_t data[2]{};
    AreaSpec overlap[] = {{AreaType::Input, 0, 1, data}, {AreaType::Holding, 0, 1, data + 1}};
    RegisterAccess unified(storage, 2, {}, RegisterLayout::Unified);
    assert(!unified.add_areas(overlap, 2) && !unified.size());
    RegisterAccess separate(storage, 2);
    assert(separate.add_areas(overlap, 2));
    assert(slave.statistics().arbitrationLate == 0);
    using Old = Bank<6, Holding<>, Input<Clicks>>;
    Old legacy;
    StaticMap<Old, WirenBoardBank> conflict;
    WirenBoardBank other;
    assert(!other.init({"Device", "Device", 42, {255, 255, 255, 127}}, {}));
    assert(other.init({"Device", "Device", 42, {255, 255, 255, 99}}, {}));
    assert(other.init({"Device", "Device", 42, {1, 2, 3, 0}}, {}));
    assert(conflict.add(legacy, {.input = 100}));
    assert(!conflict.add(other, {}) && conflict.access().size() == 1);
    using OldLabels = Bank<6, Holding<Registers<32>>>; // map 2, one byte per word
    OldLabels oldLabels;
    StaticMap<OldLabels, WirenBoardBank> collision;
    assert(collision.add(oldLabels, {.holding = 12}));
    assert(!collision.add(other, {}) && collision.access().size() == 1);
    static_assert(WbVersion{1, 2, 3, -10}.packed() == 0x01020309);
    static_assert(WbVersion{1, 2, 3, 0}.packed() == 0x01020380);
    static_assert(WbVersion{1, 2, 3, 1}.packed() == 0x01020381);
    printf("PASS %u exchanges, 8 rates, 10/11/12-bit symbols, TX complete, ACK, both scans, "
           "rollback, wrap\n",
           round);
}
