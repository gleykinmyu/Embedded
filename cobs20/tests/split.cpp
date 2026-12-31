#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <cobs/codec.hpp>
#include <crc/iso_hdlc.hpp>
#include <serial/simulator.hpp>
using B = std::uint8_t;
using S = cobs::Status;
static void boundaries(size_t n, int pattern) {
    B data[510]{}, expected[520]{}, a[520]{}, b[520]{};
    for (size_t i = 0; i < n; ++i)
        data[i] = pattern == 0 ? 0 : pattern == 1 ? 85 : B(i);
    cobs::Input in(data, n);
    auto ref = cobs::encodeFrame(in, expected);
    assert(ref);
    auto len = ref.value;
    for (size_t i = 0; i <= len; ++i) {
        auto k = std::min(i, n);
        mem::SplitSpan<const B> src(in.first(k), in.subspan(k));
        assert(crc::crc32IsoHdlc(src) == crc::crc32IsoHdlc(in));
        for (size_t cap : {len, len - 1}) {
            auto x = std::min(cap, i), y = cap - x;
            a[0] = b[0] = a[x + 1] = b[y + 1] = 77;
            mem::SplitSpan<B> out({a + 1, x}, {b + 1, y});
            cobs::Encoder enc(out);
            for (int pass = 0; pass < 2; ++pass) {
                enc.reset();
                auto s = enc.write(src);
                auto r = enc.finish();
                assert(a[0] == 77 && b[0] == 77 && a[x + 1] == 77 && b[y + 1] == 77);
                if (cap < len) {
                    assert(!r && r.status == S::NoSpace && !r.value &&
                           enc.write(B(1)) == S::NoSpace);
                    continue;
                }
                assert(s == S::Ok && r && r.value == len && enc.finish().value == len &&
                       enc.write(B(1)) == S::Finished);
                for (size_t j = 0; j < len; ++j)
                    assert(out[j] == expected[j]);
                cobs::Receiver<510> rx;
                auto e = rx.feed(out);
                assert(e.status == S::Frame && e.consumed == len &&
                       std::ranges::equal(e.payload, in));
            }
        }
    }
}
static void loopback() {
    using R = io::Status;
    serial::Simulator hw;
    serial::BufferedPort<serial::Simulator, 32, 32, serial::Diagnostics> p(hw);
    assert(!p.reserve(1) && p.peek().empty());
    assert(p.open({.baud = 9600, .dataBits = serial::DataBits::Seven}) == R::Ok);
    assert(!p.reserve(1) && p.configure({.baud = 9600}) == R::Ok);
    auto drain = [&](size_t n) {
        B tmp[32]{};
        for (size_t i = 0; i < n; ++i) {
            p.irq();
            assert(hw.finish(tmp[i]));
        }
        p.irq();
        assert(p.txIdle());
        for (size_t i = 0; i < n; ++i) {
            hw.inject(tmp[i]);
            p.irq();
        }
    };
    B seed[31]{};
    assert(p.write(seed).value == 31);
    drain(31);
    assert(p.consume(31));
    p.resetStatistics();
    {
        auto r = p.reserve(12);
        assert(r && !p.reserve(1) && !p.writable() && !p.txIdle());
        assert(p.close() == R::WouldBlock && p.discardTx() == R::WouldBlock &&
               p.setBaud(19200) == R::WouldBlock);
        assert(!p.write(seed).value);
    }
    assert(!hw.pending() && p.txIdle());
    B msg[]{11, 0, 22};
    auto r = p.reserve(12);
    assert(r && r.span().first().size() == 1 && r.span().second().size() == 11);
    cobs::Encoder tx(r.span());
    assert(tx.write(msg) == S::Ok);
    auto sum = crc::crc32IsoHdlc(msg);
    for (unsigned i = 0; i < 4; ++i)
        assert(tx.write(B(sum >> (8 * i))) == S::Ok);
    auto len = tx.finish();
    assert(len && !r.commit(13) && !hw.pending() && r.commit(len.value) && hw.pending());
    assert(!r.commit(1) && p.statistics().txPeak == len.value);
    drain(len.value);
    auto view = p.peek();
    assert(!view.contiguous() && !p.consume(view.size() + 1));
    B buf[10]{};
    cobs::Decoder rx(buf);
    auto e = rx.feed(view);
    assert(e.status == S::Frame && e.payload.size() == 7 && e.consumed == len.value);
    assert(p.consume(e.consumed) && p.peek().empty());
    assert(std::ranges::equal(e.payload.first(3), msg));
    for (unsigned i = 0; i < 4; ++i)
        assert(buf[i + 3] == B(sum >> (8 * i)));
}
int main() {
    for (size_t n : {0, 1, 2, 253, 254, 255, 508, 509})
        for (int i = 0; i < 3; ++i)
            boundaries(n, i);
    B data[]{3, 1, 0, 1, 0};
    for (size_t cut = 0; cut <= 5; ++cut) {
        cobs::Receiver<4> rx;
        mem::SplitSpan<B> v({data, cut}, {data + cut, 5 - cut});
        auto e = rx.feed(v);
        assert(e.status == S::Malformed && e.consumed == 3);
        auto next = rx.feed(v.subspan(e.consumed));
        assert(next.status == S::Frame && next.consumed == 2 && next.payload.empty());
    }
    loopback();
}
