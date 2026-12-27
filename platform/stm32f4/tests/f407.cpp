// Emulator fixture only. No startup code. Never flash this image.
#include <array>
#include <stm32f4/spi.hpp>
#include <w25q16/w25q16.hpp>

namespace gpio = stm32f4::gpio;
constexpr gpio::Pin selectFlash{GPIOA_BASE, 15, gpio::ActiveLow};
constexpr std::array lines{gpio::Pin{GPIOB_BASE, 3}, gpio::Pin{GPIOB_BASE, 4},
                           gpio::Pin{GPIOB_BASE, 5}};
constexpr GPIO_InitTypeDef spiPins{0, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_SPEED_FREQ_VERY_HIGH,
                                   GPIO_AF6_SPI3};

std::uint32_t SystemCoreClock;
extern "C" std::uint32_t HAL_GetTick() {
    return *reinterpret_cast<volatile std::uint32_t*>(0x40000024u);
}
void operator delete(void*, std::size_t) noexcept {
    __builtin_trap();
}
void operator delete(void*) noexcept {
    __builtin_trap();
}

extern "C" int exercise(unsigned stall) {
    SystemCoreClock = 168000000;
    gpio::output(selectFlash, false, GPIO_SPEED_FREQ_HIGH);
    gpio::init(lines, spiPins);
    __HAL_RCC_SPI3_CLK_ENABLE();
    SPI_HandleTypeDef spi{};
    spi.Instance = SPI3;
    spi.Init.Mode = SPI_MODE_MASTER;
    spi.Init.Direction = SPI_DIRECTION_2LINES;
    spi.Init.DataSize = SPI_DATASIZE_8BIT;
    spi.Init.CLKPolarity = SPI_POLARITY_LOW;
    spi.Init.CLKPhase = SPI_PHASE_1EDGE;
    spi.Init.NSS = SPI_NSS_SOFT;
    spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;
    spi.Init.FirstBit = SPI_FIRSTBIT_MSB;
    spi.Init.TIMode = SPI_TIMODE_DISABLE;
    spi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    spi.Init.CRCPolynomial = 7;
    if (HAL_SPI_Init(&spi) != HAL_OK)
        return 1;
    stm32f4::SpiDevice device(spi, selectFlash);
    w25q16::Flash flash(device, {[]() noexcept { return HAL_GetTick(); },
                                 [](misc::Millis) noexcept { __builtin_trap(); }});
    using io::Status;
    std::uint8_t data[70]{};
    if (device.read(data, 0) != Status::Timeout)
        return 2;
    auto s = flash.probe(20);
    if (stall) {
        if (s != Status::Timeout || spi.State != HAL_SPI_STATE_ERROR)
            return 3;
        if (device.read(data, 10) != Status::NotReady)
            return 4;
    } else {
        if (s != Status::Ok)
            return 5;
        if (flash.read(0x123000, data, 50) != Status::Ok)
            return 6;
        for (unsigned i = 0; i < sizeof data; ++i)
            if (data[i] != i)
                return 7;
        if (device.exchange(data, 20) != Status::Ok)
            return 8;
        for (unsigned i = 0; i < sizeof data; ++i)
            if (data[i] != (i ^ 0x55))
                return 9;
    }
    if (spi.pTxBuffPtr || spi.pRxBuffPtr)
        return 10;
    return 0;
}
