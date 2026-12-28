#pragma once
#include <atomic>

#include <cstddef>
#include <cstdint>
#include "../core/nexServiceHooks.hpp"

namespace nex {
class Transfer;
namespace detail { struct UploadAccess; }
class TftUpload;
namespace detail { class ServiceSession; }

class TftSource {
public:
    virtual ~TftSource() = default;
    /** Zero is a failure unless a streaming source reports wouldBlock(). */
    virtual std::size_t read(uint8_t* destination, std::size_t capacity) noexcept = 0;
    virtual bool wouldBlock() const noexcept { return false; }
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
        std::uint32_t readyTimeoutMs = 15000;
        BaudChange changeBaud = nullptr;
        void* baudContext = nullptr;
        bool probeOnly = false; // Validate comok without entering the bootloader.
    };

    explicit TftUpload(TftSource& source) noexcept : source_(source) {}
    TftUpload(const TftUpload&) = delete;
    TftUpload& operator=(const TftUpload&) = delete;


    [[nodiscard]] bool busy() const noexcept { return busy_; }
    [[nodiscard]] uint32_t acknowledged() const noexcept { return acknowledged_; }

private:
    friend class detail::ServiceSession;
    friend struct detail::UploadAccess;
    friend class Transfer;
    bool prepare(Transaction& tx, uint32_t bytes, Options options) noexcept;
    using Outcome = detail::ServiceHooks::Outcome;
    enum class Phase : uint8_t { Probe, ConnectReply, UploadInstruction, SwitchToUpload,
        InitialAck, Send, PacketAck, SwitchToInitial, Boot };

    Outcome step(Gateway& gateway, wire::Port& stream, std::uint32_t now,
        std::uint32_t timeout, std::optional<Message>& event) noexcept;
    bool validConnection() const noexcept;
    void advance(Phase phase, std::uint32_t now, std::uint32_t timeout) noexcept {
        phase_ = phase;
        timer_.start(now, timeout);
    }

    TftSource& source_;
    Options options_;
    timing::Timeout timer_;
    Phase phase_ = Phase::Probe;
    uint32_t fileSize_ = 0;
    std::atomic<uint32_t> acknowledged_{0};
    uint32_t transmitted_ = 0;
    uint32_t blockEnd_ = 0;
    std::size_t replySize_ = 0;
    unsigned terminator_ = 0;
    uint8_t buffer_[128]{};
    bool busy_ = false;
};

} // namespace nex
