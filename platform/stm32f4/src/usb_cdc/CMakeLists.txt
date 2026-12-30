# Cube headers, HAL configuration and device defines come from the application.
add_library(stm32f4_usb_cdc STATIC EXCLUDE_FROM_ALL cdc.c usb_device.c usb_irq.c stream.cpp)
target_compile_features(stm32f4_usb_cdc PUBLIC cxx_std_20 PRIVATE c_std_11)
target_include_directories(stm32f4_usb_cdc PUBLIC ../../include ../../config/usb_cdc)
target_link_libraries(stm32f4_usb_cdc PUBLIC io20)

add_library(stm32f4_usb_composite STATIC EXCLUDE_FROM_ALL
    cdc.c usb_device.c usb_irq.c stream.cpp composite.cpp)
target_compile_features(stm32f4_usb_composite PUBLIC cxx_std_20 PRIVATE c_std_11)
target_include_directories(stm32f4_usb_composite PUBLIC ../../include ../../config/usb_cdc)
target_link_libraries(stm32f4_usb_composite PUBLIC io20 time20)
target_compile_definitions(stm32f4_usb_composite PUBLIC
    USE_USBD_COMPOSITE USBD_COMPOSITE_USE_IAD=1
    USBD_CMPSIT_ACTIVATE_CDC=1 USBD_CMPSIT_ACTIVATE_MSC=1
    USBD_MAX_SUPPORTED_CLASS=2 MSC_EPIN_ADDR=0x83 MSC_EPOUT_ADDR=3)
