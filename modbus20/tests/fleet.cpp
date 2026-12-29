#include <modbus/master/controller.hpp>
#include "virtual_bus.hpp"
#include <cstdio>
using namespace modbus::master;
struct Bus {
    lab::VirtualBus wire;
    lab::Bytes reply;
    unsigned reads[248]{};
    bool bad = false, offline = false, loseAck = false;
    Step transmit(const uint8_t* p, uint16_t n) {
        assert(reply.empty() && !fast::crc(p, n));
        if (p[0] == 253) {
            if (loseAck && p[2] == 0x10 && p[5]) {
                loseAck = false;
                return Step::Ready;
            }
            reply = wire.broadcast({p, p + n}, 10);
        } else if (p[1] == 4) {
            ++reads[p[0]];
            if (offline && p[0] == 2)
                return Step::Ready;
            lab::Bytes bytes{p[0], 4, uint8_t(2 * p[5])};
            for (unsigned i = 0; i < p[5]; i++) {
                bytes.push_back(p[0]);
                bytes.push_back(i);
            }
            reply = lab::frame(bytes);
        } else if (p[0] != 65) {
            auto& node = wire.nodes.at(p[0] - 1);
            node.request({p, p + n});
            reply = node.send();
        } // Plain RTU node 65 ignores Fast subscriptions.
        if (bad && !reply.empty()) {
            reply.back() ^= 1;
            bad = false;
        }
        return Step::Ready;
    }
    Step release() { return Step::Ready; }
    Step receive(uint8_t* p, uint16_t cap, uint16_t& n) {
        if (reply.empty())
            return Step::Pending;
        assert(reply.size() <= cap);
        n = uint16_t(reply.size());
        memcpy(p, reply.data(), n);
        reply.clear();
        return Step::Ready;
    }
};
// Keep one ordinary node running across multiple complete clock cycles.
// A stalled recovery callback must prevent every subsequent transmission.
static void longRun() {
    Bus bus;
    Controller<Bus, 1> c(bus);
    assert(c.add(2, 4, 100, 1, Mode::Ordinary));
    assert(!c.snapshot(1));
    struct Recovery {
        unsigned calls = 0;
        Step operator()(uint32_t) {
            ++calls;
            return Step::Error;
        }
    } recovery;
    auto accept = [](uint8_t, const uint8_t*, uint8_t) {
        assert(false);
        return false;
    };
    uint32_t now = 0;
    for (unsigned i = 0; i < 2880000; ++i)
        assert(c.tick(now += 10000, recovery, accept) != Step::Error);
    assert(c.stats.reads > 60000 && !c.stats.probes && !c.stats.failures);
    bus.offline = true;
    for (unsigned i = 0; i < 100 && !c.recovering(); ++i)
        c.tick(now += 10000, recovery, accept);
    assert(c.recovering() && !c.snapshot(0)->valid);
    auto reads = bus.reads[2];
    for (unsigned i = 0; i < 100; i++)
        assert(c.tick(now += 10000, recovery, accept) == Step::Error);
    assert(recovery.calls == 100 && bus.reads[2] == reads);
    printf("PASS 28800 simulated seconds, reads=%u, blocked recovery calls=%u\n",
           unsigned(c.stats.reads), recovery.calls);
}
static void priorityWrites() {
    struct Link : Bus {
        unsigned attempts = 0;
        Step transmit(const uint8_t* p, uint16_t n) {
            if (p[1] != 5 && p[1] != 6)
                return Bus::transmit(p, n);
            assert(n == 8 && !fast::crc(p, n));
            if (++attempts < 3)
                reply.assign(p, p+n);
            return Step::Ready;
        }
    } link;
    Controller<Link, 1, 1, 16, 2> c(link, {0});
    assert(c.add(2, 4, 100, 1, Mode::Ordinary));
    assert(!c.enqueue({0,5,0,1}) && !c.enqueue({2,5,0,2}));
    assert(c.enqueue({2,5,0,1}) && c.enqueue({2,6,12,99}) && !c.enqueue({2,5,0,0}));
    uint32_t now = 0;
    auto run = [&](unsigned n) {
        while (n--)
            assert(c.tick(now += 1000, [](uint32_t){ return Step::Ready; },
                          [](uint8_t,const uint8_t*,uint8_t){ return false; }) != Step::Error);
    };
    WriteCompletion out;
    run(6);
    assert(link.attempts == 1 && !c.stats.reads);
    assert(c.takeWrite(out) && out.result == Result::Ok && out.command.fc == 5);
    run(12);
    assert(c.stats.reads && link.attempts == 2 && !c.snapshot(0)->valid);
    run(30);
    assert(c.snapshot(0)->valid && c.takeWrite(out) && out.command.value == 99);
    assert(c.enqueue({2,5,0,0}) && c.enqueue({2,6,12,42}));
    run(200);
    assert(c.takeWrite(out, true) && out.uncertain && out.result == Result::NoResponse);
    run(200);
    assert(link.attempts == 3 && !c.takeWrite(out) && c.stats.recoveries == 1);
    puts("PASS priority FIFO, fairness, timeout without replay and pending cancellation");
}

