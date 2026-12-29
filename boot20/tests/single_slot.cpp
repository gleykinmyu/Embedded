#include "fixture.hpp"
namespace {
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
