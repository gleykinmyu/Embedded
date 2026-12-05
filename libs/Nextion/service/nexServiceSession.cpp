#include "nexServiceSession.hpp"
#include "nexTftUpload.hpp"

#include <algorithm>
#include "../core/nexGateway.hpp"
#include "../core/nexTransaction.hpp"

namespace nex::detail {
namespace {

uint32_t crcByte(uint32_t value, uint8_t byte, uint32_t polynomial) noexcept {
    value ^= byte;
    for (unsigned bit = 0; bit < 8; ++bit)
        value = (value >> 1) ^ ((value & 1u) ? polynomial : 0u);
    return value;
}

} // namespace

bool ServiceSession::accepts(const Transaction& tx) const noexcept {
    const auto spec = tx.command().transfer();
    if (tx.kind == Transaction::Kind::TftUpload)
        return !blocked_ && spec.mode == Command::TransferMode::Upload
            && tx.upload() != nullptr && tx.upload()->busy();
    if (blocked_ || spec.count == 0)
        return false;
    if (tx.kind == Transaction::Kind::RawDataRx)
        return spec.mode == Command::TransferMode::Rx && tx.rxBuffer() != nullptr
            && (spec.crc == 0 || spec.crc == 1 || spec.crc == 10);
    if (tx.kind != Transaction::Kind::TransparentTx || tx.txBuffer() == nullptr)
        return false;
    if (spec.mode == Command::TransferMode::FileTx)
        return spec.count <= 4096u * 65536u;
    if (spec.mode != Command::TransferMode::Tx || spec.count >= 1024)
        return false;
    TxFrame preamble{};
    return tx.command().serialize(preamble)
        && preamble.length + Physical::TERM_COUNT + spec.count < 1024u;
}

bool ServiceSession::startFilePacket(Gateway& gateway, uint32_t count) noexcept {
    constexpr uint8_t prefix[]{0x3a, 0xa1, 0xbb, 0x44, 0x7f, 0xff, 0xfe, 0x00};
    std::copy_n(prefix, sizeof(prefix), header_);
    packetBytes_ = static_cast<uint16_t>(std::min<uint32_t>(4096, count - received_));
    header_[8] = static_cast<uint8_t>(packet_);
    header_[9] = static_cast<uint8_t>(packet_ >> 8);
    header_[10] = static_cast<uint8_t>(packetBytes_);
    header_[11] = static_cast<uint8_t>(packetBytes_ >> 8);
    phase_ = Phase::FileHeader;
    return gateway.writeTransparentRaw(header_, sizeof(header_));
}

ServiceHooks::Outcome ServiceSession::step(const Transaction& tx, Gateway& gateway,
    BIF::IByteStream& stream, MISC::time_t now, MISC::time_t timeout,
    std::optional<Message>& event) noexcept {
    if (tx.kind == Transaction::Kind::TftUpload)
        return tx.upload()->step(gateway, stream, now, timeout, event);
    if (!stream.isOpen() || stream.getStatus() != BIF::IByteStream::Status::OK)
        return Outcome::Transport;
    if (!gateway.isTxIdle())
        return Outcome::Pending;

    const auto spec = tx.command().transfer();
    if (phase_ == Phase::Preamble) {
        phase_ = tx.kind == Transaction::Kind::RawDataRx ? Phase::Reading : Phase::Ready;
        timer_.start(now, timeout);
        checksum_ = spec.crc == 1 ? 0xffffu : 0xffffffffu;
    } else if (phase_ == Phase::Sending) {
        phase_ = Phase::Done;
        timer_.start(now, timeout);
    }

    if (phase_ == Phase::FileHeader) {
        if (!gateway.writeTransparentRaw(tx.txBuffer() + received_, packetBytes_))
            return Outcome::Transport;
        phase_ = Phase::FileData;
        return Outcome::Pending;
    }
    if (phase_ == Phase::FileData) {
        phase_ = Phase::FileAck;
        timer_.start(now, timeout);
    }
    if (phase_ == Phase::FileAck) {
        uint8_t ack = 0;
        if (stream.read(&ack, 1) != 1)
            return timer_.timedOut(now) ? Outcome::Timeout : Outcome::Pending;
        if (ack != 0x05)
            return Outcome::Protocol;
        received_ += packetBytes_;
        if (received_ < spec.count) {
            ++packet_;
            return startFilePacket(gateway, spec.count) ? Outcome::Pending : Outcome::Transport;
        }
        phase_ = Phase::Done;
        timer_.start(now, timeout);
    }

    if (phase_ == Phase::Reading) {
        std::size_t budget = NEX_RX_BYTE_BUDGET;
        const auto count = std::min<std::size_t>(budget, spec.count - received_);
        const auto got = count ? stream.read(tx.rxBuffer() + received_, count) : 0;
        if (spec.crc != 0) {
            const uint32_t polynomial = spec.crc == 1 ? 0xa001u : 0xedb88320u;
            for (std::size_t i = 0; i < got; ++i)
                checksum_ = crcByte(checksum_, tx.rxBuffer()[received_ + i], polynomial);
        }
        if (got)
            timer_.start(now, timeout);
        received_ += static_cast<uint32_t>(got);
        budget -= got;
        if (received_ == spec.count) {
            const unsigned size = spec.crc == 0 ? 0u : spec.crc == 1 ? 2u : 4u;
            while (trailerBytes_ < size && budget != 0) {
                uint8_t byte = 0;
                if (stream.read(&byte, 1) != 1)
                    break;
                trailer_ |= static_cast<uint32_t>(byte) << (8u * trailerBytes_++);
                --budget;
                timer_.start(now, timeout);
            }
            if (trailerBytes_ == size) {
                const uint32_t expected = spec.crc == 1 ? checksum_ : checksum_ ^ 0xffffffffu;
                return size == 0 || trailer_ == expected ? Outcome::Success : Outcome::Protocol;
            }
        }
    } else {
        Message message{};
        std::size_t budget = NEX_RX_BYTE_BUDGET;
        if (gateway.receive(message, now, timeout, budget)) {
            if (const auto* control = std::get_if<msg::evTransparent>(&message)) {
                using Code = msg::evTransparent::Code;
                if (phase_ == Phase::Ready && control->code == Code::ReadyToReceive) {
                    if (spec.mode == Command::TransferMode::FileTx)
                        return startFilePacket(gateway, spec.count) ? Outcome::Pending : Outcome::Transport;
                    if (!gateway.writeTransparentRaw(tx.txBuffer(), spec.count))
                        return Outcome::Transport;
                    phase_ = Phase::Sending;
                    return Outcome::Pending;
                }
                return phase_ == Phase::Done && control->code == Code::BlockComplete
                    ? Outcome::Success : Outcome::Protocol;
            }
            if (const auto* status = std::get_if<msg::Status>(&message); status && !status->isOK())
                return Outcome::Protocol;
            if (const auto* system = std::get_if<msg::evSystem>(&message)) {
                using Code = msg::evSystem::Code;
                if (system->code == Code::StartupPreamble || system->code == Code::NextionReady)
                    return Outcome::Protocol;
            }
            event = message;
        }
        if (gateway.getStatus() != Gateway::Status::OK)
            return Outcome::Transport;
    }
    return timer_.timedOut(now) ? Outcome::Timeout : Outcome::Pending;
}

void ServiceSession::finish(const Transaction& tx, bool uncertain) noexcept {
    if (tx.kind == Transaction::Kind::TftUpload && tx.upload())
        tx.upload()->busy_ = false;
    reset();
    blocked_ = blocked_ || uncertain;
}

void ServiceSession::reset() noexcept {
    phase_ = Phase::Preamble;
    timer_.stop();
    received_ = 0;
    checksum_ = 0;
    trailer_ = 0;
    trailerBytes_ = 0;
    packet_ = 0;
    packetBytes_ = 0;
}

} // namespace nex::detail
