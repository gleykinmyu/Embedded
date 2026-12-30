#include <io/exchange_disk.hpp>
#include <array>
#include <cassert>
using namespace io;
struct Mock {
    static constexpr unsigned slots = 3;
    uint8_t data[slots][512]{};
    bool prepare(unsigned) { return true; }
    unsigned now() { return 0; }
    const uint8_t* at(unsigned i) const { return data[i]; }
    bool put(unsigned i, ConstBytes b) {
        if (b[0] == 99)
            return false;
        memcpy(data[i], b.data(), 512);
        return true;
    }
};
int main() {
    block::ExchangeDisk<Mock> volume;
    block::IBlockDevice& d = volume;
    std::array<uint8_t, 512> a{}, b{};
    assert(d.read(0, a, 1) == Status::NotReady);
    assert(d.initialize(5) == Status::Ok && d.layout().value.blockCount == 192);
    assert(d.read(192, a, 0) == Status::OutOfRange);
    assert(d.read(1, Bytes(a).first(2), 0) == Status::InvalidArgument);
    a.fill(42);
    assert(d.write(191, a, 0) == Status::Timeout);
    assert(d.write(191, a, 1) == Status::Ok);
    assert(d.write(191, a, 1) == Status::Ok);
    assert(d.read(8, b, 0) == Status::Ok && b[0] == 0);
    a.fill(99);
    assert(d.write(191, a, 1) == Status::IoError);
    assert(d.read(191, b, 0) == Status::Ok && b[0] == 42);
    a.fill(5);
    assert(d.write(191, a, 1) == Status::Ok);
    assert(d.read(191, b, 0) == Status::Ok && b == a);
    assert(d.write(8, a, 1) == Status::NoSpace);
    assert(d.write(1, a, 0) == Status::Ok && d.sync(0) == Status::Ok);
    d.deinitialize();
    assert(d.initialize(5) == Status::Ok && d.read(191, b, 0) == Status::Ok && !b[0]);
}
