#include <boot/heatshrink_update.hpp>
#include <cassert>
#include <vector>
#include <fstream>
#include <iterator>
using namespace boot;
using Bytes = std::vector<uint8_t>;
struct Sink : IFirmwareUpdate {
    Bytes bytes;
    bool reject{};
    Capabilities capabilities() const noexcept override { return {2097152, 42}; }
    Status begin(ImageInfo img) noexcept override {
        bytes.clear();
        return img.metadata.size() == 1 && img.metadata[0] == 42 ? Status::Ok : Status::DataError;
    }
    Status write(uint32_t off, io::ConstBytes data) noexcept override {
        if (reject)
            return Status::IoError;
        assert(off == bytes.size());
        bytes.insert(bytes.end(), data.data(), data.data() + data.size());
        return Status::Ok;
    }
    Status finish() noexcept override { return Status::Ok; }
    Status activate() noexcept override { return Status::Ok; }
    void abort() noexcept override { bytes.clear(); }
};
template<unsigned W>
void test(Bytes packed, const Bytes& raw) {
    Sink sink;
    HeatshrinkUpdate<W> hs(sink);
    UpdateManager<224> manager(hs);
    assert(manager.capabilities().heatshrink == W - 7);
    uint8_t m[] = {'H', 'S', '0', '1', 0, 0, 0, 0, W, W == 10 ? 4 : 3, 42};
    for (unsigned i = 0; i < 4; ++i)
        m[4 + i] = uint8_t(raw.size() >> (8 * i));
    auto start = [&]() { return manager.begin(1, {uint32_t(packed.size()), {m, sizeof m}}); };
    ++m[8];
    assert(start() == Status::InvalidArgument);
    --m[8];
    for (unsigned step : {1, 31, 224}) {
        assert(start() == Status::Ok);
        for (size_t i = 0; i < packed.size(); i += step) {
            io::ConstBytes chunk{packed.data() + i, std::min<size_t>(step, packed.size() - i)};
            for (int n = 0; n < 2; n++)
                assert(manager.write(1, i, chunk) == Status::Ok);
        }
        assert(manager.finish(1) == Status::Ok && raw == sink.bytes);
        assert(manager.close(1) == Status::Ok);
    }
    if (packed.size() > 220)
        return;
    auto directFailure = [&](Status error) {
        assert(hs.begin({uint32_t(packed.size()), {m, sizeof m}}) == Status::Ok);
        assert(hs.write(0, {packed.data(), packed.size()}) == error);
        assert(hs.finish() == Status::DataError);
        hs.abort();
    };
    sink.reject = true;
    directFailure(Status::IoError);
    sink.reject = false;
    auto rejects = [&]() {
        assert(start() == Status::Ok);
        assert(manager.write(1, 0, {packed.data(), packed.size()}) == Status::DataError);
        assert(!manager.busy() && sink.bytes.empty());
    };
    packed.push_back(0);
    rejects();
    packed.pop_back();
    if (W != 8) {
        packed.back() |= 1;
        directFailure(Status::DataError);
        rejects();
    }
    packed.pop_back();
    rejects();
}
Bytes read(const char* path) {
    std::ifstream f(path, std::ios::binary);
    assert(f);
    return {std::istreambuf_iterator<char>(f), {}};
}
int main(int argc, char** argv) {
    Bytes ab;
    for (int i = 0; i < 20; ++i) {
        ab.push_back('A');
        ab.push_back('B');
    }
    test<8>({0xa0, 0xd0, 0x80, 0x3c, 0x03, 0xc0, 0x3c, 0x03, 0xc0, 0x34}, ab);
    test<9>({0xa0, 0xd0, 0x80, 0x1e, 0, 0xf0, 7, 0x80, 0x3c, 1, 0xa0}, ab);
    test<10>({0xa0, 0xd0, 0x80, 0x0f, 0x80, 0x1f, 0, 0x2a}, ab);
    if (argc == 5) {
        auto raw = read(argv[1]);
        test<8>(read(argv[2]), raw);
        test<9>(read(argv[3]), raw);
        test<10>(read(argv[4]), raw);
    }
}
