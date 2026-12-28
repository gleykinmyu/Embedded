#include <modbus/protocol/nano.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <vector>

using namespace modbus;
using Bytes = std::vector<uint8_t>;

static Bytes frame(Bytes data) {
    const auto n = data.size();
    data.resize(n + 2);
    fast::seal(data.data(), uint16_t(n));
    return data;
}

int main() {
    AreaSpec storage[4];
    RegisterAccess access(storage, 4);
    uint16_t words[125]{};
    uint8_t bits[250]{};
    AreaSpec areas[] = {{AreaType::Holding, 0, 125, words},
                        {AreaType::Input, 0, 125, words},
                        {AreaType::Coils, 0, 2000, bits},
                        {AreaType::Discrete, 0, 2000, bits}};
    assert(access.add_areas(areas, 4) && access.freeze());
    unsigned writes = 0;
    access.set_write_hook([](void* p) { ++*static_cast<unsigned*>(p); }, &writes);
    NanoBackend backend(access, 17);
    assert(backend.ok() && !NanoBackend(access, 248).ok());
    fast::Device<4, 4> device(17, 0x0d005ca8);
    auto exchange = [&](Bytes q, size_t cap = 256, bool plain = false) {
        std::array<uint8_t, 257> out;
        out.fill(0xcd);
        auto reply = plain ? fast::standard(17, q.data(), uint16_t(q.size()), out.data(),
                                            NanoBackend::dispatch, &backend, cap)
                           : device.handle(q.data(), uint16_t(q.size()), out.data(),
                                           NanoBackend::dispatch, &backend, cap);
        assert(reply.length <= cap && (!reply.length || fast::crc(out.data(), reply.length) == 0));
        assert(std::all_of(out.begin() + cap, out.end(), [](uint8_t b) { return b == 0xcd; }));
        return Bytes(out.begin(), out.begin() + reply.length);
    };

    for (bool plain : {false, true}) {
        writes = 0;
        assert(exchange(frame({0, 6, 0, 0, 0, 8}), 256, plain).empty() && words[0] == 8);
        assert(exchange(frame({0, 5, 0, 3, 255, 0}), 256, plain).empty() && bits[0] == 8);
        assert(exchange(frame({0, 15, 0, 0, 0, 8, 1, 17}), 256, plain).empty() && bits[0] == 17);
        assert(exchange(frame({0, 16, 0, 0, 0, 2, 4, 0, 9, 0, 10}), 256, plain).empty() &&
               words[0] == 9 && words[1] == 10);
        assert(exchange(frame({0, 4, 0, 0, 0, 1}), 256, plain).empty());
        assert(exchange(frame({0, 16, 0, 0, 0, 2, 2, 0, 0}), 256, plain).empty());
        assert(exchange(frame({17, 6, 0, 0, 0, 1}), 5, plain) == frame({17, 0x86, 3}));
        assert(exchange(frame({18, 6, 0, 0, 0, 1}), 256, plain).empty());
        assert(exchange(frame({17, 3, 0, 125, 0, 1}), 256, plain) == frame({17, 0x83, 2}));
        assert(exchange(frame({17, 0x41}), 256, plain) == frame({17, 0xc1, 1}));
        auto broken = frame({17, 6, 0, 0, 0, 1});
        broken.back() ^= 1;
        assert(exchange(broken, 256, plain).empty());
        auto trailing = frame({17, 6, 0, 0, 0, 1});
        assert(exchange(frame(trailing), 256, plain) == frame({17, 0x86, 3}));
        assert(writes == 4 && words[0] == 9);
        bits[0] = 0;
    }
    assert(exchange(frame({17, 3, 0, 0, 0, 125})).size() == 255);
    assert(exchange(frame({17, 4, 0, 0, 0, 125}), 254) == frame({17, 0x84, 3}));
    assert(exchange(frame({17, 2, 0, 0, 7, 208})).size() == 255);
    assert(exchange(frame({17, 1, 0, 0, 7, 209})) == frame({17, 0x81, 3}));
    Bytes maxWrite = {17, 16, 0, 0, 0, 123, 246};
    maxWrite.resize(253, 0xa5);
    assert(exchange(frame(maxWrite)) == frame({17, 16, 0, 0, 0, 123}));
    assert(words[122] == 0xa5a5);
    assert(exchange(frame({253, 0x46, 8, 13, 0, 0x5c, 0xa8, 4, 0, 0, 0, 1})) ==
           frame({253, 0x46, 9, 13, 0, 0x5c, 0xa8, 4, 2, 0xa5, 0xa5}));
    const auto poll = frame({253, 70, 16, 0, 248, 0, 0});
    const auto boot = exchange(poll);
    assert(boot.size() == 12 && boot[3] == 1 && boot[7] == 15);
    device.sent(boot.data(), uint16_t(boot.size()));
    assert(exchange(poll) == boot);
    assert(exchange(frame({253, 70, 16, 0, 248, 17, 1})) == frame({253, 70, 18}));
    assert(device.bind(4, 100, 2) && device.bind(4, 101, 2) && device.bind(4, 102, 4));
    assert(!device.bind(4, 103, 1));
    const auto subscribe = frame({17, 70, 24, 7, 4, 0, 100, 3, 2, 1, 1});
    assert(exchange(subscribe, 6).empty() && !device.changeAt(0, 1));
    assert(exchange(subscribe) == frame({17, 70, 24, 1, 7}));
    uint8_t bytes[] = {1, 2, 3, 4};
    assert(device.changeAt(0, 11) && device.changeAt(1, 12) && device.changeAt(2, bytes, 4));
    auto event = exchange(poll);
    assert(event.size() == 28 && event[3] == 0 && event[10] == 11);
    assert(device.changeAt(0, 13));
    device.sent(event.data(), uint16_t(event.size()));
    assert(exchange(frame({253, 70, 16, 0, 6, 0, 0})).empty());
    auto retry = exchange(poll);
    assert(retry[10] == 11 && retry[4] == 4);
    auto next = exchange(frame({253, 70, 16, 0, 248, 17, 0}));
    assert(next.size() == 14 && next[10] == 13 && next[3] == 1);
    device.sent(next.data(), uint16_t(next.size()));
    assert(exchange(frame({253, 70, 16, 0, 248, 17, 1})) == frame({253, 70, 18}));
    assert(exchange(frame({0, 70, 24, 5, 4, 0, 100, 1, 0}), 0).empty() && !device.changeAt(0, 4));
    // Sweep every TX capacity, including truncated ADUs with a valid CRC.
    for (size_t cap = 0; cap <= 256; ++cap) {
        exchange(poll, cap);
        exchange(subscribe, cap);
        exchange(frame({253, 70, 1}), cap);
        exchange(frame({17, 4, 0, 0, 0, 125}), cap);
        exchange(frame({253, 70, 8, 13, 0, 0x5c, 0xa8, 4, 0, 0, 0, 125}), cap);
    }
    assert(backend.failures == 0);
    std::puts("protocol: RTU/broadcast, virtual PDU, 257 capacities, retry and ACK passed");
}
