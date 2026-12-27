#pragma once
#include <stm32f4/gpio.hpp>
#include <io/spi.hpp>

namespace stm32f4 {
// Single task owns the configured peripheral. CS is a logical select signal.
class SpiDevice final : public io::ISpiDevice {
    SPI_HandleTypeDef& spi_;
    gpio::Pin cs_;
    std::uint8_t dummy_;
    io::Status doTransfer(Segments, misc::Millis) noexcept override;

public:
    SpiDevice(SPI_HandleTypeDef& spi, gpio::Pin cs, std::uint8_t dummy = 0xff) noexcept
        : spi_(spi), cs_(cs), dummy_(dummy) {}
};
} // namespace stm32f4
