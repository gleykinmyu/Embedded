#pragma once
#include <io/block.hpp>
#include <cstring>
namespace inbox {
inline bool format(io::block::IBlockDevice& disk) {
    uint8_t p[512] = {0};
    auto write = [&](unsigned a) { return disk.write(a, p, 100) == io::Status::Ok; };
    memcpy(p,
           "\xeb\x3c\x90"
           "BOOT20  ",
           11);
    p[12] = 2;
    p[13] = 1;
    p[14] = 1;
    p[16] = 2;
    p[17] = 64;
    p[19] = 192;
    p[21] = 0xf8;
    p[22] = 1;
    p[24] = 1;
    p[26] = 1;
    p[38] = 0x29;
    memcpy(p + 39, "F407F407UPDATE FAT12   ", 23);
    p[510] = 0x55;
    p[511] = 0xaa;
    if (!write(0))
        return false;
    memset(p, 0, sizeof p);
    memcpy(p, "\xf8\xff\xff", 3);
    if (!write(1) || !write(2))
        return false;
    memcpy(p, "F407UPDATE ", 11);
    p[11] = 8;
    return write(3);
}
}
