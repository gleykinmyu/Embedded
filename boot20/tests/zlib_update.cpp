#include <boot/zlib_update.hpp>
#include <cassert>
#include <cstdlib>

using namespace boot;
struct Memory {
    static inline unsigned live{};
    static inline bool fail{};
    static void* reserve(size_t size) {
        if (fail)
            return nullptr;
        ++live;
        return std::malloc(size);
    }
    static void release(void* p) {
        --live;
        std::free(p);
    }
};
struct Sink : IFirmwareUpdate {
    unsigned wrote{}, aborts{};
    bool blocked{};
    Capabilities capabilities() const noexcept override { return {128, 42}; }
    Status begin(ImageInfo i) noexcept override {
        wrote = 0;
        return i.size == 20 && i.metadata.size() == 1 && i.metadata[0] == 42 ? Status::Ok
                                                                             : Status::AccessDenied;
    }
    Status write(uint32_t off, io::ConstBytes data) noexcept override {
        assert(off == wrote && data.size() <= 8);
        if (blocked)
            return Status::WouldBlock;
        wrote += data.size();
        return Status::Ok;
    }
    Status finish() noexcept override {
        assert(wrote == 20);
        return Status::Ok;
    }
    Status activate() noexcept override { return Status::Ok; }
    void abort() noexcept override { ++aborts; }
};
int main() {
    Sink sink;
    ZlibUpdate<Memory> z(sink);
    UpdateManager<> m(z);
    uint8_t header[]{'Z', 'L', '0', '1', 20, 0, 0, 0, 42};
    auto begin = [&](unsigned n) { return m.begin(1, {n, header}); };
    assert(m.capabilities().zlib);
    Memory::fail = true;
    assert(begin(3) == Status::NoSpace && !m.busy());
    Memory::fail = false;
    header[8] = 0;
    assert(begin(3) == Status::AccessDenied && !Memory::live);
    header[8] = 42;
    uint8_t first[]{12}, tail[]{8, 0}, truncated[]{20}, excess[]{21, 0}, trailing[]{20, 0, 5};
    for (auto data :
         {io::ConstBytes(truncated), io::ConstBytes(excess), io::ConstBytes(trailing)}) {
        assert(begin(data.size()) == Status::Ok);
        assert(m.write(1, 0, data) == Status::DataError && !m.busy() && !Memory::live);
    }
    assert(sink.aborts == 3);
    sink.blocked = true;
    assert(begin(3) == Status::Ok && m.write(1, 0, first) == Status::IoError && !Memory::live);
    sink.blocked = false;
    assert(begin(3) == Status::Ok && m.cancel(1) == Status::Ok && !Memory::live);
    assert(begin(3) == Status::Ok && Memory::live == 1);
    assert(m.write(1, 0, first) == Status::Ok && m.write(1, 0, first) == Status::Ok &&
           sink.wrote == 12);
    assert(m.write(1, 1, tail) == Status::Ok && sink.wrote == 20);
    assert(m.finish(1) == Status::Ok && !Memory::live && m.activate(1) == Status::Ok);
}
