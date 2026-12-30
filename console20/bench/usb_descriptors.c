#include "usbd_cdc.h"
#include "usbd_ctlreq.h"
// ST CDC standalone demo identifiers for this isolated bench only
#ifdef BENCH_MSC
static uint8_t desc[] = {18,1,0,2,0xef,2,1,64,0x83,4,0x21,0x57,0,1,1,2,3,1};
#else
static uint8_t desc[] = {18, 1, 0, 2, 2, 2, 0, 64, 0x83, 4, 0x40, 0x57, 0, 1, 1, 2, 3, 1};
#endif
static uint8_t lang[] = {4, 3, 9, 4}, str[128];
static uint8_t* device(USBD_SpeedTypeDef s, uint16_t* n) {
    *n = sizeof desc;
    return desc;
}
static uint8_t* language(USBD_SpeedTypeDef s, uint16_t* n) {
    *n = 4;
    return lang;
}
static uint8_t* maker(USBD_SpeedTypeDef s, uint16_t* n) {
    USBD_GetString((uint8_t*)"Lab", str, n);
    return str;
}
static uint8_t* product(USBD_SpeedTypeDef s, uint16_t* n) {
    USBD_GetString((uint8_t*)"F407 Console Bench", str, n);
    return str;
}
static uint8_t* serial(USBD_SpeedTypeDef s, uint16_t* n) {
    char id[25] = {0};
    for (int i = 0; i < 12; i++) {
        uint8_t v = ((const uint8_t*)UID_BASE)[i];
        id[2 * i] = "0123456789ABCDEF"[v >> 4];
        id[2 * i + 1] = "0123456789ABCDEF"[v & 15];
    }
    USBD_GetString((uint8_t*)id, str, n);
    return str;
}
USBD_DescriptorsTypeDef stm32f4_cdc_descriptors = {device, language, maker,  product,
                                                   serial, product,  product};
