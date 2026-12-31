#pragma once
#include <stdint.h>

// Only fields accessed by the storage bridge.
struct USBD_StorageTypeDef {
    int8_t (*init)(uint8_t);
    int8_t (*capacity)(uint8_t, uint32_t*, uint16_t*);
    int8_t (*ready)(uint8_t);
    int8_t (*protectedMedia)(uint8_t);
    int8_t (*read)(uint8_t, uint8_t*, uint32_t, uint16_t);
    int8_t (*write)(uint8_t, uint8_t*, uint32_t, uint16_t);
    int8_t (*maxLun)();
    int8_t* inquiry;
};
struct USBD_HandleTypeDef {
    void* pClassDataCmsit[2];
};
struct USBD_MSC_BOT_HandleTypeDef {
    struct {
        uint8_t CB[16];
        uint8_t bLUN;
    } cbw;
    struct {
        uint8_t bStatus;
    } csw;
    int bot_state;
    int scsi_medium_state;
};
inline constexpr int USBD_BOT_IDLE = 0;
inline unsigned exceptionNumber;
inline unsigned __get_IPSR() {
    return exceptionNumber;
}
extern "C" USBD_StorageTypeDef stm32f4_msc_storage;
extern "C" void stm32f4_msc_in_complete(USBD_HandleTypeDef*);
