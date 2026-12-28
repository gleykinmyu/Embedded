#include "bench.h"
#include "stm32f4xx_hal.h"
#include <stm32f4/usb_cdc.hpp>
#include <boot/loader.hpp>
#include <mbedtls/sha256.h>
#include <uECC.h>
#include "key.h"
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
        for (auto byte : data)
            if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_BYTE, start + offset++, byte) != HAL_OK) {
                ok = false;
                break;
            }
        return HAL_FLASH_Lock() == HAL_OK && ok;
    }

public:
    static constexpr unsigned base = 0x08020000, capacity = 896 * 1024, board = 407;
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
[[noreturn]] void launch() {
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
extern "C" void run() {
    Flash flash;
    Auth auth;
    boot::SingleSlot slot(flash, auth);
    boot::Loader loader(slot);
    stm32f4::CdcStream usb;
    uint32_t last = HAL_GetTick();
    bool autoBoot = loader.bootable(), receiving = false;
    const char* reply = nullptr;
    for (;;) {
        if (autoBoot && HAL_GetTick() - last >= 5000)
            launch();
        if (stm32f4_cdc_service()) {
            bench_wait();
            continue;
        }
        if (usb.updateSession()) {
            loader.reset();
            receiving = false;
            reply = nullptr;
        }
        if (receiving && HAL_GetTick() - last >= 15000) {
            loader.reset();
            receiving = false;
            reply = "TIMEOUT\n";
        }
        if (reply) {
            auto n = strlen(reply);
            if (usb.write({reinterpret_cast<const uint8_t*>(reply), n}).value == n)
                reply = nullptr;
        } else if (usb.readiness().readable) {
            if (!receiving) {
                uint8_t cmd;
                if (usb.read({&cmd, 1}).value) {
                    if (cmd == 'U') {
                        autoBoot = false;
                        loader.reset();
                        receiving = true;
                        last = HAL_GetTick();
                        reply = "HEADER\n";
                    }
                    if (cmd == 'G' && loader.bootable())
                        launch();
                }
            } else {
                auto before = loader.phase();
                auto status = loader.poll(usb);
                if (status == io::Status::Ok)
                    last = HAL_GetTick();
                if (loader.phase() == boot::Phase::Failed) {
                    reply = "ERROR\n";
                    receiving = false;
                } else if (loader.phase() == boot::Phase::Complete) {
                    reply = "OK\n";
                    receiving = false;
                } else if (before != loader.phase())
                    reply = "DATA\n";
            }
            continue;
        }
        bench_wait();
    }
}
