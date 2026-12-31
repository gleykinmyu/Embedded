#pragma once
#include <array>
#include <w25q16/block.hpp>
#include <stm32f4/spi.hpp>
#include <w25q16/w25q16.hpp>

struct NorBoard {
    using Pin = stm32f4::gpio::Pin;
    static constexpr Pin cs{GPIOA_BASE, 15, stm32f4::gpio::ActiveLow};
    SPI_HandleTypeDef bus{};
    stm32f4::SpiDevice spi{bus, cs};
    w25q16::Flash flash{
        spi,
        {[]() noexcept { return HAL_GetTick(); }, [](misc::Millis ms) noexcept { HAL_Delay(ms); }}};
    w25q16::Partition disk{flash, 0x140000, 384 * 1024, HAL_GetTick};
    io::Status init() {
        constexpr std::array pins{Pin{GPIOB_BASE, 3}, Pin{GPIOB_BASE, 4}, Pin{GPIOB_BASE, 5}};
        stm32f4::gpio::output(cs, false, GPIO_SPEED_FREQ_HIGH);
        stm32f4::gpio::init(
            pins, {0, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_SPEED_FREQ_VERY_HIGH, GPIO_AF5_SPI1});
        __HAL_RCC_SPI1_CLK_ENABLE();
        bus.Instance = SPI1;
        bus.Init.Mode = SPI_MODE_MASTER;
        bus.Init.Direction = SPI_DIRECTION_2LINES;
        bus.Init.DataSize = SPI_DATASIZE_8BIT;
        bus.Init.NSS = SPI_NSS_SOFT;
        bus.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;
        bus.Init.CRCPolynomial = 7;
        if (HAL_SPI_Init(&bus) != HAL_OK)
            return io::Status::IoError;
        return disk.initialize(100);
    }
    bool mount() {
        using io::Status;
        if (init() != Status::Ok)
            return false;
        uint8_t b[512];
        if (disk.read(0, b, 100) != Status::Ok)
            return false;
        // FatFs superfloppy created by the maintenance profile, 768 sectors.
        if (!memcmp(b + 3, "MSDOS5.0", 8) && b[11] == 0 && b[12] == 2 && b[19] == 0 && b[20] == 3 &&
            !memcmp(b + 54, "FAT     ", 8) && b[510] == 85 && b[511] == 170)
            return true;
        constexpr uint8_t geometry[]{0, 2, 8, 8, 0, 2, 128, 0, 0, 3, 248, 8, 0};
        if (!memcmp(b + 3, "EMB_LOG1", 8) && !memcmp(b + 11, geometry, sizeof geometry) &&
            b[510] == 85 && b[511] == 170)
            return true;
#ifdef BENCH_PROVISION_NOR
        for (unsigned i = 0; i < 768; i++)
            if (disk.read(i, b, 100) != Status::Ok ||
                !std::all_of(b, b + 512, [](auto v) { return v == 255; }))
                return false;
        // FAT12, 4 KiB aligned tables, root and clusters. Publish boot sector last.
        for (unsigned i = 8; i < 32; ++i) {
            memset(b, 0, sizeof b);
            if (i == 8 || i == 16) {
                b[0] = 248;
                b[1] = b[2] = 255;
            }
            if (i == 24) {
                memcpy(b, "LOGS       ", 11);
                b[11] = 8;
            }
            if (disk.write(i, b, 1000) != Status::Ok)
                return false;
        }
        memset(b, 0, sizeof b);
        b[0] = 235;
        b[1] = 60;
        b[2] = 144;
        memcpy(b + 3, "EMB_LOG1", 8);
        b[12] = 2;
        b[13] = 8;
        b[14] = 8;
        b[16] = 2;
        b[17] = 128;
        b[20] = 3;
        b[21] = 248;
        b[22] = 8;
        b[24] = 32;
        b[26] = 1;
        b[38] = 41;
        memcpy(b + 39, "F407LOGS       FAT12   ", 23);
        b[510] = 85;
        b[511] = 170;
        return disk.write(0, b, 1000) == Status::Ok;
#else
        return false;
#endif
    }
};
