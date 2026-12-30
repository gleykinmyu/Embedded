#include "cdc.h"
#include "usbd_cdc.h"
#include <string.h>

#ifdef USE_USBD_COMPOSITE
#include "usbd_msc.h"
#include "usbd_composite_builder.h"
static uint8_t cdc_eps[] = {0x81, 1, 0x82}, msc_eps[] = {0x83, 3};
extern USBD_StorageTypeDef stm32f4_msc_storage;
void stm32f4_msc_in_complete(USBD_HandleTypeDef*);
bool stm32f4_msc_pending(void);
void stm32f4_msc_cancel(void);
int stm32f4_msc_poll(void);

// Cube issues one EP3 continuation per storage call, or CSW plus the
// next CBW receive for a final write. Hold both until media completion.
typedef struct {
    uint8_t* buffer;
    uint32_t length;
} Transfer;
static Transfer tx, rx;
static void cancel_media(void) {
    tx = rx = (Transfer){0};
    stm32f4_msc_cancel();
}
static USBD_StatusTypeDef hold(Transfer* slot, uint8_t* data, uint32_t length) {
    if (slot->buffer || !data || !length) {
        stm32f4_cdc_fail();
        return USBD_FAIL;
    }
    *slot = (Transfer){data, length};
    return USBD_OK;
}
#endif
static PCD_HandleTypeDef pcd;
USBD_HandleTypeDef stm32f4_cdc_device;
extern USBD_CDC_ItfTypeDef stm32f4_cdc_interface;
extern USBD_DescriptorsTypeDef stm32f4_cdc_descriptors;

// Cube ignores some LL results. Latch errors before returning to middleware.
static USBD_StatusTypeDef checked(HAL_StatusTypeDef result) {
    if (result == HAL_OK)
        return USBD_OK;
    stm32f4_cdc_fail();
    return USBD_FAIL;
}
void HAL_PCD_SetupStageCallback(PCD_HandleTypeDef* h) {
#ifdef USE_USBD_COMPOSITE
    const uint8_t* setup = (const uint8_t*)h->Setup;
    // Bulk-only reset or endpoint recovery invalidates the previous CBW.
    if ((setup[0] == 0x21 && setup[1] == 0xff && setup[4] == 2) ||
        (setup[0] == 2 && setup[1] == 1 && (setup[4] & 0x7f) == 3))
        cancel_media();
#endif
    USBD_LL_SetupStage(&stm32f4_cdc_device, (uint8_t*)h->Setup);
}
void HAL_PCD_DataOutStageCallback(PCD_HandleTypeDef* h, uint8_t ep) {
    USBD_LL_DataOutStage(&stm32f4_cdc_device, ep, h->OUT_ep[ep].xfer_buff);
}
void HAL_PCD_DataInStageCallback(PCD_HandleTypeDef* h, uint8_t ep) {
#ifdef USE_USBD_COMPOSITE
    if (ep == 3)
        stm32f4_msc_in_complete(&stm32f4_cdc_device);
#endif
    USBD_LL_DataInStage(&stm32f4_cdc_device, ep, h->IN_ep[ep].xfer_buff);
}
void HAL_PCD_ResetCallback(PCD_HandleTypeDef* h) {
#ifdef USE_USBD_COMPOSITE
    cancel_media();
#endif
    stm32f4_cdc_reset();
    USBD_LL_SetSpeed(&stm32f4_cdc_device, USBD_SPEED_FULL);
    USBD_LL_Reset(&stm32f4_cdc_device);
}
void HAL_PCD_SuspendCallback(PCD_HandleTypeDef* h) {
    stm32f4_cdc_suspend();
    USBD_LL_Suspend(&stm32f4_cdc_device);
}
void HAL_PCD_ResumeCallback(PCD_HandleTypeDef* h) {
    USBD_LL_Resume(&stm32f4_cdc_device);
    stm32f4_cdc_resume();
}
void HAL_PCD_DisconnectCallback(PCD_HandleTypeDef* h) {
    stm32f4_cdc_fail();
    USBD_LL_DevDisconnected(&stm32f4_cdc_device);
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
#ifdef USE_USBD_COMPOSITE
        HAL_PCDEx_SetTxFiFo(&pcd, 0, 48) != HAL_OK || HAL_PCDEx_SetTxFiFo(&pcd, 1, 64) != HAL_OK ||
        HAL_PCDEx_SetTxFiFo(&pcd, 2, 16) != HAL_OK || HAL_PCDEx_SetTxFiFo(&pcd, 3, 64) != HAL_OK)
#else
        HAL_PCDEx_SetTxFiFo(&pcd, 0, 64) != HAL_OK || HAL_PCDEx_SetTxFiFo(&pcd, 1, 96) != HAL_OK ||
        HAL_PCDEx_SetTxFiFo(&pcd, 2, 32) != HAL_OK)
