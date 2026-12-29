#include <modbus/master/controller.hpp>
#include <modbus/master/remote_bank.hpp>
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace modbus::master;
struct Coil : modbus::Bit {};
struct Contact : modbus::Bit {};
template<size_t N>
using Bits = modbus::Bank<N, modbus::Holding<>, modbus::Input<>,
                          modbus::Discrete<modbus::Event<Contact>>, modbus::Coils<Coil>>;

struct Link {
    modbus::fast::Device<25> a{24, 1}, b{108, 2};
    uint8_t frame[256]{};
    uint16_t size = 0;
    uint8_t level = 0;
    unsigned split = 0;
    Link() {
        for (unsigned i = 0; i < 24; i++)
            assert(a.bind(1, i, 1));
        for (unsigned i = 0; i < 6; i++)
            assert(b.bind(2, 96 + i, 1));
    }
    void change(uint8_t v) {
        level = v;
        for (unsigned i = 0; i < 24; i++)
            assert(a.changeAt(i, v));
        for (unsigned i = 0; i < 6; i++)
            assert(b.changeAt(i, v));
    }
    Step transmit(const uint8_t* q, uint16_t n) {
        assert(!size && !fast::crc(q, n));
        if (q[1] == 1 || q[1] == 2) {
            frame[0] = q[0];
            frame[1] = q[1];
            frame[2] = (q[5] + 7) / 8;
            for (unsigned i = 0; i < frame[2]; i++)
                frame[3 + i] = level ? 255 : 0;
            if (q[5] == 6)
                frame[3] &= 63;
            size = fast::seal(frame, 3 + frame[2]);
        } else {
            uint8_t other[256]{};
            auto x = a.handle(q, n, frame, nullptr, nullptr);
            auto y = b.handle(q, n, other, nullptr, nullptr);
            if (q[2] == 16 && q[3] == 25)
                ++split;
            if (x.length && (!y.length || x.arb.key < y.arb.key)) {
                size = x.length;
                a.sent(frame, size);
            } else {
                size = y.length;
                assert(size);
                memcpy(frame, other, size);
                b.sent(frame, size);
            }
        }
        return Step::Ready;
    }
    Step release() { return Step::Ready; }
    Step receive(uint8_t* p, uint16_t cap, uint16_t& n) {
        assert(size && size <= cap);
        memcpy(p, frame, size);
        n = size;
        size = 0;
        return Step::Ready;
    }
};
int main() {
    Link link;
    Controller<Link, 3, 16, 16> controller(link);
    assert(controller.add(24, 1, 0, 16));
    assert(!controller.add(24, 1, 15, 2));
    assert(controller.add(24, 1, 16, 8));
    assert(controller.add(108, 2, 96, 6));
    RemoteBank<Bits<24>> a(24, {.coils = 0});
    RemoteBank<Bits<6>> b(108, {.discrete = 96});
    uint32_t seen = 0, now = UINT32_MAX - 50000;
    unsigned boots = 0;
    auto consume = [&](uint8_t id, const uint8_t* p, uint8_t n) {
        forEachEvent(p, n, [&](Event e) {
            if (e.type == 15) {
                ++boots;
                return;
            }
            size_t i = 0;
            uint16_t v = 2;
            assert(a.event<Coil>(id, e, i, v) || b.event<Contact>(id, e, i, v));
            assert(v == link.level);
            auto bit = 1UL << (i + (id == 24 ? 0 : 24));
            assert(!(seen & bit));
            seen |= bit;
        });
        return true;
    };
    auto settle = [&] {
        for (unsigned j = 0; j < 1000; j++)
            assert(controller.tick(
                       now += 500, [](uint32_t) { return Step::Error; }, consume) != Step::Error);
        for (unsigned j = 0; j < 3; j++) {
            auto r = controller.snapshot(j);
            assert(r->covered() && r->fresh(now, 1000000));
            for (unsigned i = 0; i < r->count; i++)
                assert(r->values[i] == link.level);
        }
    };
    settle();
    assert(boots == 2);
    for (unsigned i = 0; i < 100; i++) {
        seen = 0;
        link.change(!(i % 2));
        settle();
        assert(seen == 0x3fffffff);
    }
    assert(!controller.stats.failures && link.split >= 100);
    std::puts("PASS 3000 bit events, ranges 16+8+6, fragmented replies, typed snapshots");
}
