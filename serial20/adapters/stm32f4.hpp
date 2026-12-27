#pragma once
#include <serial/buffered_port.hpp>
#include <stm32f4xx.h>
namespace serial {
// USART peripheral clock and GPIO/NVIC belong to the board. Oversampling by 16.
class Stm32F4 {
    USART_TypeDef& u;
    uint32_t clockHz;
    bool active = false;
    static constexpr uint32_t rxFlags =
        USART_SR_RXNE | USART_SR_PE | USART_SR_FE | USART_SR_NE | USART_SR_ORE;

public:
    Stm32F4(USART_TypeDef& device, uint32_t peripheralHz) noexcept
        : u(device), clockHz(peripheralHz) {}
    Stm32F4(const Stm32F4&) = delete;
    uint32_t lock() noexcept {
        auto key = __get_PRIMASK();
        __disable_irq();
        __DMB();
        return key;
    }
    void unlock(uint32_t key) noexcept {
        __DMB();
        __set_PRIMASK(key);
    }
    io::Status apply(const Config& c) noexcept {
        if (!c.valid())
            return io::Status::InvalidArgument;
        if (c.dataBits == DataBits::Seven && c.parity == Parity::None)
            return io::Status::Unsupported;
        auto divider = (uint64_t(clockHz) + c.baud / 2) / c.baud;
        constexpr uint32_t minDivider = 16; // Oversampling by 16.
        constexpr uint32_t maxDivider = UINT16_MAX;
        if (divider < minDivider || divider > maxDivider)
            return io::Status::Unsupported;
        constexpr uint32_t maxBaudErrorPercent = 2;
        const auto actual = uint32_t(clockHz / divider);
        const auto error = actual > c.baud ? actual - c.baud : c.baud - actual;
        if (uint64_t(error) * 100 > uint64_t(c.baud) * maxBaudErrorPercent)
            return io::Status::Unsupported;
        uint32_t cr1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_UE;
        if (c.parity != Parity::None) {
            cr1 |= USART_CR1_PCE | USART_CR1_PEIE;
            if (c.parity == Parity::Odd)
                cr1 |= USART_CR1_PS;
            if (c.dataBits == DataBits::Eight)
                cr1 |= USART_CR1_M;
        }
        uint32_t cr2 = c.stopBits == StopBits::One   ? 0u
                       : c.stopBits == StopBits::Two ? USART_CR2_STOP_1
                                                     : USART_CR2_STOP;
        uint32_t cr3 = USART_CR3_EIE;
        if (c.flowControl == FlowControl::Rts || c.flowControl == FlowControl::RtsCts)
            cr3 |= USART_CR3_RTSE;
        if (c.flowControl == FlowControl::Cts || c.flowControl == FlowControl::RtsCts)
            cr3 |= USART_CR3_CTSE;
        if (active && (u.SR & rxFlags))
            return io::Status::WouldBlock;
        u.CR1 = 0;
        u.CR2 = cr2;
        u.CR3 = cr3;
        u.BRR = uint32_t(divider);
        if (!active) {
            (void)u.SR;
            (void)u.DR;
        }
        u.CR1 = cr1;
        active = true;
        return io::Status::Ok;
    }
    void stop() noexcept {
        u.CR1 = 0;
        u.CR3 = 0;
        active = false;
    }
    bool txIdle() const noexcept { return (u.SR & USART_SR_TC) != 0; }
    bool txReady() const noexcept { return (u.CR1 & USART_CR1_TXEIE) && (u.SR & USART_SR_TXE); }
    void txInterrupt(bool on) noexcept {
        auto v = u.CR1;
        u.CR1 = on ? v | USART_CR1_TXEIE : v & ~USART_CR1_TXEIE;
    }
    void send(uint8_t b) noexcept { u.DR = b; }
    Sample receive() noexcept {
        const auto sr = u.SR;
        if (!(sr & rxFlags))
            return {};
        const auto dr = u.DR;
        Error e{};
        if (sr & USART_SR_PE)
            e |= Error::Parity;
        if (sr & USART_SR_FE)
            e |= Error::Framing;
        if (sr & USART_SR_NE)
            e |= Error::Noise;
        if (sr & USART_SR_ORE)
            e |= Error::Overrun;
        const bool seven = (u.CR1 & (USART_CR1_M | USART_CR1_PCE)) == USART_CR1_PCE;
        return {bool(sr & USART_SR_RXNE), uint8_t(dr & (seven ? 127u : 255u)), e};
    }
};
static_assert(UartHardware<Stm32F4>);
} // namespace serial
