// STM32F407VG Discovery, HSI + PLL, USART2 on PA2/PA3, DE and /RE tied to PA1.
#include <stm32f4xx.h>
#include <modbus/slave.hpp>

// CMSIS Reset_Handler calls __libc_init_array without a second CRT startup.
extern "C" {
void _init() {
}
void* __dso_handle = nullptr;
}

namespace {
using io::Status;
using serial::Direction;
namespace fast = modbus::fast;
constexpr uint32_t baud = 115200;

uint32_t micros() noexcept {
    return TIM2->CNT;
}

void boardInit() {
    // Cold reset, VDD 3.3 V. HSI 16 MHz / 16 * 336 / 4 = 84 MHz.
    FLASH->ACR = FLASH_ACR_ICEN | FLASH_ACR_DCEN | FLASH_ACR_LATENCY_2WS;
    RCC->PLLCFGR = 16u | (336u << 6) | (1u << 16) | (7u << 24);
    RCC->CR = RCC->CR | RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) {
    }
    RCC->CFGR = RCC_CFGR_PPRE1_DIV2 | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {
    }
    SystemCoreClockUpdate();

    RCC->AHB1ENR = RCC->AHB1ENR | RCC_AHB1ENR_GPIOAEN;
    RCC->APB1ENR = RCC->APB1ENR | RCC_APB1ENR_TIM2EN | RCC_APB1ENR_USART2EN;
    __DSB();
    TIM2->PSC = 83; // APB1 clock 42 MHz, timer clock 84 MHz.
    TIM2->ARR = UINT32_MAX;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->CR1 = TIM_CR1_CEN;

    GPIOA->BSRR = 1u << 17;
    GPIOA->AFR[0] = (GPIOA->AFR[0] & ~0xff00u) | 0x7700u;
    GPIOA->PUPDR = (GPIOA->PUPDR & ~0xffu) | (1u << 6) | 2u;
    GPIOA->MODER = (GPIOA->MODER & ~0xffu) | (1u << 2) | (2u << 4) | (2u << 6);
    USART2->BRR = (42000000u + baud / 2) / baud;
    USART2->CR2 = USART_CR2_STOP_1;
    USART2->CR1 = USART_CR1_UE | USART_CR1_RE | USART_CR1_TE;
}

// One polling owner for RX, framing, RTU TX and arbitration. No competing IRQ or DMA.
class Port final : public io::IByteStream,
                   public modbus::IFrameReceiver,
                   public serial::IDirectionControl {
    static constexpr uint32_t errors = USART_SR_FE | USART_SR_NE | USART_SR_ORE | USART_SR_PE;
    size_t used = 0;
    uint32_t last = 0;
    bool damaged = false;

public:
    Status setDirection(Direction d) noexcept override {
        GPIOA->BSRR = 1u << (d == Direction::Transmit ? 1 : 17);
        return Status::Ok;
    }
    io::Result<size_t> read(io::Bytes dst) noexcept override {
        if (dst.empty())
            return {Status::Ok, 0};
        const auto sr = USART2->SR;
        if (!(sr & (USART_SR_RXNE | errors)))
            return {Status::WouldBlock, 0};
        dst[0] = uint8_t(USART2->DR); // SR then DR clears the receive errors.
        if (sr & errors)
            return {Status::DataError, 0};
        return {dst.size() == 1 ? Status::Ok : Status::WouldBlock, 1};
    }
    io::Result<size_t> write(io::ConstBytes src) noexcept override {
        size_t n = 0;
        while (n < src.size() && (USART2->SR & USART_SR_TXE))
            USART2->DR = src[n++];
        return {n == src.size() ? Status::Ok : Status::WouldBlock, n};
    }
    Status sync() noexcept override {
        return (USART2->SR & USART_SR_TC) ? Status::Ok : Status::WouldBlock;
    }
    io::Result<modbus::FrameInfo> receive(io::Bytes dst) noexcept override {
        uint8_t byte;
        auto r = read({&byte, 1});
        const auto now = micros();
        if (r.status != Status::WouldBlock) {
            // Compare completion times, including one new 11-bit character.
            if (used && now - last > 750 + 96)
                damaged = true;
            last = now;
            if (!r || used == dst.size())
                damaged = true;
            else
                dst[used++] = byte;
        } else if (used || damaged) {
            // Fast event and search requests are fixed-size. Prepare the response
            // before the first slot. Ordinary RTU frames require a 1750 us gap.
            bool scan =
                used == 5 && (dst[1] == 0x46 || dst[1] == 0x60) && (dst[2] == 1 || dst[2] == 2);
            bool events = used == 9 && dst[1] == 0x46 && dst[2] == 0x10;
            bool early = !damaged && (scan || events) && dst[0] == 253;
            if (now - last >= (early ? 240u : 1750u)) {
                const auto status = damaged ? Status::DataError : Status::Ok;
                const modbus::FrameInfo frame{used, last};
                used = 0;
                damaged = false;
                return {status, frame};
            }
        }
        return {Status::WouldBlock, {}};
    }

    bool begin() noexcept { return sync() == Status::Ok; }
    fast::Line activity() noexcept {
        uint8_t byte;
        auto r = read({&byte, 1});
        if (r.status == Status::WouldBlock)
            return fast::Line::Quiet;
        return r && byte == 0xff ? fast::Line::Active : fast::Line::Error;
    }
    bool dominant() noexcept {
        if (!(USART2->SR & USART_SR_TXE))
            return false;
        setDirection(Direction::Transmit);
        const auto start = micros();
        USART2->DR = 0xff;
        // Release DE immediately after stop bit two, before a following listen slot.
        while (sync() != Status::Ok) {
            if (micros() - start > 120) {
                end();
                return false;
            }
        }
        end();
        return true;
    }
    void end() noexcept { setDirection(Direction::Receive); }
};

struct Counter : modbus::U16 {};
struct Pressed : modbus::Bit {};
using Buttons = modbus::Bank<1, modbus::Holding<>, modbus::Input<modbus::Event<Counter>>,
                             modbus::Discrete<modbus::Event<Pressed>>>;
Buttons buttons;
modbus::StaticMap<Buttons> map;
modbus::Workspace<> work;
Port port;
modbus::FastModbus fastExtension(port, baud, 11, 25);
modbus::Slave<decltype(map), decltype(work), decltype(fastExtension)> slave{
    modbus::RtuTransport{port, micros, &port, &port}, map, work, fastExtension};
} // namespace

int main() {
    boardInit();
    if (!map.add(buttons, {.input = 100, .discrete = 0}) ||
        !slave.begin({.address = 17, .serialNumber = 0x0d000012})) {
        for (;;) {
        }
    }
    bool sampled = false;
    uint32_t changed = 0;
    for (;;) {
        slave.poll();
        if (slave.busy())
            continue;
        const bool high = (GPIOA->IDR & 1u) != 0;
        if (high != sampled) {
            sampled = high;
            changed = micros();
        }
        if (micros() - changed >= 20000 && high != buttons.get<Pressed>(0)) {
            buttons.set<Pressed>(0, high);
            if (high)
                buttons.set<Counter>(0, uint16_t(buttons.get<Counter>(0) + 1));
        }
    }
}
