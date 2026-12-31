#include <cobs/codec.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
using namespace cobs;
using B = std::uint8_t;
using Bytes = std::vector<B>;
#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                \
            std::abort();                                                                          \
        }                                                                                          \
    } while (false)
bool same(Input a, Input b) {
    return std::ranges::equal(a, b);
}
Bytes hex(const char* s) {
    Bytes out;
    while (*s) {
        char* end;
        auto b = std::strtoul(s, &end, 16);
        CHECK(end > s && b <= 255);
        out.push_back(B(b));
        s = end;
    }
    return out;
}
// Independent oracle: next code index, no block copy or pending-zero state.
bool reference(Input body, Bytes& out) {
    out.clear();
    std::size_t next = 0;
    unsigned previous = 255;
    for (std::size_t i = 0; i < body.size(); ++i) {
        if (body[i] == B{})
            return false;
        if (i != next)
            out.push_back(body[i]);
        else {
            if (previous != 255)
                out.push_back(B{});
            previous = body[i];
            next = i + previous;
        }
    }
    return !body.empty() && next == body.size();
}
void bounds() {
    constexpr auto top = (std::numeric_limits<std::size_t>::max)();
    for (auto fn : {maxEncodedSize, maxFrameSize}) {
        auto n = top - top / 255;
        while (!fn(n))
            --n;
        while (fn(n + 1))
            ++n;
        CHECK(fn(n).value >= top - 1);
        for (auto invalid : {n + 1, top - 1, top}) {
            auto r = fn(invalid);
            CHECK(r.status == Status::Overflow && !r.value);
        }
    }
}
template<class Fn>
void guarded(Fn fn, Input in, Input expected) {
    for (auto capacity :
         {expected.size(), expected.empty() ? 0 : expected.size() - 1, std::size_t{0}}) {
        Bytes buffer(capacity + 2, B{0x7b});
        auto r = fn(in, Output(buffer).subspan(1, capacity));
        CHECK(buffer.front() == B{0x7b} && buffer.back() == B{0x7b});
        if (capacity < expected.size()) {
            CHECK(r.status == Status::NoSpace && !r.value);
            CHECK(buffer == Bytes(buffer.size(), B{0x7b}));
        } else
            CHECK(r && r.value == capacity && same(Input(buffer).subspan(1, capacity), expected));
    }
}
void vectorTest(Input plain, Input wire, bool canonical = true) {
    auto body = wire.first(wire.size() - 1);
    CHECK(wire.back() == B{} && wire.size() <= maxFrameSize(plain.size()).value);
    Bytes ref;
    CHECK(reference(body, ref) && same(ref, plain));
    if (canonical) {
        guarded(encode, plain, body);
        guarded(encodeFrame, plain, wire);
        Bytes buf(wire.size() + 2, 0xab);
        Encoder tx(Output(buf).subspan(1, wire.size()));
        for (std::size_t split = 0; split <= plain.size(); ++split) {
            tx.reset();
            CHECK(tx.write(plain.first(split)) == Status::Ok);
            for (auto b : plain.subspan(split))
                CHECK(tx.write(b) == Status::Ok);
            auto frame = tx.finish();
            CHECK(frame && frame.value == wire.size() &&
                  same(Input(buf).subspan(1, frame.value), wire));
            CHECK(tx.write(1) == Status::Finished && tx.finish().value == wire.size());
            CHECK(buf.front() == 0xab && buf.back() == 0xab);
        }
        for (auto cap : {std::size_t{0}, std::size_t{1}, wire.size() - 1}) {
            Bytes dst(cap + 2, 0xcd);
            Encoder limited(Output(dst).subspan(1, cap));
            CHECK(limited.write(plain) == Status::NoSpace);
            CHECK(limited.write(0) == Status::NoSpace);
            auto result = limited.finish();
            CHECK(result.status == Status::NoSpace && result.value == 0);
            CHECK(dst.front() == 0xcd && dst.back() == 0xcd);
            limited.reset();
            CHECK(bool(limited.finish()) == (cap >= 2));
        }
    }
    guarded(decode, body, plain);
    for (std::size_t i = 0; i <= wire.size(); ++i) {
        Bytes decoded(plain.size() + 2, 0xac);
        Decoder rx(Output(decoded).subspan(1, plain.size()));
        auto a = rx.feed(wire.first(i));
        CHECK(a.consumed == i);
        if (i < wire.size()) {
            CHECK(a.status == Status::NeedMore && a.payload.empty());
            CHECK(rx.feed({}).consumed == 0);
            a = rx.feed(wire.subspan(i));
            CHECK(a.consumed == wire.size() - i);
        }
        CHECK(a.status == Status::Frame && same(a.payload, plain));
        CHECK(a.payload.data() == decoded.data() + 1 && decoded.front() == 0xac &&
              decoded.back() == 0xac);
    }
    Receiver<509> rx;
    for (std::size_t i = 0; i < wire.size(); ++i) {
        auto a = rx.feed(wire.subspan(i, 1));
        CHECK(a.consumed == 1);
        if (i + 1 == wire.size())
            CHECK(a.status == Status::Frame && same(a.payload, plain));
        else
            CHECK(a.status == Status::NeedMore);
    }
}
void vectors() {
    vectorTest({}, hex("01 00"));
    vectorTest(hex("00"), hex("01 01 00"));
    vectorTest(hex("11 00 22"), hex("02 11 02 22 00"));
    vectorTest(hex("11 22 00"), hex("03 11 22 01 00"));
    vectorTest(hex("00 00 FF 00 00"), hex("01 01 02 FF 01 01 00"));
    for (unsigned n : {0, 1, 2, 253, 254, 255, 256, 257, 508, 509}) {
        Bytes zeros(n + 1, B{1});
        zeros.push_back(B{});
        vectorTest(Bytes(n), zeros);
        Bytes wire, plain(n, B{0xab});
        for (unsigned i = 0; i < n / 254; ++i) {
            wire.push_back(B{255});
            wire.insert(wire.end(), 254, B{0xab});
        }
        if (n && n % 254 == 0) {
            wire.push_back(B{});
            vectorTest(plain, wire, false);
            wire.pop_back();
        }
        wire.push_back(B(n % 254 + 1));
        wire.insert(wire.end(), n % 254, B{0xab});
        wire.push_back(B{});
        vectorTest(plain, wire);
        Receiver<256> rx;
        auto e = rx.feed(wire);
        CHECK(e.status == (n > 256 ? Status::TooLarge : Status::Frame));
        if (n <= 256)
            CHECK(same(e.payload, plain));
    }
    Bytes full(254, B{0x11});
    Bytes terminated{B{255}};
    terminated.insert(terminated.end(), full.begin(), full.end());
    terminated.insert(terminated.end(), {B{1}, B{1}, B{}});
    full.push_back(B{});
    vectorTest(full, terminated);
    Bytes all, wire = hex("01 FF");
    for (unsigned i = 0; i < 256; ++i)
        all.push_back(B(i));
    wire.insert(wire.end(), all.begin() + 1, all.end() - 1);
    wire.insert(wire.end(), {B{2}, B{255}, B{}});
    vectorTest(all, wire);
}
void stream() {
    for (auto body :
         {Bytes{}, hex("00"), hex("02 00"), hex("01 00"), hex("04 11 22"), hex("FF 11")}) {
        Bytes out(8, B{9});
        auto r = decode(body, out);
        CHECK(r.status == Status::Malformed && r.value == 0 && out == Bytes(8, B{9}));
    }
    Receiver<0> empty;
    CHECK(empty.feed(hex("00 01 00")).status == Status::Frame);
    CHECK(empty.feed(hex("01 01 00")).status == Status::TooLarge);
    std::array<B, 2> external{};
    Decoder a(external);
    Receiver<2> b;
    auto first = a.feed(hex("00 00 03 11 00 02 22 00"));
    CHECK(first.status == Status::Malformed && first.consumed == 5 && first.payload.empty());
    auto ring = hex("22 00 01 00 02 11 00 02");
    CHECK(a.feed(Input(ring).last(1)).status == Status::NeedMore);
    CHECK(b.feed(hex("02 44")).status == Status::NeedMore);
    Input chunk = Input(ring).first(7);
    auto e = a.feed(chunk);
    CHECK(e.consumed == 2 && e.status == Status::Frame);
    ring[0] = B{};
    auto other = b.feed(hex("00"));
    CHECK(same(other.payload, hex("44")) && same(e.payload, hex("22")));
    chunk = chunk.subspan(e.consumed);
    e = a.feed(chunk);
    CHECK(e.status == Status::Frame && e.payload.empty() && e.consumed == 2);
    e = a.feed(chunk.subspan(e.consumed));
    CHECK(e.consumed == 3 && same(e.payload, hex("11")));
    CHECK(a.feed(hex("04 11")).status == Status::NeedMore);
    a.reset();
    CHECK(same(a.feed(hex("02 88 00")).payload, hex("88")));
    CHECK(a.feed(hex("03 11")).status == Status::NeedMore);
    a.discardUntilDelimiter();
    CHECK(a.feed(hex("02 FF")).status == Status::NeedMore);
    e = a.feed(hex("00 02 55 00"));
    CHECK(e.consumed == 4 && same(e.payload, hex("55")));
    for (auto byte : {B{1}, B{255}}) {
        Bytes noise(10000, byte);
        auto tail = hex("00 00 02 66 00");
        noise.insert(noise.end(), tail.begin(), tail.end());
        Input rest = noise;
        e = a.feed(rest);
        CHECK(e.status == Status::TooLarge && e.consumed == 4 && e.payload.empty());
        rest = rest.subspan(e.consumed);
        e = a.feed(rest);
        CHECK(e.status == Status::Frame && e.consumed == rest.size() && same(e.payload, hex("66")));
    }
    // Force discard across calls, including an apparent valid frame in the tail.
    auto oversized = a.feed(hex("04 11 22 33"));
    CHECK(oversized.status == Status::TooLarge && oversized.consumed == 4);
    CHECK(a.feed(hex("02 11")).status == Status::NeedMore);
    e = a.feed(hex("00 01 00"));
    CHECK(e.status == Status::Frame && e.payload.empty() && e.consumed == 3);
    Receiver<3> joined;
    CHECK(same(joined.feed(hex("02 11 02 22 00")).payload, hex("11 00 22")));
}

