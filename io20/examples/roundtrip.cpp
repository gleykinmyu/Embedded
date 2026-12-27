// Executable contract example. Run with assertions enabled on a fresh test volume.
#include <cassert>
#include <io/fs/browser.hpp>
#include <io/buffer.hpp>
#include <io/fs/save.hpp>
#include <timing/software_clock.hpp>

namespace io::example {
void roundtrip(io::fs::IVolume& v, io::fs::IFile& file, io::fs::IDirectory& dir) {
    using F = io::fs::Status;
    using S = Status;
    timing::SoftwareClock clock;
    assert(clock.set(1700000000, 0));
    auto payload = [&] {
        auto t = clock.now();
        return std::array<std::uint8_t, 4>{uint8_t(t), uint8_t(t >> 8), uint8_t(t >> 16),
                                           uint8_t(t >> 24)};
    };
    constexpr auto kPath = "/clock.Bin";
    io::fs::StaticSafeSave<32> save(file);
    auto read = [&](const char* path, auto expected) {
        assert(file.open(v, path, io::fs::FileAccess::Read) == F::Ok);
        StaticBufferedReader<8> in(file);
        decltype(expected) bytes{};
        auto r = in.read(bytes);
        assert(r && r.value == bytes.size() && bytes == expected);
        assert(in.read(bytes).status == S::EndOfStream && file.close() == F::Ok);
    };
    auto write = [&](io::fs::OpenMode mode) {
        assert(save.begin(v, kPath, mode, io::fs::BackupPolicy::Keep) == F::Ok);
        StaticBufferedWriter<8> out(save.writer());
        auto bytes = payload();
        auto r = out.write(bytes);
        assert(r && r.value == bytes.size() && out.flush() == S::Ok);
        assert(save.commit() == F::Ok && save.published());
        io::fs::StaticFileBrowser<2, 64> browser(dir);
        io::fs::ExtensionFilter filter(".bin");
        browser.setFilter(&filter);
        assert(browser.open(v, "/") == F::Ok);
        auto page = browser.load(io::fs::Range{0, 1});
        assert(page.result == F::Ok && page.range.count == 1);
        auto entry = browser.entry(0);
        io::fs::FileInfo info;
        assert(entry.name == "clock.Bin" && v.stat(kPath, info) == F::Ok);
        assert(info.size == bytes.size() && entry.info.modified == info.modified);
        assert(v.fat() ? info.modified == timing::kUnknownTime : info.modified != 0);
        assert(browser.close() == F::Ok);
        read(kPath, bytes);
    };
    auto first = payload();
    write(io::fs::OpenMode::CreateNew);
    clock.process(1000);
    assert(clock.now() == 1700000001);
    write(io::fs::OpenMode::CreateAlways);
    read("/clock.Bin.bak", first);

    struct Short : IByteWriter {
        IByteWriter& sink;
        explicit Short(IByteWriter& s) : sink(s) {}
        Result<std::size_t> write(ConstBytes b) noexcept override {
            auto r = sink.write(b.first(1));
            return {S::NoSpace, r.value};
        }
        S sync() noexcept override { return sink.sync(); }
    };
    assert(save.begin(v, kPath, io::fs::OpenMode::CreateAlways) == F::Ok);
    Short shortWrite(save.writer());
    StaticBufferedWriter<8> out(shortWrite);
    assert(out.write(first).value == first.size());
    assert(out.flush() == S::NoSpace && out.pending() == 3);
    out.discard();
    assert(save.cancel() == F::Ok && !save.published());
    read(kPath, payload());
    read("/clock.Bin.bak", first);
    assert(v.remove(kPath) == F::Ok && v.remove("/clock.Bin.bak") == F::Ok);
}
} // namespace io::example

static_assert(io::fs::ScanResult{io::fs::Status::Ok, 1});
static_assert(io::fs::LoadResult{io::fs::Status::Ok, {}, true});
static_assert(!std::is_convertible_v<io::fs::LoadResult, bool> &&
              !std::is_convertible_v<io::fs::ScanResult, bool>);
