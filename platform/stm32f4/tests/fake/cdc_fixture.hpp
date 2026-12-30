#pragma once
// Single-translation-unit fixture shared by driver and console integration tests.
#include <stm32f4/usb_cdc.hpp>
#include <stm32f4xx.h>
#include <usbd_cdc.h>
#include <cassert>
#include <cstring>
#include <string_view>
using io::Status;
int fake_tx, fake_rx, fake_register, fake_resets, fake_arms;
TestTimer timer;
TestCore core;
uint32_t primask, basepri, enabled, clears;
uint32_t priority_bits = 0xe0, usb_priority;
static bool completeOnSubmit;
static uint8_t *rx, *tx;
static uint32_t length;
static uint8_t submit, setTx, setRx, rearm;
static USBD_CDC_HandleTypeDef* storage;
static stm32f4::UsbCdcStream stream;

uint8_t USBD_CDC_SetTxBuffer(USBD_HandleTypeDef*, uint8_t* b, uint32_t n) {
    tx = b;
    length = n;
    return setTx;
}
uint8_t USBD_CDC_SetRxBuffer(USBD_HandleTypeDef*, uint8_t* b) {
    rx = b;
    return setRx;
}
// Mirror Cube 1.28.3: the class ignores both LL return values.
uint8_t USBD_CDC_TransmitPacket(USBD_HandleTypeDef* device) {
    assert(basepri == 0x80 && !primask);
    if (submit != USBD_OK)
        return submit;
    storage->TxState = 1;
    (void)USBD_LL_Transmit(device, CDC_IN_EP, tx, length);
    if (completeOnSubmit) {
        storage->TxState = 0;
        stm32f4_cdc_interface.TransmitCplt(tx, &length, 1);
    }
    return USBD_OK;
}
uint8_t USBD_CDC_ReceivePacket(USBD_HandleTypeDef* device) {
    if (rearm != USBD_OK)
        return rearm;
    (void)USBD_LL_PrepareReceive(device, 1, rx, 64);
    return USBD_OK;
}
static void dtr(bool on) {
    USBD_SetupReqTypedef setup{uint16_t(on)};
    stm32f4_cdc_interface.Control(CDC_SET_CONTROL_LINE_STATE, reinterpret_cast<uint8_t*>(&setup),
                                  0);
}
static void connect() {
    fake_tx = fake_rx = fake_register = fake_arms = 0;
    setTx = setRx = submit = rearm = USBD_OK;
    HAL_PCD_ResetCallback(nullptr);
    storage = static_cast<USBD_CDC_HandleTypeDef*>(stm32f4_cdc_class_storage(sizeof *storage));
    assert(storage);
    storage->TxState = 0;
    assert(stm32f4_cdc_interface.Init() == USBD_OK);
    assert(stream.sync() == Status::NotOpen);
    dtr(true);
    stream.updateSession();
    assert(stream.sync() == Status::Ok);
    assert(!stream.readiness().readable);
}
static void packet(std::string_view text) {
    assert(text.size() <= 64);
    uint32_t n = text.size();
    if (n)
        std::memcpy(rx, text.data(), n);
    assert(stm32f4_cdc_interface.Receive(rx, &n) == USBD_OK);
}
static void complete() {
    storage->TxState = 0;
    stm32f4_cdc_interface.TransmitCplt(tx, &length, 1);
}
