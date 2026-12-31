#pragma once
#define HAL_MODULE_ENABLED
#define HAL_PCD_MODULE_ENABLED
#define HAL_RCC_MODULE_ENABLED
#define HAL_GPIO_MODULE_ENABLED
#define HAL_CORTEX_MODULE_ENABLED
#define USE_RTOS 0U
#define HSE_VALUE 8000000U
#define HSI_VALUE 16000000U
#define USE_HAL_PCD_REGISTER_CALLBACKS 0U
#define assert_param(x) ((void)0)
#include "stm32f4xx_hal_rcc.h"
#include "stm32f4xx_hal_gpio.h"
#include "stm32f4xx_hal_cortex.h"
#include "stm32f4xx_hal_pcd.h"

#ifdef BENCH_SD
#define HAL_SD_MODULE_ENABLED
#ifdef BENCH_SD_DMA
#define HAL_DMA_MODULE_ENABLED
#endif
#define USE_HAL_SD_REGISTER_CALLBACKS 0U
#include "stm32f4xx_hal_dma.h"
#include "stm32f4xx_hal_sd.h"
#endif

#ifdef BENCH_NOR
#define HAL_SPI_MODULE_ENABLED
#define USE_HAL_SPI_REGISTER_CALLBACKS 0U
#include "stm32f4xx_hal_spi.h"
#endif

#ifdef SINGLE_LOADER
#define HAL_FLASH_MODULE_ENABLED
#include "stm32f4xx_hal_flash.h"
#endif
