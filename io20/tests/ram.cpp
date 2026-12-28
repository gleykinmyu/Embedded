#include "diskio.hpp"
#include <io/removable.hpp>
#include "fat.hpp"
#include <array>
#include <cassert>
#include <cstring>
#include <diskio.h>
#include <ff.h>

namespace {
using io::Status;
using io::block::State;
using io::block::Layout;
using io::fatfs::Disk;
template<class T>
concept Bindable = requires(T&& table) { io::fatfs::bind(static_cast<T&&>(table)); };
static_assert(Bindable<const std::array<Disk, 2>&>);
static_assert(!Bindable<std::array<Disk, 2>>);
static_assert(Bindable<std::span<const Disk>>);
constexpr Layout kLayout{512, 8192};
static_assert(Layout{512, 1u << 24}.capacity() == (1ull << 33));

class RamDisk final : public io::block::IBlockDevice {
    State state_ = State::Uninitialized;

    Status check(io::block::Address first, std::size_t bytes, misc::Millis timeout) noexcept {
        lastTimeout = timeout;
        if (timeout > kMaxTimeout || !bytes || bytes % kLayout.blockSize)
            return Status::InvalidArgument;
        if (state_ != State::Ready && state_ != State::ReadOnly)
            return Status::NotReady;
        if (first >= kLayout.blockCount || bytes / kLayout.blockSize > kLayout.blockCount - first)
            return Status::OutOfRange;
        return Status::Ok;
    }

public:
    std::array<BYTE, kLayout.capacity()> data{};
    misc::Millis lastTimeout{};
    unsigned starts{}, reads{}, writes{}, syncs{};
    Layout reported = kLayout;
    bool protect{};
    bool failSync{};

    State state() const noexcept override { return state_; }
    io::Result<Layout> layout() const noexcept override {
        if (state_ != State::Ready && state_ != State::ReadOnly)
            return {Status::NotReady, {}};
        return {Status::Ok, reported};
    }
    Status initialize(misc::Millis timeout) noexcept override {
        if (timeout > kMaxTimeout)
            return Status::InvalidArgument;
        ++starts;
        state_ = protect ? State::ReadOnly : State::Ready;
        return Status::Ok;
    }
    void deinitialize() noexcept override { state_ = State::Uninitialized; }
    Status read(io::block::Address first, io::Bytes bytes, misc::Millis timeout) noexcept override {
        if (auto s = check(first, bytes.size(), timeout); s != Status::Ok)
            return s;
        ++reads;
        std::memcpy(bytes.data(), data.data() + first * kLayout.blockSize, bytes.size());
        return Status::Ok;
    }
    Status write(io::block::Address first, io::ConstBytes bytes,
                 misc::Millis timeout) noexcept override {
        if (auto s = check(first, bytes.size(), timeout); s != Status::Ok)
            return s;
        if (state_ == State::ReadOnly)
            return Status::AccessDenied;
        ++writes;
        std::memcpy(data.data() + first * kLayout.blockSize, bytes.data(), bytes.size());
        return Status::Ok;
    }
    Status sync(misc::Millis timeout) noexcept override {
        if (timeout > kMaxTimeout)
            return Status::InvalidArgument;
        if (state_ != State::Ready && state_ != State::ReadOnly)
            return Status::NotReady;
        ++syncs;
        lastTimeout = timeout;
        if (failSync) {
            state_ = State::Fault;
            return Status::Timeout;
        }
        return Status::Ok;
    }
};

RamDisk a, b;
constexpr std::array disks{Disk{a, 123}, Disk{b, 0}};
} // namespace

