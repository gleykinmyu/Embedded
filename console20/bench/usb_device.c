#include "cdc.h"
#include "usbd_cdc.h"
#include <string.h>

static PCD_HandleTypeDef pcd;
USBD_HandleTypeDef usb_device;
extern USBD_CDC_ItfTypeDef cdc_interface;
extern USBD_DescriptorsTypeDef descriptors;

// Cube ignores some LL results. Latch errors before returning to middleware.
static USBD_StatusTypeDef checked(HAL_StatusTypeDef result) {
    if (result == HAL_OK)
        return USBD_OK;
    cdc_fail();
    return USBD_FAIL;
}
void HAL_PCD_SetupStageCallback(PCD_HandleTypeDef* h) {
    USBD_LL_SetupStage(&usb_device, (uint8_t*)h->Setup);
}
void HAL_PCD_DataOutStageCallback(PCD_HandleTypeDef* h, uint8_t ep) {
    USBD_LL_DataOutStage(&usb_device, ep, h->OUT_ep[ep].xfer_buff);
}
void HAL_PCD_DataInStageCallback(PCD_HandleTypeDef* h, uint8_t ep) {
    USBD_LL_DataInStage(&usb_device, ep, h->IN_ep[ep].xfer_buff);
}
void HAL_PCD_ResetCallback(PCD_HandleTypeDef* h) {
    cdc_reset();
    USBD_LL_SetSpeed(&usb_device, USBD_SPEED_FULL);
    USBD_LL_Reset(&usb_device);
}
void HAL_PCD_SuspendCallback(PCD_HandleTypeDef* h) {
    cdc_suspend();
    USBD_LL_Suspend(&usb_device);
}
void HAL_PCD_ResumeCallback(PCD_HandleTypeDef* h) {
    USBD_LL_Resume(&usb_device);
    cdc_resume();
}
void HAL_PCD_DisconnectCallback(PCD_HandleTypeDef* h) {
    cdc_fail();
    USBD_LL_DevDisconnected(&usb_device);
}
USBD_StatusTypeDef USBD_LL_Init(USBD_HandleTypeDef* d) {
    pcd.Instance = USB_OTG_FS;
    pcd.pData = d;
    d->pData = &pcd;
    pcd.Init.dev_endpoints = 4;
    pcd.Init.speed = PCD_SPEED_FULL;
    pcd.Init.phy_itface = PCD_PHY_EMBEDDED;
    pcd.Init.vbus_sensing_enable = DISABLE;
    // 320 FIFO words total on FS.
    if (HAL_PCD_Init(&pcd) != HAL_OK || HAL_PCDEx_SetRxFiFo(&pcd, 128) != HAL_OK ||
        HAL_PCDEx_SetTxFiFo(&pcd, 0, 64) != HAL_OK || HAL_PCDEx_SetTxFiFo(&pcd, 1, 96) != HAL_OK ||
        HAL_PCDEx_SetTxFiFo(&pcd, 2, 32) != HAL_OK)
        return checked(HAL_ERROR);
    return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_DeInit(USBD_HandleTypeDef* d) {
    return checked(HAL_PCD_DeInit(&pcd));
}
USBD_StatusTypeDef USBD_LL_Start(USBD_HandleTypeDef* d) {
    return checked(HAL_PCD_Start(&pcd));
}
USBD_StatusTypeDef USBD_LL_Stop(USBD_HandleTypeDef* d) {
    return checked(HAL_PCD_Stop(&pcd));
}
USBD_StatusTypeDef USBD_LL_OpenEP(USBD_HandleTypeDef* d, uint8_t ep, uint8_t type, uint16_t mps) {
    return checked(HAL_PCD_EP_Open(&pcd, ep, mps, type));
}
USBD_StatusTypeDef USBD_LL_CloseEP(USBD_HandleTypeDef* d, uint8_t ep) {
    return checked(HAL_PCD_EP_Close(&pcd, ep));
}
USBD_StatusTypeDef USBD_LL_FlushEP(USBD_HandleTypeDef* d, uint8_t ep) {
    return checked(HAL_PCD_EP_Flush(&pcd, ep));
}
USBD_StatusTypeDef USBD_LL_StallEP(USBD_HandleTypeDef* d, uint8_t ep) {
    return checked(HAL_PCD_EP_SetStall(&pcd, ep));
}
USBD_StatusTypeDef USBD_LL_ClearStallEP(USBD_HandleTypeDef* d, uint8_t ep) {
    return checked(HAL_PCD_EP_ClrStall(&pcd, ep));
}
USBD_StatusTypeDef USBD_LL_SetUSBAddress(USBD_HandleTypeDef* d, uint8_t addr) {
    return checked(HAL_PCD_SetAddress(&pcd, addr));
}
USBD_StatusTypeDef USBD_LL_Transmit(USBD_HandleTypeDef* d, uint8_t ep, uint8_t* buf, uint32_t n) {
    return checked(HAL_PCD_EP_Transmit(&pcd, ep, buf, n));
}
USBD_StatusTypeDef USBD_LL_PrepareReceive(USBD_HandleTypeDef* d, uint8_t ep, uint8_t* buf,
                                          uint32_t n) {
    return checked(HAL_PCD_EP_Receive(&pcd, ep, buf, n));
}
uint8_t USBD_LL_IsStallEP(USBD_HandleTypeDef* d, uint8_t ep) {
    return (ep & 128 ? pcd.IN_ep : pcd.OUT_ep)[ep & 127].is_stall;
}
uint32_t USBD_LL_GetRxDataSize(USBD_HandleTypeDef* d, uint8_t ep) {
    return HAL_PCD_EP_GetRxCount(&pcd, ep);
}

// Initialization and recovery run in thread mode with the USB line disabled.
// SysTick remains available for Cube delays. NVIC pending is cleared on restart.
void usb_start(void) {
    usb_irq_clear();
    if (USBD_Init(&usb_device, &descriptors, 0) != USBD_OK || cdc_status() == CDC_ERROR ||
        USBD_RegisterClass(&usb_device, &USBD_CDC) != USBD_OK ||
        USBD_CDC_RegisterInterface(&usb_device, &cdc_interface) != USBD_OK ||
        USBD_Start(&usb_device) != USBD_OK || cdc_status() == CDC_ERROR) {
        cdc_fail();
        return;
    }
    usb_irq_enable();
}
void usb_handle_irq(void) {
    if (cdc_status() != CDC_ERROR)
        HAL_PCD_IRQHandler(&pcd);
    if (cdc_status() == CDC_ERROR)
        usb_irq_disable();
}

bool usb_service(void) {
    static bool disconnecting;
    static uint32_t since;
    if (!disconnecting) {
        const uint32_t saved = usb_lock();
        bool error = cdc_status() == CDC_ERROR;
        if (error)
            usb_irq_disable();
        usb_unlock(saved);
        if (!error)
            return false;
        if (pcd.Instance)
            HAL_PCD_DevDisconnect(&pcd);
        since = HAL_GetTick();
        disconnecting = true;
        return true;
    }
    if (HAL_GetTick() - since < 300)
        return true;
    __HAL_RCC_USB_OTG_FS_FORCE_RESET();
    __DSB();
    __HAL_RCC_USB_OTG_FS_RELEASE_RESET();
    memset(&pcd, 0, sizeof pcd);
    memset(&usb_device, 0, sizeof usb_device);
    cdc_reset();
    disconnecting = false;
    usb_start();
    return false;
}
