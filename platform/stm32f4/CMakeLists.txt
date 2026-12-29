# The application supplies the device define, HAL configuration and Cube headers
# through a target linked to stm32f4_io. No vendor sources are bundled.
add_library(stm32f4_io STATIC EXCLUDE_FROM_ALL src/gpio.cpp src/spi.cpp)
target_compile_features(stm32f4_io PUBLIC cxx_std_20)
target_include_directories(stm32f4_io PUBLIC include)
target_link_libraries(stm32f4_io PUBLIC io20)

# SD is opt-in so GPIO/SPI users can omit HAL_SD_MODULE_ENABLED.
add_library(stm32f4_sd STATIC EXCLUDE_FROM_ALL src/sd.cpp)
target_compile_features(stm32f4_sd PUBLIC cxx_std_20)
target_include_directories(stm32f4_sd PUBLIC include)
target_link_libraries(stm32f4_sd PUBLIC io20)

# Optional DMA path. Only this target needs ETL and the Cube DMA module.
add_library(stm32f4_sd_dma STATIC EXCLUDE_FROM_ALL src/sd_dma.cpp)
target_link_libraries(stm32f4_sd_dma PUBLIC stm32f4_sd)
if(EMBEDDED_ETL_INCLUDE)
    target_include_directories(stm32f4_sd_dma SYSTEM PUBLIC "${EMBEDDED_ETL_INCLUDE}")
endif()

# Call in the directory that creates the Cube target. Redirect only the SD
# driver's CMD55 calls. The LL implementation must retain its original name.
function(stm32f4_sd_bound_init hal_sd_source)
    set_property(SOURCE "${hal_sd_source}" APPEND PROPERTY COMPILE_DEFINITIONS
        SDMMC_CmdAppCommand=embedded_sd_cmd55)
endfunction()

# The optional Cube bridge uses C as well as C++. Keep C++-only projects working.
if(CMAKE_C_COMPILER_LOADED)
    add_subdirectory(src/usb_cdc)
endif()
add_library(stm32f4_usart INTERFACE)
target_include_directories(stm32f4_usart INTERFACE include)
target_link_libraries(stm32f4_usart INTERFACE io20)
