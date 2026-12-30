#pragma once
#include "stm32f4xx_hal.h"
#include <string.h>
#ifdef USE_USBD_COMPOSITE
#define USBD_MAX_NUM_INTERFACES 3U
#else
#define USBD_MAX_NUM_INTERFACES 2U
#endif
#define USBD_MAX_NUM_CONFIGURATION 1U
#define USBD_MAX_STR_DESC_SIZ 128U
#define USBD_SELF_POWERED 0U
#define USBD_DEBUG_LEVEL 0U
#ifdef __cplusplus
extern "C"
#endif
    void* stm32f4_cdc_class_storage(unsigned n);
#define USBD_malloc stm32f4_cdc_class_storage
#define USBD_free(p) ((void)0)
#define USBD_memset memset
#define USBD_memcpy memcpy
#define USBD_Delay HAL_Delay
#define USBD_UsrLog(...)
#define USBD_ErrLog(...)
#define USBD_DbgLog(...)
