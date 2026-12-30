#include "usbd_msc.h"
#include <string.h>
#include <stdbool.h>
#define SECTORS 192
uint8_t volume[SECTORS][512];
volatile bool frozen, dirty;
static int8_t inquiry[] = {0,   0x80, 2,   2,   31,  0,   0,   0,   'E', 'm', 'b', 'e',
                           'd', 'd',  'e', 'd', 'F', '4', '0', '7', ' ', 'U', 'p', 'd',
                           'a', 't',  'e', ' ', ' ', ' ', ' ', ' ', '0', '0', '0', '1'};
void format_inbox(void) {
    uint8_t* p = volume[0];
    memcpy(p,
           "\xeb\x3c\x90"
           "BOOT20  ",
           11);
    p[12] = 2;
    p[13] = 1;
    p[14] = 1;
    p[16] = 2;
    p[17] = 64;
    p[19] = SECTORS;
    p[21] = 0xf8;
    p[22] = 1;
    p[24] = 1;
    p[26] = 1;
    p[38] = 0x29;
    memcpy(p + 39, "F407F407UPDATE FAT12   ", 23);
    p[510] = 0x55;
    p[511] = 0xaa;
    for (int i = 1; i <= 2; i++)
        memcpy(volume[i], "\xf8\xff\xff", 3);
    memcpy(volume[3], "F407UPDATE ", 11);
    volume[3][11] = 8;
}
static int8_t ready(uint8_t lun) {
    return lun || frozen ? -1 : 0;
}
static int8_t capacity(uint8_t lun, uint32_t* n, uint16_t* len) {
    *n = SECTORS;
    *len = 512;
    return ready(lun);
}
static int8_t read_blocks(uint8_t lun, uint8_t* p, uint32_t addr, uint16_t n) {
    if (ready(lun) || addr >= SECTORS || n > SECTORS - addr)
        return -1;
    memcpy(p, volume[addr], 512u * n);
    return 0;
}
static int8_t write_blocks(uint8_t lun, uint8_t* p, uint32_t addr, uint16_t n) {
    if (ready(lun) || addr >= SECTORS || n > SECTORS - addr)
        return -1;
    memcpy(volume[addr], p, 512u * n);
    dirty = true;
    return 0;
}
static int8_t max_lun(void) {
    return 0;
}
USBD_StorageTypeDef storage_ops = {ready,       capacity,     ready,   ready,
                                   read_blocks, write_blocks, max_lun, inquiry};
void check_eject(USBD_HandleTypeDef* dev) {
    USBD_MSC_BOT_HandleTypeDef* m = dev->pClassDataCmsit[dev->classId];
    if (m && m->cbw.CB[0] == 0x1b && (m->cbw.CB[4] & 3) == 2 && m->csw.bStatus == 0 &&
        m->bot_state == USBD_BOT_IDLE) {
        __DMB();
        frozen = true;
    }
}
