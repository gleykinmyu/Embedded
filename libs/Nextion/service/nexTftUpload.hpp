#pragma once

#include <cstddef>
#include <cstdint>
#include "../core/nexServiceHooks.hpp"

namespace nex {
class Application;
class TftUpload;
namespace detail { class ServiceSession; }

class TftSource {
public:
    virtual ~TftSource() = default;
    /** Fills up to capacity bytes. Zero before the declared end is a source failure. */
    virtual std::size_t read(uint8_t* destination, std::size_t capacity) noexcept = 0;
};

/** v1.1, unaddressed panel, known console baud. Object and source must outlive the FIFO operation. */
class TftUpload {
public:
    enum class BaudResult : uint8_t { Pending, Ready, Failed };
    /** A bounded callback. Drain local TX before changing speed. */
    using BaudChange = BaudResult (*)(void* context, uint32_t baud) noexcept;

    struct Options {
        const char* expectedModel = nullptr;
        uint32_t initialBaud = 0;
        uint32_t uploadBaud = 0;
        MISC::time_t readyTimeoutMs = 15000;
        BaudChange changeBaud = nullptr;
        void* baudContext = nullptr;
    };

    explicit TftUpload(TftSource& source) noexcept : source_(source) {}
    TftUpload(const TftUpload&) = delete;
    TftUpload& operator=(const TftUpload&) = delete;

    [[nodiscard]] bool enqueue(Application& app, uint32_t bytes, Options options) noexcept;
    [[nodiscard]] bool busy() const noexcept { return busy_; }
    [[nodiscard]] uint32_t acknowledged() const noexcept { return acknowledged_; }

private:
    friend class detail::ServiceSession;
    using Outcome = detail::ServiceHooks::Outcome;
    enum class Phase : uint8_t { Probe, ConnectReply, UploadInstruction, SwitchToUpload,
        InitialAck, Send, PacketAck, SwitchToInitial, Boot };

    Outcome step(Gateway& gateway, BIF::IByteStream& stream, MISC::time_t now,
        MISC::time_t timeout, std::optional<Message>& event) noexcept;
    bool validConnection() const noexcept;
    void advance(Phase phase, MISC::time_t now, MISC::time_t timeout) noexcept {
        phase_ = phase;
        timer_.start(now, timeout);
    }

    TftSource& source_;
    Options options_;
    MsTimer timer_;
    Phase phase_ = Phase::Probe;
    uint32_t fileSize_ = 0;
    uint32_t acknowledged_ = 0;
    uint32_t transmitted_ = 0;
    uint32_t blockEnd_ = 0;
    std::size_t replySize_ = 0;
    unsigned terminator_ = 0;
    uint8_t buffer_[128]{};
    bool busy_ = false;
};

} // namespace nex