static void stationLoss() {
    Bus bus;
    Controller<Bus, 3> c(bus, {20000, 1000000, 20000, 10000000, 500000});
    assert(c.configureLine(115200, 11));
    assert(c.add(2, 4, 100, 1, Mode::Ordinary));
    assert(c.add(2, 4, 101, 1, Mode::Ordinary));
    assert(c.add(3, 4, 100, 1, Mode::Ordinary));
    auto accept = [](uint8_t, const uint8_t*, uint8_t) { return false; };
    uint32_t now = UINT32_MAX - 100000;
    auto run = [&](unsigned n) {
        while (n--)
            assert(c.tick(now += 1000, [](uint32_t) { return Step::Ready; }, accept) != Step::Error);
    };
    run(50);
    assert(!c.configureLine(9600, 11));
    assert(c.snapshot(0)->valid && c.snapshot(1)->valid && c.snapshot(2)->valid);
    bus.offline = true;
    const auto n = bus.reads[2], good = bus.reads[3];
    run(400);
    assert(!c.snapshot(0)->valid && !c.snapshot(1)->valid && c.snapshot(2)->fresh(now,50000));
    assert(bus.reads[2] == n + 1 && bus.reads[3] > good + 5);
    assert(c.stats.timeouts == 1 && c.stats.recoveries == 1);
    assert(c.snapshot(0)->readFailures + c.snapshot(1)->readFailures == 1);
    bus.offline = false;
    run(400);
    assert(c.snapshot(0)->fresh(now,50000) && c.snapshot(1)->fresh(now,50000));
    printf("PASS shared station timeout, healthy station kept polling, both ranges restored\n");
}

