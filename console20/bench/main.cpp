#include "service.hpp"
#ifdef BENCH_MSC
#include <io/readonly_fat.hpp>
#include <stm32f4/usb_composite.hpp>
#endif
#ifdef BENCH_SD
#include <stm32f4/sd.hpp>
static volatile uint32_t sd_probe[5];

static void configureSdio(SD_HandleTypeDef& sd) {
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_SDIO_CLK_ENABLE();
    GPIO_InitTypeDef pin{};
    pin.Mode = GPIO_MODE_AF_PP;
    pin.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    pin.Alternate = GPIO_AF12_SDIO;
    pin.Pull = GPIO_PULLUP;
    pin.Pin = GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11;
    HAL_GPIO_Init(GPIOC, &pin);
    pin.Pin = GPIO_PIN_2;
    HAL_GPIO_Init(GPIOD, &pin);
    pin.Pin = GPIO_PIN_12;
    pin.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOC, &pin);
    sd.Instance = SDIO;
    sd.Init.BusWide = SDIO_BUS_WIDE_1B;
    sd.Init.ClockDiv = 2; // 12 MHz, polling
}
#endif
// Freestanding image: virtual destructors reference both delete forms.
void operator delete(void*) noexcept {
    __builtin_trap();
}
void operator delete(void*, size_t) noexcept {
    __builtin_trap();
}
#ifdef MSC_TEST_APP
constexpr auto identity = "F407 FLASH bench synthetic v3.2-MSC";
#elif defined(BENCH_FLASH)
constexpr auto identity = "F407 FLASH bench synthetic v3.2";
#elif !defined(BENCH_SD)
constexpr auto identity = "F407 RAM bench synthetic v3.2";
#endif

extern "C" void run() {
#ifdef BENCH_SD
    SD_HandleTypeDef sd{};
    configureSdio(sd);
    stm32f4::sd::Device disk(sd, stm32f4::sd::WidthPolicy::Automatic);
    const auto status = disk.initialize(3000);
    sd_probe[0] = 1 + static_cast<uint32_t>(status);
    sd_probe[1] = disk.lastFailure().halError;
    sd_probe[2] = disk.lastFailure().flags;
    sd_probe[3] = sd.SdCard.LogBlockNbr;
    sd_probe[4] = static_cast<uint32_t>(disk.busWidth());
    using Usb = stm32f4::UsbComposite;
    Usb composite(disk, Usb::Access::ReadOnly);
    // No bound LUN means "medium not present". Keep the console available.
    const bool mounted = status == io::Status::Ok;
    const bool started = mounted ? composite.start() == io::Status::Ok : stm32f4_cdc_start();
    if (!started)
        __builtin_trap();
#elif defined(BENCH_MSC)
    static constexpr uint8_t text[] = "Hello from Embedded USB Composite!\r\n";
    io::block::ReadOnlyFat disk("EMBEDDED   ", 407);
    stm32f4::UsbComposite composite(disk);
    if (!disk.add("README  TXT", {text, sizeof(text) - 1}) ||
        disk.initialize(0) != io::Status::Ok || composite.start() != io::Status::Ok)
        __builtin_trap();
#endif
    BenchService service;
    for (;;) {
#ifdef BENCH_SD
        service.step(mounted ? "F407 SD read-only" : "F407 SD unavailable");
#else
        service.step(identity);
#endif
        bench_wait();
    }
}
