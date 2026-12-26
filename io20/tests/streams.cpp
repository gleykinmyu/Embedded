#include <cassert>
#include <io/buffer.hpp>
#include <io/path.hpp>
using namespace io;
using S = SResult;
struct Sink : IByteWriter {
    unsigned calls{};
    size_t total{};
    TResult write(ConstBytes b) noexcept override {
        if (!calls++)
            return {S::Ok, 0};
        auto n = calls == 2 ? 300 : b.size();
        for (size_t i = 0; i < n; ++i)
            assert(b[i] == uint8_t(total + i));
        total += n;
        return {calls == 2 ? S::NoSpace : S::Ok, n};
    }
    S sync() noexcept override { return S::Timeout; }
};
struct Source : IByteReader {
    int calls{};
    TResult read(Bytes b) noexcept override {
        if (!calls++)
            return {S::Ok, 0};
        b[0] = 42;
        return {S::IoError, 1};
    }
};
int main() {
    Source source;
    StaticBufferedReader<1> reader(source);
    uint8_t byte[1]{};
    assert(reader.read(byte).result == S::WouldBlock);
    assert(reader.read(byte).result == S::Ok && byte[0] == 42);
    assert(reader.read(byte).result == S::IoError && source.calls == 2);
    assert(reader.read(byte).count == 1);
    reader.discard();
    assert(reader.read(byte).count == 1 && source.calls == 4);
#if IO_OFFSET_BITS == 16
    static uint8_t large[65536];
    assert(MemoryStream(large, 0).sync() == S::Overflow);
#endif
    uint8_t b[512]{}, out[20]{};
    MemoryStream ro{ConstBytes(b, 100)};
    assert(ro.write(b).result == S::AccessDenied);
    StaticBufferedReader<512> r(ro);
    for (int i = 0; i < 5; i++)
        assert(r.read(out).result == S::Ok);
    assert(r.read(out).result == S::EndOfStream);
    MemoryStream m(b, 3);
    assert(m.seek(3) == S::Ok && m.seek(4) == S::OutOfRange);
    auto a = m.write(b);
    assert(a.count == 509 && a.result == S::NoSpace);
    assert(m.seek(0) == S::Ok && m.read(b).result == S::Ok);
    assert(MemoryStream(b, 513).sync() == S::InvalidArgument);
    Sink s;
    StaticBufferedWriter<512> w(s);
    for (size_t i = 0; i < sizeof b; ++i) b[i] = uint8_t(i);
    assert(w.write(b).count == 512);
    assert(w.flush() == S::WouldBlock && w.flush() == S::NoSpace && w.pending() == 212);
    assert(w.sync() == S::Timeout && s.total == 512);
    StaticBufferedWriter<1> one(m);
    assert(one.write(out).count == 1);
    one.discard();
    assert(!one.pending());
    BufferedReader z(m, {});
    assert(z.read(out).result == S::InvalidArgument);
    uint8_t storage[]{1, 2, 3, 4, 5};
    MemoryStream mid(storage, 4);
    assert(mid.seek(1) == S::Ok && mid.write(byte).count == 1);
    assert(mid.size().value == 4 && storage[1] == 42 && storage[2] == 3);
    auto tail = mid.read(out);
    assert(tail.result == S::EndOfStream && tail.count == 2);
    BufferedWriter empty(mid, {});
    assert(empty.write(byte).result == S::InvalidArgument && !empty.write({}).count);
    { StaticBufferedWriter<4> lazy(mid); assert(lazy.write(byte).count == 1); }
    assert(mid.tell().value == 4);
    StaticBufferedWriter<2> small(mid);
    auto partial = small.write(out);
    assert(partial.result == S::NoSpace && partial.count == 2 && small.pending() == 1);
    StaticPath<5> exact;
    assert(exact.assign("/abc") && !exact.append("d") && exact.view() == "/abc");
    auto &alias = exact;
    exact = alias;
    auto independent = exact;
    assert(exact.parent() && !exact.parent() && independent.view() == "/abc");
    StaticPath<24> p;
    assert(p.append("а.json") && p.assign(p.view()) && p.append(p.filename()));
    auto q = p;
    assert(!p.append("12345678901234567890") && p.view() == q.view());
    assert(p.parent() && p.replaceExtension(".bin") && p.stem() == "а" && p.parent() &&
           !p.parent());
    assert(!p.assign("/../a") && !p.assign({"/a\0b", 4}) && !p.assign("/\xff"));
}
