#include <storage/commands.hpp>
#include <io/ram_disk.hpp>
#include <cassert>
#include <string>
#include <diskio.h>

namespace {
using io::fs::FatVolume;
using io::fs::FormatOptions;
using F = io::fs::Status;
using S = io::Status;
using svc::Text;
using Type = FormatOptions::Type;
// Keep only the metadata prefix when simulating the board's larger SD card.
struct TestCard final : io::block::IBlockDevice {
    io::block::RamDisk data;
    uint32_t sectors = 131072;
    bool protect{}, failWrite{};
    explicit TestCard(io::Bytes storage) : data(storage) {}
    io::block::State state() const noexcept override {
        return protect ? io::block::State::ReadOnly : data.state();
    }
    io::Result<io::block::Layout> layout() const noexcept override {
        return {S::Ok, {512, sectors}};
    }
    S initialize(misc::Millis ms) noexcept override { return data.initialize(ms); }
    void deinitialize() noexcept override { data.deinitialize(); }
    S sync(misc::Millis ms) noexcept override { return data.sync(ms); }
    S read(uint32_t n, io::Bytes b, misc::Millis ms) noexcept override {
        return data.read(n, b, ms);
    }
    S write(uint32_t n, io::ConstBytes b, misc::Millis ms) noexcept override {
        assert(!protect);
        return failWrite ? S::IoError : data.write(n, b, ms);
    }
};
struct Link final : io::IByteStream {
    Text input;
    std::string output;
    io::Result<size_t> read(io::Bytes b) noexcept override {
        if (input.empty())
            return {S::WouldBlock, 0};
        b[0] = input.front();
        input.remove_prefix(1);
        return {S::Ok, 1};
    }
    io::Result<size_t> write(io::ConstBytes b) noexcept override {
        output.append(reinterpret_cast<const char*>(b.data()), b.size());
        return {S::Ok, b.size()};
    }
    S sync() noexcept override { return S::Ok; }
};
using View = const storage::Commands*;
using Entry = svc::Command<View>;
constexpr Entry entries[] = {{"disk", "", true,
                              [](svc::Reply& r, Text args, const View& v, const svc::Counters&,
                                 std::span<const Entry>) noexcept { v->run(r, args); },
                              true}};
std::string run(View view, Text request) {
    svc::Console<View> console(entries);
    Link link;
    link.input = request;
    for (int i = 0; i < 30 && (!link.input.empty() || console.outputPending()); ++i)
        console.poll(link, view);
    assert(link.output.ends_with("\r\n.\r\n"));
    return link.output.substr(0, link.output.size() - 5);
}
}
int main() {
    static uint8_t sd[64 * 1024 * 1024], nor[384 * 1024], ram[80 * 1024];
    TestCard a(sd);
    io::block::RamDisk b(nor), c(ram);
    const io::fatfs::Disk drives[] = {{a, 100}, {b, 100, 8}, {c, 100}};
    assert(io::fatfs::bind(drives) == S::Ok);
    FatVolume v0(0), v1(1), v2(2), alias(2);
    uint8_t scratch[4096];
    bool local = false;
    auto released = [](void* p) noexcept { return *static_cast<bool*>(p); };
    auto publish = [](void* p) noexcept {
        *static_cast<bool*>(p) = false;
        return true;
    };
    const storage::Target targets[] = {{"sd", "SDCARD", v0, released, &local, true},
                                       {"flash", "LOGS", v1, released, &local, false},
                                       {"ram", "RAMDISK", v2, released, &local, false, publish}};
    storage::Commands cmd(targets, drives, scratch);
    const storage::Target wrong[] = {
        {"sd", "SDCARD", v2, released, &local, true}, targets[1], targets[2]};
    storage::Commands miswired(wrong, drives, scratch);
    assert(run(&miswired, "disk format sd auto ERASE-sd\n") == "ERR mapping");
    assert(v2.format({}, scratch) == F::NotReady);
    for (auto& d : drives)
        assert(d.device.initialize(0) == S::Ok);
    assert(run(&cmd, "disk list\n").find("ram usb blocks=160") != std::string::npos);
    assert(run(&cmd, "disk format ram auto ERASE-ram\n") == "ERR eject USB first");
    local = true;
    assert(run(&cmd, "disk format ram auto\n") == "ERR confirm ERASE-ram");
    assert(run(&cmd, "disk format ram auto ERASE-sd\n") == "ERR confirm ERASE-ram");
    assert(run(&cmd, "disk format ram auto ERASE-ram x\n") == "ERR confirm ERASE-ram");
    assert(run(&cmd, "disk format ram exfat ERASE-ram\n") == "ERR unsupported");
    assert(run(&cmd, "disk format ram fat32 ERASE-ram\n") == "ERR geometry");
    assert(v2.format({Type::Auto, "BAD:"}, scratch) == F::InvalidArgument);
    assert(v2.format({Type::Auto, "", 513}, scratch) == F::InvalidArgument);
    assert(v2.format({}, {scratch, 511}) == F::InvalidArgument);
    for (auto byte : ram)
        assert(!byte);
    assert(run(&cmd, "disk format ram auto ERASE-ram\n") == "OK");
    assert(run(&cmd, "disk mount ram\n") == "OK");
    assert(run(&cmd, "disk format ram fat ERASE-ram\n") == "ERR unmount first");
    assert(alias.format({}, scratch) == F::Busy && alias.mount() == F::Busy);
    assert(run(&cmd, "disk export ram\n") == "ERR unmount first");
    assert(v2.mkdir("/CHECK") == F::Ok);
    assert(run(&cmd, "disk unmount ram\n") == "OK");
    assert(run(&cmd, "disk export ram\n") == "OK" && !local);
    assert(run(&cmd, "disk export ram\n") == "ERR eject USB first");
    local = true;
    assert(run(&cmd, "disk format flash fat ERASE-flash\n") == "OK");
    a.protect = true;
    assert(v0.format({}, scratch) == F::WriteProtected);
    assert(run(&cmd, "disk format sd auto ERASE-sd\n") == "ERR protected");
    a.protect = false;
    a.failWrite = true;
    assert(v0.format({}, scratch) == F::IoError && !v0.isMounted());
    a.failWrite = false;
    assert(run(&cmd, "disk format sd fat32 ERASE-sd\n") == "OK");
    assert(sd[510] == 85 && sd[511] == 170 && sd[446 + 4] != 0);
    assert(!memcmp(sd + 63 * 512 + 82, "FAT32", 5));
    assert(v0.mount() == F::Ok && v1.mount() == F::Ok && v2.mount() == F::Ok);
    io::fs::FileInfo info{};
    assert(v2.stat("/CHECK", info) == F::Ok);
    assert(v1.stat("/CHECK", info) == F::NotFound);
    DWORD block{};
    assert(disk_ioctl(1, GET_BLOCK_SIZE, &block) == RES_OK && block == 8);
    assert(v0.unmount() == F::Ok);
    assert(v0.format({Type::Fat12Or16, "FAT16", 4096}, scratch) == F::Ok);
    assert(v0.mount() == F::Ok);
    assert(v0.unmount() == F::Ok);
    a.deinitialize();
    a.sectors = 61071360;
    assert(a.initialize(0) == S::Ok);
    assert(run(&cmd, "disk format sd auto ERASE-sd\n") == "OK");
    assert(!memcmp(sd + 63 * 512 + 82, "FAT32", 5));
}
