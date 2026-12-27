#include <cassert>
#include <cstdio>
#include <deque>
#include <random>
#include <serial/simulator.hpp>
using namespace serial;
using R = io::Status;
int main() {
    Simulator hw;
    BufferedPort<Simulator, 3, 2, Diagnostics> p(hw);
    IPort& port = p;
    IDiagnostics& diag = p;
    uint8_t b[5]{1, 2, 3, 4, 5}, x;
    assert(port.read(b).status == R::NotOpen && port.write(b).status == R::NotOpen);
    assert(port.close() == R::NotOpen && port.sync() == R::NotOpen && !port.txIdle());
    assert(port.open({.baud = 0}) == R::InvalidArgument);
    assert(port.open({.parity = Parity(7)}) == R::InvalidArgument);
    assert(port.open({.baud = 250000}) == R::Ok && port.open({}) == R::NotReady);
    assert(port.write({}) && port.read({}) && port.read(b).status == R::WouldBlock);
    auto w = port.write(b);
    assert(w.value == 2 && w.status == R::WouldBlock && !port.writable());
    assert(!port.write(b).value && port.close() == R::WouldBlock);
    p.irq();
    assert(port.discardTx() == R::Ok);
    assert(!port.txIdle() && port.sync() == R::WouldBlock && port.setBaud(115200) == R::WouldBlock);
    assert(hw.finish(x) && x == 1 && port.txIdle());
    assert(port.setBaud(2000000) == R::Unsupported && port.config().baud == 250000);
    hw.inject(33);
    assert(port.setBaud(9600) == R::WouldBlock);
    p.irq();
    assert(port.setBaud(9600) == R::Ok && port.available() == 1);
    assert(port.read(b).value == 1 && b[0] == 33);
    for (auto i : {1, 2, 3, 4}) {
        hw.inject(i);
        p.irq();
    }
    assert(port.available() == 3 && port.status().has(Error::RxOverflow));
    auto r = port.read(b);
    assert(r.value == 3 && r.status == R::Overflow && b[0] == 1 && b[2] == 3);
    assert(port.takeErrors().has(Error::RxOverflow) && port.status().flags == Error::None);
    hw.inject(7, Error::Noise | Error::Framing | Error::Parity);
    p.irq();
    assert(port.read(b).status == R::DataError && !port.available());
    hw.inject(1);
    hw.inject(2);
    p.irq();
    assert(port.takeErrors().has(Error::Overrun));
    hw.inject(1, Error::Hardware);
    p.irq();
    assert(port.takeErrors().result() == R::IoError);
    auto s = diag.statistics();
    assert(s.rxPeak == 3 && s.txPeak == 2 && s.txBytes == 1 && s.rxBytes == 4);
    assert(s.rxOverflows == 1 && s.noiseErrors == 1 && s.framingErrors == 1 &&
           s.parityErrors == 1 && s.overrunErrors == 1 && s.hardwareErrors == 1);
    diag.resetStatistics();
    assert(!diag.statistics().rxBytes);
    hw.inject(77);
    assert(port.discardRx() == R::Ok && !hw.pending());
    auto key = hw.lock();
    hw.inject(1);
    (void)port.takeErrors();
    assert(!hw.pending());
    hw.unlock(key);
    assert(hw.pending());
    p.irq();
    assert(port.close() == R::Ok);
    assert(port.open({}) == R::Ok && !port.available());
    std::mt19937 rng(0x4311);
    std::deque<uint8_t> rx, tx;
    for (unsigned i = 0; i < 200000; ++i) {
        auto u = uint8_t(rng());
        switch (rng() % 7) {
        case 0:
        case 1: {
            bool space = tx.size() < 2 + unsigned(!hw.txIdle());
            auto a = port.write({&u, 1});
            assert(a.value == space);
            if (a.value)
                tx.push_back(u);
            break;
        }
        case 2:
            if (hw.finish(x)) {
                assert(!tx.empty() && x == tx.front());
                tx.pop_front();
            }
            continue;
        case 3:
            hw.inject(u);
            if (rx.size() < 3)
                rx.push_back(u);
            break;
        case 4: {
            auto a = port.read({&x, 1});
            assert(a.value == !rx.empty());
            if (a.value) {
                assert(x == rx.front());
                rx.pop_front();
            }
            break;
        }
        case 5:
            assert(port.discardRx() == R::Ok);
            rx.clear();
            break;
        default:
            port.takeErrors();
            break;
        }
        if (hw.pending())
            p.irq();
        assert(port.available() == rx.size());
        assert(port.writable() + tx.size() == 2 + unsigned(!hw.txIdle()));
    }
    while (!tx.empty()) {
        if (hw.pending())
            p.irq();
        assert(hw.finish(x) && x == tx.front());
        tx.pop_front();
    }
    assert(port.sync() == R::Ok);
    assert(port.configure({.baud = 19200, .dataBits = DataBits::Seven, .parity = Parity::Even}) ==
           R::Ok);
    uint8_t mixed[] = {42, 128};
    auto partial = port.write(mixed);
    assert(partial.status == R::InvalidArgument && partial.value == 1);
    p.irq();
    assert(hw.finish(x) && x == 42 && port.close() == R::Ok);
    puts("PASS UART lifecycle, faults and 200000 simulated events");
}