void testBlockAdapter() {
    static RamDisk medium;
    static std::uint32_t generation;
    io::block::RemovableDevice slot(medium, *+[]() noexcept { return generation; });
    assert(slot.initialize(10) == Status::NotReady && medium.starts == 0);
    generation = 1;
    assert(slot.initialize(10) == Status::Ok);
    generation = 0;
    assert(slot.state() == State::Uninitialized);
    generation = 1;
    assert(slot.sync(10) == Status::NotReady && medium.syncs == 0);
    assert(slot.initialize(10) == Status::Ok && medium.starts == 2);
    generation = 2;
    assert(!slot.layout() && slot.state() == State::Uninitialized);
    slot.deinitialize();
    assert(disk_status(0) == STA_NOINIT);
    assert(io::fatfs::bind({}) == Status::InvalidArgument);
    constexpr std::array invalid{Disk{a, RamDisk::kMaxTimeout + 1}};
    assert(io::fatfs::bind(invalid) == Status::InvalidArgument);
    assert(io::fatfs::bind(disks) == Status::Ok);
    assert(io::fatfs::bind(disks) == Status::AccessDenied);

    io::fs::FatVolume volume{0};
    assert(volume.mount() == io::fs::Status::NotReady);
    assert(disk_initialize(0) == STA_NOINIT && a.starts == 0);
    assert(disk_initialize(2) == STA_NOINIT);
    assert(!a.layout());
    a.reported.blockSize = 4096;
    assert(a.initialize(0) == Status::Ok);
    assert(disk_initialize(0) == STA_NOINIT);
    a.deinitialize();
    a.reported = kLayout;
    assert(a.initialize(0) == Status::Ok);
    b.protect = true;
    assert(b.initialize(0) == Status::Ok);
    assert(disk_initialize(0) == 0 && a.starts == 2);
    assert(disk_initialize(1) == STA_PROTECT);

    BYTE src[1025]{}, dst[1025]{};
    src[1] = 0x55;
    src[1024] = 0xaa;
    assert(a.read(0, {}, 0) == Status::InvalidArgument);
    assert(a.write(0, src, 0) == Status::InvalidArgument);
    assert(a.read(8192, {dst, 512}, 0) == Status::OutOfRange);
    assert(disk_read(2, dst, 0, 1) == RES_PARERR);
    assert(disk_read(0, nullptr, 0, 1) == RES_PARERR);
    assert(disk_write(0, src, 0, 0) == RES_PARERR);
    assert(disk_read(0, dst, 8191, 2) == RES_PARERR);
    assert(disk_write(0, src, 0xffffffffu, 2) == RES_PARERR);
    assert(disk_write(1, src, 0, 1) == RES_WRPRT && b.writes == 0);
    assert(disk_write(0, src + 1, 8190, 2) == RES_OK && a.writes == 1 && a.lastTimeout == 123);
    assert(disk_read(0, dst + 1, 8190, 2) == RES_OK && a.reads == 1 && a.lastTimeout == 123);
    assert(std::memcmp(src, dst, sizeof src) == 0);
    assert(disk_read(1, dst + 1, 8190, 2) == RES_OK && dst[1] == 0 && b.reads == 1);
    WORD size{};
    DWORD count{};
    assert(disk_ioctl(0, GET_SECTOR_SIZE, &size) == RES_OK && size == 512);
    assert(disk_ioctl(0, GET_SECTOR_COUNT, &count) == RES_OK && count == 8192);
    assert(disk_ioctl(0, GET_BLOCK_SIZE, &count) == RES_OK && count == 1);
    assert(disk_ioctl(0, GET_BLOCK_SIZE, nullptr) == RES_PARERR);
    assert(disk_ioctl(0, 0xff, nullptr) == RES_PARERR);
    assert(disk_ioctl(0, CTRL_SYNC, nullptr) == RES_OK && a.syncs == 1 && a.lastTimeout == 123);
    a.failSync = true;
    assert(disk_ioctl(0, CTRL_SYNC, nullptr) == RES_ERROR);
    assert(disk_read(0, dst, 0, 1) == RES_NOTRDY);
    assert(volume.mount() == io::fs::Status::NotReady);
    assert(a.state() == State::Fault && a.starts == 2);
    a.deinitialize();
    b.deinitialize();
    a.failSync = b.protect = false;
    assert(disk_initialize(0) == STA_NOINIT && a.starts == 2 && a.syncs == 2);
    assert(a.initialize(0) == Status::Ok && b.initialize(0) == Status::Ok);
}

void formatRam() {
    BYTE b[512];
    TCHAR p[] = {'0', ':', 0};
    for (int i = 0; i < 2; i++) {
        assert(f_mkfs(p, FM_FAT | FM_SFD, 0, b, sizeof b) == FR_OK);
        ++p[0];
    }
}

// Freeze volume 0 before any later cleanup or unmount can affect the image.
void snapshotRam() {
    b.data = a.data;
}
