#pragma once

#include "../core/nexServiceHooks.hpp"

namespace nex::detail {

class ServiceSession final : public ServiceHooks {
public:
    bool blocked() const noexcept override { return blocked_; }
    bool accepts(const Transaction& tx) const noexcept override;
    Outcome step(const Transaction& tx, Gateway& gateway, wire::Port& stream,
        std::uint32_t now, std::uint32_t timeout, std::optional<Message>& event) noexcept override;
    void finish(const Transaction& tx, bool uncertain) noexcept override;
    void resync() noexcept override { reset(); blocked_ = false; }

private:
    void reset() noexcept;
    bool startFilePacket(Gateway& gateway, uint32_t count) noexcept;
    enum class Phase : uint8_t { Preamble, Ready, Sending, Done, Reading, FileHeader, FileData, FileAck, FileEnd };
    Phase phase_ = Phase::Preamble;
    timing::Timeout timer_;
    uint32_t received_ = 0;
    uint32_t checksum_ = 0;
    uint32_t trailer_ = 0;
    unsigned trailerBytes_ = 0;
    uint8_t header_[12]{};
    uint16_t packet_ = 0;
    uint16_t packetBytes_ = 0;
    bool blocked_ = false;
};

} // namespace nex::detail
