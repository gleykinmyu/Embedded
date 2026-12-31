#include "service.hpp"
#ifdef BENCH_MSC
#include <io/readonly_fat.hpp>
#include <stm32f4/usb_composite.hpp>
#endif
#ifdef BENCH_SD
#include <stm32f4/sd.hpp>
#ifdef BENCH_SD_DMA
#include <stm32f4/sd_dma.hpp>
void configureDma(SD_HandleTypeDef&, stm32f4::sd::Dma&);
void waitDma(misc::Millis);
void notifyDma();
#endif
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
#ifdef BENCH_RAM_DISK
    sd.Init.ClockDiv = 6; // 6 MHz, single data line
#else
    sd.Init.ClockDiv = 2; // 12 MHz
#endif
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
#elif defined(BENCH_FLASH) && !defined(BENCH_SD)
constexpr auto identity = "F407 FLASH bench synthetic v3.2";
#elif !defined(BENCH_SD)
constexpr auto identity = "F407 RAM bench synthetic v3.2";
#endif

#ifdef BENCH_NOR
#include "nor_board.hpp"
#ifdef BENCH_RAM_DISK
#include "ram_volume.hpp"
#endif
#endif
extern "C" void run() {
#ifdef BENCH_NOR
    NorBoard nor;
    const bool logsReady = nor.mount();
#endif
#ifdef BENCH_SD
    SD_HandleTypeDef sd{};
    configureSdio(sd);
#ifdef BENCH_SD_DMA
    using Dma = stm32f4::sd::Dma;
#ifdef BENCH_SD_ASYNC
    alignas(16) static uint8_t workspace[MSC_MEDIA_PACKET];
#else
    alignas(16) static uint8_t workspace[512];
#endif
    Dma dma(workspace, Dma::Wait::create<&waitDma>(), Dma::Notify::create<&notifyDma>());
#ifdef BENCH_RAM_DISK
    stm32f4::sd::Device disk(sd, stm32f4::sd::WidthPolicy::Configured, dma);
#else
    stm32f4::sd::Device disk(sd, stm32f4::sd::WidthPolicy::Automatic, dma);
#endif
#else
    stm32f4::sd::Device disk(sd, stm32f4::sd::WidthPolicy::Automatic);
#endif
    auto status = disk.initialize(3000);
#ifdef BENCH_RAM_DISK
    if (status != io::Status::Ok) {
        disk.deinitialize();
        HAL_Delay(50);
        status = disk.initialize(3000);
    }
#endif
    sd_probe[0] = 1 + static_cast<uint32_t>(status);
    sd_probe[1] = disk.lastFailure().halError;
    sd_probe[2] = disk.lastFailure().flags;
    sd_probe[3] = sd.SdCard.LogBlockNbr;
    sd_probe[4] = static_cast<uint32_t>(disk.busWidth());
    using Usb = stm32f4::UsbComposite;
#ifdef BENCH_SD_DMA
    if (status == io::Status::Ok)
        configureDma(sd, dma);
#endif
#ifdef BENCH_SD_WRITE
    constexpr auto access = Usb::Access::Native;
    constexpr auto product = "F407 SD writable";
#else
    constexpr auto access = Usb::Access::ReadOnly;
    constexpr auto product = "F407 SD read-only";
#endif
#ifdef BENCH_SD_ASYNC
    struct Backend {
        Dma& dma;
        stm32f4::sd::Device& disk;
#ifdef BENCH_RAM_DISK
        SD_HandleTypeDef& card;
        uint32_t address{};
        io::Bytes data{};
        bool retry{};
        bool recover() {
            retry = false;
            auto count = card.SdCard.LogBlockNbr;
            uint32_t cid[4];
            memcpy(cid, card.CID, sizeof cid);
            disk.deinitialize();
            if (disk.initialize(1000) != io::Status::Ok)
                return false;
            if (count != card.SdCard.LogBlockNbr || memcmp(cid, card.CID, sizeof cid)) {
                disk.deinitialize();
                return false;
            }
            return dma.begin(disk, false, address, data, 500) == io::Status::Ok;
        }
    } backend{dma, disk, sd};
#else
    } backend{dma, disk};
#endif
    Usb composite(
        disk, access,
        Usb::Async{&backend,
                   [](void* context, bool write, uint32_t address, io::Bytes data) noexcept {
                       auto& b = *static_cast<Backend*>(context);
#ifdef BENCH_RAM_DISK
                       b.retry = !write;
                       b.address = address;
                       b.data = data;
                       auto result = b.dma.begin(b.disk, write, address, data, 500);
                       if (result != io::Status::Ok && b.retry &&
                           b.disk.state() == io::block::State::Fault && b.recover())
                           return io::Status::Ok;
                       return result;
#else
                       return b.dma.begin(b.disk, write, address, data, 250);
#endif
                   },
                   [](void* context, bool discard) noexcept {
                       auto& b = *static_cast<Backend*>(context);
                       auto result = b.dma.poll(discard);
#ifdef BENCH_RAM_DISK
                       if (!discard && b.retry && result != io::Status::WouldBlock &&
                           result != io::Status::Ok && b.disk.state() == io::block::State::Fault &&
                           b.recover())
                           return io::Status::WouldBlock;
#endif
                       return result;
                   }});
#else
    Usb composite(disk, access);
#endif
    // No bound LUN means "medium not present". Keep the console available.
    const bool mounted = status == io::Status::Ok;
#ifdef BENCH_NOR
    Usb logs(nor.disk, access);
#ifdef BENCH_RAM_DISK
#ifdef BENCH_DISK_SERVICE
    static uint8_t memory[80 * 1024]{};
    io::block::RamDisk ram(memory);
#else
    auto ram = makeRamVolume();
#endif
    if (ram.initialize(0) != io::Status::Ok)
        __builtin_trap();
    Usb temp(ram, access);
#ifdef BENCH_DISK_SERVICE
    const io::fatfs::Disk drives[] = {{disk, 2000}, {nor.disk, 2000, 8}, {ram, 100}};
    io::fs::FatVolume sdVolume(0), flashVolume(1), ramVolume(2);
    static uint8_t work[4096];
    if (io::fatfs::bind(drives) != io::Status::Ok ||
        ramVolume.format({io::fs::FormatOptions::Type::Auto, "RAMDISK"}, work) !=
            io::fs::Status::Ok)
        __builtin_trap();
    auto released = [](void* context) noexcept {
        return static_cast<Usb*>(context)->event() == Usb::Event::Ejected;
    };
    auto publish = [](void* ctx) noexcept { return static_cast<Usb*>(ctx)->reinsert(); };
    const storage::Target targets[] = {
        {"sd", "SDCARD", sdVolume, released, &composite, true, publish},
        {"flash", "LOGS", flashVolume, released, &logs, false, publish},
        {"ram", "RAMDISK", ramVolume, released, &temp, false, publish}};
    storage::Commands commands(targets, drives, work);
    diskCommands = &commands;
#endif
    const bool started =
        (mounted     ? (logsReady ? composite.start(&logs, &temp) : composite.start(&temp))
         : logsReady ? logs.start(&temp)
                     : temp.start()) == io::Status::Ok;
#else
    const bool started = mounted ? composite.start(logsReady ? &logs : nullptr) == io::Status::Ok
                         : logsReady ? logs.start() == io::Status::Ok
                                     : stm32f4_cdc_start();
#endif
#else
    const bool started = mounted ? composite.start() == io::Status::Ok : stm32f4_cdc_start();
#endif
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
        service.step(mounted ? product : "F407 SD unavailable");
#else
        service.step(identity);
#endif
        bench_wait();
    }
}
