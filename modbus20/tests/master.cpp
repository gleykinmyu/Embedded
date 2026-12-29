#include <modbus/master/embedded_link.hpp>
#include <modbus/master/remote_bank.hpp>
#include <modbus/slave.hpp>
#include <modbus/wirenboard.hpp>
#include <cassert>
#include <cstdio>
#include <vector>
#include <algorithm>
using namespace modbus::master;
using S = io::Status;
using Bytes = std::vector<uint8_t>;
static uint32_t now = UINT32_MAX - 500;
static uint32_t clockUs() noexcept {
    return now;
}
struct Stream : io::IByteStream {
    Bytes bytes;
    bool ready = false, stall = false, fail = false;
    unsigned syncs = 0;
    io::Result<size_t> read(io::Bytes) noexcept override { return {S::WouldBlock, 0}; }
    io::Result<size_t> write(io::ConstBytes s) noexcept override {
        if (fail)
            return {S::IoError, 0};
        if (stall)
            return {S::WouldBlock, 0};
        auto n = std::min<size_t>(s.size(), 2);
        bytes.insert(bytes.end(), s.begin(), s.begin() + n);
        return {n == s.size() ? S::Ok : S::WouldBlock, n};
    }
    S sync() noexcept override {
        if (++syncs % 2)
            return S::WouldBlock;
        ready = true;
        return S::Ok;
    }
};
struct Direction : serial::IDirectionControl {
    bool tx = false, defer = true;
    S setDirection(serial::Direction d) noexcept override {
        if (d == serial::Direction::Receive && defer) {
            defer = false;
            return S::WouldBlock;
        }
        tx = d == serial::Direction::Transmit;
        defer = true;
        return S::Ok;
    }
};
struct Rx : modbus::IFrameReceiver {
    Bytes frame;
    size_t received = 0;
    modbus::FrameReceiver decoder;
    io::Result<modbus::FrameInfo> receive(io::Bytes dst) noexcept override {
        if (frame.empty())
            return {S::WouldBlock, {}};
        size_t n = std::min<size_t>(frame.size() - received, 3);
        auto part = io::ConstBytes(frame.data() + received, n);
        received += n;
        bool end = received == frame.size();
        auto r = decoder.append(dst, part, end, now);
        if (end) {
            received = 0;
            frame.clear();
        }
        return r;
    }
};
struct Reg : modbus::U16 {};
using Bank = modbus::Bank<125, modbus::Holding<Reg>, modbus::Input<modbus::U16>>;
struct Name : modbus::Utf8String<32> {};
struct Number : modbus::U32<modbus::WordOrder::LowFirst> {};
struct Click : modbus::U16 {};
struct Press : modbus::Bit {};
struct Relay : modbus::Bit {};
struct Feedback : modbus::Bit {};
struct RelaySource : modbus::Bank<6, modbus::Holding<>, modbus::Input<>,
                                  modbus::Discrete<modbus::Event<Feedback>>> {
    template<class Fn>
    static void describe(modbus::Addresses, Fn fn) {
        fn(1, 0, kEventCount, 1);
    }
};
struct Color : modbus::U16 {};
using Panel =
    modbus::Bank<6, modbus::Holding<Color, Name, Number>, modbus::Input<modbus::Event<Click>>,
                 modbus::Discrete<modbus::Event<Press>>, modbus::Coils<Relay>>;
using Bits = modbus::Bank<2000, modbus::Holding<>, modbus::Input<>, modbus::Discrete<>,
                          modbus::Coils<modbus::Bit>>;