static void slowLine() {
    Bus bus;
    Master<Bus,125> m(bus);
    assert(!m.configureLine(0,11) && !m.configureLine(9600,9));
    assert(m.configureLine(1200,11));
    assert(m.submit(0, 1, 4, 0, 125));
    assert(!m.configureLine(115200,11));
    m.poll(31000);
    assert(!bus.reads[1]);
    m.poll(33000);
    m.poll(34000);
    m.poll(35000);
    assert(m.poll(2400000) == Result::Ok && m.values()[124] == 380);
    assert(m.pollEvents(2500000));
    assert(m.poll(2533000)==Result::Pending);
    assert(m.cancel()==Result::Cancelled);
    printf("PASS 1200 baud, full 255-byte ADU and turn-around gap\n");
}
// Accelerated endurance run with two Fast stations and an ordinary RTU
// reader. Inject one loss of a unicast read per minute across clock wraps.
static void endurance() {
    Bus bus;
    bus.wire.add(1, 0x78292);
    bus.wire.add(2, 0xd000018);
    Controller<Bus,3> c(bus);
    assert(c.add(1,4,100,1) && c.add(2,4,100,1) && c.add(65,4,100,1,Mode::Ordinary));
    uint32_t now = UINT32_MAX-100000;
    unsigned events = 0, boots = 0;
    bool reject = true;
    auto consume = [&](uint8_t id,const uint8_t* data,uint8_t size) {
        assert(id==1 || id==2);
        if (reject) {
            reject=false;
            assert(!c.snapshot(id-1)->valid);
            return false;
        }
        forEachEvent(data,size,[&](Event e) {
            if (e.type==15) ++boots;
            else ++events;
        });
        return true;
    };
    for(unsigned i=0;i<28800000;++i) {
        if (i%60000==10000) bus.offline=true;
        if (i%60000==30000) {
            for (auto& node:bus.wire.nodes)
                assert(node.device.changeAt(0,uint16_t(i/60000 + 1)));
        }
        auto recover=[&](uint32_t){bus.offline=false;return Step::Ready;};
        assert(c.tick(now+=1000,recover,consume)!=Step::Error);
    }
    assert(boots==2 && events==960 && c.stats.rejected==1);
    assert(c.stats.timeouts==480 && c.stats.failures==480 && c.stats.recoveries==480);
    assert(c.snapshot(0)->covered() && c.snapshot(1)->covered() && bus.reads[65]>200000);
    assert(!bus.wire.collisions && !bus.wire.failures && !bus.wire.late);
    printf("PASS 8h simulated mixed bus: reads=%u probes=%u polls=%u events=%u recoveries=%u\n",
           unsigned(c.stats.reads),unsigned(c.stats.probes),unsigned(c.stats.polls),events,
           unsigned(c.stats.recoveries));
}
int main() {
    endurance();
    priorityWrites();
    stationLoss();
    slowLine();
    longRun();
    Bus bus;
    for (unsigned id = 1; id <= 64; ++id)
        bus.wire.add(id, 0x1230000 + id * 37);
    Master<Bus> m(bus);
    uint32_t now = UINT32_MAX - 4000;
    using Table = Inventory<64>;
    for (bool legacy : {false, true}) {
        Table table;
        for (unsigned i = 0; i <= 64; ++i) {
            assert(m.discover(now, i == 0, legacy));
            while (m.busy())
                m.poll(now += 100);
            auto s = table.collect(m);
            assert(s == (i < 64 ? Table::Status::More : Table::Status::Complete));
            if (i < 64)
                assert(table.entries[i].serial == 0x1230000u + table.entries[i].id * 37u);
            if (!i)
                assert(table.collect(m) == Table::Status::Conflict);
        }
        assert(table.size == 64);
    }
    assert(!bus.wire.collisions);
    Controller<Bus, 65, 2> c(bus, {200000, 900000, 20000, 9000000, 250000});
    for (unsigned id = 1; id <= 65; ++id)
        assert(c.add(id, 4, 100, id == 3 ? 2 : 1));
    assert(!c.add(1, 4, 100, 1));
    unsigned boots[66]{}, changes[66]{}, recovered = 0;
    bool reject = true;
    auto accept = [&](uint8_t id, const uint8_t* p, uint8_t n) {
        assert(id && id <= 64);
        if (reject) {
            reject = false;
            return false;
        }
        forEachEvent(p, n, [&](Event e) {
            if (e.type == 15)
                ++boots[id];
            else {
                uint16_t v;
                assert(e.value(v) && v == id + 500);
                ++changes[id];
            }
        });
        return true;
    };
    bool draining = false;
    auto recover = [&](uint32_t) {
        draining = !draining;
        if (draining)
            return Step::Pending;
        ++recovered;
        bus.reply.clear();
        return Step::Ready;
    };
    auto run = [&](unsigned ticks) {
        while (ticks--)
            assert(c.tick(now += 250, recover, accept) != Step::Error);
    };
    now = UINT32_MAX - 300000;
    run(18000);
    assert(c.stats.rejected == 1 && !c.snapshot(64)->mask && bus.reads[65] > 5);
    assert(c.snapshot(2)->mask == 1 && !c.snapshot(2)->covered());
    for (unsigned i = 0; i < 64; i++) {
        assert(boots[i + 1] == 1 && c.snapshot(i)->valid && c.snapshot(i)->mask);
        assert(c.snapshot(i)->values[0] == (i + 1) * 256);
        assert(bus.wire.nodes[i].device.changeAt(0, i + 501));
    }
    bus.loseAck = true;
    run(13000);
    assert(!bus.loseAck);
    for (unsigned i = 1; i <= 64; i++)
        assert(changes[i] == 1);
    auto failures = c.stats.failures;
    bus.bad = bus.offline = true;
    run(7000);
    assert(!c.snapshot(1)->valid && c.stats.failures >= failures + 2);
    bus.offline = false;
    run(12000);
    assert(c.snapshot(1)->fresh(now, 1500000) && c.snapshot(1)->mask);
    assert(!bus.wire.collisions && recovered == c.stats.failures);
    printf("PASS 2 scans x64, 64 boots + 64 events, ordinary node reads=%u, reads=%u probes=%u "
           "polls=%u recovered=%u collisions=%u controller=%zu\n",
           bus.reads[65], unsigned(c.stats.reads), unsigned(c.stats.probes),
           unsigned(c.stats.polls), recovered, bus.wire.collisions, sizeof(c));
}
