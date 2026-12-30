# Stage the pinned upstream TinyUSB src/ directory alongside this file.
idf_component_register(
    SRCS src/tusb.c src/common/tusb_fifo.c src/device/usbd.c src/device/usbd_control.c
         src/class/cdc/cdc_device.c src/class/msc/msc_device.c
         src/portable/synopsys/dwc2/dwc2_common.c src/portable/synopsys/dwc2/dcd_dwc2.c
    INCLUDE_DIRS "." src
    REQUIRES usb esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error=deprecated-declarations)