struct Line {
    bool begin() { return true; }
    modbus::fast::Line activity() { return modbus::fast::Line::Quiet; }
    bool dominant() { return true; }
    void end() {}
};
enum Fault { None, Drop, BadCrc, Truncate, Extra, WrongId, WrongCount, WrongSerial, WrongRecord };
static void prefixes() {
    uint8_t poll[] = {253,70,16,1,247,0,0};
    uint8_t frame[] = {0xef,0xff,0xfb,253,70,18,0x52,0x5d};
    uint16_t n = sizeof frame;
    assert(!fast::stripArbitration(poll, frame, n, 10));
    frame[0] = 0x3f;
    assert(!fast::stripArbitration(poll, frame, n));
    frame[0] = 0xfe;
    frame[7] ^= 1;
    assert(!fast::stripArbitration(poll, frame, n));
    frame[7] ^= 1;
    assert(fast::stripArbitration(poll, frame, n, 9) && n == 5 && frame[0] == 253);
    uint8_t scan[] = {253,70,1};
    uint8_t reply[] = {0xfd,0xff,253,70,3,0,7,130,146,108,0x65,0x30};
    n = sizeof reply;
    assert(fast::stripArbitration(scan, reply, n) && n == 10 && reply[7] == 108);
}
int main() {
    prefixes();
    Bank b;
    Panel panel;
    Bits bits;
    constexpr modbus::Addresses bases{.holding = 1000, .input = 500, .discrete = 0, .coils = 0};
    RemoteBank<Panel> remote(17, bases);
    modbus::StaticMap<Bank, Panel, Bits, RelaySource> map;
    RelaySource pins;
    assert(map.add(pins, {.discrete = 96}));
    assert(map.add(panel, bases) && map.add(bits, {.coils = 100}));
    assert(map.add(b, {.holding = 0, .input = 0}));
    b.set<modbus::U16>(0, 5);
    unsigned effects = 0;
    map.access().set_write_hook([](void* p) { ++*static_cast<unsigned*>(p); }, &effects);
    Stream client, server;
    Direction dir;
    Rx rx;
    EmbeddedLink link({client, clockUs, &rx, &dir});
    Master<EmbeddedLink, 125> master(link);
    modbus::Workspace<> ws;
    Line line;
    modbus::FastModbus fastBus(line, 115200, 11, 38);
    modbus::Slave slave(modbus::RtuTransport{server, clockUs}, map, ws, fastBus);
    assert(slave.begin({17}));
    unsigned frames = 0, polls = 0;
    auto drive = [&](Fault fault = None) {
        unsigned before = frames;
        for (unsigned i = 0; i < 10000 && master.busy(); ++i) {
            now += 31;
            ++polls;
            master.poll(now);
            if (client.ready && !dir.tx) {
                assert(client.bytes.size() <= ws.rx.size());
                std::copy(client.bytes.begin(), client.bytes.end(), ws.rx.begin());
                auto st = slave.submit({client.bytes.size(), now});
                assert(st == S::WouldBlock || st == S::Ok);
                ++frames;
                client.bytes.clear();
                client.ready = false;
            }
            if (slave.busy())
                slave.poll();
            if (server.ready) {
                auto& v = server.bytes;
                if (fault == WrongRecord) {
                    v[6] = 0xff;
                    modbus::fast::seal(v.data(), uint16_t(v.size() - 2));
                }
                if (fault == BadCrc)
                    v.back() ^= 1;
                if (fault == Extra)
                    v.push_back(0);
                if (fault == Truncate)
                    v.pop_back();
                if (fault == WrongId || fault == WrongCount || fault == WrongSerial) {
                    v[fault == WrongSerial ? 3 : fault == WrongId ? 0 : 2] ^= 1;
                    modbus::fast::seal(v.data(), uint16_t(v.size() - 2));
                }
                if (fault != Drop)
                    rx.frame = v;
                v.clear();
                server.ready = false;
            }
        }
        assert(!master.busy() && !dir.tx && frames == before + 1);
        if (master.needsRecovery()) {
            assert(!master.submit(now, 17, 3, 0, 1));
            assert(rx.frame.empty() && client.bytes.empty());
            master.rearm();
        }
        return master.result();
    };
    uint16_t values[125]{};
    assert(!master.submit(now, 0, 3, 0, 1) && !master.submit(now, 17, 3, 65535, 2));
    assert(!master.submit(now, 17, 16, 0, 124, values));
    assert(master.submit(now, 17, 4, 0, 1));
    assert(drive() == Result::Ok && master.values()[0] == 5);
    for (unsigned round = 0; round < 200; ++round) {
        uint16_t n = uint16_t(1 + round % 123);
        for (unsigned i = 0; i < n; ++i)
            values[i] = uint16_t(0x9000 + round + i);
        assert(master.submit(now, 17, 16, 0, n, values));
        values[0] = 0;
        assert(!master.submit(now, 17, 3, 0, 1));
        assert(drive() == Result::Ok && effects == round + 1);
        assert(master.submit(now, 17, 3, 0, n));
        assert(drive() == Result::Ok);
        for (unsigned i = 0; i < n; ++i)
            assert(master.values()[i] == 0x9000 + round + i);
    }
    assert(master.submit(now, 17, 3, 0, 125) && drive() == Result::Ok);
    assert(master.submit(now, 17, 3, 200, 1) && drive() == Result::Exception);
    assert(master.protocolStatus() == NMBS_EXCEPTION_ILLEGAL_DATA_ADDRESS);
    for (auto f : {BadCrc, Truncate, Extra, WrongId, WrongCount, Drop}) {
        assert(master.submit(now, 17, 3, 0, 1));
        assert(drive(f) == (f == Drop ? Result::NoResponse : Result::InvalidFrame));
        assert(!master.values());
    }
    assert(master.submit(now, 17, 16, 0, 1, values));
    assert(drive(Drop) == Result::NoResponse && master.uncertainWrite() && effects == 201);
    assert(master.submit(now, 0, 16, 0, 1, values));
    assert(drive() == Result::SentUnconfirmed && effects == 202);
    assert(master.submit(now, 17, 3, 0, 1) && master.cancel() == Result::Cancelled &&
           !master.needsRecovery());
    client.stall = true;
    assert(master.submit(now, 17, 3, 0, 1, nullptr, 100, 0));
    master.poll(now);
    master.poll(now);
    assert(master.poll(now + 101) == Result::Transport && master.needsRecovery());
    assert(link.release() == Step::Pending && link.release() == Step::Ready);
    client.stall = false;
    master.rearm();
    assert(master.submit(now, 17, 3, 0, 1) && drive() == Result::Ok);
    auto ok = [&](bool submitted) { assert(submitted && drive() == Result::Ok); };
    uint8_t pattern[246];
    for (unsigned i = 0; i < sizeof(pattern); ++i)
        pattern[i] = uint8_t(17 * i + 11);
    assert(!master.writeCoils(now, 17, 100, 1969, pattern, sizeof(pattern)));
    assert(!master.writeCoils(now, 17, 100, 9, pattern, 1));
    ok(master.writeCoils(now, 17, 100, 1968, pattern, sizeof(pattern)));
    ok(master.submit(now, 17, 1, 100, 2000));
    bool bit = false;
    for (unsigned i = 0; i < 2000; ++i) {
        assert(master.bit(i, bit));
        assert(bit == (i < 1968 && (pattern[i / 8] & (1u << (i % 8)))));
    }
    ok(master.writeCoils(now, 17, 100, 9, pattern, 2));
    assert(master.submit(now, 17, 1, 100, 9) && drive(WrongCount) == Result::InvalidFrame);
    assert(!master.bit(0, bit));
    ok(remote.write<Relay>(master, now, 2, true));
    ok(remote.read<Relay>(master, now, 2));
    assert(remote.result<Relay>(master, 2, bit) && bit && !remote.result<Relay>(master, 3, bit));
    ok(remote.write<Color>(master, now, 3, uint16_t(4)));
    assert(panel.get<Color>(3) == 4);
    ok(remote.write<Number>(master, now, 5, 0x1234abcdUL));
    ok(remote.read<Number>(master, now, 5));
    uint32_t number = 0;
    assert(remote.result<Number>(master, 5, number) && number == 0x1234abcdUL);
    assert(!remote.read<Name>(master, now, 6));
    assert(!remote.write<Name>(master, now, 1, "a\0b"));
    ok(remote.write<Name>(master, now, 1, "Кнопка 2"));
    ok(remote.read<Name>(master, now, 1));
    Name::Value name{};
    assert(remote.result<Name>(master, 1, name) && !strcmp(name.c_str(), "Кнопка 2"));
    ok(remote.read<Press>(master, now, 1));
    assert(remote.result<Press>(master, 1, bit) && !bit);

    using Session = Inbox<100>;
    Session inbox;
    using D = Session::Delivery;
    unsigned boot = 0, clicks = 0, presses = 0;
    auto consume = [&](uint8_t sender, const uint8_t* records, uint8_t size) {
        forEachEvent(records, size, [&](Event e) {
            size_t i;
            uint16_t value;
            if (e.type == 15)
                ++boot;
            else if (remote.event<Click>(sender, e, i, value)) {
                assert(i == 4 && value == 0x1234);
                ++clicks;
            } else {
                assert(remote.event<Press>(sender, e, i, value) && i == 2 && value == 1);
                ++presses;
            }
        });
        return true;
    };
    ok(remote.watch<Press>(master, now, 2));
    for (unsigned i = 0; i < 6; ++i)
        assert(master.subscribed(i));
    ok(remote.watch<Click>(master, now, 1));
    assert(master.subscribed(5));
    ok(master.subscribe(now, 17, 4, 505, 2, 1));
    assert(master.subscribed(0) && !master.subscribed(1));
    ok(master.pollEvents(now));
    assert(inbox.accept(master, consume) == D::Fresh && boot == 1);
    ok(master.pollEvents(now));
    assert(inbox.accept(master, consume) == D::Duplicate && boot == 1);
    ok(master.pollEvents(now, inbox.ack()));
    assert(inbox.accept(master, consume) == D::Empty);
    map.update([&] {
        panel.set<Press>(2, true);
        panel.set<Click>(4, 0x1234);
    });
    assert(master.pollEvents(now) && drive(WrongRecord) == Result::InvalidFrame);
    assert(inbox.accept(master, consume) == D::Invalid && !inbox.ack().id);
    ok(master.pollEvents(now));
    assert(inbox.accept(master, [](auto...) { return false; }) == D::Full && !inbox.ack().id);
    assert(inbox.accept(master, consume) == D::Fresh && clicks == 1 && presses == 1);
    ok(remote.read<Click>(master, now, 4));
    uint16_t readback = 0;
    assert(remote.result<Click>(master, 4, readback) && readback == 0x1234);
    ok(master.pollEvents(now));
    assert(inbox.accept(master, consume) == D::Duplicate && clicks == 1 && presses == 1);
    ok(master.pollEvents(now, inbox.ack()));
    assert(inbox.accept(master, consume) == D::Empty);
    // A missing response to the ACK must not be mistaken for an empty bus.
    map.update([&] { panel.set<Click>(4, 0x5678); });
    ok(master.pollEvents(now));
    assert(inbox.accept(master, [](uint8_t id, const uint8_t* p, uint8_t n) {
        return id == 17 && n == 6 && p[1] == 4 && p[4] == 0x78 && p[5] == 0x56;
    }) == D::Fresh);
    Ack saved = inbox.ack();
    assert(master.pollEvents(now, saved) && drive(Drop) == Result::NoResponse);
    assert(inbox.accept(master, consume) == D::Invalid && inbox.ack().id == saved.id);
    ok(master.pollEvents(now, inbox.ack()));
    assert(inbox.accept(master, consume) == D::Empty);
    ok(remote.watch<Click>(master, now, 0));
    assert(!master.subscribed(0));
    map.update([&] { panel.set<Click>(4, 0x9999); });
    ok(master.pollEvents(now));
    assert(inbox.accept(master, consume) == D::Empty);
    assert(!master.pollEvents(now, {248, 0}) && !master.subscribe(now, 17, 2, 65535, 2, 1));
    assert(!remote.write<Name>(master, now, 1, nullptr));
    assert(!remote.write<Name>(master, now, 1, "1234567890123456789012345678901Я"));
    assert(master.readSerial(now, 0, 4, 0, 1) && drive() == Result::Ok);
    assert(master.values()[0] == 5 && !master.matches(1, 4, 0, 1));
    assert(master.readSerial(now, 0, 3, 65535, 1) && drive() == Result::Exception);
    assert(master.readSerial(now, 0, 4, 0, 1) && drive(BadCrc) == Result::InvalidFrame);
    assert(master.readSerial(now, 0, 4, 0, 1) && drive(WrongSerial) == Result::InvalidFrame);
    assert(!master.values());
    assert(!master.readSerial(now, 0, 4, 0, 123));
    ok(remote.watch<Relay>(master, now, 1));
    assert(master.subscribed(2));
    map.update([&] { pins.set<Feedback>(2, true); });
    ok(master.pollEvents(now));
    unsigned relayEvents = 0;
    assert(inbox.accept(master,
                        [&](uint8_t id, const uint8_t* records, uint8_t size) {
                            forEachEvent(records, size, [&](Event e) {
                                size_t index;
                                uint16_t value;
                                assert(remote.event<Relay>(id, e, index, value) && index == 2 &&
                                       value == 1);
                                ++relayEvents;
                            });
                            return true;
                        }) == D::Fresh &&
           relayEvents == 1);
    ok(master.pollEvents(now, inbox.ack()));
    assert(inbox.accept(master, consume) == D::Empty);
    assert(slave.statistics().requests == frames);
    std::printf("PASS %u virtual ADUs, %u write effects, %u polls, master=%zu bytes (125 words)\n",
                frames, effects, polls, sizeof(master));
}
