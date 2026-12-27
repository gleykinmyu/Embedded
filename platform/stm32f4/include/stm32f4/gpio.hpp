#pragma once
#include <stm32f4xx_hal.h>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace stm32f4::gpio {
// Logical polarity for the inverted argument of Pin.
inline constexpr bool ActiveHigh = false;
inline constexpr bool ActiveLow = true;

class Pin {
    std::uint32_t code_;

public:
    // Compile-time wiring, usable by value in runtime arrays.
    consteval Pin(std::uint32_t base, unsigned index, bool inverted = ActiveHigh)
        : code_(base | index | (inverted ? 16u : 0u)) {
        if (index >= 16)
            std::abort();
        switch (base) {
#ifdef GPIOA_BASE
        case GPIOA_BASE:
            break;
#endif
#ifdef GPIOB_BASE
        case GPIOB_BASE:
            break;
#endif
#ifdef GPIOC_BASE
        case GPIOC_BASE:
            break;
#endif
#ifdef GPIOD_BASE
        case GPIOD_BASE:
            break;
#endif
#ifdef GPIOE_BASE
        case GPIOE_BASE:
            break;
#endif
#ifdef GPIOF_BASE
        case GPIOF_BASE:
            break;
#endif
#ifdef GPIOG_BASE
        case GPIOG_BASE:
            break;
#endif
#ifdef GPIOH_BASE
        case GPIOH_BASE:
            break;
#endif
#ifdef GPIOI_BASE
        case GPIOI_BASE:
            break;
#endif
#ifdef GPIOJ_BASE
        case GPIOJ_BASE:
            break;
#endif
#ifdef GPIOK_BASE
        case GPIOK_BASE:
            break;
#endif
        default:
            std::abort(); // Invalid wiring fails constant evaluation.
        }
    }
    constexpr std::uint32_t base() const noexcept { return code_ & ~31u; }
    constexpr std::uint32_t mask() const noexcept { return 1u << (code_ & 15u); }
    GPIO_TypeDef* port() const noexcept { return reinterpret_cast<GPIO_TypeDef*>(base()); }
    bool read() const noexcept { return bool(port()->IDR & mask()) != bool(code_ & 16u); }
    bool latch() const noexcept { return bool(port()->ODR & mask()) != bool(code_ & 16u); }
    void write(bool active) const noexcept {
        port()->BSRR = 1u << ((code_ & 31u) ^ (active ? 0u : 16u));
    }
    void toggle() const noexcept { write(!latch()); } // Single writer only.
};
static_assert(sizeof(Pin) == 4);

void init(Pin pin, const GPIO_InitTypeDef& config) noexcept;
void init(std::span<const Pin> pins, const GPIO_InitTypeDef& config) noexcept;
void output(Pin pin, bool initial, std::uint32_t speed = GPIO_SPEED_FREQ_LOW) noexcept;
void input(Pin pin, std::uint32_t pull = GPIO_NOPULL) noexcept;
} // namespace stm32f4::gpio
