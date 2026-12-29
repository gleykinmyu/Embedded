#pragma once
#include "compact.hpp"

namespace boot {
// Clock returns milliseconds modulo 2^32. A short gap discards framing
// only. Session expiry releases the adapter, except after activation.
template<std::size_t Block = 128>
class CompactChannel {
    UpdateManager<Block>& manager_;
    uint32_t id_;
    Compact<Block> link_;
    io::IByteStream& port_;
    uint32_t last_{};
    bool lost_{};

public:
    static constexpr uint32_t frameMs = 250, sessionMs = 15000;
    CompactChannel(UpdateManager<Block>& manager, uint32_t id, io::IByteStream& port)
        : manager_(manager), id_(id), link_(manager, id), port_(port) {}
    bool busy() const noexcept { return link_.partial() || link_.pending(); }
    bool activating() const noexcept {
        return manager_.owns(id_) && manager_.progress().state == State::Activated;
    }
    void reset() noexcept {
        lost_ = activating();
        link_.reset();
    }
    bool handoffReady() noexcept {
        return activating() && !lost_ && !link_.pending() && port_.sync() == Status::Ok;
    }
    bool handoffExpired(uint32_t now) const noexcept {
        return activating() && now - last_ >= sessionMs;
    }
    template<class Clock>
    bool step(Clock clock) noexcept {
        if (manager_.progress().state == State::Activated) {
            if (!activating() || lost_ || !link_.pending())
                return false;
        } else {
            auto age = uint32_t(clock() - last_);
            if (age >= sessionMs && (manager_.owns(id_) || busy()))
                reset();
            else if (age >= frameMs && link_.partial())
                link_.discardPartial();
        }
        auto status = link_.poll(port_);
        if (status == Status::Ok)
            last_ = clock();
        else if (status != Status::WouldBlock && activating())
            lost_ = true;
        return status == Status::Ok;
    }
};
}
