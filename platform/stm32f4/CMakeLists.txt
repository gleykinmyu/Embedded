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

# Call in the directory that creates the Cube target. Redirect only the SD
# driver's CMD55 calls. The LL implementation must retain its original name.
function(stm32f4_sd_bound_init hal_sd_source)
    set_property(SOURCE "${hal_sd_source}" APPEND PROPERTY COMPILE_DEFINITIONS
        SDMMC_CmdAppCommand=embedded_sd_cmd55)
endfunction()
