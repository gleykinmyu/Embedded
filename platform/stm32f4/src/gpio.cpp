#include <stm32f4/gpio.hpp>
namespace stm32f4::gpio {
namespace {
void enable(Pin p) noexcept {
    switch (p.base()) {
#ifdef GPIOA_BASE
    case GPIOA_BASE:
        __HAL_RCC_GPIOA_CLK_ENABLE();
        break;
#endif
#ifdef GPIOB_BASE
    case GPIOB_BASE:
        __HAL_RCC_GPIOB_CLK_ENABLE();
        break;
#endif
#ifdef GPIOC_BASE
    case GPIOC_BASE:
        __HAL_RCC_GPIOC_CLK_ENABLE();
        break;
#endif
#ifdef GPIOD_BASE
    case GPIOD_BASE:
        __HAL_RCC_GPIOD_CLK_ENABLE();
        break;
#endif
#ifdef GPIOE_BASE
    case GPIOE_BASE:
        __HAL_RCC_GPIOE_CLK_ENABLE();
        break;
#endif
#ifdef GPIOF_BASE
    case GPIOF_BASE:
        __HAL_RCC_GPIOF_CLK_ENABLE();
        break;
#endif
#ifdef GPIOG_BASE
    case GPIOG_BASE:
        __HAL_RCC_GPIOG_CLK_ENABLE();
        break;
#endif
#ifdef GPIOH_BASE
    case GPIOH_BASE:
        __HAL_RCC_GPIOH_CLK_ENABLE();
        break;
#endif
#ifdef GPIOI_BASE
    case GPIOI_BASE:
        __HAL_RCC_GPIOI_CLK_ENABLE();
        break;
#endif
#ifdef GPIOJ_BASE
    case GPIOJ_BASE:
        __HAL_RCC_GPIOJ_CLK_ENABLE();
        break;
#endif
#ifdef GPIOK_BASE
    case GPIOK_BASE:
        __HAL_RCC_GPIOK_CLK_ENABLE();
        break;
#endif
    }
}
}
void init(std::span<const Pin> pins, const GPIO_InitTypeDef& config) noexcept {
    auto local = config;
    for (auto pin : pins) {
        enable(pin);
        local.Pin = pin.mask();
        HAL_GPIO_Init(pin.port(), &local);
    }
}
void init(Pin pin, const GPIO_InitTypeDef& config) noexcept {
    init({&pin, 1}, config);
}
void output(Pin pin, bool initial, std::uint32_t speed) noexcept {
    enable(pin);
    pin.write(initial);
    GPIO_InitTypeDef cfg{pin.mask(), GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, speed, 0};
    HAL_GPIO_Init(pin.port(), &cfg);
}
void input(Pin pin, std::uint32_t pull) noexcept {
    init(pin, {0, GPIO_MODE_INPUT, pull, 0, 0});
}
} // namespace stm32f4::gpio