void randomTests() {
    std::uint32_t seed = 0xc0b52026;
    auto random = [&]() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return seed;
    };
    Bytes input(509), frame(maxFrameSize(509).value), output(frame.size()), ref;
    for (int i = 0; i < 100000; ++i) {
        auto plain = Output(input).first(random() % 510);
        for (auto& x : plain)
            x = B(random() & 255);
        const auto r = encodeFrame(plain, frame);
        CHECK(r && frame[r.value - 1] == B{});
        auto body = Output(frame).first(r.value - 1);
        CHECK(reference(body, ref) && same(ref, plain));
        auto d = decode(body, output);
        CHECK(d && same(Input(output).first(d.value), plain));
        std::array<B, 513> tmp{};
        Encoder encoder(tmp);
        auto pieces = Input(plain);
        while (!pieces.empty()) {
            auto n = std::min<std::size_t>(pieces.size(), 1 + random() % 37);
            CHECK(encoder.write(pieces.first(n)) == Status::Ok);
            pieces = pieces.subspan(n);
        }
        auto encoded = encoder.finish();
        CHECK(encoded && encoded.value == r.value &&
              same(Input(tmp).first(encoded.value), Input(frame).first(r.value)));
        Decoder rx(tmp);
        Receiver<513> owned;
        auto run = [&](Input chunk, Status expected, Input payload) {
            while (!chunk.empty()) {
                auto n = std::min<std::size_t>(chunk.size(), 1 + random() % 47);
                auto e = rx.feed(chunk.first(n));
                auto o = owned.feed(chunk.first(n));
                CHECK(o.status == e.status && o.consumed == e.consumed &&
                      same(o.payload, e.payload));
                CHECK(e.consumed == n);
                chunk = chunk.subspan(n);
                CHECK(e.status == (chunk.empty() ? expected : Status::NeedMore));
                if (e.status == Status::Frame)
                    CHECK(same(e.payload, payload));
                else
                    CHECK(e.payload.empty());
            }
        };
        run(Input(frame).first(r.value), Status::Frame, plain);
        auto& target = body[random() % body.size()];
        target ^= B(1 + random() % 255);
        bool valid = reference(body, ref);
        d = decode(body, output);
        CHECK(valid == bool(d));
        if (valid)
            CHECK(same(Input(output).first(d.value), ref));
        else
            CHECK(d.status == Status::Malformed && d.value == 0);
        // A mutation can introduce an earlier delimiter.
        Input left = Input(frame).first(r.value);
        while (!left.empty()) {
            auto n = std::find(left.begin(), left.end(), B{}) - left.begin();
            bool ok = reference(left.first(n), ref);
            run(left.first(n + 1),
                !n   ? Status::NeedMore
                : ok ? Status::Frame
                     : Status::Malformed,
                ref);
            left = left.subspan(n + 1);
        }
    }
}
} // namespace
int main() {
    bounds();
    vectors();
    stream();
    auto t = std::chrono::steady_clock::now();
    randomTests();
    std::printf("100000 cases seed 0xc0b52026, %.3f s, Receiver<256> %zu bytes\n",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(),
                sizeof(cobs::Receiver<256>));
}
