#include "diskio.hpp"
#include <cstring>
#include <type_traits>
#include <diskio.h>
#include <ff.h>

namespace {
using io::block::State;
using io::fatfs::Disk;
constinit std::span<const Disk> table{};

DRESULT translate(io::Status status) noexcept {
    using enum io::Status;
    switch (status) {
    case Ok:
        return RES_OK;
    case NotReady:
        return RES_NOTRDY;
    case AccessDenied:
        return RES_WRPRT;
    case InvalidArgument:
    case OutOfRange:
    case Overflow:
        return RES_PARERR;
    default:
        return RES_ERROR;
    }
}

bool usable(io::block::Layout layout) noexcept {
    const auto size = layout.blockSize;
    return layout.blockCount && size >= _MIN_SS && size <= _MAX_SS && !(size & (size - 1));
}

DSTATUS inspect(const Disk& disk, io::block::Layout& layout) noexcept {
    const auto state = disk.device.state();
    if (state != State::Ready && state != State::ReadOnly)
        return STA_NOINIT;
    const auto result = disk.device.layout();
    if (!result || !usable(result.value))
        return STA_NOINIT;
    layout = result.value;
    return state == State::ReadOnly ? STA_PROTECT : 0;
}

template<class Byte>
DRESULT transfer(BYTE drive, Byte* data, DWORD first, UINT count) noexcept {
    const auto* disk = io::fatfs::boundDisk(drive);
    if (!disk || !data || !count)
        return RES_PARERR;
    io::block::Layout layout{};
    const auto status = inspect(*disk, layout);
    if (status & STA_NOINIT)
        return RES_NOTRDY;
    if (first >= layout.blockCount || count > layout.blockCount - first ||
        count > SIZE_MAX / layout.blockSize)
        return RES_PARERR;
    const auto bytes = static_cast<std::size_t>(count) * layout.blockSize;
    if constexpr (std::is_const_v<Byte>) {
        if (status & STA_PROTECT)
            return RES_WRPRT;
        return translate(disk->device.write(first, {data, bytes}, disk->timeoutMs));
    } else {
        return translate(disk->device.read(first, {data, bytes}, disk->timeoutMs));
    }
}

template<class T>
DRESULT output(void* buffer, T value) noexcept {
    if (!buffer)
        return RES_PARERR;
    std::memcpy(buffer, &value, sizeof value);
    return RES_OK;
}
} // namespace

const io::fatfs::Disk* io::fatfs::boundDisk(unsigned index) noexcept {
    return index < table.size() ? &table[index] : nullptr;
}

io::Status io::fatfs::bind(std::span<const Disk> disks) noexcept {
    if (disks.empty() || disks.size() > UINT8_MAX + 1u)
        return Status::InvalidArgument;
    for (const auto& disk : disks)
        if (disk.timeoutMs > block::IBlockDevice::kMaxTimeout || !disk.eraseBlocks ||
            disk.eraseBlocks > 32768 || (disk.eraseBlocks & (disk.eraseBlocks - 1)))
            return Status::InvalidArgument;
    if (!table.empty())
        return Status::AccessDenied;
    table = disks;
    return Status::Ok;
}

extern "C" DSTATUS disk_status(BYTE drive) {
    io::block::Layout layout{};
    const auto* disk = io::fatfs::boundDisk(drive);
    return disk ? inspect(*disk, layout) : STA_NOINIT;
}

extern "C" DSTATUS disk_initialize(BYTE drive) {
    return disk_status(drive);
}

extern "C" DRESULT disk_read(BYTE drive, BYTE* data, DWORD first, UINT count) {
    return transfer(drive, data, first, count);
}

extern "C" DRESULT disk_write(BYTE drive, const BYTE* data, DWORD first, UINT count) {
    return transfer(drive, data, first, count);
}

extern "C" DRESULT disk_ioctl(BYTE drive, BYTE cmd, void* buffer) {
    const auto* disk = io::fatfs::boundDisk(drive);
    if (!disk)
        return RES_PARERR;
    io::block::Layout layout{};
    if (inspect(*disk, layout) & STA_NOINIT)
        return RES_NOTRDY;
    switch (cmd) {
    case CTRL_SYNC:
        return translate(disk->device.sync(disk->timeoutMs));
    case GET_SECTOR_COUNT:
        return output<DWORD>(buffer, layout.blockCount);
    case GET_SECTOR_SIZE:
        return output<WORD>(buffer, static_cast<WORD>(layout.blockSize));
    case GET_BLOCK_SIZE:
        return output<DWORD>(buffer, disk->eraseBlocks);
    default:
        return RES_PARERR;
    }
}
