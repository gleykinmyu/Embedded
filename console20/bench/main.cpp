#include "service.hpp"
#ifdef BENCH_MSC
#include <io/readonly_fat.hpp>
#include <stm32f4/usb_composite.hpp>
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
#else
constexpr auto identity = "F407 RAM bench synthetic v3.2";
#endif

extern "C" void run() {
#ifdef BENCH_MSC
    static constexpr uint8_t text[] = "Hello from Embedded USB Composite!\r\n";
    io::block::ReadOnlyFat disk("EMBEDDED   ", 407);
    stm32f4::UsbComposite composite(disk);
    if (!disk.add("README  TXT", {text, sizeof(text) - 1}) ||
        disk.initialize(0) != io::Status::Ok || composite.start() != io::Status::Ok)
        __builtin_trap();
#endif
    BenchService service;
    for (;;) {
        service.step(identity);
        bench_wait();
    }
}
