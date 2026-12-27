#include "fat.hpp"
#ifdef _WIN32
#include "host.hpp"
#endif
#include "ticks.hpp"
#include <cassert>
#include <cstdio>
#include <timing/timestamp.hpp>
#include <filesystem>
#include <string>
#include <io/fs/browser.hpp>
#include <io/buffer.hpp>
#include <io/fs/save.hpp>
static_assert(sizeof(DWORD) == 4 && sizeof(LONG) == 4);
using namespace io;
using F = io::fs::Status;
using S = Status;
using A = io::fs::FileAccess;
using M = io::fs::OpenMode;
constexpr auto kSecond = 10000000ULL;
constexpr auto kEpoch = 11644473600ULL * kSecond;
static_assert(io::fs::FileInfo{}.modified == timing::kUnknownTime);
static_assert(io::fs::detail::fromTicks(0) == 0 && io::fs::detail::fromTicks(kEpoch - 1) == 0);
static_assert(io::fs::detail::fromTicks(kEpoch) == 0 &&
              io::fs::detail::fromTicks(kEpoch + kSecond) == 1);
static_assert(io::fs::detail::fromTicks(kEpoch + 2 * kSecond - 1) == 1);
static_assert(io::fs::detail::fromTicks(kEpoch + 2147483648ULL * kSecond) == 2147483648ULL);
static_assert(io::fs::detail::fromTicks(kEpoch + UINT32_MAX * kSecond) == UINT32_MAX);
static_assert(io::fs::detail::fromTicks(kEpoch + 4294967296ULL * kSecond) ==
              (sizeof(timing::Timestamp) == 8 ? 4294967296ULL : 0));
