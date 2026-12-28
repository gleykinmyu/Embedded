#include "cdc.h"
#include "usbd_cdc.h"
#include <string.h>

extern USBD_HandleTypeDef usb_device;
static USBD_CDC_HandleTypeDef storage;
void* class_storage(unsigned n) {
    return n <= sizeof storage ? &storage : NULL;
}

// Cube arms the first OUT in class Init. A completed packet owns the
// endpoint until consumed or discarded, even when its payload is forgotten.
static uint8_t rx[CDC_DATA_FS_OUT_PACKET_SIZE] __attribute__((aligned(4)));
static uint8_t tx[CDC_DATA_FS_IN_PACKET_SIZE] __attribute__((aligned(4)));
static size_t cursor, received;
static uint32_t epoch;
static bool needs_arm, transmitting, dtr, suspended, failed;

static void discard_input(void) {
    ++epoch;
    cursor = received = 0;
}
void cdc_fail(void) {
    failed = true;
    usb_notify();
}
void cdc_reset(void) {
    // Called only after bus reset or a peripheral reset with callbacks stopped.
    discard_input();
    storage.TxState = 0;
    needs_arm = transmitting = dtr = suspended = failed = false;
}
uint32_t cdc_epoch(void) {
    return epoch;
}
bool cdc_has_input(void) {
    return received != 0;
}

CdcStatus cdc_status(void) {
    if (failed)
        return CDC_ERROR;
    if (!dtr || suspended)
        return CDC_OFFLINE;
    return transmitting || storage.TxState ? CDC_BUSY : CDC_READY;
}

static void rearm(void) {
    if (!needs_arm || suspended || failed || received)
        return;
    if (USBD_CDC_ReceivePacket(&usb_device) != USBD_OK || failed) {
        cdc_fail();
        return;
    }
    needs_arm = false;
}
void cdc_suspend(void) {
    if (transmitting || storage.TxState)
        cdc_fail(); // Cancel before a pending IN can cross the session boundary.
    suspended = true;
    discard_input();
}
void cdc_resume(void) {
    if (!suspended)
        return;
    suspended = false;
    rearm();
}
static int8_t init(void) {
    discard_input();
    dtr = suspended = needs_arm = false;
    if (USBD_CDC_SetRxBuffer(&usb_device, rx) != USBD_OK)
        cdc_fail();
    return failed ? USBD_FAIL : USBD_OK;
}
static int8_t deinit(void) {
    discard_input();
    dtr = false;
    if (transmitting)
        cdc_fail();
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
                cdc_fail();
            else
                rearm();
        }
    }
    return USBD_OK;
}
static int8_t receive(uint8_t* data, uint32_t* length) {
    if (data != rx || *length > sizeof rx || needs_arm) {
        cdc_fail();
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
USBD_CDC_ItfTypeDef cdc_interface = {init, deinit, control, receive, done};

size_t cdc_read(uint8_t* dst, size_t capacity) {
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
size_t cdc_write(const uint8_t* src, size_t length) {
    if (cdc_status() != CDC_READY || !length)
        return 0;
    if (length > sizeof tx)
        length = sizeof tx;
    memcpy(tx, src, length);
    if (USBD_CDC_SetTxBuffer(&usb_device, tx, length) != USBD_OK) {
        cdc_fail();
        return 0;
    }
    // Publish ownership before starting IN. Never overwrite a completion
    // that arrived inside the submit call.
    transmitting = true;
    const uint8_t result = USBD_CDC_TransmitPacket(&usb_device);
    if (result == USBD_OK && !failed)
        return length;
    transmitting = false;
    if (result != USBD_BUSY || failed)
        cdc_fail();
    return 0;
}
