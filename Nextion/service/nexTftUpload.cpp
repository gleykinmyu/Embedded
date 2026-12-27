#include "../core/nexTransferProtocol.hpp"
#include "nexTftUpload.hpp"

#include <algorithm>
#include <limits>
#include <string_view>
#include "../core/nexTransaction.hpp"
#include "../core/nexGateway.hpp"

namespace nex {
namespace {

class Probe final : public Command {
public:
    Transfer transfer() const noexcept override { return {TransferMode::Upload}; }
    bool serialize(TxFrame& frame) const noexcept override {
        return pushBytes(frame, transfer::probe.data(),
                         transfer::probe.size() - Physical::TERM_COUNT);
    }
    NEX_COMMAND_SLOT(Probe)
};

// Transaction holds a non-owning command pointer until completion.
const Probe probe;

class UploadInstruction final : public Command {
public:
    UploadInstruction(uint32_t size, uint32_t baud) noexcept : size_(size), baud_(baud) {}
    bool serialize(TxFrame& frame) const noexcept override {
        return printLiteral(frame, nis::verb::whmi_wri) && printSpace(frame) && printUint32(frame, size_)
            && printComma(frame) && printUint32(frame, baud_) && printComma(frame)
            && printUint32(frame, 0);
    }
    NEX_COMMAND_SLOT(UploadInstruction)
private:
    uint32_t size_;
    uint32_t baud_;
};

bool decimal(std::string_view input, uint32_t& result) noexcept {
    if (input.empty())
        return false;
    result = 0;
    for (const char digit : input) {
        if (digit < '0' || digit > '9')
            return false;
        const auto value = static_cast<uint32_t>(digit - '0');
        if (result > (std::numeric_limits<uint32_t>::max() - value) / 10u)
            return false;
        result = result * 10u + value;
    }
    return true;
}

} // namespace

bool TftUpload::prepare(Transaction& tx, uint32_t bytes, Options options) noexcept {
    if (busy_ || bytes == 0 || options.expectedModel == nullptr || *options.expectedModel == '\0'
        || options.initialBaud == 0 || options.uploadBaud == 0 || options.readyTimeoutMs == 0
        || (options.initialBaud != options.uploadBaud && options.changeBaud == nullptr))
        return false;
    options_ = options;
    timer_.stop();
    phase_ = Phase::Probe;
    fileSize_ = bytes;
    acknowledged_ = transmitted_ = blockEnd_ = 0;
    replySize_ = terminator_ = 0;
    tx = Transaction{probe, {}, 0, Transaction::Kind::TftUpload};
    tx.bindUpload(*this);
    busy_ = true;
    return true;
}

bool TftUpload::validConnection() const noexcept {
    std::string_view reply(reinterpret_cast<const char*>(buffer_), replySize_);
    constexpr auto prefix = transfer::connection;
    if (reply.substr(0, prefix.size()) != prefix)
        return false;
    reply.remove_prefix(prefix.size());
    std::string_view fields[7];
    for (unsigned i = 0; i < 6; ++i) {
        const auto comma = reply.find(',');
        if (comma == std::string_view::npos || comma == 0)
            return false;
        fields[i] = reply.substr(0, comma);
        reply.remove_prefix(comma + 1);
    }
    // Recent panels append a baud capability suffix to the capacity.
    fields[6] = reply.substr(0, reply.find('-'));
    uint32_t capacity = 0;
    if (fields[2] != options_.expectedModel || !decimal(fields[6], capacity) || fileSize_ > capacity)
        return false;
    uint32_t address = 0;
    const auto separator = fields[1].find('-');
    return separator == std::string_view::npos
        || (decimal(fields[1].substr(separator + 1), address) && address == 0);
}

TftUpload::Outcome TftUpload::step(Gateway& gateway, wire::Port& stream, std::uint32_t now,
    std::uint32_t timeout, std::optional<Message>& event) noexcept {
    if (!stream.isOpen() || wire::status(stream) != wire::Status::OK)
        return Outcome::Transport;
    if (!gateway.isTxIdle())
        return Outcome::Pending;

    switch (phase_) {
    case Phase::Probe:
        advance(Phase::ConnectReply, now, timeout);
        [[fallthrough]];
    case Phase::ConnectReply: {
        std::size_t budget = NEX_RX_BYTE_BUDGET;
        uint8_t byte = 0;
        while (budget--) {
            const auto rx = wire::read(stream, &byte, 1);
            if (rx.failed()) return Outcome::Transport;
            if (!rx.count) break;
            if (byte == Physical::TERM_BYTE) {
                if (++terminator_ != Physical::TERM_COUNT)
                    continue;
                const bool connection = replySize_ >= transfer::connection.size() &&
                    std::memcmp(buffer_, transfer::connection.data(), transfer::connection.size()) == 0;
                if (connection) {
                    if (!validConnection())
                        return Outcome::Protocol;
                    if (options_.probeOnly)
                        return Outcome::Success;
                    if (!gateway.pushCommand(UploadInstruction(fileSize_, options_.uploadBaud)))
                        return Outcome::Transport;
                    advance(Phase::UploadInstruction, now, timeout);
                    return Outcome::Pending;
                }
                replySize_ = terminator_ = 0;
                continue;
            }
            if (terminator_ != 0 || replySize_ == sizeof(buffer_))
                return Outcome::Protocol;
            buffer_[replySize_++] = byte;
        }
        break;
    }
    case Phase::UploadInstruction:
        advance(Phase::SwitchToUpload, now, timeout);
        [[fallthrough]];
    case Phase::SwitchToUpload:
    case Phase::SwitchToInitial: {
        const bool starting = phase_ == Phase::SwitchToUpload;
        const auto baud = starting ? options_.uploadBaud : options_.initialBaud;
        const auto changed = options_.initialBaud == options_.uploadBaud ? BaudResult::Ready
            : options_.changeBaud(options_.baudContext, baud);
        if (changed == BaudResult::Failed)
            return Outcome::Transport;
        if (changed == BaudResult::Ready)
            advance(starting ? Phase::InitialAck : Phase::Boot, now,
                starting ? timeout : options_.readyTimeoutMs);
        break;
    }
    case Phase::InitialAck:
    case Phase::PacketAck: {
        uint8_t byte = 0;
        const auto rx = wire::read(stream, &byte, 1);
        if (rx.failed()) return Outcome::Transport;
        if (!rx.count)
            break;
        if (byte != transfer::ack)
            return Outcome::Protocol;
        acknowledged_ = transmitted_;
        if (acknowledged_ == fileSize_)
            advance(Phase::SwitchToInitial, now, timeout);
        else {
            blockEnd_ = acknowledged_ + std::min<uint32_t>(transfer::uploadBlock, fileSize_ - acknowledged_);
            advance(Phase::Send, now, timeout);
        }
        break;
    }
    case Phase::Send: {
        const auto capacity = std::min<std::size_t>(sizeof(buffer_), blockEnd_ - transmitted_);
        if (capacity == 0) {
            advance(Phase::PacketAck, now, timeout);
            return Outcome::Pending;
        }
        const auto got = source_.read(buffer_, capacity);
        if (!got && source_.wouldBlock())
            break; // Keep the original deadline while waiting for a producer.
        if (got == 0 || got > capacity || !gateway.writeTransparentRaw(buffer_, got))
            return Outcome::Transport;
        transmitted_ += static_cast<uint32_t>(got);
        timer_.start(now, timeout);
        break;
    }
    case Phase::Boot: {
        Message message{};
        std::size_t budget = NEX_RX_BYTE_BUDGET;
        if (gateway.receive(message, now, timeout, budget)) {
            event = message;
            const auto* system = std::get_if<msg::evSystem>(&message);
            if (system && system->code == msg::evSystem::Code::NextionReady)
                return Outcome::Success;
        }
        if (gateway.getStatus() != Gateway::Status::OK)
            return Outcome::Transport;
        break;
    }
    }
    return timer_.timedOut(now) ? Outcome::Timeout : Outcome::Pending;
}

} // namespace nex
