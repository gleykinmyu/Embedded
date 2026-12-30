#include <modbus/transport/shared_rtu.hpp>
#include <cassert>
#include <vector>
using namespace modbus;
using Bytes = std::vector<uint8_t>;
int main() {
    detail::ForeignRx foreign;
    auto feed = [&](const Bytes& adu, unsigned errorAt = 0) {
        for (unsigned n = 1; n <= adu.size(); ++n)
            foreign.append(adu.data(), n, 24, n == errorAt);
        return foreign.complete;
    };
    auto sealFrame = [](Bytes data) {
        data.resize(data.size() + 2);
        fast::seal(data.data(), data.size() - 2);
        return data;
    };
    for (unsigned len : {2, 32, 40, 48, 250}) {
        Bytes data{108, 3, uint8_t(len)};
        data.resize(3 + len, 0x55);
        auto adu = sealFrame(data);
        assert(feed(adu));
        assert(!feed(adu, 3));
        adu[4] ^= 1;
        assert(!feed(adu));
    }
    assert(feed(sealFrame({108, 16, 0, 110, 0, 3})));
    assert(feed(sealFrame({108, 6, 0, 110, 4, 128})));
    assert(!feed(sealFrame({24, 6, 0, 110, 4, 128})));
    assert(!feed(sealFrame({0, 6, 0, 110, 4, 128})));
    assert(!feed(sealFrame({108, 3, 0, 0, 0, 1})));
    assert(!feed(sealFrame({108, 3, 4, 0, 0})));
    assert(!feed(sealFrame({108, 16, 0, 110, 0, 1, 2, 4, 128})) && foreign.verified());
    Bytes config{108, 0x46, 0x18, 84, 1, 0, 0, 80};
    config.resize(88, 1);
    auto subscription = sealFrame(config);
    assert(!feed(subscription) && foreign.verified());
    assert(!feed(subscription, 14) && !foreign.verified());
    subscription[7] ^= 1;
    assert(!feed(subscription) && !foreign.verified());
    assert(!feed(Bytes(257, 108)));
    const Bytes mr{108, 70, 17, 1, 1, 5, 1, 2, 0, 96, 1, 0xe1, 0xcf};
    for (int prefix = 0; prefix <= 12; ++prefix) {
        Bytes raw(prefix, 255);
        raw.insert(raw.end(), mr.begin(), mr.end());
        detail::FastRx rx;
        assert(rx.finish(raw.data(), raw.size(), 24, 0) == raw.size());
        if (prefix == 2)
            assert(fast::crc(raw.data(), raw.size()) == 0xeb03);
        rx.start(0);
        auto n = rx.finish(raw.data(), raw.size(), 24, 0);
        assert(!rx.remaining && n == (prefix <= 11 ? mr.size() : raw.size()));
        if (prefix <= 11) {
            assert(!fast::crc(raw.data(), n));
            raw[10] ^= 1;
            assert(fast::crc(raw.data(), n));
        }
    }
    for (Bytes raw : {Bytes{255, 24, 5, 0, 0, 255, 0, 0, 0},
                      Bytes{255, 108, 70, 17, 1, 1, 5, 1, 2, 0, 96, 1, 0xe1}}) {
        detail::FastRx rx;
        rx.start(0);
        assert(rx.finish(raw.data(), raw.size(), 24, 0) == raw.size() && !rx.remaining);
    }
    for (bool expired : {false, true}) {
        detail::FastRx rx;
        rx.window = 2800;
        rx.start(UINT32_MAX - 999);
        Bytes raw{255, 255, 255};
        assert(rx.finish(raw.data(), raw.size(), 24, UINT32_MAX - 699) == 0);
        assert(rx.remaining == 8);
        raw = {255, 255};
        raw.insert(raw.end(), mr.begin(), mr.end());
        auto n = rx.finish(raw.data(), raw.size(), 24, expired ? 1801 : 600);
        assert(n == (expired ? raw.size() : mr.size()));
        assert((fast::crc(raw.data(), n) != 0) == expired);
    }

    SharedRtuReceiver rx;
    uint8_t buf[256]{};
    assert(!rx.configure(0, 11));
    assert(rx.configure(115200, 11, 14) && rx.gapUs() == 335);
    auto send = [&](const Bytes& data, uint32_t t) {
        for (auto x : data)
            rx.push(buf, x, t, 24);
    };
    send(sealFrame({108, 6, 0, 110, 4, 128}), 10);
    assert(!rx.idle(buf, 119, 24) && rx.pending());
    assert(!rx.idle(buf, 120, 24) && !rx.pending() && rx.foreignFrames() == 1);
    send(sealFrame({24, 6, 0, 110, 4, 128}), 140);
    assert(!rx.idle(buf, 488, 24));
    auto r = rx.idle(buf, 489, 24);
    assert(r && r.value.size == 8 && r.value.end == 154);
    send(subscription, 500);
    assert(rx.idle(buf, 900, 24) && fast::crc(buf, subscription.size()) != 0);
    rx.arbitrationLost(1000, ArbitrationKind::Events);
    send({255, 255}, 1200);
    assert(!rx.idle(buf, 1600, 24));
    send({255, 255}, 1700);
    send(mr, 2900);
    assert(rx.idle(buf, 3300, 24).value.size == mr.size() && !fast::crc(buf, mr.size()));
    rx.push(buf, 108, 3400, 24, true);
    send(mr, 3500);
    assert(rx.idle(buf, 3900, 24).status == io::Status::Overflow);
    send(Bytes(257, 108), 4000);
    assert(rx.idle(buf, 4400, 24).status == io::Status::Overflow);
    send(sealFrame({253, 70, 16, 1, 240, 0, 0}), 4500);
    assert(!rx.idle(buf, 4813, 24));
    assert(rx.idle(buf, 4814, 24).value.size == 9);
    assert(rx.configure(115200, 11, 14, true));
    send(sealFrame({253, 70, 16, 1, 240, 0, 0}), 4500);
    assert(!rx.idle(buf, 4705, 24));
    assert(rx.idle(buf, 4706, 24).value.size == 9);
    assert(rx.configure(115200, 11, 14));
    // Unit 24 is acknowledged but excluded. The remaining arbitration
    // symbols can arrive as separate fragments before the reply.
    auto excluded = sealFrame({253, 70, 16, 25, 247, 24, 1});
    auto passive = [&](const Bytes& poll, const Bytes& reply, uint32_t offset = 2836) {
        send(poll, 6000);
        assert(rx.idle(buf, 6400, 24).value.size == 9 && buf[5] == 24 && buf[6] == 1);
        send({255, 255}, 7600);
        (void)rx.idle(buf, 8000, 24);
        // MR6C at 115200, relative to the corrected poll end.
        send({255, 255}, 6014 + offset);
        send(reply, 10000);
        auto result = rx.idle(buf, 10400, 24);
        assert(result);
        return result.value.size;
    };
    auto empty = sealFrame({253, 70, 18});
    // The withdrawing node can still receive FF FF followed by the empty ADU.
    for (bool corrupt : {false, true}) {
        auto reply = empty;
        reply.back() ^= corrupt;
        rx.arbitrationLost(5100, ArbitrationKind::Events);
        send({255, 255}, 5300);
        send(reply, 5600);
        auto result = rx.idle(buf, 6000, 24);
        assert(result && result.value.size == 5 && (fast::crc(buf, 5) != 0) == corrupt);
    }
    assert(passive(excluded, empty) == 5 && !fast::crc(buf, 5));
    // Last boundary 1005 + ceil(240 bits) plus two 96 us characters.
    assert(passive(excluded, empty, 3281) == 5);
    assert(passive(excluded, empty, 3282) == 7);
    assert(passive(excluded, mr) == mr.size() && !fast::crc(buf, mr.size()));
    empty.back() ^= 1;
    assert(passive(excluded, empty) == 5 && fast::crc(buf, 5));
    assert(passive(excluded, sealFrame({24, 5, 0, 0, 255, 0})) == 10);
    excluded.back() ^= 1;
    assert(passive(excluded, mr) == mr.size() + 2);
    assert(passive(sealFrame({253, 70, 16, 24, 247, 24, 1}), mr) == mr.size() + 2);
    for (auto fc : {0x46, 0x60}) {
        auto kind = fc == 0x46 ? ArbitrationKind::Discovery : ArbitrationKind::LegacyDiscovery;
        for (Bytes p :
             {Bytes{253, uint8_t(fc), 3, 0, 7, 130, 146, 108}, Bytes{253, uint8_t(fc), 4}}) {
            rx.arbitrationLost(5100, kind);
            send(Bytes(15, 255), 8400);
            assert(!rx.idle(buf, 8800, 24));
            send(Bytes(4, 255), 8900);
            auto packet = sealFrame(p);
            send(packet, 10200);
            assert(rx.idle(buf, 10600, 24).value.size == packet.size() &&
                   !fast::crc(buf, packet.size()));
        }
    }
    rx.push(buf, 24, 5100, 24);
    assert(rx.configure(38400, 11) && !rx.pending() && rx.gapUs() == 1003);
}