struct BrokenDirectory : io::fs::FatDirectory {
    int calls{};
    F next(io::fs::DirEntry& e) noexcept override {
        if (++calls == 2) {
            e = {};
            return F::IoError;
        }
        return io::fs::FatDirectory::next(e);
    }
};
namespace io::example {
void roundtrip(io::fs::IVolume&, io::fs::IFile&, io::fs::IDirectory&);
}
void testBlockAdapter();
void formatRam();
void testFaults();
void check(io::fs::IVolume& v, io::fs::IVolume& other, io::fs::IFile& f, io::fs::IDirectory& d) {
    io::fs::FileInfo info;
    io::fs::VolumeInfo vi;
    assert(v.stat("/", info) == F::NotMounted);
    assert(v.mount() == F::Ok && v.mount() == F::Ok && other.mount() == F::Ok);
    assert(v.info(vi) == F::Ok && vi.capacity >= vi.free && vi.free);
    example::roundtrip(v, f, d);
    assert(vi.capacity > UINT16_MAX);
    assert(v.mkdir("/data") == F::Ok);
    io::fs::DirEntry empty;
    assert(d.open(v, "/data") == F::Ok && d.next(empty) == F::EndOfDirectory);
    assert(d.close() == F::Ok);
    auto p = "/data/Снегурочка.json";
    assert(f.open(v, p, A::Read, M::CreateAlways) == F::InvalidArgument);
    assert(f.open(v, p, A::ReadWrite, M::CreateNew) == F::Ok);
    assert(f.open(other, p, A::Read) == F::Busy && v.unmount() == F::Busy);
    assert(v.remove(p) == F::Busy && v.rename(p, "/out") == F::Busy);
    uint8_t b[]{1, 2, 3};
    assert(f.write(b).value == 3 && f.tell().value == 3);
    assert(f.seek(4) == S::OutOfRange && f.seek(2) == S::Ok && f.sync() == S::Ok &&
           f.tell().value == 2);
    assert(f.resize(600) == F::Ok && f.tell().value == 2 && f.size().value == 600);
    assert(f.read(b).status == S::Ok && b[0] == 3 && !b[1] && !b[2]);
    assert(f.resize(1) == F::Ok && f.tell().value == 1 && f.size().value == 1);
    assert(f.close() == F::Ok && f.close() == F::Ok);
    assert(f.open(v, p, A::Write, M::CreateNew) == F::AlreadyExists);
    assert(f.open(v, p, A::Read, M::CreateAlways) == F::InvalidArgument);
    assert(f.open(v, p, A::ReadWrite, M::OpenAlways) == F::Ok);
    assert(f.size().value == 1 && f.read(b).value == 1 && b[0] == 1 && f.close() == F::Ok);
    assert(f.open(v, p, A::Write, M::CreateAlways) == F::Ok && f.size().value == 0);
    assert(f.write({b, 1}).value == 1 && f.close() == F::Ok);
    assert(v.remove("/data") == F::NotEmpty);
    assert(f.open(other, "/x", A::Write, M::OpenAlways) == F::Ok && f.close() == F::Ok);
    assert(other.remove("/x") == F::Ok && other.unmount() == F::Ok);
    assert(d.open(v, "/data") == F::Ok && v.unmount() == F::Busy);
    io::fs::DirEntry item;
    assert(d.next(item) == F::Ok && item.name == "Снегурочка.json");
    assert(d.next(item) == F::EndOfDirectory && item.name.empty() && d.close() == F::Ok);
    io::fs::StaticSafeSave<80> save(f);
    assert(save.begin(v, p, M::CreateAlways) == F::Ok && save.writer().write(b).value == 3 &&
           save.commit() == F::Ok);
    assert(v.stat("/data/Снегурочка.json.bak", info) == F::Ok && info.size == 1);
    assert(v.rename(p, "/data/Снегурочка.json.bak") == F::AlreadyExists);
    assert(v.remove(p) == F::Ok && v.remove("/data/Снегурочка.json.bak") == F::Ok);
    char name[64];
    for (int i = 0; i < 500; i++) {
        std::snprintf(name, sizeof name, "/data/%03d.%s", i, i % 2 ? "JSON" : "txt");
        assert(f.open(v, name, A::Write, M::CreateNew) == F::Ok && f.close() == F::Ok);
    }
    io::fs::StaticFileBrowser<3, 32> browser(d);
    io::fs::ExtensionFilter filter(".json");
    auto opened = browser.open(v, "/data");
    auto scanned = browser.scan();
    std::fprintf(stderr, "host=%d open=%d scan=%d count=%zu\n", v.host() != nullptr, int(opened),
                 int(scanned.result), scanned.count);
    assert(opened == F::Ok && scanned.result == F::Ok && scanned.count == 500);
    browser.setFilter(&filter);
    auto r = browser.load({0, 5});
    assert(r.result == F::NoSpace && r.range.count == 3 && r.hasMore);
    auto first = browser.entry(0).name;
    char copy[9]{};
    assert(first.size() == 8);
    std::memcpy(copy, first.data(), 8);
    assert(browser.scan().count == 250 && browser.entry(0).name == copy &&
           browser.load({1, 1}).hasMore);
    assert(browser.load({3, 3}).range.count == 3 && browser.entry(3).name != copy);
    assert(browser.load({0, 1}).range.count == 1 && browser.entry(0).name == copy);
    assert(browser.refresh().range.count == 1);
    assert(!browser.load({247, 3}).hasMore && browser.load({247, 1}).hasMore);
    assert(browser.load({SIZE_MAX, 2}).result == F::OutOfRange &&
           browser.load({250, 1}).range.empty());
    assert(browser.close() == F::Ok);
    assert(v.remove("/data/499.JSON") == F::Ok && v.remove("/data/498.txt") == F::Ok);
    assert(v.mkdir("/data/Каталог") == F::Ok);
    assert(f.open(v, "/data/Очень длинное зимнее название Снегурочка.JsOn", A::Write,
                  M::CreateNew) == F::Ok &&
           f.close() == F::Ok);
    // Independent enumeration in native order. Copy names before the next call.
    static std::string reference[500];
    size_t count = 0, total = 0;
    assert(d.open(v, "/data") == F::Ok);
    F status;
    while ((status = d.next(item)) == F::Ok) {
        ++total;
        if (item.info.type == io::fs::FileType::Directory || item.name.ends_with(".JSON") ||
            item.name.ends_with(".JsOn"))
            reference[count++] = item.name;
    }
    assert(status == F::EndOfDirectory && total == 500 && count == 251 && d.close() == F::Ok);
    io::fs::StaticFileBrowser<16, 96> page(d);
    page.setFilter(&filter);
    assert(page.open(v, "/data") == F::Ok);
    for (size_t i = 0; i < count;) {
        auto result = page.load({i, 16});
        assert(result.range.first == i && result.range.count);
        assert(result.result == (result.hasMore ? F::NoSpace : F::Ok));
        if (!i)
            assert(page.scan().count == count);
        for (auto end = result.range.end(); i < end; ++i)
            assert(page.entry(i).name == reference[i]);
        assert(result.hasMore == (i < count));
    }
    page.setFilter(nullptr);
    assert(page.scan().count == 500 && page.close() == F::Ok);
    assert(v.unmount() == F::Ok);
}
int main() {
    testBlockAdapter();
    formatRam();
    testFaults();
    io::fs::StaticPath<7> exact;
    io::fs::StaticPath<6> shortPath;
    for (auto version : {io::fs::SaveVersion::Temporary, io::fs::SaveVersion::Backup}) {
        assert(io::fs::SafeSave::makePath(exact, "/a", version) == F::Ok);
        assert(exact.view() == (version == io::fs::SaveVersion::Temporary ? "/a.tmp" : "/a.bak"));
        assert(io::fs::SafeSave::makePath(shortPath, "/a", version) == F::NoSpace);
    }
    formatRam();
    io::fs::FatVolume a(0), b(1);
    io::fs::FatFile f;
    io::fs::FatDirectory d;
    check(a, b, f, d);
    assert(a.mount() == F::Ok);
    io::fs::FileInfo missing{};
    // The 512 TCHAR buffer also holds the drive prefix and terminator.
    std::string path = "/absent";
    while (path.size() < 509)
        path += "/x";
    assert(a.stat(path.c_str(), missing) == F::NotFound);
    path += 'x';
    assert(a.stat(path.c_str(), missing) == F::InvalidPath);
    assert(a.unmount() == F::Ok);
#if IO_OFFSET_BITS == 16
    assert(a.mount() == F::Ok);
    FIL native{};
    const TCHAR largePath[]{'0', ':', '/', 'b', 'i', 'g', 0};
    assert(f_open(&native, largePath, FA_WRITE | FA_CREATE_NEW) == FR_OK);
    assert(f_lseek(&native, 65536) == FR_OK && f_close(&native) == FR_OK);
    assert(f.open(a, "/big", A::Write, M::CreateAlways) == F::OutOfRange);
    FILINFO info{};
    assert(f_stat(largePath, &info) == FR_OK && info.fsize == 65536);
    assert(a.remove("/big") == F::Ok && a.unmount() == F::Ok);
#endif
    BrokenDirectory broken;
    io::fs::StaticFileBrowser<2, 16> cache(broken);
    assert(a.mount() == F::Ok && cache.open(a, "/data") == F::Ok && broken.calls == 0);
    auto look = cache.load({0, 1});
    assert(look.result == F::IoError && look.range.count == 1);
    assert(cache.refresh().hasMore && cache.load({0, 0}).hasMore && cache.close() == F::Ok);
    io::fs::StaticFileBrowser<2, 2> tiny(d);
    assert(tiny.open(a, "/data") == F::Ok);
    auto partial = tiny.load({0, 1});
    assert(partial.result == F::NoSpace && partial.range.empty() && partial.hasMore);
    assert(tiny.close() == F::Ok && a.unmount() == F::Ok);
#if IO_OFFSET_BITS >= 32
    assert(b.mount() == F::Ok && f.open(b, "/full", A::Write, M::CreateNew) == F::Ok);
    static uint8_t block[32768]{};
    bool full = false;
    for (int j = 0; j < 130 && !full; ++j) {
        auto pos = f.tell().value;
        auto written = f.write(block);
        assert(f.tell().value == pos + written.value);
        full = written.status == S::NoSpace;
        assert(full ? written.value < sizeof block : written.value == sizeof block);
    }
    assert(full && f.close() == F::Ok && b.unmount() == F::Ok);
#endif
#ifdef _WIN32
    namespace hostfs = std::filesystem;
    auto root = hostfs::temp_directory_path() / std::to_wstring(GetCurrentProcessId());
    assert(hostfs::create_directory(root) && hostfs::create_directory(root / "second"));
    io::fs::HostVolume x(root.c_str()), y((root / "second").c_str());
    io::fs::HostFile hf;
    io::fs::HostDirectory hd;
    check(x, y, hf, hd);
    assert(x.mount() == F::Ok);
    io::fs::FileInfo i;
    for (auto sec : {1700000000ULL, 4294967296ULL}) {
        auto handle = CreateFileW((root / "stamp").c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_ALWAYS, 0, nullptr);
        assert(handle != INVALID_HANDLE_VALUE);
        auto ticks = (11644473600ULL + sec) * 10000000ULL;
        FILETIME stamp{DWORD(ticks), DWORD(ticks >> 32)};
        assert(SetFileTime(handle, nullptr, nullptr, &stamp) && CloseHandle(handle));
        assert(x.stat("/stamp", i) == F::Ok);
        assert(i.modified == (sec > (std::numeric_limits<timing::Timestamp>::max)() ? 0 : sec));
        assert(hd.open(x, "/") == F::Ok);
        io::fs::DirEntry entry;
        do {
            assert(hd.next(entry) == F::Ok);
        } while (entry.name != "stamp");
        assert(entry.info.modified == i.modified && hd.close() == F::Ok);
    }
    for (auto p : {"/../x", "/C:/x", "/a\\b", "/NUL", "/a."})
        assert(x.stat(p, i) == F::InvalidPath);
    assert(hf.open(a, "/x", A::Read) == F::InvalidArgument);
#if IO_OFFSET_BITS == 16
    auto large = root / "data" / "001.JSON";
    hostfs::resize_file(large, 65536);
    assert(hf.open(x, "/data/001.JSON", A::Write, M::CreateAlways) == F::OutOfRange);
    assert(hostfs::file_size(large) == 65536);
#endif
    hostfs::create_hard_link(root / "data" / "000.txt", root / "linked");
    assert(hf.open(x, "/linked", A::Write, M::CreateAlways) == F::InvalidPath);
    hostfs::remove_all(root);
    std::printf("offset %d Memory %zu Reader %zu Writer %zu Path %zu Browser %zu Entry %zu Save "
                "%zu FatFile %zu FatDir %zu HostFile %zu HostDir %zu\n",
                IO_OFFSET_BITS, sizeof(MemoryStream), sizeof(BufferedReader),
                sizeof(BufferedWriter), sizeof(io::fs::Path), sizeof(io::fs::FileBrowser),
                sizeof(io::fs::BrowserEntry), sizeof(io::fs::SafeSave), sizeof(io::fs::FatFile),
                sizeof(io::fs::FatDirectory), sizeof(io::fs::HostFile),
                sizeof(io::fs::HostDirectory));
#endif
}
