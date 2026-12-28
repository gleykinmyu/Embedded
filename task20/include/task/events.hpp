#pragma once
#include "notify.hpp"
#include "platform.hpp"
#include <cstdint>
#include <type_traits>
#ifdef TASK20_FREERTOS
#include <task.h>
#if configUSE_TASK_NOTIFICATIONS != 1 || INCLUDE_vTaskSuspend != 1
#error "Events requires notifications and indefinite blocking"
#endif
#if INCLUDE_xTaskGetCurrentTaskHandle != 1 && configUSE_MUTEXES != 1
#error "Events needs xTaskGetCurrentTaskHandle"
#endif
#else
#include <chrono>
#include <condition_variable>
#include <mutex>
#endif

namespace task {
inline constexpr std::uint32_t kForever = UINT32_MAX;
namespace detail {
// Both factors are at most 32 bits. Reserve the last tick value.
constexpr std::uint64_t ticks(std::uint32_t ms, std::uint32_t hz, std::uint64_t limit) {
    if (ms == kForever)
        return limit;
    auto n = (std::uint64_t(ms) * hz + 999) / 1000;
    return n < limit ? n : limit - 1;
}
} // namespace detail

// One receiver consumes all pending bits per wait. Repeated bits coalesce.
// Reserve a dedicated notification index for this receiver on FreeRTOS.
template<class Event, unsigned Index = 0>
class Events {
    static_assert(std::is_enum_v<Event> && !std::is_convertible_v<Event, std::uint32_t>);
    static_assert(std::is_same_v<std::underlying_type_t<Event>, std::uint32_t>);
#ifdef TASK20_FREERTOS
#if defined(xTaskNotifyIndexed) && defined(xTaskNotifyWaitIndexed)
    static_assert(Index < configTASK_NOTIFICATION_ARRAY_ENTRIES);
#else
    static_assert(Index == 0, "Kernel has no indexed notifications");
#endif
    TaskHandle_t _receiver = nullptr;
#else
    std::mutex _mutex;
    std::condition_variable _ready;
    std::uint32_t _pending = 0;
#endif
    template<Event Bit>
    void signal() noexcept {
        notify(Bit);
    }

public:
    Events() = default;
    Events(const Events&) = delete;
    Events& operator=(const Events&) = delete;
    class Flags {
        std::uint32_t _bits;

    public:
        explicit constexpr Flags(std::uint32_t bits) : _bits(bits) {}
        constexpr bool has(Event mask) const noexcept {
            return (_bits & static_cast<std::uint32_t>(mask)) != 0;
        }
    };
#ifdef TASK20_FREERTOS
    // Publish the binding to senders via the application's startup barrier.
    void bind(TaskHandle_t receiver) {
        detail::require(receiver && !_receiver);
        _receiver = receiver;
    }
#endif
    template<Event Bit>
    Notify notifier() & noexcept {
        return Notify::bind<Events, &Events::template signal<Bit>>(*this);
    }
    // Bind a separate callback for interrupt context. Never call notifier() from an ISR.
    void notifyFromISR(Event event) noexcept {
#ifdef TASK20_FREERTOS
        const auto bits = static_cast<std::uint32_t>(event);
        if (!bits)
            return;
        detail::require(_receiver != nullptr);
        BaseType_t wake = pdFALSE;
#if defined(xTaskNotifyIndexedFromISR)
        detail::require(xTaskNotifyIndexedFromISR(_receiver, Index, bits, eSetBits, &wake) ==
                        pdPASS);
#else
        static_assert(Index == 0);
        detail::require(xTaskNotifyFromISR(_receiver, bits, eSetBits, &wake) == pdPASS);
#endif
        portYIELD_FROM_ISR(wake);
#else
        // Simulated ISR on an ordinary desktop thread.
        notify(event);
#endif
    }
    template<Event Bit>
    void signalFromISR() noexcept {
        notifyFromISR(Bit);
    }
    template<Event Bit>
    Notify notifierFromISR() & noexcept {
        return Notify::bind<Events, &Events::template signalFromISR<Bit>>(*this);
    }
    void waitForNotification(std::uint32_t ms) noexcept { (void)wait(ms); }

    void notify(Event event) noexcept {
        const auto bits = static_cast<std::uint32_t>(event);
        if (!bits)
            return;
#ifdef TASK20_FREERTOS
        detail::require(_receiver != nullptr);
#if defined(xTaskNotifyIndexed) && defined(xTaskNotifyWaitIndexed)
        detail::require(xTaskNotifyIndexed(_receiver, Index, bits, eSetBits) == pdPASS);
#else
        detail::require(xTaskNotify(_receiver, bits, eSetBits) == pdPASS);
#endif
#else
        {
            std::lock_guard lock(_mutex);
            _pending |= bits;
        }
        _ready.notify_one();
#endif
    }

    [[nodiscard]] Flags wait(std::uint32_t timeoutMs = kForever) {
        std::uint32_t bits = 0;
#ifdef TASK20_FREERTOS
        detail::require(_receiver && _receiver == xTaskGetCurrentTaskHandle());
        static_assert(configTICK_RATE_HZ > 0 && configTICK_RATE_HZ <= UINT32_MAX);
        const auto delay =
            static_cast<TickType_t>(detail::ticks(timeoutMs, configTICK_RATE_HZ, portMAX_DELAY));
        // Consume on exit, never clear on entry or after processing.
#if defined(xTaskNotifyIndexed) && defined(xTaskNotifyWaitIndexed)
        auto received = xTaskNotifyWaitIndexed(Index, 0, UINT32_MAX, &bits, delay);
#else
        auto received = xTaskNotifyWait(0, UINT32_MAX, &bits, delay);
#endif
        if (received != pdTRUE)
            bits = 0;
#else
        std::unique_lock lock(_mutex);
        auto ready = [this] { return _pending != 0; };
        if (timeoutMs == kForever)
            _ready.wait(lock, ready);
        else if (timeoutMs)
            _ready.wait_for(lock, std::chrono::milliseconds(timeoutMs), ready);
        bits = _pending;
        _pending = 0;
#endif
        return Flags(bits);
    }
};
} // namespace task
