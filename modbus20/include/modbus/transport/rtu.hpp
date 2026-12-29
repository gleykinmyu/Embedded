#pragma once
#include <misc/time.hpp>
#include <serial/port.hpp>
#include <array>

namespace modbus {
template<size_t Rx = 256, size_t Tx = 256>
struct Workspace {
    static_assert(Rx >= 4 && Rx <= 256 && Tx >= 5 && Tx <= 256);
    std::array<uint8_t, Rx> rx{};
    std::array<uint8_t, Tx> tx{};
};
struct FrameInfo {
    size_t size;
    misc::Micros end;
};
enum class ArbitrationKind : uint8_t { Events, Discovery, LegacyDiscovery };
struct IFrameReceiver {
    virtual ~IFrameReceiver() = default;
    // Optional for shared lines. Called on loss or withdrawal after a missed slot.
    virtual void arbitrationLost(misc::Micros, ArbitrationKind) noexcept {}
    // One complete ADU. On WouldBlock, retain any partial data until the next call.
    virtual io::Result<FrameInfo> receive(io::Bytes buffer) noexcept = 0;
};

// For drivers with timestamped RX chunks. After an overrun, drop through the
// next known boundary. Never interpret a suffix of a damaged frame as a new ADU.
class FrameReceiver {
    size_t count = 0;
    bool dropping = false;

public:
    void reset() noexcept {
        count = 0;
        dropping = false;
    }
    void invalidate() noexcept {
        count = 0;
        dropping = true;
    }
    io::Result<FrameInfo> append(io::Bytes target, io::ConstBytes chunk, bool boundary,
                                 misc::Micros end) noexcept {
        if (count > target.size() || chunk.size() > target.size() - count)
            invalidate();
        if (!dropping) {
            for (auto byte : chunk)
                target[count++] = byte;
        }
        if (!boundary)
            return {io::Status::WouldBlock, {}};
        auto status = dropping ? io::Status::Overflow : io::Status::Ok;
        auto n = count;
        reset();
        return {status, {n, end}};
    }
};

// One owner. sync() must mean physical TX completion. On fatal errors the
// driver must cancel queued TX and recover the receiver before the next frame.
struct RtuTransport {
    io::IByteStream& port;
    misc::MicrosFn micros;
    IFrameReceiver* receiver = nullptr;
    serial::IDirectionControl* direction = nullptr;
};

class RtuLink {
    RtuTransport transport;
    size_t offset = 0;
    bool driving = false;

public:
    explicit RtuLink(RtuTransport t) : transport(t) {}
    RtuLink(const RtuLink&) = delete;
    RtuLink& operator=(const RtuLink&) = delete;
    misc::Micros now() const noexcept { return transport.micros(); }
    bool valid() const noexcept { return transport.micros != nullptr; }
    void arbitrationLost(misc::Micros when, ArbitrationKind kind) noexcept {
        if (transport.receiver)
            transport.receiver->arbitrationLost(when, kind);
    }
    io::Result<FrameInfo> receive(io::Bytes data) {
        if (!transport.receiver)
            return {io::Status::WouldBlock, {}};
        return transport.receiver->receive(data);
    }
    io::Status cancel() {
        offset = 0;
        if (!driving)
            return io::Status::Ok;
        auto status = transport.direction->setDirection(serial::Direction::Receive);
        if (status == io::Status::Ok)
            driving = false;
        return status;
    }
    io::Status transmit(io::ConstBytes frame) {
        using io::Status;
        if (transport.direction && !driving) {
            auto status = transport.direction->setDirection(serial::Direction::Transmit);
            if (status != Status::Ok)
                return status;
            driving = true;
        }
        if (offset < frame.size()) {
            auto tail = frame.subspan(offset);
            auto r = transport.port.write(tail);
            if (r.value > tail.size())
                return Status::IoError;
            offset += r.value;
            if (!r && r.status != Status::WouldBlock)
                return r.status;
            if (offset < frame.size())
                return Status::WouldBlock;
        }
        return transport.port.sync();
    }
};
} // namespace modbus
