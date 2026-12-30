#include <modbus/slave.hpp>
#include <serial/simulator.hpp>
#include <cassert>
#include <vector>
#include <algorithm>
using namespace modbus;
using S = io::Status;
using Bytes = std::vector<uint8_t>;
struct Count : U16 {};
struct Color : U16 {};
struct Pressed : Bit {};
using Buttons = Bank<2, Holding<Color>, Input<Event<Count>>, Discrete<Event<Pressed>>>;
using Info = Bank<1, Holding<>, Input<U16>, Discrete<>>;
struct Mutex {
    bool held = false;
    void lock() {
        assert(!held);
        held = true;
    }
    void unlock() {
        assert(held);
        held = false;
    }
};
static uint32_t tick;
static uint32_t micros() noexcept {
    return tick;
}
struct Line {
    uint32_t firstPulse = 0, secondPulse = 0;
    bool lose = false;
    bool begin() { return true; }
    fast::Line activity() { return lose ? fast::Line::Active : fast::Line::Quiet; }
    bool dominant() {
        if (!firstPulse)
            firstPulse = tick;
        else if (!secondPulse)
            secondPulse = tick;
        return true;
    }
    void end() {}
};
struct Direction : serial::IDirectionControl {
    bool tx = false, defer = false;
    S setDirection(serial::Direction d) noexcept override {
        assert(tx != (d == serial::Direction::Transmit));
        if (tx && defer) {
            defer = false;
            return S::WouldBlock;
        }
        tx = !tx;
        return S::Ok;
    }
};
struct Receiver : IFrameReceiver {
    unsigned losses = 0;
    void arbitrationLost(misc::Micros, ArbitrationKind kind) noexcept override {
        assert(kind == ArbitrationKind::Events);
        ++losses;
    }
    Bytes data;
    io::Result<FrameInfo> receive(io::Bytes dst) noexcept override {
        if (data.empty())
            return {S::WouldBlock, {}};
        size_t n = data.size();
        std::copy(data.begin(), data.end(), dst.begin());
        data.clear();
        return {S::Ok, {n, tick}};
    }
};
static Bytes frame(Bytes b) {
    auto n = b.size();
    b.resize(n + 2);
    fast::seal(b.data(), uint16_t(n));
    return b;
}
int main() {
    Mutex mutex;
    Buttons b;
    Info info;
    StaticMap<Buttons, Info> m(LockRef::from(mutex));
    assert(m.add(info, {.input = 0}));
    assert(!m.add(b, {.holding = 0, .input = 0, .discrete = 0}));
    assert(m.access().size() == 1 && m.registeredEvents() == 0);
    assert(m.add(b, {.holding = 0, .input = 100, .discrete = 0}));
    assert(m.registeredEvents() == 4);
    serial::Simulator hw;
    serial::BufferedPort<serial::Simulator, 32, 2> uart(hw);
    assert(uart.open({}) == S::Ok);
    Line line;
    FastModbus fastBus(line, 115200, 11, 12);
    Workspace<64, 64> w;
    Direction dir;
    Receiver rx;
    Slave slave(RtuTransport{uart, micros, &rx, &dir}, m, w, fastBus);
    assert(!slave.stageEvents());
    assert(!slave.begin({17, 0xf0000001UL}) && !slave.begin({17, 0xf0000000UL}));
    assert(!slave.begin({17, 0x10000000, 10, 5000, true}));
    assert(!slave.begin({0}) && slave.begin({17, 0x0d005ca8, 10, 5000, true}));
    assert(!slave.begin({17}) && !m.add(info, {.input = 200}));
    tick = UINT32_MAX - 1000;
    auto transfer = [&](Bytes q, bool paused = false) {
        rx.data = frame(q);
        auto s = paused ? slave.submit(rx.receive(w.rx).value, true) : slave.poll();
        assert(s == S::WouldBlock || s == S::Ok);
        Bytes out;
        unsigned steps = 0;
        while (slave.busy()) {
            assert(++steps < 20000);
            ++tick;
            auto rc = slave.poll();
            assert(rc == S::WouldBlock || rc == S::Ok);
            assert(!mutex.held);
            uart.irq();
            uint8_t byte;
            if (hw.finish(byte)) {
                assert(dir.tx);
                out.push_back(byte);
            }
        }
        assert(!dir.tx && !mutex.held);
        if (!out.empty()) {
            assert(out.size() >= 5 && !fast::crc(out.data(), uint16_t(out.size())));
            out.resize(out.size() - 2);
        }
        return out;
    };
    auto poll = Bytes{253, 70, 16, 0, 248, 0, 0};
    auto ack = [&](const Bytes& reply) {
        auto q = poll;
        q[5] = 17;
        q[6] = reply.at(3);
        return transfer(q);
    };
    dir.defer = true;
    auto boot = transfer(poll);
    assert(!dir.defer && slave.statistics().responses == 1);
    assert(boot.size() == 10 && boot[7] == 15 && transfer(poll) == boot);
    assert(slave.statistics().eventAcks == 0);
    auto empty = ack(boot);
    assert(empty == Bytes({253, 70, 18}));
    assert(ack(boot) == empty && slave.statistics().eventAcks == 1);
    b.set<Count>(0, 4);
    assert(transfer({17, 70, 24, 5, 4, 0, 100, 1, 2}) == Bytes({17, 70, 24, 1, 1}));
    assert(transfer(poll) == empty);
    m.update([&] { b.set<Count>(0, 5); });
    assert(slave.stageEvents());
    line.lose = true;
    assert(transfer(poll).empty());
    line.lose = false;
    assert(rx.losses == 1);
    auto event = transfer(poll);
    assert(event.at(10) == 5);
    b.set<Count>(0, 6);
    assert(transfer(poll).at(10) == 5);
    auto newer = ack(event);
    assert(newer.at(10) == 6 && ack(newer) == empty);
    assert(slave.statistics().eventAcks == 3);
    const auto previous = b.get<Color>(0);
    assert(transfer({17, 6, 0, 0, 0, 7}, true) == Bytes({17, 0x86, 6}));
    assert(transfer({0, 6, 0, 0, 0, 7}, true).empty());
    assert(transfer({18, 6, 0, 0, 0, 7}, true).empty());
    assert(b.get<Color>(0) == previous);
    assert(transfer({0, 6, 0, 0, 0, 3}).empty() && b.get<Color>(0) == 3);
    assert(transfer({17, 3, 0, 0, 0, 1}) == Bytes({17, 3, 2, 0, 3}));
    assert(transfer({17, 4, 0, 100, 0, 1}) == Bytes({17, 4, 2, 0, 6}));
    rx.data = {17, 6, 0, 0, 0, 9, 0, 0};
    assert(slave.poll() == S::DataError && b.get<Color>(0) == 3);
    assert(slave.statistics().crcErrors == 1 && slave.statistics().arbitrationLost == 1);
    assert(slave.statistics().lastBadHeader == 0x00081106u);
    rx.data = frame(poll);
    assert(slave.poll() == S::WouldBlock);
    tick += 1200;
    assert(!slave.stageEvents());
    assert(slave.poll() == S::Timeout && slave.statistics().arbitrationLate == 1);
    assert(rx.losses == 2 && slave.statistics().arbitrationLost == 1);
    assert(transfer(poll) == empty);
    line.firstPulse = line.secondPulse = 0;
    const auto start = tick;
    auto scan = transfer({253, 70, 1});
    assert(scan == Bytes({253, 70, 3, 13, 0, 92, 168, 17}));
    assert(line.firstPulse == start + 1005 && line.secondPulse == start + 1005 + 521);
    line.firstPulse = 0;
    const auto next = tick;
    assert(transfer({253, 70, 2}) == Bytes({253, 70, 4}));
    assert(line.firstPulse == next + 1005 + 1042);
    FrameReceiver chunks;
    uint8_t small[2]{};
    assert(!chunks.append(small, small, false, 0));
    assert(chunks.append(small, small, true, 1).status == S::Overflow);
    assert(chunks.append(small, small, true, 2).value.size == 2);
    StaticMap<Info> basic;
    assert(basic.add(info, {.input = 0}));
    Slave<decltype(basic), decltype(w), NoFast, NoDiagnostics> simple({uart, micros, &rx, &dir},
                                                                      basic, w);
    assert(simple.begin({17, 0xf0000001UL}));
    rx.data = frame(poll);
    assert(simple.poll() == S::Ok && !simple.busy());
    rx.data = frame({17, 4, 0, 0, 0, 1});
    assert(simple.poll() == S::WouldBlock);
    assert(simple.poll() == S::WouldBlock && dir.tx);
    tick += 100001;
    assert(simple.poll() == S::Timeout && !simple.busy() && !dir.tx);
}
