#include <cassert>
#include <cstring>
#include <diskio.h>
#include <ff.h>
namespace {
constexpr DWORD kSectors = 8192;
BYTE g_disk[2][kSectors][512];
} // namespace
DSTATUS disk_initialize(BYTE d) {
    return d < 2 ? 0 : STA_NOINIT;
}
DSTATUS disk_status(BYTE d) {
    return disk_initialize(d);
}
DRESULT disk_read(BYTE d, BYTE* b, DWORD s, UINT n) {
    if (d >= 2 || s >= kSectors || n > kSectors - s)
        return RES_PARERR;
    std::memcpy(b, g_disk[d][s], 512 * n);
    return RES_OK;
}
DRESULT disk_write(BYTE d, const BYTE* b, DWORD s, UINT n) {
    if (d >= 2 || s >= kSectors || n > kSectors - s)
        return RES_PARERR;
    std::memcpy(g_disk[d][s], b, 512 * n);
    return RES_OK;
}
DRESULT disk_ioctl(BYTE d, BYTE cmd, void* b) {
    if (d >= 2)
        return RES_PARERR;
    switch (cmd) {
    case CTRL_SYNC:
        break;
    case GET_SECTOR_COUNT:
        *static_cast<DWORD*>(b) = kSectors;
        break;
    case GET_BLOCK_SIZE:
        *static_cast<DWORD*>(b) = 1;
        break;
    case GET_SECTOR_SIZE:
        *static_cast<WORD*>(b) = 512;
        break;
    default:
        return RES_PARERR;
    }
    return RES_OK;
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
    std::memcpy(g_disk[1], g_disk[0], sizeof g_disk[0]);
}
