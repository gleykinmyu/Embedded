#pragma once
#include <boot/loader.hpp>
#include <cassert>
#include <cstdio>
using io::Status;
using boot::Manifest;
using io::ConstBytes;
namespace {
void put(Manifest& m, unsigned at, unsigned n) {
    for (unsigned i = 0; i < 4; i++)
        m[at + i] = std::uint8_t(n >> (8 * i));
}
// Deterministic fixture only. The board uses SHA-256 and P-256.
unsigned checksum(ConstBytes data) {
    unsigned n = 1;
    for (auto x : data)
        n = n * 31 + x;
    return n;
}
struct Auth {
    bool signature(ConstBytes m, ConstBytes sig) noexcept {
        return checksum(m) == boot::word(sig, 0);
    }
    bool digest(ConstBytes b, ConstBytes expected) noexcept {
        return checksum(b) == boot::word(expected, 0);
    }
};
struct Flash {
    static constexpr unsigned base = 0x08020000, board = 407, capacity = 135;
    Manifest meta{};
    std::array<std::uint8_t, capacity> app{};
    int budget = 10000;
    bool mutate(io::Bytes dst, ConstBytes src = {}) {
        for (std::size_t i = 0; i < dst.size(); i++) {
            if (budget-- == 0)
                return false;
            if (src.empty())
                dst[i] = 255;
            else {
                assert((dst[i] & src[i]) == src[i]);
                dst[i] = src[i];
            }
        }
        return true;
    }
    bool metadata(Manifest& m) {
        m = meta;
        return true;
    }
    bool eraseMetadata() { return mutate(meta); }
    bool eraseImage(std::size_t n) { return mutate(io::Bytes(app).first(n)); }
    bool writeImage(std::size_t off, ConstBytes src) {
        return mutate(io::Bytes(app).subspan(off, src.size()), src);
    }
    bool writeMetadata(std::size_t off, ConstBytes src) {
        return mutate(io::Bytes(meta).subspan(off, src.size()), src);
    }
    ConstBytes image(std::size_t n) { return ConstBytes(app).first(n); }
    bool executable(ConstBytes b) { return b.front() == 42; }
};
Manifest make(ConstBytes data, unsigned version = 1) {
    Manifest m{};
    put(m, 0, 0x31544f42);
    put(m, 4, Flash::board);
    put(m, 8, Flash::base);
    put(m, 12, data.size());
    put(m, 16, version);
    put(m, 20, checksum(data));
    put(m, 52, checksum(ConstBytes(m).first(52)));
    return m;
}
}
