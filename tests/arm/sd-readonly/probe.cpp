#include <stm32f4/sd.hpp>
#include "diskio.hpp"
#include <ff.h>
#include <array>
#include <cstring>
// Run only from SRAM after reset halt. HSI / 16 * 336 gives 168 MHz core and 48 MHz SDIO.
// Use the DWT instead of interrupts. Poll at least once per CYCCNT wrap (~25 s).
static_assert(_FS_READONLY && !_USE_MKFS);
uint32_t SystemCoreClock = 168000000;
static uint32_t ms, cycle;
extern "C" uint32_t HAL_GetTick() {
    const uint32_t now = DWT->CYCCNT;
    const uint32_t dt = (now - cycle) / 168000;
    cycle += dt * 168000;
    ms += dt;
    return ms;
}
extern "C" void HAL_Delay(uint32_t n) {
    auto t = HAL_GetTick();
    while (HAL_GetTick() - t <= n) {
    }
}
void operator delete(void*, std::size_t) noexcept {
    __builtin_trap();
}
void operator delete(void*) noexcept {
    __builtin_trap();
}
extern "C" uint32_t _begin, _end;
static volatile uint32_t* const logbuf = (volatile uint32_t*)0x2001c000;
#ifdef CHECK_DMA
static SD_HandleTypeDef handle;
#include "dma.hpp"
alignas(16) static uint8_t workspace[4096];
#endif
static uint8_t reference[4096], block[4097];
static void pins(bool enable) {
    GPIO_InitTypeDef p{};
    p.Pin = 0xf00;
    p.Mode = enable ? GPIO_MODE_AF_PP : GPIO_MODE_INPUT;
    p.Pull = GPIO_PULLUP;
    p.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    p.Alternate = GPIO_AF12_SDIO;
    HAL_GPIO_Init(GPIOC, &p);
    p.Pin = GPIO_PIN_2;
    HAL_GPIO_Init(GPIOD, &p);
    p.Pin = GPIO_PIN_12;
    p.Pull = enable ? GPIO_NOPULL : GPIO_PULLDOWN;
    HAL_GPIO_Init(GPIOC, &p);
}
extern "C" __attribute__((section(".entry"), noreturn)) void start() {
    __disable_irq();
    std::memset(&_begin, 0, (uintptr_t)&_end - (uintptr_t)&_begin);
    for (unsigned i = 0; i < 300; i++)
        logbuf[i] = 0;
    logbuf[0] = 1;
    logbuf[1] = DBGMCU->IDCODE;
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_VOS;
    FLASH->ACR = FLASH_ACR_LATENCY_5WS;
    RCC->PLLCFGR = 16u | (336u << 6) | (7u << 24);
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) {
    }
    RCC->CFGR = RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2 | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {
    }
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_SDIO_CLK_ENABLE();
    GPIO_InitTypeDef cd{};
    cd.Mode = GPIO_MODE_INPUT;
    cd.Pull = GPIO_PULLUP;
    cd.Pin = GPIO_PIN_3;
    HAL_GPIO_Init(GPIOD, &cd);
    pins(false);
    HAL_Delay(100);
    logbuf[2] = HAL_GPIO_ReadPin(GPIOD, GPIO_PIN_3);
    if (logbuf[2]) {
        logbuf[0] = 0xcdf0;
        for (;;)
            __NOP();
    }
    logbuf[0] = 2;
#ifdef CHECK_DMA
    auto& h = handle;
    h.Instance = SDIO;
    auto* vectors = reinterpret_cast<volatile uint32_t*>(0x2001d000);
    dmaVectors(vectors);
    SCB->VTOR = reinterpret_cast<uintptr_t>(vectors);
    __DSB();
    __ISB();
    Dma engine(workspace);
    if (!setupDma(engine))
        __builtin_trap();
    stm32f4::sd::Device card(h, stm32f4::sd::WidthPolicy::Configured, engine);
    __enable_irq();
#else
    SD_HandleTypeDef h{};
    h.Instance = SDIO;
    stm32f4::sd::Device card(h);
#endif
    const std::array table{io::fatfs::Disk{card, 500}};
    if (io::fatfs::bind(table) != io::Status::Ok)
        __builtin_trap();
    // Four width/clock combinations, then ten 1-bit warm starts at 24 MHz.
    // RAM report layout is described in README.md. No sector data is exported.
    bool have = false;
    for (unsigned mode = 0; mode < 14; mode++) {
        auto* r = logbuf + 8 + mode * 20;
        logbuf[0] = 10 + mode;
        pins(false);
        HAL_Delay(100);
        pins(true);
        __HAL_RCC_SDIO_FORCE_RESET();
        __HAL_RCC_SDIO_RELEASE_RESET();
        h.Init.BusWide = (mode < 4 && (mode & 1)) ? SDIO_BUS_WIDE_4B : SDIO_BUS_WIDE_1B;
        h.Init.ClockDiv = mode < 2 ? 10 : 0;
        auto t = HAL_GetTick();
        const auto status = card.initialize(2000);
        r[0] = (unsigned)status;
        r[1] = HAL_GetTick() - t;
        r[2] = h.SdCard.LogBlockNbr;
        r[3] = SDIO->CLKCR;
        r[4] = 0xff;
        r[8] = 0xff;
        if (status == io::Status::Ok) {
            t = HAL_GetTick();
            for (unsigned j = 0; j < 100; j++) {
                auto st = card.read(0, {block + 1, 4096}, 500);
                r[4] = (unsigned)st;
                if (st != io::Status::Ok)
                    break;
                if (!have) {
                    std::memcpy(reference, block + 1, 4096);
                    have = true;
                }
                if (std::memcmp(reference, block + 1, 4096)) {
                    r[6] = 1;
                    break;
                }
                r[5] = j + 1;
            }
            r[7] = HAL_GetTick() - t;
            if (r[5] == 100) {
                FATFS fs{};
                r[8] = f_mount(&fs, "0:", 1);
                r[9] = fs.fs_type;
                f_mount(nullptr, "0:", 0);
            }
        }
        const auto& err = card.lastFailure();
        if (card.state() == io::block::State::Fault) {
            r[10] = (unsigned)err.phase;
            r[11] = err.halError;
            r[12] = err.flags;
            r[13] = err.response;
            r[14] = err.elapsedMs;
            r[15] = err.pollingStatus;
        }
        card.deinitialize();
    }
    pins(false);
    for (auto& b : reference)
        static_cast<volatile uint8_t&>(b) = 0;
    for (auto& b : block)
        static_cast<volatile uint8_t&>(b) = 0;
    logbuf[0] = 0x600d;
    for (;;)
        __NOP();
}
