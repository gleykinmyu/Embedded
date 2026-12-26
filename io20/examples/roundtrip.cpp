// Executable contract example. Run with assertions enabled on a fresh test volume.
#include <cassert>
#include <io/browser.hpp>
#include <io/buffer.hpp>
#include <io/save.hpp>
#include <timing/software_clock.hpp>

namespace io::example {
void roundtrip(IVolume &v, IFile &file, IDirectory &dir) {
    using F = FResult;
    using S = Status;
    timing::SoftwareClock clock;
    assert(clock.set(1700000000, 0));
    auto payload = [&] {
        auto t = clock.now();
        return std::array<std::uint8_t, 4>{uint8_t(t), uint8_t(t >> 8), uint8_t(t >> 16),
                                           uint8_t(t >> 24)};
    };
    constexpr auto kPath = "/clock.Bin";
    StaticSafeSave<32> save(file);
    auto read = [&](const char *path, auto expected) {
        assert(file.open(v, path, FileAccess::Read) == F::Ok);
        StaticBufferedReader<8> in(file);
        decltype(expected) bytes{};
        auto r = in.read(bytes);
        assert(r && r.value == bytes.size() && bytes == expected);
        assert(in.read(bytes).status == S::EndOfStream && file.close() == F::Ok);
    };
    auto write = [&](OpenMode mode) {
        assert(save.begin(v, kPath, mode, BackupPolicy::Keep) == F::Ok);
        StaticBufferedWriter<8> out(save.writer());
        auto bytes = payload();
        auto r = out.write(bytes);
        assert(r && r.value == bytes.size() && out.flush() == S::Ok);
        assert(save.commit() == F::Ok && save.published());
        StaticFileBrowser<2, 64> browser(dir);
        ExtensionFilter filter(".bin");
        browser.setFilter(&filter);
        assert(browser.open(v, "/") == F::Ok);
        auto page = browser.load(mem::Range<std::size_t>{0, 1});
        assert(page.result == F::Ok && page.range.count == 1);
        auto entry = browser.entry(0);
        FileInfo info;
        assert(entry.name == "clock.Bin" && v.stat(kPath, info) == F::Ok);
        assert(info.size == bytes.size() && entry.info.modified == info.modified);
        assert(v.fat() ? info.modified == timing::kUnknownTime : info.modified != 0);
        assert(browser.close() == F::Ok);
        read(kPath, bytes);
    };
    auto first = payload();
    write(OpenMode::CreateNew);
    clock.process(1000);
    assert(clock.now() == 1700000001);
    write(OpenMode::CreateAlways);
    read("/clock.Bin.bak", first);

    struct Short : IByteWriter {
        IByteWriter &sink;
        explicit Short(IByteWriter &s) : sink(s) {}
        Result<std::size_t> write(ConstBytes b) noexcept override {
            auto r = sink.write(b.first(1));
            return {S::NoSpace, r.value};
        }
        S sync() noexcept override { return sink.sync(); }
    };
    assert(save.begin(v, kPath, OpenMode::CreateAlways) == F::Ok);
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

static_assert(io::ScanResult{io::FResult::Ok, 1});
static_assert(io::LoadResult{io::FResult::Ok, {}, true});
static_assert(!std::is_convertible_v<io::LoadResult,bool> && !std::is_convertible_v<io::ScanResult,bool>);
