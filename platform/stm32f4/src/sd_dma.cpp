#include <stm32f4/sd_dma.hpp>
#include <cstring>

namespace stm32f4::sd {
using io::Status;
namespace {
constexpr std::size_t sector = 512;

bool valid(const SD_HandleTypeDef& h, io::Bytes buffer) {
    const auto base = reinterpret_cast<std::uintptr_t>(buffer.data());
    // F407 SRAM1 + SRAM2. CCM and external memories are not DMA workspaces.
    if ((base & 15u) || base < 0x20000000u || base >= 0x20020000u ||
        buffer.size() > 0x20020000u - base || buffer.empty() || buffer.size() % sector)
        return false;
    auto stream = [&](const DMA_HandleTypeDef* d, DMA_Stream_TypeDef* instance,
                      uint32_t direction) {
        return d && d->Parent == &h && d->Instance == instance && d->Init.Direction == direction &&
               d->Init.Channel == DMA_CHANNEL_4 &&
               d->Init.PeriphDataAlignment == DMA_PDATAALIGN_WORD &&
               d->Init.MemDataAlignment == DMA_MDATAALIGN_WORD &&
               d->Init.MemInc == DMA_MINC_ENABLE && d->Init.PeriphInc == DMA_PINC_DISABLE &&
               d->Init.Mode == DMA_PFCTRL && d->Init.FIFOMode == DMA_FIFOMODE_ENABLE &&
               d->Init.FIFOThreshold == DMA_FIFO_THRESHOLD_FULL &&
               d->Init.MemBurst == DMA_MBURST_INC4 && d->Init.PeriphBurst == DMA_PBURST_INC4 &&
               d->State == HAL_DMA_STATE_READY && !(d->Instance->CR & DMA_SxCR_EN);
    };
    return (stream(h.hdmarx, DMA2_Stream3, DMA_PERIPH_TO_MEMORY) &&
            stream(h.hdmatx, DMA2_Stream6, DMA_MEMORY_TO_PERIPH)) ||
           (stream(h.hdmarx, DMA2_Stream6, DMA_PERIPH_TO_MEMORY) &&
            stream(h.hdmatx, DMA2_Stream3, DMA_MEMORY_TO_PERIPH));
}

// Exclusive streams. No stale IRQ may escape into the next transaction.
// A stuck stream keeps its private buffer and requires board-level recovery.
void stop(SD_HandleTypeDef& h, DMA_HandleTypeDef& stream) {
    NVIC_DisableIRQ(SDIO_IRQn);
    NVIC_DisableIRQ(DMA2_Stream3_IRQn);
    NVIC_DisableIRQ(DMA2_Stream6_IRQn);
    __DSB();
    h.Instance->MASK = 0;
    h.Instance->DCTRL = 0;
    if (stream.State == HAL_DMA_STATE_BUSY)
        (void)HAL_DMA_Abort(&stream);
    __HAL_DMA_DISABLE(&stream);
    const bool rearmed = !(stream.Instance->CR & DMA_SxCR_EN) &&
                         HAL_DMA_DeInit(&stream) == HAL_OK && HAL_DMA_Init(&stream) == HAL_OK;
    h.Instance->ICR = SDIO_STATIC_FLAGS;
    __DSB();
    NVIC_ClearPendingIRQ(SDIO_IRQn);
    NVIC_ClearPendingIRQ(DMA2_Stream3_IRQn);
    NVIC_ClearPendingIRQ(DMA2_Stream6_IRQn);
    if (rearmed) {
        NVIC_EnableIRQ(DMA2_Stream3_IRQn);
        NVIC_EnableIRQ(DMA2_Stream6_IRQn);
        NVIC_EnableIRQ(SDIO_IRQn);
    }
}
} // namespace

Device::Device(SD_HandleTypeDef& h, WidthPolicy policy, Dma& dma) noexcept
    : dma_(&dma), runDma_(&Dma::run), handle_(h), policy_(policy) {
}

void Dma::complete(Stage expected) noexcept {
    if (stage_.compare_exchange_strong(expected, Stage::Complete) && notify_)
        notify_();
}
void Dma::readCompleteFromISR() noexcept {
    complete(Stage::Reading);
}
void Dma::writeCompleteFromISR() noexcept {
    complete(Stage::Writing);
}
void Dma::errorFromISR() noexcept {
    auto s = stage_.load();
    while (s != Stage::Idle && s != Stage::Failed) {
        if (stage_.compare_exchange_weak(s, Stage::Failed)) {
            if (notify_)
                notify_();
            return;
        }
    }
}

Status Dma::run(Device& owner, Device::Operation& op, std::uint8_t* bytes) noexcept {
    auto& d = *owner.dma_;
    auto& h = owner.handle_;
    if (!valid(h, d.buffer_) || bool(d.wait_) != bool(d.notify_))
        return owner.fail(op, Status::InvalidArgument);
    const auto p = reinterpret_cast<std::uintptr_t>(bytes);
    const auto b = reinterpret_cast<std::uintptr_t>(d.buffer_.data());
    if (p < b + d.buffer_.size() && b < p + op.count * sector)
        return Status::InvalidArgument;
    const bool read = op.phase == Phase::Read;
    auto& stream = *(read ? h.hdmarx : h.hdmatx);
    auto remaining = op.count;
    const bool direct = d.stuck_ && !(p & 15u) && p >= 0x20000000u && p < 0x20020000u &&
                        remaining <= (0x20020000u - p) / sector;
    const auto capacity = direct ? remaining : static_cast<uint32_t>(d.buffer_.size() / sector);
    while (remaining) {
        op.count = remaining < capacity ? remaining : capacity;
        auto n = op.count * sector;
        auto* data = direct ? bytes : d.buffer_.data();
        if (!read && !direct)
            std::memcpy(data, bytes, n);
        if (!op.remaining())
            return owner.fail(op, Status::Timeout);
        d.stage_.store(read ? Stage::Reading : Stage::Writing);
        __DMB();
        const auto rc = read ? HAL_SD_ReadBlocks_DMA(&h, data, op.first, op.count)
                             : HAL_SD_WriteBlocks_DMA(&h, data, op.first, op.count);
        const auto pending = read ? Stage::Reading : Stage::Writing;
        while (rc == HAL_OK && d.stage_.load() == pending) {
            const auto left = op.remaining();
            if (!left)
                break;
            if (d.wait_)
                d.wait_(left);
        }
        const auto final = d.stage_.exchange(Stage::Idle);
        __DMB();
        if (rc != HAL_OK || final != Stage::Complete || h.ErrorCode ||
            (stream.Instance->CR & DMA_SxCR_EN)) {
            const auto error = rc == HAL_OK && final == pending ? Status::Timeout
                                                                : Device::classify(rc, h.ErrorCode);
            const auto flags = h.Instance->STA;
            stop(h, stream);
            __DSB();
            if (direct && (stream.Instance->CR & DMA_SxCR_EN)) {
                d.stuck_();
                __builtin_trap();
            }
            const auto status = owner.fail(op, error);
            owner.failure_.flags |= flags;
            return status;
        }
        // RX DMA can finish before the SDIO DATAEND IRQ. Cube leaves the
        // mask enabled, which can consume the next polling command's flags.
        h.Instance->MASK = 0;
        h.Instance->ICR = SDIO_STATIC_DATA_FLAGS;
        __DSB();
        NVIC_ClearPendingIRQ(SDIO_IRQn);
        const auto status = owner.waitReady(op, read ? nullptr : d.pause_);
        if (status != Status::Ok)
            return status;
        if (read && !direct)
            std::memcpy(bytes, data, n);
        bytes += n;
        remaining -= op.count;
        op.first += op.count;
    }
    return Status::Ok;
}
} // namespace stm32f4::sd