#endif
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
#ifdef USE_USBD_COMPOSITE
    if ((ep & 0x7f) == 3)
        cancel_media();
#endif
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
#ifdef USE_USBD_COMPOSITE
    if (ep == 0x83 && stm32f4_msc_pending())
        return hold(&tx, buf, n);
#endif
    return checked(HAL_PCD_EP_Transmit(&pcd, ep, buf, n));
}
USBD_StatusTypeDef USBD_LL_PrepareReceive(USBD_HandleTypeDef* d, uint8_t ep, uint8_t* buf,
                                          uint32_t n) {
#ifdef USE_USBD_COMPOSITE
    if (ep == 3 && stm32f4_msc_pending())
        return hold(&rx, buf, n);
#endif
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
static void usb_start(void) {
    stm32f4_cdc_irq_clear();
    if (USBD_Init(&stm32f4_cdc_device, &stm32f4_cdc_descriptors, 0) != USBD_OK ||
        stm32f4_cdc_status() == CDC_ERROR ||
#ifdef USE_USBD_COMPOSITE
        USBD_CDC_RegisterInterface(&stm32f4_cdc_device, &stm32f4_cdc_interface) != USBD_OK ||
        USBD_RegisterClassComposite(&stm32f4_cdc_device, &USBD_CDC, CLASS_TYPE_CDC, cdc_eps) !=
            USBD_OK ||
        USBD_MSC_RegisterStorage(&stm32f4_cdc_device, &stm32f4_msc_storage) != USBD_OK ||
        USBD_RegisterClassComposite(&stm32f4_cdc_device, &USBD_MSC, CLASS_TYPE_MSC, msc_eps) !=
            USBD_OK ||
#else
        USBD_RegisterClass(&stm32f4_cdc_device, &USBD_CDC) != USBD_OK ||
        USBD_CDC_RegisterInterface(&stm32f4_cdc_device, &stm32f4_cdc_interface) != USBD_OK ||
#endif
        USBD_Start(&stm32f4_cdc_device) != USBD_OK || stm32f4_cdc_status() == CDC_ERROR) {
        stm32f4_cdc_fail();
        return;
    }
    stm32f4_cdc_irq_enable();
}
bool stm32f4_cdc_start(void) {
    if (!stm32f4_cdc_configure_irq())
        return false;
    usb_start();
    // Cube startup failures are latched and retried by service().
    return true;
}
#ifdef USE_USBD_COMPOSITE
// Cube shares mutable class/endpoint state between CDC, BOT and EP0.
// Leave the level interrupt latched until the foreground owns the entire PCD.
static volatile bool pcd_pending;
static void service_media(void) {
    if (stm32f4_cdc_status() == CDC_ERROR)
        cancel_media();
    const int result = stm32f4_msc_poll();
    if (!result)
        return;
    // Never release stale data or acknowledge a failed write. Force a
    // clean re-enumeration if the backend fails after Cube accepted it.
    if (result < 0 || (!tx.buffer && !rx.buffer)) {
        stm32f4_cdc_fail();
    } else {
        if (tx.buffer)
            checked(HAL_PCD_EP_Transmit(&pcd, 0x83, tx.buffer, tx.length));
        if (rx.buffer && stm32f4_cdc_status() != CDC_ERROR)
            checked(HAL_PCD_EP_Receive(&pcd, 3, rx.buffer, rx.length));
    }
    tx = rx = (Transfer){0};
}
#endif
void stm32f4_cdc_irq(void) {
#ifdef USE_USBD_COMPOSITE
    stm32f4_cdc_irq_disable();
    pcd_pending = true;
#else
    if (stm32f4_cdc_status() != CDC_ERROR)
        HAL_PCD_IRQHandler(&pcd);
    if (stm32f4_cdc_status() == CDC_ERROR)
        stm32f4_cdc_irq_disable();
#endif
    stm32f4_cdc_notify();
}

bool stm32f4_cdc_service(void) {
    static bool disconnecting;
    static uint32_t since;
    if (!disconnecting) {
#ifdef USE_USBD_COMPOSITE
        if (pcd_pending) {
            pcd_pending = false;
            if (stm32f4_cdc_status() != CDC_ERROR)
                HAL_PCD_IRQHandler(&pcd);
            if (stm32f4_cdc_status() != CDC_ERROR)
                stm32f4_cdc_irq_enable();
        }
        service_media();
#endif
        const uint32_t saved = stm32f4_cdc_lock();
        bool error = stm32f4_cdc_status() == CDC_ERROR;
        if (error) {
            stm32f4_cdc_irq_disable();
#ifdef USE_USBD_COMPOSITE
            pcd_pending = false;
            cancel_media();
#endif
        }
        stm32f4_cdc_unlock(saved);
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
    memset(&stm32f4_cdc_device, 0, sizeof stm32f4_cdc_device);
    stm32f4_cdc_reset();
    disconnecting = false;
    usb_start();
    return false;
}
