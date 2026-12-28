#include <modbus/protocol/nano.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>

namespace {
using namespace modbus;
using Bytes = std::vector<uint8_t>;

Bytes sealed(Bytes request) {
    auto n = request.size();
    request.resize(n + 2);
    fast::seal(request.data(), uint16_t(n));
    return request;
}

class Fixture {
    AreaSpec table[4]{};
    std::array<uint16_t, 125> words{};
    std::array<uint8_t, 250> bits{};
    RegisterAccess regs{table, 4};
    NanoBackend backend{regs, 17};
    fast::Device<9> device{17, 0x0d005ca8};
    unsigned writes = 0;

public:
    unsigned count = 0;
    Fixture() {
        words.fill(0x5aa5);
        bits.fill(0x5a);
        const AreaSpec areas[] = {{AreaType::Holding, 0, 125, words.data()},
                                  {AreaType::Input, 0, 125, words.data()},
                                  {AreaType::Discrete, 0, 2000, bits.data()},
                                  {AreaType::Coils, 0, 2000, bits.data()}};
        assert(regs.add_areas(areas, 4) && regs.freeze() && backend.ok());
        regs.set_write_hook([](void* p) { ++*static_cast<unsigned*>(p); }, &writes);
        for (unsigned i = 0; i < 8; ++i)
            assert(device.bind(4, uint16_t(i), 2));
    }
    // No request used here may change a register, even if the target bytes
    // coincidentally already hold the supplied value. Also count write hooks.
    Bytes check(const Bytes& request, size_t cap = 256, bool silent = false) {
        ++count;
        constexpr size_t guard = 16;
        std::array<uint8_t, 256 + 2 * guard> storage;
        storage.fill(0xe3);
        auto* out = storage.data() + guard;
        auto saved = request;
        const auto result = device.handle(request.data(), uint16_t(request.size()), out,
                                          NanoBackend::dispatch, &backend, cap);
        assert(!writes && request == saved && result.length <= cap && result.length <= 256);
        assert(!silent || !result.length);
        assert(!result.length || (result.length >= 5 && !fast::crc(out, result.length)));
        for (size_t i = 0; i < guard; ++i)
            assert(storage[i] == 0xe3);
        for (size_t i = cap; i < 256 + guard; ++i)
            assert(out[i] == 0xe3);
        return {out, out + result.length};
    }
    void verify() const {
        assert(!backend.failures);
        for (auto word : words)
            assert(word == 0x5aa5);
        for (auto byte : bits)
            assert(byte == 0x5a);
    }
};

void exhaustive(Fixture& f) {
    for (const auto& prefix : {Bytes{0}, Bytes{17}, Bytes{253, 0x46, 8, 13, 0, 0x5c, 0xa8}}) {
        for (auto fc : {5, 6, 15, 16}) {
            auto q = prefix;
            q.push_back(uint8_t(fc));
            q.insert(q.end(), {0, 0, 0, 1});
            if (fc == 5) {
                q[q.size() - 2] = 255;
                q.back() = 0;
            }
            if (fc == 15)
                q.insert(q.end(), {1, 1});
            if (fc == 16)
                q.insert(q.end(), {2, 0, 1});
            const auto complete = sealed(q);
            // Truncate before every byte. Recompute CRC for incomplete PDUs.
            for (size_t n = 0; n < complete.size(); ++n) {
                f.check(Bytes(complete.begin(), complete.begin() + n));
                if (n < q.size())
                    f.check(sealed(Bytes(q.begin(), q.begin() + n)));
            }
            for (unsigned i = 0; i < complete.size() * 8; ++i) {
                auto corrupt = complete;
                corrupt[i / 8] ^= uint8_t(1u << (i % 8));
                f.check(corrupt, 256, true);
            }
            // Valid inner frame with trailing bytes and a second valid CRC.
            for (size_t n = complete.size(); n <= 256; ++n) {
                auto extended = complete;
                extended.resize(n, 0x55);
                f.check(sealed(extended));
            }
        }
    }
    for (auto fc : {15, 16}) {
        for (unsigned byteCount = 0; byteCount <= 255; ++byteCount) {
            Bytes q{17, uint8_t(fc), 0, 0, 0, 0, uint8_t(byteCount)};
            q.resize(7 + byteCount, 42);
            f.check(sealed(q)); // zero quantity, even if byteCount matches the packet
        }
    }
    for (unsigned n : {254u, 255u, 256u, 257u, 258u}) {
        Bytes q(n - 2, 0);
        q[0] = 17;
        q[1] = 16;
        q[5] = 123;
        q[6] = 246;
        if (n != 255)
            f.check(sealed(q), 256, n > 256);
        q[1] = 0x41;
        assert(f.check(sealed(q)) == (n <= 256 ? sealed({17, 0xc1, 1}) : Bytes{}));
    }
}

void fullEventPacket() {
    fast::Device<42, 4> device(17, 0x0d005ca8);
    for (unsigned i = 0; i < 41; ++i)
        assert(device.bind(4, uint16_t(i), i == 40 ? 4 : 2));
    Bytes config{17, 70, 24, 45, 4, 0, 0, 41};
    config.resize(49, 1);
    config = sealed(config);
    std::array<uint8_t, 257> out{};
    auto handle = [&](const Bytes& q) {
        return device.handle(q.data(), uint16_t(q.size()), out.data(), nullptr, nullptr);
    };
    assert(handle(config).length == 12);
    auto poll = sealed({253, 70, 16, 0, 248, 0, 0});
    assert(handle(poll).length == 12);
    device.sent(out.data(), 12);
    assert(handle(sealed({253, 70, 16, 0, 248, 17, 1})).length == 5);
    for (unsigned i = 0; i < 40; ++i)
        assert(device.changeAt(i, uint16_t(i)));
    uint8_t last[] = {1, 2, 3, 4};
    assert(device.changeAt(40, last, 4));
    out[256] = 0x7f;
    assert(handle(poll).length == 256 && out[5] == 248 && !fast::crc(out.data(), 256));
    const auto initial = out;
    device.sent(out.data(), 256);
    assert(handle(poll).length == 256 && initial == out && out[256] == 0x7f);
    assert(handle(sealed({253, 70, 16, 0, 248, 17, 0})).length == 5);
}

void randomized(Fixture& f) {
    std::mt19937 random(0xabbacafe);
    for (unsigned i = 0; i < 65536; ++i) {
        Bytes q(2 + random() % 260);
        for (auto& b : q)
            b = uint8_t(random());
        const auto cap = random() % 257;
        switch (i % 5) {
        case 0:
            break;
        case 1:
            q[0] = 17;
            break;
        case 2:
            q[0] = 0;
            break;
        case 3:
            q[0] = 253;
            q[1] = 0x46;
            if (q.size() > 2)
                q[2] = uint8_t(random() % 25);
            break;
        case 4:
            q.insert(q.begin(), {253, 0x46, 8, 13, 0, 0x5c, 0xa8});
            break;
        }
        // Make every ordinary write deliberately out-of-range for this map.
        // This also covers a nested PDU inadvertently generated by the PRNG.
        auto offset = (q[1] == 0x46 || q[1] == 0x60) ? 7u : 1u;
        if (q.size() > offset + 2) {
            auto fc = q[offset];
            if (fc == 5 || fc == 6 || fc == 15 || fc == 16)
                q[offset + 1] = 0xff;
        }
        q = sealed(q);
        if (i % 7 == 0)
            q.back() ^= 0x80;
        f.check(q, cap, i % 7 == 0 || q.size() > 256);
    }
}
}
int main() {
    Fixture f;
    exhaustive(f);
    fullEventPacket();
    randomized(f);
    f.verify();
    std::printf("malformed: %u frames, guards intact, no write side effects\n", f.count);
}
