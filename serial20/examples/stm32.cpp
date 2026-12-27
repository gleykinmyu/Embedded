#include "stm32f4.hpp"
namespace {
serial::Stm32F4 usart(*USART2, 16000000);
serial::BufferedPort<serial::Stm32F4, 512, 512, serial::Diagnostics> display(usart);
} // namespace
extern "C" void USART2_IRQHandler() {
    display.irq();
}
// Board code configures the peripheral clock (16 MHz APB1) and AF7 pins first.
io::Status startDisplay() {
    auto status = display.open({.baud = 250000});
    if (status == io::Status::Ok)
        NVIC_EnableIRQ(USART2_IRQn);
    return status;
}
serial::IPort& displayPort() {
    return display;
}
