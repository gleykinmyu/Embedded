#pragma once
#include <io/block.hpp>
#include <stm32f4/usb_cdc.hpp>
#include <atomic>

namespace stm32f4 {
// One FS controller, one CDC stream and one 512-byte LUN. The caller
// owns the initialized device and the gate for the USB stack's lifetime.
// Block methods and the optional gate run in USB IRQ context.
class UsbComposite {
public:
    using Gate = bool (*)(void*) noexcept;
    enum class Event : uint8_t { Online, Ejected, Discarded };
    static constexpr unsigned blockSize = 512;
    explicit UsbComposite(io::block::IBlockDevice& disk, Gate allowed = nullptr,
                          void* context = nullptr)
        : disk_(disk), allowed_(allowed), context_(context) {}
    [[nodiscard]] io::Status start() noexcept;
    [[nodiscard]] Event event() const noexcept { return event_.load(); }
    [[nodiscard]] bool dirty() const noexcept { return dirty_.load(); }

private:
    friend struct MscBridge;
    io::block::IBlockDevice& disk_;
    Gate allowed_;
    void* context_;
    std::atomic<Event> event_{Event::Online};
    std::atomic<bool> dirty_{false};
    uint32_t blocks_{};
    bool enabled() const noexcept { return !allowed_ || allowed_(context_); }
};
}
