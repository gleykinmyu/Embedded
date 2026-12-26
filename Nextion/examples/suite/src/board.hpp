#pragma once
#include "v1/os.hpp"
#include "stm32f4xx.h"
#include "stm32f4.hpp"
// USART2 PA2/PA3, USART1 PA9/PA10.
namespace board {
constexpr unsigned baud = 250000;
inline uint32_t peripheralHz(bool apb2) {
  const auto shift = apb2 ? RCC_CFGR_PPRE2_Pos : RCC_CFGR_PPRE1_Pos;
  const auto bits = (RCC->CFGR >> shift) & 7U;
  return SystemCoreClock >> (bits < 4 ? 0 : bits - 3);
}
inline void setup() {
  RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
  RCC->APB1ENR |= RCC_APB1ENR_USART2EN;
  RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
  (void)RCC->APB2ENR;
  for (int pin : {2, 3, 9, 10}) {
    auto shift = pin * 2;
    GPIOA->MODER = (GPIOA->MODER & ~(3u << shift)) | (2u << shift);
    GPIOA->PUPDR = (GPIOA->PUPDR & ~(3u << shift)) | (1u << shift);
    auto bit = (pin % 8) * 4;
    GPIOA->AFR[pin / 8] = (GPIOA->AFR[pin / 8] & ~(15u << bit)) | (7u << bit);
  }
  USART1->BRR = (peripheralHz(true) + baud / 2) / baud;
  USART1->CR1 = USART_CR1_UE | USART_CR1_RE | USART_CR1_TE;
  NVIC_SetPriority(USART2_IRQn, 6);
}
struct Serial {
  serial::Stm32F4 hw{*USART2, peripheralHz(false)};
  serial::BufferedPort<serial::Stm32F4,512,512,serial::Diagnostics> link{hw};
  struct Diagnostics { uint32_t ore, fe, ne, pe, overflow, lastMs, lastFlags; };
  uint32_t lastMs{},lastFlags{};
  Diagnostics diagnostics(bool reset=false) {
    auto key=hw.lock();
    auto s=link.statistics();
    Diagnostics d{s.overrunErrors,s.framingErrors,s.noiseErrors,s.parityErrors,s.rxOverflows,lastMs,lastFlags};
    if(reset){link.resetStatistics();lastMs=lastFlags=0;}
    hw.unlock(key);
    return d;
  }
  void interrupt() {
    auto errors=link.irqErrors();
    if(errors!=serial::Error::None){
      lastFlags=uint32_t(errors)&15u;
      lastMs=nex::v1::os::tickMillis<configTICK_RATE_HZ>(xTaskGetTickCountFromISR());
    }
  }
};
inline void report(const char *s) {
  while (*s) {
    while (!(USART1->SR & USART_SR_TXE)) {
    }
    USART1->DR = *s++;
  }
}
} // namespace board
