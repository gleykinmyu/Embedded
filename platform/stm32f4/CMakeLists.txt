# The application supplies the device define, HAL configuration and Cube headers
# through a target linked to stm32f4_io. No vendor sources are bundled.
add_library(stm32f4_io STATIC EXCLUDE_FROM_ALL src/gpio.cpp src/spi.cpp)
target_compile_features(stm32f4_io PUBLIC cxx_std_20)
target_include_directories(stm32f4_io PUBLIC include)
target_link_libraries(stm32f4_io PUBLIC io20)
