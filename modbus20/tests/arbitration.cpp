#include "virtual_bus.hpp"
#include <cstdio>
using namespace lab;

Bytes poll(uint8_t ack = 0, uint8_t flag = 0, uint8_t from = 1) {
    return frame({253, 0x46, 0x10, from, 248, ack, flag});
}
void events() {
    VirtualBus bus;
    for (int i = 64; i; --i)
        bus.add(uint8_t(i), 0x0d000000u + i);
    Bytes q = poll();
    for (int i = 1; i <= 64; ++i) {
        auto r = bus.broadcast(q, 10);
        assert(r.size() == 12 && r[0] == i && r[2] == 0x11 && r[7] == 15);
        q = poll(r[0], r[3]);
    }
    assert(bus.broadcast(q, 10)[2] == 0x12);
    for (auto& n : bus.nodes) {
        n.request(frame({n.id, 0x46, 0x18, 5, 4, 0, 100, 1, uint8_t(n.id % 3 == 0 ? 2 : 1)}));
        assert(n.reply.length && n.send()[4] == 1);
        assert(n.device.changeAt(0, 0x7000 + n.id));
    }
    q = poll();
    for (int p = 2; p >= 1; --p)
        for (int i = 1; i <= 64; ++i) {
            if ((i % 3 == 0 ? 2 : 1) != p)
                continue;
            auto r = bus.broadcast(q, 10);
            assert(r.size() == 14 && r[2] == 0x11 && r[0] == i && r[10] == i && r[11] == 0x70);
            if (i == 3) {
                assert(bus.broadcast(poll(), 10) == r);
                assert(bus.nodes[64 - i].device.changeAt(0, 0xbeef));
                auto retry = bus.broadcast(poll(), 10);
                assert(retry.size() == r.size() && retry[4] == 2 && r[4] == 1);
                retry[4] = 1;
                seal(retry.data(), uint16_t(retry.size() - 2));
                assert(retry == r);
                r = bus.broadcast(poll(r[0], r[3]), 10);
                assert(r[0] == 3 && r[10] == 0xef && r[11] == 0xbe);
            }
            q = poll(r[0], r[3]);
        }
    assert(bus.broadcast(q)[2] == 0x12);
    assert(bus.broadcast(poll(0, 0, 65)).empty());
    assert(bus.broadcast(poll(0, 0, 42))[2] == 0x12 &&
           bus.nodes[64 - 42].engine.state() == State::Won);
    auto bad = poll();
    bad.back() ^= 1;
    assert(bus.broadcast(bad).empty());
    assert(!bus.collisions && !bus.late && !bus.failures);
    printf("events: 64 slaves, %u rounds, %u losses, 0 collisions, ACK/retry OK\n", bus.rounds,
           bus.losses);
}
void discovery() {
    unsigned rounds = 0;
    for (auto baud : {9600u, 38400u, 57600u, 115200u, 230400u, 460800u})
        for (uint8_t fc : {0x46, 0x60}) {
            VirtualBus bus(baud);
            std::vector<uint32_t> serials;
            for (unsigned i = 0; i < 64; ++i) {
                auto sn = uint32_t(0x0d000000u + ((i * 37) % 64) * 0x10003u);
                bus.add(uint8_t(i + 1), sn);
                serials.push_back(sn);
            }
            std::sort(serials.begin(), serials.end());
            for (auto sn : serials) {
                auto r =
                    bus.broadcast(frame({253, fc, uint8_t(sn == serials.front() ? 1 : 2)}), 10);
                assert(r.size() == 10 && r[2] == 3 &&
                       (uint32_t(be(&r[3])) << 16 | be(&r[5])) == sn);
            }
            assert(bus.broadcast(frame({253, fc, 2}), 10)[2] == 4);
            assert(bus.broadcast(frame({253, fc, 1}), 10)[2] == 3);
            assert(!bus.collisions && !bus.late && !bus.failures);
            rounds += bus.rounds;
        }
    printf("discovery: 64 slaves, 6 baud rates, 2 modes, %u rounds, 0 collisions\n", rounds);
}
void edges() {
    for (uint8_t fc : {0x46, 0x60}) {
        // The highest unscanned key must beat the lowest completion key.
        VirtualBus boundary;
        boundary.add(1, 0);
        boundary.add(2, 0xefffffffUL);
        assert(boundary.broadcast(frame({253, fc, 1}), 10).at(7) == 1);
        assert(boundary.broadcast(frame({253, fc, 2}), 10).at(7) == 2);
        assert(boundary.broadcast(frame({253, fc, 2}), 10).at(2) == 4);
        assert(!boundary.collisions);
    }
    for (unsigned bit = 0; bit < 32; ++bit) {
        VirtualBus bus;
        bus.add(1, 0);
        auto& n = bus.add(2, uint32_t(1) << bit);
        assert(bus.broadcast(frame({253, 0x46, 1}), 10)[7] == 1);
        assert(n.engine.state() == State::Lost && n.engine.index() == 32 - bit);
    }
    VirtualBus bus;
    auto& n = bus.add(1, 123);
    assert(bus.broadcast(poll(), 0, 1, 0).empty());
    assert(bus.broadcast(poll(), 0, 1, 12).empty() && bus.late == 2);
    n.line.fault = true;
    assert(bus.broadcast(poll()).empty());
    n.line.fault = false;
    n.line.txFault = true;
    assert(bus.broadcast(poll()).empty() && bus.failures == 2);
    n.line.txFault = false;
    assert(bus.broadcast(poll())[2] == 0x11 && n.line.releases == 5);
    bus.add(2, 123);
    assert(bus.broadcast(frame({253, 0x46, 1})).empty() && bus.collisions == 1 && bus.winners == 2);
    Schedule s;
    assert(!s.configure(0, 11, false, 12) && !s.configure(115200, 11, false, 77));
    assert(s.configure(115200, 11, false, 12));
    ArbitrationEngine<> dyn(n.line, s);
    assert(!dyn.start({0, 33, false}, 0));
    assert(dyn.start({0, 12, false}, 0) && !dyn.start({0, 12, false}, 0));
    assert(dyn.step(904) == State::Waiting);
    dyn.cancel();
    dyn.cancel();
    assert(!n.line.owned && dyn.step(1000) == State::Idle);
    puts("edges: 32 losing positions, late start/end, errors, cancel, duplicate SN detected OK");
}
void stress() {
    constexpr unsigned count = 64, rounds = 2048;
    VirtualBus bus;
    for (unsigned i = 0; i < count; ++i)
        bus.add(uint8_t(i + 1), 0x0d000000 + i);
    for (auto& n : bus.nodes) {
        n.request(poll());
        auto boot = n.send();
        n.request(poll(n.id, boot[3]));
        assert(n.out[2] == 0x12);
    }
    std::mt19937 random{0x575242};
    std::vector<unsigned> ids;
    for (unsigned i = 0; i < count; ++i)
        ids.push_back(i);
    for (unsigned k = 0; k < rounds; ++k) {
        // Random subsets, mixed priority and independent wake-up jitter.
        // The expected winner is calculated separately from the wire.
        std::shuffle(ids.begin(), ids.end(), random);
        unsigned limit = 1 + random() % count;
        uint8_t from = uint8_t(1 + random() % count);
        unsigned expected = 0, best = 0;
        for (unsigned j = 0; j < count; ++j) {
            auto& n = bus.nodes[ids[j]];
            unsigned p = j < limit ? 1 + random() % 2 : 0;
            // Disable before reconfiguring to discard the previous round's events.
            n.request(frame({n.id, 0x46, 0x18, 5, 4, 0, 100, 1, 0}));
            n.request(frame({n.id, 0x46, 0x18, 5, 4, 0, 100, 1, uint8_t(p)}));
            assert(n.device.changeAt(0, uint16_t(k)) == bool(p));
            if (n.id >= from && (p > best || (p == best && (!expected || n.id < expected)))) {
                best = p;
                expected = n.id;
            }
        }
        bus.epoch = UINT32_MAX - random() % 3000;
        auto r = bus.broadcast(poll(0, 0, from), 12);
        assert(bus.winners == 1 && bus.nodes[expected - 1].engine.state() == State::Won);
        if (best)
            assert(r.size() == 14 && r[0] == expected && r[10] == uint8_t(k) &&
                   r[11] == uint8_t(k >> 8));
        else
            assert(r.size() == 5 && r[2] == 0x12);
    }
    assert(!bus.collisions && !bus.failures && !bus.late);
    printf("stress: %u rounds, %u slaves, jitter 0..12 us, 0 collisions\n", rounds, count);
}
void wbTiming() {
    struct Rate { uint32_t baud, first, width; };
    for (auto r : {Rate{9600,3670,13}, Rate{19200,1840,16}, Rate{38400,1339,16},
                   Rate{57600,1172,16}, Rate{115200,1005,20}}) {
        for (unsigned stops : {1u, 2u}) {
            Schedule schedule;
            assert(schedule.configure(r.baud, 11, false, 44, stops));
            auto phase = schedule.initialPhase();
            auto t = schedule.first();
            for (unsigned i = 0; i <= 32; ++i) {
                auto start = r.first + (2-stops)*((1000000+r.baud/2)/r.baud);
                assert(t == start + (i*r.width*1000000+r.baud-1)/r.baud);
                t += schedule.advance(phase);
            }
        }
    }
    VirtualBus bus;
    auto& node = bus.add(108, 0x78292);
    node.request(poll());
    assert(node.reply.arb.key == 0x96c);
    auto boot = node.send();
    node.request(poll(108, boot[3]));
    assert(node.reply.arb.key == 0xf6c);
    node.request(frame({108, 70, 24, 5, 4, 0, 100, 1, 2}));
    node.send();
    assert(node.device.changeAt(0, 1));
    node.request(poll());
    assert(node.reply.arb.key == 0x86c);
}
int main() {
    wbTiming();
    events();
    discovery();
    edges();
    stress();
}
