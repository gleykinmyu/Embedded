#pragma once
#include <io/ram_disk.hpp>

// Fresh FAT12 superfloppy on each MCU reset. One sector per cluster,
// two one-sector FATs and 64 root entries leave 153 data clusters.
inline io::block::RamDisk makeRamVolume() {
    static uint8_t b[160 * 512]{};
    b[0] = 235;
    b[1] = 60;
    b[2] = 144;
    memcpy(b + 3, "EMB_RAM1", 8);
    b[12] = 2;
    b[13] = 1;
    b[14] = 1;
    b[16] = 2;
    b[17] = 64;
    b[19] = 160;
    b[21] = 248;
    b[22] = 1;
    b[24] = 16;
    b[26] = 1;
    b[38] = 41;
    memcpy(b + 39, "RAM1RAMDISK    FAT12   ", 23);
    b[510] = 85;
    b[511] = 170;
    for (unsigned i : {512u, 1024u}) {
        b[i] = 248;
        b[i + 1] = b[i + 2] = 255;
    }
    memcpy(b + 1536, "RAMDISK    ", 11);
    b[1536 + 11] = 8;
    return io::block::RamDisk(b);
}
