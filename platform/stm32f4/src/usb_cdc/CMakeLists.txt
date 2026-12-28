# Cube headers, HAL configuration and device defines come from the application.
add_library(stm32f4_usb_cdc STATIC EXCLUDE_FROM_ALL cdc.c usb_device.c usb_irq.c stream.cpp)
target_compile_features(stm32f4_usb_cdc PUBLIC cxx_std_20 PRIVATE c_std_11)
target_include_directories(stm32f4_usb_cdc PUBLIC ../../include ../../config/usb_cdc)
target_link_libraries(stm32f4_usb_cdc PUBLIC io20)
