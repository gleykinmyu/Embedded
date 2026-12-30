#include "bench.h"
#include "stm32f4xx_hal.h"
#include <stm32f4/usb_cdc.hpp>
#include <mbedtls/sha256.h>
#include <uECC.h>
#include "trial.h"
#include <cstring>

void operator delete(void*) noexcept {
    __builtin_trap();
}
void operator delete(void*, size_t) noexcept {
    __builtin_trap();
}

namespace {
static_assert(FrameSize <= 65536 && SignedSize == ImageSize + 512 && FrameSize == SignedSize + 64);
auto* const frame = reinterpret_cast<uint8_t*>(0x20000000);

bool verified() {
    uint8_t digest[32];
    return !std::memcmp(frame, expected_header, sizeof expected_header) &&
           mbedtls_sha256_ret(frame, SignedSize, digest, 0) == 0 &&
           uECC_verify(public_key, digest, sizeof digest, frame + SignedSize, uECC_secp256r1()) ==
               1;
}

[[noreturn]] void launch(bool watchdog) {
    HAL_Delay(50);
    NVIC_DisableIRQ(OTG_FS_IRQn);
    reinterpret_cast<USB_OTG_DeviceTypeDef*>(USB_OTG_FS_PERIPH_BASE + USB_OTG_DEVICE_BASE)->DCTL |=
        USB_OTG_DCTL_SDIS;
    HAL_Delay(350);
    if (watchdog) {
        // Negative trial. The stock RAM console never feeds the independent watchdog.
        RCC->CSR |= RCC_CSR_RMVF;
        IWDG->KR = 0xCCCC;
        IWDG->KR = 0x5555;
        IWDG->PR = IWDG_PR_PR_2; // LSI / 64
        IWDG->RLR = 3999;
        while (IWDG->SR) {
        }
        IWDG->KR = 0xAAAA;
    }
    __disable_irq();
    SysTick->CTRL = 0;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
    __HAL_RCC_USB_OTG_FS_FORCE_RESET();
    __DSB();
    __HAL_RCC_USB_OTG_FS_RELEASE_RESET();
    NVIC_ClearPendingIRQ(OTG_FS_IRQn);
    std::memmove(frame, frame + 512, ImageSize);
    __DSB();
    __ISB();
    // Fixed RAM image starts with its own stack and vector setup.
    reinterpret_cast<void (*)()>(0x20000001u)();
    __builtin_trap();
}
}

extern "C" void run() {
    stm32f4::UsbCdcStream usb;
    size_t used = 0;
    uint32_t last = 0;
    const char* reply = nullptr;
    bool launchPending = false, watchdog = false;
    for (;;) {
        if (stm32f4_cdc_service()) {
            bench_wait();
            continue;
        }
        if (usb.updateSession()) {
            used = 0;
            reply = nullptr;
            launchPending = false;
        }
        if (reply) {
            auto n = std::strlen(reply);
            auto result = usb.write({reinterpret_cast<const uint8_t*>(reply), n});
            if (result.value == n)
                reply = nullptr;
        } else if (launchPending) {
            if (usb.sync() == io::Status::Ok)
                launch(watchdog);
        } else if (used && HAL_GetTick() - last >= 2000) {
            used = 0;
            reply = "TIMEOUT\n";
        } else if (usb.readiness().readable) {
            if (!used) {
                uint8_t cmd;
                if (usb.read({&cmd, 1}).value) {
                    if (cmd == '?')
                        reply = "RAM-TRIAL 1\n";
                    else if (cmd == 'U' || cmd == 'W') {
                        watchdog = cmd == 'W';
                        used = 1;
                        last = HAL_GetTick();
                        reply = "READY\n";
                    }
                }
            } else {
                auto r = usb.read({frame + used - 1, FrameSize - (used - 1)});
                used += r.value;
                last = HAL_GetTick();
                if (used == FrameSize + 1) {
                    used = 0;
                    launchPending = verified();
                    reply = launchPending ? "VERIFIED\n" : "REJECTED\n";
                }
            }
            continue;
        }
        bench_wait();
    }
}
