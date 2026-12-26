#pragma once
// Host-only register subset used by the real Suite43 USART2 ISR.
struct UartRegs {
  unsigned SR{}, DR{}, CR1{}, CR2{}, CR3{}, BRR{};
};
using USART_TypeDef = UartRegs;
inline unsigned __get_PRIMASK() { return 0; }
inline void __set_PRIMASK(unsigned) {}
inline void __disable_irq() {}
enum : unsigned {
  USART_CR1_PCE = 1024, USART_CR1_PS = 512, USART_CR1_PEIE = 256,
  USART_CR1_M = 4096, USART_CR2_STOP_1 = 8192, USART_CR2_STOP = 12288,
  USART_CR3_EIE = 1, USART_CR3_RTSE = 256, USART_CR3_CTSE = 512
};
inline unsigned SystemCoreClock = 16000000U;
constexpr unsigned RCC_CFGR_PPRE1_Pos = 10, RCC_CFGR_PPRE2_Pos = 13;
struct ClockRegs {
  unsigned CFGR{};
  unsigned AHB1ENR{}, APB1ENR{}, APB2ENR{};
};
struct Pins {
  unsigned MODER{}, PUPDR{}, AFR[2]{};
};
inline UartRegs uart1, uart2;
inline ClockRegs clocks;
inline Pins pins;
inline auto *USART1 = &uart1, *USART2 = &uart2;
inline auto *RCC = &clocks;
inline auto *GPIOA = &pins;
enum : unsigned {
  USART_SR_PE = 1,
  USART_SR_FE = 2,
  USART_SR_NE = 4,
  USART_SR_ORE = 8,
  USART_SR_RXNE = 32,
  USART_SR_TC = 64,
  USART_SR_TXE = 128,
  USART_CR1_RXNEIE = 32,
  USART_CR1_TXEIE = 128,
  USART_CR1_UE = 8192,
  USART_CR1_RE = 4,
  USART_CR1_TE = 8,
  USART2_IRQn = 38,
  RCC_AHB1ENR_GPIOAEN = 1,
  RCC_APB1ENR_USART2EN = 1,
  RCC_APB2ENR_USART1EN = 1,
  configTICK_RATE_HZ = 1000
};
inline void NVIC_SetPriority(unsigned, unsigned) {}
inline void NVIC_DisableIRQ(unsigned) {}
inline void NVIC_EnableIRQ(unsigned) {}
inline void __DMB() {}
inline unsigned xTaskGetTickCountFromISR() { return 456; }
