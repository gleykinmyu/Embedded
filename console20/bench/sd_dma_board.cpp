#include "bench.h"
#include <stm32f4/sd_dma.hpp>
#include <stm32f4/sleep.h>

namespace {
DMA_HandleTypeDef rx, tx;
SD_HandleTypeDef* card;
stm32f4::sd::Dma* owner;
volatile bool signaled;

void setup(DMA_HandleTypeDef& h, DMA_Stream_TypeDef* stream, uint32_t direction) {
    h.Instance = stream;
    h.Init.Channel = DMA_CHANNEL_4;
    h.Init.Direction = direction;
    h.Init.PeriphInc = DMA_PINC_DISABLE;
    h.Init.MemInc = DMA_MINC_ENABLE;
    h.Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
    h.Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
    h.Init.Mode = DMA_PFCTRL;
    h.Init.Priority = DMA_PRIORITY_VERY_HIGH;
    h.Init.FIFOMode = DMA_FIFOMODE_ENABLE;
    h.Init.FIFOThreshold = DMA_FIFO_THRESHOLD_FULL;
    h.Init.MemBurst = DMA_MBURST_INC4;
    h.Init.PeriphBurst = DMA_PBURST_INC4;
    if (HAL_DMA_Init(&h) != HAL_OK)
        __builtin_trap();
}
}

void configureDma(SD_HandleTypeDef& sd, stm32f4::sd::Dma& dma) {
    card = &sd;
    owner = &dma;
    __HAL_RCC_DMA2_CLK_ENABLE();
    setup(rx, DMA2_Stream3, DMA_PERIPH_TO_MEMORY);
    setup(tx, DMA2_Stream6, DMA_MEMORY_TO_PERIPH);
    __HAL_LINKDMA(&sd, hdmarx, rx);
    __HAL_LINKDMA(&sd, hdmatx, tx);
    for (auto irq : {SDIO_IRQn, DMA2_Stream3_IRQn, DMA2_Stream6_IRQn}) {
        NVIC_SetPriority(irq, 4);
        NVIC_ClearPendingIRQ(irq);
        NVIC_EnableIRQ(irq);
    }
}

extern "C" void DMA2_Stream3_IRQHandler() { HAL_DMA_IRQHandler(&rx); }
extern "C" void DMA2_Stream6_IRQHandler() { HAL_DMA_IRQHandler(&tx); }
extern "C" void SDIO_IRQHandler() { HAL_SD_IRQHandler(card); }
extern "C" void HAL_SD_RxCpltCallback(SD_HandleTypeDef*) { owner->readCompleteFromISR(); }
extern "C" void HAL_SD_TxCpltCallback(SD_HandleTypeDef*) { owner->writeCompleteFromISR(); }
extern "C" void HAL_SD_ErrorCallback(SD_HandleTypeDef*) { owner->errorFromISR(); }

void notifyDma() {
#ifdef BENCH_SD_ASYNC
    stm32f4_cdc_notify();
#else
    signaled = true;
#endif
}

// Called in foreground. PRIMASK closes the check-to-sleep race. SysTick
// wakes us at least once per millisecond for the driver's timeout check.
void waitDma(misc::Millis) {
    const auto saved = __get_PRIMASK();
    __disable_irq();
    if (!signaled) {
        const auto start = TIM2->CNT;
        __DSB();
        stm32f4_wfi();
        __ISB();
        bench_metrics.sleep_us = bench_metrics.sleep_us + (TIM2->CNT - start);
    }
    signaled = false;
    __set_PRIMASK(saved);
}
