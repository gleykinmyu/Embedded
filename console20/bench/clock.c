#include "stm32f4xx_hal.h"
#include <stdbool.h>
uint32_t SystemCoreClock = 96000000;
void HAL_Delay(uint32_t n) {
    uint32_t t = HAL_GetTick();
    while (HAL_GetTick() - t <= n) {
    }
}
void USBD_LL_Delay(uint32_t n) {
    HAL_Delay(n);
}
uint32_t HAL_RCC_GetHCLKFreq(void) {
    return SystemCoreClock;
}

static bool wait_bits(volatile uint32_t* reg, uint32_t mask, uint32_t value) {
    // Independent of SysTick and TIM2, both still unavailable at boot.
    for (uint32_t tries = 2000000; tries; --tries)
        if ((*reg & mask) == value)
            return true;
    return false;
}
bool clock_start(void) {
    // HSE 8 MHz, VCO 384 MHz, core 96 MHz, USB 48 MHz.
    RCC->CR |= RCC_CR_HSEON;
    if (!wait_bits(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY))
        return false;
    RCC->PLLCFGR = 8 | (384 << 6) | (1 << 16) | RCC_PLLCFGR_PLLSRC_HSE | (8 << 24);
    RCC->CR |= RCC_CR_PLLON;
    if (!wait_bits(&RCC->CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY))
        return false;
    FLASH->ACR = FLASH_ACR_LATENCY_3WS;
    RCC->CFGR = RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2 | RCC_CFGR_SW_PLL;
    if (!wait_bits(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL))
        return false;
    // PCLK1 is 24 MHz. Timer input doubles for the APB1 divider of four.
    __HAL_RCC_TIM2_CLK_ENABLE();
    __HAL_RCC_TIM2_CLK_SLEEP_ENABLE();
    TIM2->PSC = 48 - 1;
    TIM2->ARR = UINT32_MAX;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->CR1 = TIM_CR1_CEN;
    return true;
}
