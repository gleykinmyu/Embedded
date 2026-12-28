#pragma once
// Dedicated SRAM probe only. The application owns the IRQ vectors.
#include <stm32f4/sd_dma.hpp>
using stm32f4::sd::Dma;
static DMA_HandleTypeDef rx, tx;
static Dma* dma;
static void sdIrq() {
    HAL_SD_IRQHandler(&handle);
}
static void rxIrq() {
    HAL_DMA_IRQHandler(&rx);
}
static void txIrq() {
    HAL_DMA_IRQHandler(&tx);
}
extern "C" void HAL_SD_RxCpltCallback(SD_HandleTypeDef* h) {
    if (h == &handle) {
        dma->readCompleteFromISR();
    }
}
extern "C" void HAL_SD_TxCpltCallback(SD_HandleTypeDef* h) {
    if (h == &handle) {
        dma->writeCompleteFromISR();
    }
}
extern "C" void HAL_SD_ErrorCallback(SD_HandleTypeDef* h) {
    if (h == &handle)
        dma->errorFromISR();
}
extern "C" void HAL_SD_AbortCallback(SD_HandleTypeDef* h) {
    if (h == &handle)
        dma->errorFromISR();
}
static bool setupDma(Dma& engine) {
    dma = &engine;
    __HAL_RCC_DMA2_CLK_ENABLE();
    for (auto* stream : {&rx, &tx}) {
        stream->Instance = stream == &rx ? DMA2_Stream3 : DMA2_Stream6;
        stream->Init.Channel = DMA_CHANNEL_4;
        stream->Init.Direction = stream == &rx ? DMA_PERIPH_TO_MEMORY : DMA_MEMORY_TO_PERIPH;
        stream->Init.PeriphInc = DMA_PINC_DISABLE;
        stream->Init.MemInc = DMA_MINC_ENABLE;
        stream->Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
        stream->Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
        stream->Init.Mode = DMA_PFCTRL;
        stream->Init.Priority = DMA_PRIORITY_VERY_HIGH;
        stream->Init.FIFOMode = DMA_FIFOMODE_ENABLE;
        stream->Init.FIFOThreshold = DMA_FIFO_THRESHOLD_FULL;
        stream->Init.MemBurst = DMA_MBURST_INC4;
        stream->Init.PeriphBurst = DMA_PBURST_INC4;
        if (HAL_DMA_Init(stream) != HAL_OK)
            return false;
    }
    __HAL_LINKDMA(&handle, hdmarx, rx);
    __HAL_LINKDMA(&handle, hdmatx, tx);
    for (auto irq : {DMA2_Stream3_IRQn, DMA2_Stream6_IRQn, SDIO_IRQn}) {
        NVIC_SetPriority(irq, 6);
        NVIC_ClearPendingIRQ(irq);
        NVIC_EnableIRQ(irq);
    }
    return true;
}
static void dmaVectors(volatile uint32_t* vectors) {
    vectors[16 + SDIO_IRQn] = (uintptr_t)sdIrq;
    vectors[16 + DMA2_Stream3_IRQn] = (uintptr_t)rxIrq;
    vectors[16 + DMA2_Stream6_IRQn] = (uintptr_t)txIrq;
}
