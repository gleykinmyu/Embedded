#pragma once
// Minimal host substitute for Cube and the controller. Only endpoint I/O,
// session callbacks, class registration and peripheral reset are simulated.
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {
    USBD_OK,
    USBD_BUSY,
    USBD_FAIL,
    CDC_DATA_FS_IN_PACKET_SIZE = 64,
    CDC_DATA_FS_OUT_PACKET_SIZE = 64,
    CDC_IN_EP = 0x81,
    CDC_SET_LINE_CODING = 32,
    CDC_GET_LINE_CODING,
    CDC_SET_CONTROL_LINE_STATE,
    HAL_OK = 0,
    HAL_ERROR = 1,
    USB_OTG_FS = 1,
    PCD_SPEED_FULL = 1,
    PCD_PHY_EMBEDDED = 1,
    DISABLE = 0
};
typedef int HAL_StatusTypeDef;
typedef int USBD_StatusTypeDef;
typedef int USBD_DescriptorsTypeDef;
typedef struct {
    uint32_t TxState;
} USBD_CDC_HandleTypeDef;
typedef struct {
    void* pData;
} USBD_HandleTypeDef;
typedef struct {
    uint16_t wValue;
} USBD_SetupReqTypedef;
typedef struct {
    int8_t (*Init)(void);
    int8_t (*DeInit)(void);
    int8_t (*Control)(uint8_t, uint8_t*, uint16_t);
    int8_t (*Receive)(uint8_t*, uint32_t*);
    int8_t (*TransmitCplt)(uint8_t*, uint32_t*, uint8_t);
} USBD_CDC_ItfTypeDef;
typedef struct {
    int Instance;
    void* pData;
    struct {
        int dev_endpoints, speed, phy_itface, vbus_sensing_enable;
    } Init;
    struct {
        uint8_t is_stall;
    } IN_ep[16], OUT_ep[16];
} PCD_HandleTypeDef;
extern USBD_HandleTypeDef stm32f4_cdc_device;
extern USBD_CDC_ItfTypeDef stm32f4_cdc_interface;
void* stm32f4_cdc_class_storage(unsigned);
uint8_t USBD_CDC_SetTxBuffer(USBD_HandleTypeDef*, uint8_t*, uint32_t);
uint8_t USBD_CDC_SetRxBuffer(USBD_HandleTypeDef*, uint8_t*);
uint8_t USBD_CDC_TransmitPacket(USBD_HandleTypeDef*);
uint8_t USBD_CDC_ReceivePacket(USBD_HandleTypeDef*);
USBD_StatusTypeDef USBD_LL_Transmit(USBD_HandleTypeDef*, uint8_t, uint8_t*, uint32_t);
USBD_StatusTypeDef USBD_LL_PrepareReceive(USBD_HandleTypeDef*, uint8_t, uint8_t*, uint32_t);
void HAL_PCD_SuspendCallback(PCD_HandleTypeDef*);
void HAL_PCD_ResumeCallback(PCD_HandleTypeDef*);
void HAL_PCD_ResetCallback(PCD_HandleTypeDef*);
extern int fake_tx, fake_rx, fake_register, fake_resets, fake_arms;
#ifdef __cplusplus
}
#else
#define HAL_PCD_EP_Transmit(...) fake_tx
#define HAL_PCD_EP_Receive(...) (++fake_arms, fake_rx)
#define USBD_RegisterClass(...) fake_register
#define __HAL_RCC_USB_OTG_FS_FORCE_RESET() (++fake_resets)
#define __HAL_RCC_USB_OTG_FS_RELEASE_RESET() ((void)0)
#define __DSB() ((void)0)
void fake_dispatch(void);
#define HAL_PCD_IRQHandler(...) fake_dispatch()
#define HAL_PCD_DevDisconnect(...) ((void)0)
#define USBD_LL_SetupStage(...) ((void)0)
#define USBD_LL_DataOutStage(...) ((void)0)
#define USBD_LL_DataInStage(...) ((void)0)
#define USBD_LL_SetSpeed(...) ((void)0)
#define USBD_LL_Reset(...) ((void)0)
#define USBD_LL_Suspend(...) ((void)0)
#define USBD_LL_Resume(...) ((void)0)
#define USBD_LL_DevDisconnected(...) ((void)0)
#define USBD_Init(...) USBD_OK
#define USBD_CDC_RegisterInterface(...) USBD_OK
#define USBD_Start(...) USBD_OK
#define HAL_PCD_Init(...) HAL_OK
#define HAL_PCDEx_SetRxFiFo(...) HAL_OK
#define HAL_PCDEx_SetTxFiFo(...) HAL_OK
#define HAL_PCD_DeInit(...) HAL_OK
#define HAL_PCD_Start(...) HAL_OK
#define HAL_PCD_Stop(...) HAL_OK
#define HAL_PCD_EP_Open(...) HAL_OK
#define HAL_PCD_EP_Close(...) HAL_OK
#define HAL_PCD_EP_Flush(...) HAL_OK
#define HAL_PCD_EP_SetStall(...) HAL_OK
#define HAL_PCD_EP_ClrStall(...) HAL_OK
#define HAL_PCD_SetAddress(...) HAL_OK
#define HAL_PCD_EP_GetRxCount(...) 0
#endif
