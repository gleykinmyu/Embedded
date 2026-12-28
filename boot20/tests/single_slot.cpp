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
struct Reader final : io::IByteReader {
    ConstBytes src;
    Status status = Status::WouldBlock;
    std::size_t chunk = 7;
    io::Result<std::size_t> read(io::Bytes b) noexcept override {
        auto n = std::min({b.size(), src.size(), chunk});
        std::copy_n(src.begin(), n, b.begin());
        src = src.subspan(n);
        return {status, n};
    }
};
struct Alternate {
    bool done = false;
    Status begin(const Manifest&) noexcept { return Status::Ok; }
    Status append(ConstBytes) noexcept { return Status::Ok; }
    std::size_t remaining() noexcept { return 0; }
    Status finish() noexcept { return Status::Ok; }
    bool bootable() noexcept { return done; }
    void abort() noexcept { done = false; }
};
}
int main() {
    Flash original;
    Auth auth;
    auto old = original.app;
    old[0] = 42;
    auto next = old;
    next.back() = 7;
    auto m = make(next, 2);
    boot::SingleSlot initial(original, auth);
    assert(!initial.bootable());
    assert(initial.begin(make(old)) == Status::Ok);
    assert(initial.append(old) == Status::Ok && initial.finish() == Status::Ok &&
           initial.bootable());
    for (unsigned field : {0, 4, 8, 12, 16, 52}) {
        auto invalid = m;
        put(invalid, field, field == 12 ? 0xffffffff : 0);
        if (field != 52)
            put(invalid, 52, checksum(ConstBytes(invalid).first(52)));
        assert(initial.begin(invalid) == Status::AccessDenied && initial.bootable());
    }
    constexpr int steps = 2 * (Manifest{}.size() + Flash::capacity);
    for (int cut = 0; cut <= steps; cut++) {
        auto f = original;
        f.budget = cut;
        boot::SingleSlot slot(f, auth);
        auto s = slot.begin(m);
        if (s == Status::Ok)
            s = slot.append(next);
        if (s == Status::Ok)
            s = slot.finish();
        assert((s == Status::Ok) == (cut == steps));
        boot::SingleSlot reboot(f, auth);
        assert(reboot.bootable() == (cut == 0 || cut == steps));
        if (cut == 0)
            assert(f.app == old);
        f.budget = 10000;
        assert(reboot.begin(m) == Status::Ok && reboot.append(next) == Status::Ok);
        assert(reboot.finish() == Status::Ok && reboot.bootable() && f.app == next);
    }
    std::printf("PASS %d interruption boundaries and retries\n", steps + 1);
    Reader reader;
    boot::Loader loader(initial);
    assert(loader.poll(reader) == Status::WouldBlock);
    reader.src = m;
    while (!reader.src.empty())
        assert(loader.poll(reader) == Status::Ok);
    assert(loader.phase() == boot::Phase::Payload && !loader.bootable());
    reader.src = next;
    reader.status = Status::IoError;
    assert(loader.poll(reader) == Status::IoError && loader.phase() == boot::Phase::Failed);
    loader.reset();
    reader.status = Status::WouldBlock;
    reader.src = m;
    while (!reader.src.empty())
        assert(loader.poll(reader) == Status::Ok);
    reader.src = next;
    while (!reader.src.empty())
        assert(loader.poll(reader) == Status::Ok);
    assert(loader.phase() == boot::Phase::Complete && loader.bootable());
    original.app[3] ^= 1;
    assert(!loader.bootable());
    assert(initial.begin(m) == Status::Ok && initial.append(old) == Status::Ok);
    assert(initial.finish() == Status::DataError && !initial.bootable());
    assert(initial.begin(m) == Status::Ok);
    assert(initial.append(ConstBytes(old).first(1)) == Status::Ok);
    assert(initial.finish() == Status::NotReady && initial.append(next) == Status::OutOfRange);
    assert(!initial.bootable());
    auto bad = next;
    bad[0] = 0;
    assert(initial.begin(make(bad)) == Status::Ok && initial.append(bad) == Status::Ok);
    assert(initial.finish() == Status::DataError && !initial.bootable());
    Alternate alternative;
    boot::Loader other(alternative);
    alternative.done = true;
    assert(other.bootable());
    other.reset();
    assert(!other.bootable());
}
