#include "usbd_msc.h"
#include <string.h>
#include <stdbool.h>
#define SECTORS 192
extern int disk_start(void);
extern int disk_read(uint32_t, uint8_t*, unsigned);
extern int disk_write(uint32_t, const uint8_t*, unsigned);
static bool offline;
extern bool updating(void);
volatile bool frozen, dirty;
static int8_t inquiry[] = {0,   0x80, 2,   2,   31,  0,   0,   0,   'E', 'm', 'b', 'e',
                           'd', 'd',  'e', 'd', 'F', '4', '0', '7', ' ', 'U', 'p', 'd',
                           'a', 't',  'e', ' ', ' ', ' ', ' ', ' ', '0', '0', '0', '1'};
void format_inbox(void) {
    offline = true;
    if (disk_start())
        return;
    uint8_t p[512] = {0};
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
    if (disk_write(0, p, 1))
        return;
    memset(p, 0, sizeof p);
    memcpy(p, "\xf8\xff\xff", 3);
    if (disk_write(1, p, 1) || disk_write(2, p, 1))
        return;
    memcpy(p, "F407UPDATE ", 11);
    p[11] = 8;
    offline = disk_write(3, p, 1) != 0;
}
static int8_t ready(uint8_t lun) {
    return lun || frozen || offline ? -1 : 0;
}
static int8_t capacity(uint8_t lun, uint32_t* n, uint16_t* len) {
    *n = SECTORS;
    *len = 512;
    return ready(lun);
}
static int8_t read_blocks(uint8_t lun, uint8_t* p, uint32_t addr, uint16_t n) {
    if (ready(lun) || addr >= SECTORS || n > SECTORS - addr)
        return -1;
    return disk_read(addr, p, n);
}
static int8_t write_blocks(uint8_t lun, uint8_t* p, uint32_t addr, uint16_t n) {
    if (ready(lun) || addr >= SECTORS || n > SECTORS - addr)
        return -1;
    if (updating() || disk_write(addr, p, n))
        return -1;
    dirty = true;
    return 0;
}
static int8_t max_lun(void) {
    return 0;
}
USBD_StorageTypeDef storage_ops = {ready,       capacity,     ready,   ready,
                                   read_blocks, write_blocks, max_lun, inquiry};
void check_eject(USBD_HandleTypeDef* dev) {
    USBD_MSC_BOT_HandleTypeDef* m = dev->pClassDataCmsit[1];
    if (m && m->cbw.CB[0] == 0x1b && (m->cbw.CB[4] & 3) == 2 && m->csw.bStatus == 0 &&
        m->bot_state == USBD_BOT_IDLE) {
        __DMB();
        if (updating())
            offline = true;
        else if (!offline)
            frozen = true;
    }
}
