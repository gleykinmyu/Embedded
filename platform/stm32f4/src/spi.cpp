#include <stm32f4/spi.hpp>
#include <algorithm>

namespace stm32f4 {
io::Status SpiDevice::doTransfer(Segments segments, misc::Millis ms) noexcept {
    using io::Status;
    if (!ms)
        return Status::Timeout;
    const auto start = HAL_GetTick();
    if (!spi_.Instance || spi_.State != HAL_SPI_STATE_READY || spi_.Lock != HAL_UNLOCKED)
        return Status::NotReady;
    const auto& cfg = spi_.Init;
    if (cfg.Mode != SPI_MODE_MASTER || cfg.Direction != SPI_DIRECTION_2LINES ||
        cfg.DataSize != SPI_DATASIZE_8BIT || cfg.NSS != SPI_NSS_SOFT ||
        cfg.CRCCalculation != SPI_CRCCALCULATION_DISABLE || cfg.TIMode != SPI_TIMODE_DISABLE)
        return Status::Unsupported;

    // Larger chunks reduce HAL calls at the cost of stack space.
    constexpr std::size_t scratchSize = 32;
    std::uint8_t scratch[scratchSize];
    if (HAL_GetTick() - start >= ms)
        return Status::Timeout;
    cs_.write(true);
    struct Release {
        gpio::Pin pin;
        ~Release() { pin.write(false); }
    } release{cs_};

    for (const auto& part : segments) {
        for (std::size_t pos = 0; pos < part.size();) {
            const auto n = std::min(part.size() - pos, sizeof scratch);
            auto* rx = part.isWrite() ? scratch : part.rx().data() + pos;
            if (part.isRead())
                std::fill_n(scratch, n, dummy_);
            const auto* tx = part.isRead() ? scratch : part.tx().data() + pos;
            const auto elapsed = HAL_GetTick() - start;
            if (elapsed >= ms)
                return Status::Timeout;
            const auto result =
                HAL_SPI_TransmitReceive(&spi_, tx, rx, static_cast<std::uint16_t>(n), ms - elapsed);
            if (result == HAL_BUSY)
                return Status::NotReady;
            spi_.pTxBuffPtr = nullptr;
            spi_.pRxBuffPtr = nullptr;
            if (result != HAL_OK) {
                // No DMA/IRQs in this backend. Require owner recovery before reuse.
                __HAL_SPI_DISABLE(&spi_);
                spi_.State = HAL_SPI_STATE_ERROR;
                return result == HAL_TIMEOUT ? Status::Timeout : Status::IoError;
            }
            pos += n;
        }
    }
    return HAL_GetTick() - start >= ms ? Status::Timeout : Status::Ok;
}
} // namespace stm32f4
