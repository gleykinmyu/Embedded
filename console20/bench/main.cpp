#include "service.hpp"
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
    BenchService service;
    for (;;) {
        service.step(identity);
        bench_wait();
    }
}
