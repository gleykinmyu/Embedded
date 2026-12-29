#include <stm32f4/usart.hpp>
#include <cassert>

uint32_t primask;
void fake_restore(uint32_t value) { primask = value; }

int main() {
    using io::Status;
    USART_TypeDef regs{};
    stm32f4::UsartStream<4, 2> uart(regs);
    io::IByteStream& port = uart;
    uint8_t data[] = {1, 2, 3};
    assert(port.sync() == Status::NotOpen);
    assert(uart.start(48000000, 0) == Status::InvalidArgument);
    assert(uart.start(48000000, 1) == Status::OutOfRange);
    assert(uart.start(48000000, 115200) == Status::Ok && regs.BRR == 417);
    auto written = port.write(data);
    assert(written.value == 2 && written.status == Status::WouldBlock);
    assert(port.write(data).value == 0);
    regs.SR = USART_SR_TXE;
    uart.irq();
    assert(regs.DR == 1 && port.write({data + 2, 1}).value == 1);
    uart.irq();
    assert(regs.DR == 2);
    uart.irq();
    assert(regs.DR == 3 && !(regs.CR1 & USART_CR1_TXEIE));
    assert(port.sync() == Status::WouldBlock);
    regs.SR = USART_SR_TC;
    assert(port.sync() == Status::Ok);
    assert(!primask);
    primask = 1;
    regs.SR = USART_SR_RXNE;
    for (int i = 0; i < 10; ++i) {
        regs.DR = i;
        uart.irq();
        regs.DR = i + 1;
        uart.irq();
        auto r = port.read(data);
        assert(r.value == 2 && r.status == Status::WouldBlock);
        assert(data[0] == i && data[1] == i + 1);
    }
    assert(primask == 1);
    for (int i = 0; i < 5; ++i)
        uart.irq();
    assert(port.read(data).status == Status::Overflow);
    assert(port.read(data).value == 0);
    regs.SR = USART_SR_ORE;
    uart.irq();
    assert(port.read(data).status == Status::Overflow);
    regs.SR = USART_SR_FE;
    uart.irq();
    assert(port.read(data).status == Status::DataError);
    uart.stop();
    assert(!regs.CR1 && port.write(data).status == Status::NotOpen);
}
