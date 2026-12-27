# STM32F407 cross-build checks

These targets check compilation and linking only. Neither image has a
startup file or vector table. **Do not flash them.**

| Target | What is linked |
| --- | --- |
| `f407` | [GPIO and SPI fixture](../../platform/stm32f4/tests/f407.cpp), W25Q16, STM32F4 HAL GPIO and SPI |
| `freertos` | [Task and job fixture](../../task20/tests/probe.cpp), FreeRTOS kernel and GCC Cortex-M4F port |

The [workflow](../../.github/workflows/host.yml) pins ETL, CMSIS Core,
the STM32F4 device headers, the HAL driver and FreeRTOS. To repeat the
build, use its `build/` checkout layout and run from the repository root
with CMake, Arm GNU C++20, newlib and the Arm C++ headers installed.

```sh
cmake -S tests/arm -B build/arm \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/tests/arm/toolchain.cmake" \
  -DEMBEDDED_ETL_INCLUDE="$PWD/build/etl/include" \
  -DCMSIS_CORE="$PWD/build/cmsis/CMSIS/Core/Include" \
  -DCMSIS_DEVICE="$PWD/build/device/Include" \
  -DHAL="$PWD/build/hal" -DKERNEL="$PWD/build/kernel"
cmake --build build/arm -j 2
arm-none-eabi-size build/arm/f407 build/arm/freertos
```

The HAL fixture copies the vendor configuration template to the build
directory. The FreeRTOS fixture uses [FreeRTOSConfig.h](../../task20/tests/FreeRTOSConfig.h)
and minimal termination hooks in [runtime.cpp](runtime.cpp). A board project
supplies its own startup, linker script, system clock, HAL configuration and
runtime. See [STM32F4 integration](../../platform/stm32f4/README.md).
