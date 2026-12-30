#pragma once
#include "sd.hpp"
#include <atomic>
#include <optional>
#include <etl/delegate.h>

namespace stm32f4::sd {
// One SDIO owner. Keep this object, delegates and exclusive SRAM workspace
// alive until deinitialization and until interrupts have been disconnected.
class Dma final {
public:
    using Wait = etl::delegate<void(misc::Millis)>;
    using Notify = etl::delegate<void()>;
    explicit Dma(io::Bytes buffer, Wait wait = {}, Notify notifyFromISR = {}) noexcept
        : buffer_(buffer), wait_(wait), notify_(notifyFromISR) {}
    // Borrow one dedicated notification index. No task20 dependency here.
    template<auto Bit, class Events>
    static Dma bind(io::Bytes buffer, Events& events) noexcept {
        return Dma(buffer, Wait::create<Events, &Events::waitForNotification>(events),
                   Notify::create<Events, &Events::template signalFromISR<Bit>>(events));
    }
    // Opt in only with a board fail-stop handler. It must never return.
    void enableDirect(void (&onStuck)() noexcept) noexcept { stuck_ = &onStuck; }
    void setReadyPause(void (*pause)() noexcept) noexcept { pause_ = pause; }
    // One exclusive request, staged in the private DMA workspace. Do not
    // use the device again until poll returns something other than WouldBlock.
    // Keep the read destination alive or drain with discard=true on reset.
    [[nodiscard]] io::Status begin(Device&, bool write, io::block::Address, io::Bytes,
                                   misc::Millis) noexcept;
    [[nodiscard]] io::Status poll(bool discard = false) noexcept;
    void readCompleteFromISR() noexcept;
    void writeCompleteFromISR() noexcept;
    void errorFromISR() noexcept;

private:
    friend class Device;
    enum class Stage : std::uint8_t { Idle, Reading, Writing, Complete, Failed };
    static_assert(std::atomic<Stage>::is_always_lock_free);
    std::atomic<Stage> stage_{Stage::Idle};
    io::Bytes buffer_;
    Wait wait_;
    Notify notify_;
    void (*stuck_)() noexcept {};
    void (*pause_)() noexcept {};
    struct Request {
        Device* device;
        Device::Operation op;
        io::Bytes bytes;
        bool checking{};
        uint32_t lastCheck{};
    };
    std::optional<Request> request_;
    HAL_StatusTypeDef launch(Device&, const Device::Operation&, uint8_t*) noexcept;
    io::Status finish(Device&, const Device::Operation&, HAL_StatusTypeDef, bool direct) noexcept;
    void complete(Stage expected) noexcept;
    static io::Status run(Device&, Device::Operation&, std::uint8_t*) noexcept;
};
} // namespace stm32f4::sd
