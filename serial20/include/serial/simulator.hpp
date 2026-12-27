#pragma once
#include "buffered_port.hpp"
namespace serial {
// Single-threaded register model. Tests drive interrupts and wire time
// independently.
class Simulator {
    bool enabled{}, interrupt{}, busy{};
    Sample incoming{};
    uint8_t outgoing{};
    uint32_t mask{};

public:
    Config settings{};
    uint32_t lock() noexcept {
        auto prev = mask;
        mask = 1;
        return prev;
    }
    void unlock(uint32_t key) noexcept { mask = key; }
    io::Status apply(const Config& c) noexcept {
        if (c.baud > 1000000)
            return io::Status::Unsupported;
        if (busy || incoming.present || incoming.errors != Error::None)
            return io::Status::WouldBlock;
        enabled = true;
        settings = c;
        interrupt = false;
        return io::Status::Ok;
    }
    void stop() noexcept {
        enabled = busy = interrupt = false;
        incoming = {};
    }
    bool txIdle() const noexcept { return !busy; }
    bool txReady() const noexcept { return enabled && interrupt && !busy; }
    void txInterrupt(bool on) noexcept { interrupt = on; }
    void send(uint8_t b) noexcept {
        outgoing = b;
        busy = true;
    }
    Sample receive() noexcept {
        auto s = incoming;
        incoming = {};
        return s;
    }
    bool pending() const noexcept { return !mask && enabled && (incoming.present || txReady()); }
    void inject(uint8_t b, Error e = Error::None) noexcept {
        if (!enabled)
            return;
        if (incoming.present)
            incoming.errors |= Error::Overrun;
        else
            incoming = {true, b, e};
    }
    bool finish(uint8_t& b) noexcept {
        if (!busy)
            return false;
        b = outgoing;
        busy = false;
        return true;
    }
};
} // namespace serial
