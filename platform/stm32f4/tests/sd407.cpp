// Link check only. No startup, physical card or working time base.
#include <stm32f4/sd.hpp>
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
    stm32f4::sd::Device device{*handle};
    auto result = device.initialize(2000);
    if (result == io::Status::Ok)
        result = device.read(0, *bytes, 500);
    device.deinitialize();
    return static_cast<int>(result);
}
