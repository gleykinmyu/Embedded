#include "cdc.h"
#include "usbd_cdc.h"
#include <string.h>

extern USBD_HandleTypeDef stm32f4_cdc_device;
#ifdef USE_USBD_COMPOSITE
#include "usbd_msc.h"
static USBD_MSC_BOT_HandleTypeDef msc_storage;
#endif
static USBD_CDC_HandleTypeDef storage;
void* stm32f4_cdc_class_storage(unsigned n) {
#ifdef USE_USBD_COMPOSITE
    if (stm32f4_cdc_device.classId == 1)
        return n <= sizeof msc_storage ? &msc_storage : NULL;
#endif
    return n <= sizeof storage ? &storage : NULL;
}

// Cube arms the first OUT in class Init. A completed packet owns the
// endpoint until consumed or discarded, even when its payload is forgotten.
_Static_assert(CDC_DATA_FS_IN_PACKET_SIZE == 64 && CDC_DATA_FS_OUT_PACKET_SIZE == 64,
               "USB FS driver expects 64-byte CDC bulk endpoints");
_Static_assert(CDC_IN_EP == 0x81, "USB FS TX FIFO 1 is reserved for CDC data");
_Alignas(4) static uint8_t rx[CDC_DATA_FS_OUT_PACKET_SIZE];
_Alignas(4) static uint8_t tx[CDC_DATA_FS_IN_PACKET_SIZE];
static size_t cursor, received;
static uint32_t epoch;
static bool needs_arm, transmitting, dtr, suspended, failed;

static void discard_input(void) {
    ++epoch;
    cursor = received = 0;
}
void stm32f4_cdc_fail(void) {
    failed = true;
    stm32f4_cdc_notify();
}
void stm32f4_cdc_reset(void) {
    // Called only after bus reset or a peripheral reset with callbacks stopped.
    discard_input();
    storage.TxState = 0;
    needs_arm = transmitting = dtr = suspended = failed = false;
}
uint32_t stm32f4_cdc_epoch(void) {
    return epoch;
}
bool stm32f4_cdc_has_input(void) {
    return received != 0;
}

CdcStatus stm32f4_cdc_status(void) {
    if (failed)
        return CDC_ERROR;
    if (!dtr || suspended)
        return CDC_OFFLINE;
    return transmitting || storage.TxState ? CDC_BUSY : CDC_READY;
}

static void rearm(void) {
    if (!needs_arm || suspended || failed || received)
        return;
#ifdef USE_USBD_COMPOSITE
    stm32f4_cdc_device.classId = 0;
#endif
    if (USBD_CDC_ReceivePacket(&stm32f4_cdc_device) != USBD_OK || failed) {
        stm32f4_cdc_fail();
        return;
    }
    needs_arm = false;
}
void stm32f4_cdc_suspend(void) {
    if (transmitting || storage.TxState)
        stm32f4_cdc_fail(); // Cancel before a pending IN can cross the session boundary.
    suspended = true;
    discard_input();
}
void stm32f4_cdc_resume(void) {
    if (!suspended)
        return;
    suspended = false;
    rearm();
}
static int8_t init(void) {
    discard_input();
    dtr = suspended = needs_arm = false;
    if (USBD_CDC_SetRxBuffer(&stm32f4_cdc_device, rx) != USBD_OK)
        stm32f4_cdc_fail();
    return failed ? USBD_FAIL : USBD_OK;
}
static int8_t deinit(void) {
    discard_input();
    dtr = false;
    if (transmitting)
        stm32f4_cdc_fail();
    return USBD_OK;
}
static int8_t control(uint8_t cmd, uint8_t* data, uint16_t size) {
    static uint8_t coding[7] = {0, 194, 1, 0, 0, 0, 8};
    if (cmd == CDC_SET_LINE_CODING && size == sizeof coding)
        memcpy(coding, data, size);
    if (cmd == CDC_GET_LINE_CODING && size == sizeof coding)
        memcpy(data, coding, size);
    if (cmd == CDC_SET_CONTROL_LINE_STATE && !size) {
        bool next = (((USBD_SetupReqTypedef*)data)->wValue & 1) != 0;
        if (dtr != next) {
            discard_input();
            dtr = next;
            if (transmitting || storage.TxState)
                stm32f4_cdc_fail();
            else
                rearm();
        }
    }
    return USBD_OK;
}
static int8_t receive(uint8_t* data, uint32_t* length) {
    if (data != rx || *length > sizeof rx || needs_arm) {
        stm32f4_cdc_fail();
        return USBD_FAIL;
    }
    needs_arm = true;
    if (dtr && !suspended && *length) {
        cursor = 0;
        received = *length;
    } else
        rearm();
    return USBD_OK;
}
static int8_t done(uint8_t* data, uint32_t* length, uint8_t ep) {
    (void)length;
    if (data == tx && (ep & 0x7f) == (CDC_IN_EP & 0x7f))
        transmitting = false;
    return USBD_OK;
}
USBD_CDC_ItfTypeDef stm32f4_cdc_interface = {init, deinit, control, receive, done};

size_t stm32f4_cdc_read(uint8_t* dst, size_t capacity) {
    if (!dtr || suspended || failed || !received)
        return 0;
    size_t count = received - cursor;
    if (count > capacity)
        count = capacity;
    memcpy(dst, rx + cursor, count);
    cursor += count;
    if (cursor == received) {
        cursor = received = 0;
        rearm();
    }
    return count;
}
size_t stm32f4_cdc_write(const uint8_t* src, size_t length) {
    if (stm32f4_cdc_status() != CDC_READY || !length)
        return 0;
    if (length > sizeof tx)
        length = sizeof tx;
    memcpy(tx, src, length);
#ifdef USE_USBD_COMPOSITE
    if (USBD_CDC_SetTxBuffer(&stm32f4_cdc_device, tx, length, 0) != USBD_OK) {
#else
    if (USBD_CDC_SetTxBuffer(&stm32f4_cdc_device, tx, length) != USBD_OK) {
#endif
        stm32f4_cdc_fail();
        return 0;
    }
    // Publish ownership before starting IN. Never overwrite a completion
    // that arrived inside the submit call.
    transmitting = true;
#ifdef USE_USBD_COMPOSITE
    const uint8_t result = USBD_CDC_TransmitPacket(&stm32f4_cdc_device, 0);
#else
    const uint8_t result = USBD_CDC_TransmitPacket(&stm32f4_cdc_device);
#endif
    if (result == USBD_OK && !failed)
        return length;
    transmitting = false;
    if (result != USBD_BUSY || failed)
        stm32f4_cdc_fail();
    return 0;
}
