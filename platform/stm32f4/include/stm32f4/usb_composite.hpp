#pragma once
#include <io/block.hpp>
#include <stm32f4/usb_cdc.hpp>
#include <atomic>

namespace stm32f4 {
// One FS controller, one CDC stream and up to three 512-byte LUNs. The caller
// owns the initialized device and the gate for the USB stack's lifetime.
// Call stm32f4_cdc_service() in foreground on every USB notification.
// With async storage also service DMA notifications and the timeout tick.
class UsbComposite {
public:
    enum class Access { Native, ReadOnly };
    // Single-flight backend. begin copies write data before returning Ok.
    // poll returns WouldBlock while pending. On discard it must not touch
    // the USB buffer, even if a read completed during bus reset.
    struct Async {
        void* context;
        io::Status (*begin)(void*, bool, uint32_t, io::Bytes) noexcept;
        io::Status (*poll)(void*, bool discard) noexcept;
    };
    using Gate = bool (*)(void*) noexcept;
    enum class Event : uint8_t { Online, Ejected, Discarded };
    static constexpr unsigned blockSize = 512;
    explicit UsbComposite(io::block::IBlockDevice& disk, Gate allowed = nullptr,
                          void* context = nullptr)
        : disk_(disk), allowed_(allowed), context_(context) {}
    UsbComposite(io::block::IBlockDevice& disk, Access access) : UsbComposite(disk) {
        access_ = access;
    }
    UsbComposite(io::block::IBlockDevice& disk, Access access, Async backend)
        : UsbComposite(disk, access) {
        async_ = backend;
    }
    [[nodiscard]] io::Status start(UsbComposite* second = nullptr,
                                   UsbComposite* third = nullptr) noexcept;
    // Foreground only, after local unmount and sync.
    [[nodiscard]] bool reinsert() noexcept;
    [[nodiscard]] Event event() const noexcept { return event_.load(); }
    [[nodiscard]] bool dirty() const noexcept { return dirty_.load(); }

private:
    io::Status prepare() noexcept;
    friend struct MscBridge;
    io::block::IBlockDevice& disk_;
    Gate allowed_;
    void* context_;
    Async async_{};
    Access access_{Access::Native};
    std::atomic<Event> event_{Event::Online};
    std::atomic<bool> dirty_{false};
    uint32_t blocks_{};
    bool enabled() const noexcept { return !allowed_ || allowed_(context_); }
};
}
