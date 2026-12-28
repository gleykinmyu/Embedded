cmake_minimum_required(VERSION 3.16)
project(EmbeddedArmChecks LANGUAGES C CXX)

# The default targets only check compile and link. They lack startup and vectors.
get_filename_component(root "../.." ABSOLUTE)
add_subdirectory("${root}" embedded EXCLUDE_FROM_ALL)

configure_file("${HAL}/Inc/stm32f4xx_hal_conf_template.h"
               stm32f4xx_hal_conf.h COPYONLY)
add_library(cube STATIC "${HAL}/Src/stm32f4xx_hal_gpio.c" "${HAL}/Src/stm32f4xx_hal_spi.c")
target_include_directories(cube SYSTEM PUBLIC
    "${CMAKE_CURRENT_BINARY_DIR}" "${HAL}/Inc" "${CMSIS_CORE}" "${CMSIS_DEVICE}")
target_compile_definitions(cube PUBLIC STM32F407xx USE_HAL_DRIVER)
target_link_libraries(stm32f4_io PUBLIC cube)

function(arm_check name source entry)
    add_executable(${name} "${root}/${source}")
    target_link_options(${name} PRIVATE -nostdlib
        "-Wl,-Ttext=0x08000000,-Tdata=0x20000000,--gc-sections,-e,${entry},--fatal-warnings")
endfunction()

arm_check(f407 platform/stm32f4/tests/f407.cpp exercise)
target_link_libraries(f407 PRIVATE stm32f4_io w25q16 c gcc)

set(port "${KERNEL}/portable/GCC/ARM_CM4F")
add_library(kernel STATIC "${KERNEL}/tasks.c" "${KERNEL}/queue.c"
    "${KERNEL}/list.c" "${port}/port.c")
target_include_directories(kernel PUBLIC "${root}/task20/tests" "${KERNEL}/include" "${port}")
target_compile_definitions(kernel PUBLIC STM32F407xx TASK20_FREERTOS)
arm_check(freertos task20/tests/probe.cpp main)
target_compile_definitions(freertos PRIVATE BOUND)
target_link_libraries(freertos PRIVATE task20 job20 kernel c gcc)
target_sources(freertos PRIVATE runtime.cpp)

stm32f4_sd_bound_init("${HAL}/Src/stm32f4xx_hal_sd.c")
target_sources(cube PRIVATE "${HAL}/Src/stm32f4xx_hal_dma.c"
    "${HAL}/Src/stm32f4xx_hal_sd.c" "${HAL}/Src/stm32f4xx_ll_sdmmc.c")
target_link_libraries(stm32f4_sd PUBLIC cube)
arm_check(sd407 platform/stm32f4/tests/sd407.cpp exerciseSd)
target_link_libraries(sd407 PRIVATE stm32f4_sd c gcc)
if(EMBEDDED_ETL_INCLUDE)
    arm_check(sd407_dma platform/stm32f4/tests/sd407.cpp exerciseSd)
    target_compile_definitions(sd407_dma PRIVATE CHECK_DMA)
    target_link_libraries(sd407_dma PRIVATE stm32f4_sd_dma stm32f4_sd cube c gcc)
endif()

# Optional RAM-only read test. Building never starts a debugger.
function(add_sd_probe name image)
    add_executable(${name} EXCLUDE_FROM_ALL sd-readonly/probe.cpp
        "${root}/io20/adapters/fatfs/diskio.cpp" "${root}/third_party/FatFs/ff.c")
    target_include_directories(${name} PRIVATE sd-readonly "${root}/io20/adapters/fatfs"
        "${root}/third_party/FatFs")
    target_link_libraries(${name} PRIVATE stm32f4_sd c gcc)
    target_link_options(${name} PRIVATE -nostdlib "-T${CMAKE_CURRENT_SOURCE_DIR}/sd-readonly/ram.ld"
        "-Wl,--gc-sections")
    set_property(TARGET ${name} APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/sd-readonly/ram.ld")
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${name}> ${CMAKE_CURRENT_BINARY_DIR}/${image}.bin)
endfunction()
add_sd_probe(sd_probe probe)
if(EMBEDDED_ETL_INCLUDE)
    add_sd_probe(sd_dma_probe probe_dma)
    target_compile_definitions(sd_dma_probe PRIVATE CHECK_DMA)
    target_link_libraries(sd_dma_probe PRIVATE stm32f4_sd_dma stm32f4_sd cube c gcc)
endif()
