#include <modbus/slave.hpp>
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <vector>
#include <algorithm>
using namespace modbus;
using Bytes = std::vector<uint8_t>;
struct ClickCounter : U16 {};
struct Pressed : Bit {};
struct Enabled : U16 {};
struct Color : U16 {};
struct Text : Registers<32> {};
using Buttons =
    Bank<6, Holding<Enabled, Color, Text>, Input<Event<ClickCounter>>, Discrete<Event<Pressed>>>;
using Info = Bank<1, Holding<>, Input<U16>>;
using Outputs = Bank<16, Holding<>, Input<>, Discrete<>, Coils<Bit>>;
struct Wire : io::IByteStream {
    Bytes sent;
    bool lost = false;
    io::Result<size_t> read(io::Bytes) noexcept override { return {io::Status::WouldBlock, 0}; }
    io::Result<size_t> write(io::ConstBytes b) noexcept override {
        sent.assign(b.begin(), b.end());
        return {io::Status::Ok, b.size()};
    }
    io::Status sync() noexcept override { return io::Status::Ok; }
    bool begin() { return true; }
    fast::Line activity() { return lost ? fast::Line::Active : fast::Line::Quiet; }
    bool dominant() { return true; }
    void end() {}
};
static uint32_t now;
int main() {
    Info info;
    Buttons buttons;
    Outputs coils;
    info.set<U16>(0, 2);
    StaticMap<Buttons, Info, Outputs> map;
    assert(map.add(info, {.input = 0}) &&
           map.add(buttons, {.holding = 0, .input = 100, .discrete = 0}) &&
           map.add(coils, {.coils = 0}));
    auto& reg = map.access();
    unsigned writes = 0;
    reg.set_write_hook([](void* p) { ++*static_cast<unsigned*>(p); }, &writes);
    Workspace<> w;
    Wire line;
    FastModbus ext(line, 115200, 11, 12);
    Slave slave(RtuTransport{line, []() noexcept { return now; }}, map, w, ext);
    assert(slave.begin({17, 0x0d005ca8}));
    auto& bridge = slave.protocol();
    unsigned frames = 0;
    auto send = [&](Bytes b, bool bad = false, bool lost = false) {
        ++frames;
        now += 5000;
        assert(b.size() <= 254);
        std::copy(b.begin(), b.end(), w.rx.begin());
        auto n = fast::seal(w.rx.data(), uint16_t(b.size()));
        if (bad)
            w.rx[n - 1] ^= 1;
        line.lost = lost;
        line.sent.clear();
        slave.submit({n, now});
        unsigned steps = 0;
        while (slave.busy()) {
            assert(++steps < 36);
            now = slave.nextDeadline();
            slave.poll();
        }
        auto& out = line.sent;
        if (out.empty())
            return Bytes{};
        assert(out.size() >= 5 && !fast::crc(out.data(), uint16_t(out.size())));
        return Bytes(out.begin(), out.end() - 2);
    };
    auto expect = [&](Bytes b, Bytes expected) {
        auto got = send(b);
        if (got != expected) {
            printf("Mismatch frame %u:", frames);
            for (auto x : got)
                printf(" %02x", x);
            puts("");
            fflush(stdout);
            abort();
        }
    };
    const Bytes poll{253, 70, 16, 0, 100, 0, 0};
    expect({17, 4, 0, 0, 0, 1}, {17, 4, 2, 0, 2});
    expect({253, 70, 1}, {253, 70, 3, 13, 0, 92, 168, 17});
    expect({253, 70, 2}, {253, 70, 4});
    auto boot = send(poll);
    assert(boot.size() == 10 && boot[7] == 15);
    expect({17, 6, 0, 6, 0, 3}, {17, 6, 0, 6, 0, 3});
    expect(poll, boot);
    expect({253, 70, 16, 0, 100, 17, boot[3]}, {253, 70, 18});
    expect({253, 70, 8, 13, 0, 92, 168, 3, 0, 6, 0, 1}, {253, 70, 9, 13, 0, 92, 168, 3, 2, 0, 3});
    expect({253, 70, 8, 13, 0, 92, 168, 6, 0, 6, 0, 4},
           {253, 70, 9, 13, 0, 92, 168, 6, 0, 6, 0, 4});
    expect({17, 3, 0, 6, 0, 1}, {17, 3, 2, 0, 4});
    expect({17, 16, 0, 6, 0, 2, 4, 0, 1, 0, 2}, {17, 16, 0, 6, 0, 2});
    expect({17, 3, 0, 6, 0, 2}, {17, 3, 4, 0, 1, 0, 2});
    expect({17, 5, 0, 3, 255, 0}, {17, 5, 0, 3, 255, 0});
    expect({17, 1, 0, 0, 0, 8}, {17, 1, 1, 8});
    expect({17, 15, 0, 0, 0, 10, 2, 170, 3}, {17, 15, 0, 0, 0, 10});
    expect({17, 1, 0, 0, 0, 10}, {17, 1, 2, 170, 3});
    assert(writes == 5);
    expect({17, 16, 0, 203, 0, 2, 4, 0, 8, 0, 9}, {17, 144, 2});
    expect({17, 16, 0, 6, 0, 2, 2, 0, 9}, {17, 144, 3});
    expect({17, 6, 0, 6, 0, 1, 0, 0}, {17, 134, 3});
    expect({17, 3, 0, 0, 0, 0}, {17, 131, 3});
    expect({17, 23, 0, 0}, {17, 151, 1});
    expect({253, 70, 8, 13, 0, 92, 168, 3, 0, 0, 0, 123}, {253, 70, 9, 13, 0, 92, 168, 131, 3});
    assert(send({17, 3, 0, 0, 0, 125}).size() == 253);
    assert(send({253, 70, 8, 13, 0, 92, 168, 3, 0, 0, 0, 122}).size() == 253);
    assert(send({17, 6, 0, 6, 0, 5}, true).empty());
    assert(send({18, 6, 0, 6, 0, 5}).empty());
    assert(send({253, 70, 8, 13, 0, 92, 169, 6, 0, 6, 0, 5}).empty());
    assert(writes == 5);
    expect({17, 3, 0, 6, 0, 2}, {17, 3, 4, 0, 1, 0, 2});
    expect({17, 70, 24, 10, 4, 0, 100, 6, 2, 2, 2, 2, 2, 2}, {17, 70, 24, 1, 63});
    for (unsigned i = 1; i <= 10000; i++) {
        uint8_t lo = i, hi = i >> 8;
        buttons.set<ClickCounter>(0, uint16_t(i));
        uint16_t v;
        assert(reg.input(100, 1, &v) == modbus::Result::Ok && v == i);
        if (i % 10 == 0)
            assert(send(poll, false, true).empty());
        auto event = send(poll);
        assert(event.size() == 12 && event[2] == 17 && event[7] == 4 && event[9] == 100 &&
               event[10] == lo && event[11] == hi);
        expect({17, 4, 0, 100, 0, 1}, {17, 4, 2, hi, lo});
        expect({17, 2, 0, 0, 0, 6}, {17, 2, 1, 0});
        expect({253, 70, 8, 13, 0, 92, 168, 4, 0, 100, 0, 1},
               {253, 70, 9, 13, 0, 92, 168, 4, 2, hi, lo});
        expect(poll, event);
        expect({253, 70, 16, 0, 100, 17, event[3]}, {253, 70, 18});
    }
    // A CRC-valid outer frame contains an entire valid FC06 as its prefix.
    // A stream-only parser could apply this write before seeing the extra data.
    uint8_t prefix[8] = {17, 6, 0, 6, 0, 7};
    fast::seal(prefix, 6);
    expect(Bytes(prefix, prefix + 8), {17, 134, 3});
    assert(writes == 5);
    Bytes maxWrite{17, 16, 0, 12, 0, 123, 246};
    for (unsigned i = 0; i < 246; i++)
        maxWrite.push_back(uint8_t(i));
    expect(maxWrite, {17, 16, 0, 12, 0, 123});
    Bytes readBack{17, 3, 246};
    readBack.insert(readBack.end(), maxWrite.begin() + 7, maxWrite.end());
    expect({17, 3, 0, 12, 0, 123}, readBack);
    assert(writes == 6);
    // Exercise recovery between all truncated versions of a maximum write.
    while (maxWrite.size() > 2) {
        maxWrite.pop_back();
        expect(maxWrite, {17, 144, 3});
        expect({17, 3, 0, 12, 0, 123}, readBack);
        expect(poll, {253, 70, 18});
    }
    assert(writes == 6);
    assert(bridge.failures == 0 && bridge.calls >= 30000);
    printf("PASS frames=%u nano_polls=%u nano_failures=%u bridge_bytes=%zu\n", frames,
           unsigned(bridge.calls), unsigned(bridge.failures), sizeof(bridge));
}
