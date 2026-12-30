#include "bench.h"
#include <stm32f4.hpp>
#include "stm32f4xx_hal.h"
#include <stm32f4/usb_cdc.hpp>
#include <boot/channel.hpp>
#include <boot/single_slot.hpp>
#include <mbedtls/sha256.h>
#include <uECC.h>
#include "key.h"
#ifdef BENCH_MSC
#include "inbox.hpp"
#include <io/exchange_disk.hpp>
#include <new>
#endif
void operator delete(void*) noexcept {
    __builtin_trap();
}
void operator delete(void*, size_t) noexcept {
    __builtin_trap();
}
namespace {
using io::ConstBytes;
struct Auth {
    bool signature(ConstBytes b, ConstBytes sig) noexcept {
        uint8_t hash[32];
        return !mbedtls_sha256_ret(b.data(), b.size(), hash, 0) &&
               uECC_verify(public_key, hash, 32, sig.data(), uECC_secp256r1()) == 1;
    }
    bool digest(ConstBytes b, ConstBytes expected) noexcept {
        uint8_t hash[32];
        return !mbedtls_sha256_ret(b.data(), b.size(), hash, 0) &&
               !memcmp(hash, expected.data(), 32);
    }
};
class Flash {
    static constexpr unsigned meta = 0x08010000;
    static bool erase(unsigned sector, unsigned count) {
        FLASH_EraseInitTypeDef e{};
        e.TypeErase = FLASH_TYPEERASE_SECTORS;
        e.Sector = sector;
        e.NbSectors = count;
        e.VoltageRange = FLASH_VOLTAGE_RANGE_3;
        uint32_t error;
        if (HAL_FLASH_Unlock() != HAL_OK)
            return false;
        bool ok = HAL_FLASHEx_Erase(&e, &error) == HAL_OK;
        return HAL_FLASH_Lock() == HAL_OK && ok;
    }
    static bool program(unsigned start, size_t limit, size_t offset, ConstBytes data) {
        if (offset > limit || data.size() > limit - offset || HAL_FLASH_Unlock() != HAL_OK)
            return false;
        bool ok = true;
        // Same 2.7–3.6 V supply requirement as sector erase. Compact
        // accepts arbitrary offsets and the source need not be aligned.
        while (!data.empty()) {
            const auto address = start + offset;
            const bool word = !(address & 3u) && data.size() >= 4;
            const auto width = word ? 4u : 1u;
            uint32_t value = 0;
            memcpy(&value, data.data(), width);
            const auto type = word ? FLASH_TYPEPROGRAM_WORD : FLASH_TYPEPROGRAM_BYTE;
            if (HAL_FLASH_Program(type, address, value) != HAL_OK) {
                ok = false;
                break;
            }
            data = data.subspan(width);
            offset += width;
        }
        return HAL_FLASH_Lock() == HAL_OK && ok;
    }

public:
    static constexpr unsigned base = 0x08020000, board = 407;
#ifdef BENCH_MSC
    static constexpr unsigned capacity = 768 * 1024;
    struct Staging {
        static constexpr unsigned start = base + capacity, slots = 255;
        static uint32_t now() { return HAL_GetTick(); }
        static const uint8_t* at(unsigned i) {
            return reinterpret_cast<const uint8_t*>(start + 512 * (i + 1));
        }
        static bool prepare(unsigned) {
            const auto manifest = reinterpret_cast<const uint32_t*>(0x08010000);
            if (manifest[0] == 0x31544f42 && manifest[3] > capacity)
                return false;
            const auto first = reinterpret_cast<const uint32_t*>(start);
            constexpr uint32_t marker = 0x434d5346;
            if (*first == marker && !erase(11, 1))
                return false;
            for (unsigned i = 0; i < 32768; i++)
                if (first[i] != 0xffffffffu)
                    return false;
            return program(start, 512, 0, {reinterpret_cast<const uint8_t*>(&marker), 4});
        }
        static bool put(unsigned i, ConstBytes b) {
            return program(start, 131072, (i + 1) * 512, b);
        }
    };
#else
    static constexpr unsigned capacity = 896 * 1024;
#endif
    bool eraseMetadata() { return erase(4, 1); }
    bool eraseImage(size_t n) { return n && n <= capacity && erase(5, (n + 131071) / 131072); }
    bool writeImage(size_t off, ConstBytes b) { return program(base, capacity, off, b); }
    bool writeMetadata(size_t off, ConstBytes b) {
        return program(meta, boot::Manifest{}.size(), off, b);
    }
    bool metadata(boot::Manifest& m) {
        memcpy(m.data(), reinterpret_cast<const void*>(meta), m.size());
        return true;
    }
    ConstBytes image(size_t n) { return {reinterpret_cast<const uint8_t*>(base), n}; }
    bool executable(ConstBytes b) {
        auto pc = boot::word(b, 4);
        return boot::word(b, 0) == 0x20020000 && (pc & 1) && pc >= base + 8 && pc - base < b.size();
    }
};
#ifdef BENCH_MSC
using Disk = io::block::ExchangeDisk<Flash::Staging>;
alignas(Disk) uint8_t diskSpace[sizeof(Disk)];
Disk* disk;
// Only the atomic owner query is used from the MSC interrupt.
boot::UpdateManager<>* owner;
extern "C" bool updating() {
    return owner && owner->busy();
}
extern "C" int disk_start() {
    disk = new (diskSpace) Disk{};
    return disk->initialize(5000) == io::Status::Ok ? 0 : -1;
}
extern "C" int disk_read(uint32_t a, uint8_t* p, unsigned n) {
    return disk->read(a, {p, n * 512}, 0) == io::Status::Ok ? 0 : -1;
}
extern "C" int disk_write(uint32_t a, const uint8_t* p, unsigned n) {
    return disk->write(a, {p, n * 512}, 100) == io::Status::Ok ? 0 : -1;
}
extern "C" const uint8_t* sector(unsigned a) {
    return disk->sector(a);
}
#endif
using Uart = serial::BufferedPort<serial::Stm32F4, 256, 32>;
Uart* uart;
void startUart(Uart& port) {
    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_USART1_FORCE_RESET();
    __HAL_RCC_USART1_RELEASE_RESET();
    // PA9 TX, PA10 RX, AF7. Leave USB FS on PA11/12.
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~0xff0u) | 0x770u;
    GPIOA->PUPDR = (GPIOA->PUPDR & ~(3u << 20)) | (1u << 20);
    GPIOA->MODER = (GPIOA->MODER & ~(15u << 18)) | (10u << 18);
    uart = &port;
    if (port.open({.baud = 115200}) != io::Status::Ok)
        __builtin_trap();
    NVIC_SetPriority(USART1_IRQn, 4);
    NVIC_ClearPendingIRQ(USART1_IRQn);
    NVIC_EnableIRQ(USART1_IRQn);
}
[[noreturn]] void launch() {
    NVIC_DisableIRQ(USART1_IRQn);
    if (uart->close() != io::Status::Ok) {
        // A peer response may still be queued when the USB owner launches.
        __HAL_RCC_USART1_FORCE_RESET();
        __HAL_RCC_USART1_RELEASE_RESET();
    }
    NVIC_ClearPendingIRQ(USART1_IRQn);
    GPIOA->MODER = GPIOA->MODER & ~(15u << 18);
    GPIOA->PUPDR = GPIOA->PUPDR & ~(3u << 20);
    __HAL_RCC_USART1_CLK_DISABLE();
    NVIC_DisableIRQ(OTG_FS_IRQn);
    reinterpret_cast<USB_OTG_DeviceTypeDef*>(USB_OTG_FS_PERIPH_BASE + USB_OTG_DEVICE_BASE)->DCTL |=
        USB_OTG_DCTL_SDIS;
    HAL_Delay(350);
    __disable_irq();
    SysTick->CTRL = 0;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
    __HAL_RCC_USB_OTG_FS_FORCE_RESET();
    __DSB();
    __HAL_RCC_USB_OTG_FS_RELEASE_RESET();
    NVIC_ClearPendingIRQ(OTG_FS_IRQn);
    __asm volatile("ldr r0,=0x08020000\nldr sp,[r0]\nldr r1,[r0,#4]\nbx r1" ::: "memory");
    __builtin_unreachable();
}
}
extern "C" volatile bool uart_wake;
extern "C" void USART1_IRQHandler() {
    uart->irq();
    uart_wake = true;
}
extern "C" void run() {
    Flash flash;
    Auth auth;
    boot::SingleSlot slot(flash, auth);
    boot::UpdateManager<> manager(slot);
#ifdef BENCH_MSC
    NVIC_DisableIRQ(OTG_FS_IRQn);
    owner = &manager;
    NVIC_EnableIRQ(OTG_FS_IRQn);
#endif
    stm32f4::UsbCdcStream usb;
    serial::Stm32F4 hardware(*USART1, 48000000);
    Uart port(hardware);
    startUart(port);
    const auto start = HAL_GetTick();
    boot::CompactChannel<> cdc(manager, 1, usb);
    boot::CompactChannel<> vcp(manager, 2, port);
    bool autoBoot = true; // Verify once at the deadline, immediately before handoff.
    for (;;) {
        uart_wake = false;
        (void)stm32f4_cdc_take_notification();
        bool recovering = stm32f4_cdc_service();
        if (usb.updateSession())
            cdc.reset();
#ifdef BENCH_MSC
        if (frozen && !manager.busy()) {
            NVIC_DisableIRQ(OTG_FS_IRQn);
            if (inbox::install(manager) || slot.bootable())
                launch();
            NVIC_SystemReset();
        }
        if (dirty)
            autoBoot = false;
        constexpr unsigned window = 60000;
#else
        constexpr unsigned window = 5000;
#endif
        if (autoBoot && HAL_GetTick() - start >= window && !cdc.busy() && !vcp.busy()) {
            autoBoot = false;
            if (slot.bootable())
                launch();
        }
        bool work = false;
        if (!recovering)
            work = cdc.step(HAL_GetTick);
        // serial20 latches faults until acknowledged. Drop the damaged frame
        // and only the UART session, even when USB owns the update.
        if (port.takeErrors().result() != io::Status::Ok) {
            (void)port.discardRx();
            vcp.reset();
        }
        work |= vcp.step(HAL_GetTick);
        if (manager.owns(1) || manager.owns(2))
            autoBoot = false;
        if (cdc.handoffReady() || vcp.handoffReady())
            launch();
        // A disconnected owner cannot drain its ACK. Re-enter verified boot
        // after a bounded wait instead of accepting a second installation.
        if (cdc.handoffExpired(HAL_GetTick()) || vcp.handoffExpired(HAL_GetTick()))
            NVIC_SystemReset();
        if (!work)
            bench_wait();
    }
}
