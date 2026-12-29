#pragma once
#include <io/stream.hpp>
#include <stm32f4xx.h>

namespace stm32f4 {
// One foreground caller and one IRQ. The board owns pins, peripheral clock and NVIC.
// Call start on a reset USART, then enable its IRQ. Disable IRQ before stop.
template<std::size_t Rx = 256, std::size_t Tx = 32>
class UsartStream final : public io::IByteStream {
    using Status = io::Status;
    struct Guard {
        std::uint32_t saved = __get_PRIMASK();
        Guard() { __disable_irq(); }
        ~Guard() { __set_PRIMASK(saved); }
    };
    template<std::size_t N>
    struct Queue {
        static_assert(N && (N & (N - 1)) == 0);
        std::array<std::uint8_t, N> bytes;
        std::size_t head{}, count{};
        void push(std::uint8_t b) { bytes[(head + count++) & (N - 1)] = b; }
        std::uint8_t pop() {
            auto b = bytes[head];
            head = (head + 1) & (N - 1);
            --count;
            return b;
        }
    };
    USART_TypeDef& regs;
    Queue<Rx> rx;
    Queue<Tx> tx;
    Status error{Status::Ok};
    bool running{};

public:
    explicit UsartStream(USART_TypeDef& port) noexcept : regs(port) {}
    UsartStream(const UsartStream&) = delete;
    UsartStream& operator=(const UsartStream&) = delete;
    Status start(std::uint32_t clock, std::uint32_t baud) noexcept {
        if (!baud || running)
            return Status::InvalidArgument;
        auto divisor = (std::uint64_t(clock) + baud / 2) / baud;
        if (divisor < 16 || divisor > 65535)
            return Status::OutOfRange;
        regs.CR1 = 0;
        regs.CR2 = 0;
        regs.CR3 = 0;
        regs.BRR = divisor;
        (void)regs.SR;
        (void)regs.DR;
        running = true;
        regs.CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
        return Status::Ok;
    }
    void stop() noexcept {
        regs.CR1 = 0;
        running = false;
        rx.count = tx.count = 0;
        error = Status::Ok;
    }
    void irq() noexcept {
        const auto sr = regs.SR;
        constexpr auto faults = USART_SR_ORE | USART_SR_NE | USART_SR_FE | USART_SR_PE;
        if (sr & (USART_SR_RXNE | faults)) {
            auto b = regs.DR; // SR followed by DR clears RX errors.
            if ((sr & USART_SR_ORE) || rx.count == Rx)
                error = Status::Overflow;
            else if (sr & faults)
                error = Status::DataError;
            else if (error == Status::Ok)
                rx.push(b);
        }
        if ((sr & USART_SR_TXE) && (regs.CR1 & USART_CR1_TXEIE)) {
            regs.DR = tx.pop();
            if (!tx.count)
                regs.CR1 = regs.CR1 & ~USART_CR1_TXEIE;
        }
    }
    io::Result<std::size_t> read(io::Bytes out) noexcept override {
        Guard guard;
        if (!running)
            return {Status::NotOpen, 0};
        if (error != Status::Ok) {
            auto status = error;
            rx.count = 0;
            error = Status::Ok;
            return {status, 0};
        }
        auto n = std::min(out.size(), rx.count);
        for (std::size_t i = 0; i < n; ++i)
            out[i] = rx.pop();
        return {n == out.size() ? Status::Ok : Status::WouldBlock, n};
    }
    io::Result<std::size_t> write(io::ConstBytes in) noexcept override {
        Guard guard;
        if (!running)
            return {Status::NotOpen, 0};
        auto n = std::min(in.size(), Tx - tx.count);
        for (auto b : in.first(n))
            tx.push(b);
        if (n)
            regs.CR1 = regs.CR1 | USART_CR1_TXEIE;
        return {n == in.size() ? Status::Ok : Status::WouldBlock, n};
    }
    Status sync() noexcept override {
        Guard guard;
        if (!running)
            return Status::NotOpen;
        return !tx.count && (regs.SR & USART_SR_TC) ? Status::Ok : Status::WouldBlock;
    }
};
}
