// Link check only. No startup, physical card or working time base.
#ifdef CHECK_DMA
#include <stm32f4/sd_dma.hpp>
#else
#include <stm32f4/sd.hpp>
#endif
std::uint32_t SystemCoreClock = 168000000;
extern "C" std::uint32_t HAL_GetTick() {
    return 0;
}
extern "C" void HAL_Delay(std::uint32_t) {
    __builtin_trap();
}
void operator delete(void*, std::size_t) noexcept {
    __builtin_trap();
}
void operator delete(void*) noexcept {
    __builtin_trap();
}

extern "C" int exerciseSd(SD_HandleTypeDef* handle, io::Bytes* bytes) {
#ifdef CHECK_DMA
    alignas(16) static std::uint8_t workspace[512];
    stm32f4::sd::Dma dma{workspace};
    stm32f4::sd::Device device{*handle, stm32f4::sd::WidthPolicy::Automatic, dma};
#else
    stm32f4::sd::Device device{*handle};
#endif
    auto result = device.initialize(2000);
    if (result == io::Status::Ok)
        result = device.read(0, *bytes, 500);
    device.deinitialize();
    return static_cast<int>(result);
}
