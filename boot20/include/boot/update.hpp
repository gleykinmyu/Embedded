#pragma once
#include <io/status.hpp>
#include <io/bytes.hpp>
#include <algorithm>
#include <array>

namespace boot {
using io::Status;
using std::uint32_t;
using std::uint8_t;

struct Capabilities {
    uint32_t capacity;
    uint32_t board;
    bool confirmation{};
    bool rollback{};
    bool commitsOnFinish{};
};
struct ImageInfo {
    uint32_t size;
    io::ConstBytes metadata;
};
enum class State : uint8_t { Idle, Receiving, Verified, Activated };
struct Progress {
    State state{};
    uint32_t offset{}, size{};
};

// Calls are serialized by the application. Buffers are borrowed only for the call.
// WouldBlock means no change; retry the same operation. activate prepares a
// boot target; reset or handoff must wait for the transport acknowledgement.
struct IFirmwareUpdate {
    virtual ~IFirmwareUpdate() = default;
    virtual Capabilities capabilities() const noexcept = 0;
    virtual Status begin(ImageInfo image) noexcept = 0;
    virtual Status write(uint32_t offset, io::ConstBytes data) noexcept = 0;
    virtual Status finish() noexcept = 0;
    virtual Status activate() noexcept = 0;
    virtual void abort() noexcept = 0;
    virtual Status confirm() noexcept { return Status::Unsupported; }
};

// A nonzero owner identifies an adapter/session, never an ID from the wire.
template<std::size_t Block = 128>
class UpdateManager {
    static_assert(Block > 0 && Block <= 65535);
    IFirmwareUpdate& backend_;
    uint32_t owner_{};
    Progress progress_{};
    std::array<uint8_t, Block> last_{};
    std::size_t length_{};
    Status failure(Status s) noexcept {
        if (s != Status::WouldBlock)
            disconnect(owner_);
        return s;
    }

public:
    static constexpr auto maxBlock = Block;
    explicit UpdateManager(IFirmwareUpdate& backend) noexcept : backend_(backend) {}
    UpdateManager(const UpdateManager&) = delete;
    UpdateManager& operator=(const UpdateManager&) = delete;
    Capabilities capabilities() const noexcept { return backend_.capabilities(); }
    Progress progress() const noexcept { return progress_; }
    bool owns(uint32_t id) const noexcept { return id && id == owner_; }
    // Activation is terminal until handoff. Losing the transport cannot
    // revoke the selection or allow a second erase while draining the ACK.
    void disconnect(uint32_t id) noexcept {
        if (!owns(id) || progress_.state == State::Activated)
            return;
        if (progress_.state == State::Receiving)
            backend_.abort();
        owner_ = 0;
        progress_ = {};
        length_ = 0;
    }
    Status cancel(uint32_t id) noexcept {
        if (!owns(id))
            return Status::AccessDenied;
        if (progress_.state != State::Receiving)
            return Status::NotReady;
        disconnect(id);
        return Status::Ok;
    }
    Status close(uint32_t id) noexcept {
        if (!owns(id))
            return Status::AccessDenied;
        if (progress_.state != State::Verified)
            return Status::NotReady;
        disconnect(id);
        return Status::Ok;
    }
    Status begin(uint32_t id, ImageInfo image) noexcept {
        if (!id || owner_)
            return Status::AccessDenied;
        if (!image.size || image.size > capabilities().capacity)
            return Status::OutOfRange;
        auto s = backend_.begin(image);
        if (s == Status::Ok) {
            owner_ = id;
            progress_ = {State::Receiving, 0, image.size};
        }
        return s;
    }
    Status write(uint32_t id, uint32_t offset, io::ConstBytes data) noexcept {
        if (!owns(id))
            return Status::AccessDenied;
        if (progress_.state != State::Receiving)
            return Status::NotReady;
        if (data.empty() || data.size() > Block)
            return Status::InvalidArgument;
        if (offset != progress_.offset) {
            if (data.size() == length_ && offset == progress_.offset - length_ &&
                std::equal(data.begin(), data.end(), last_.begin()))
                return Status::Ok;
            return Status::OutOfRange;
        }
        if (data.size() > progress_.size - offset)
            return Status::OutOfRange;
        auto s = backend_.write(offset, data);
        if (s != Status::Ok)
            return failure(s);
        std::copy(data.begin(), data.end(), last_.begin());
        length_ = data.size();
        progress_.offset += length_;
        return Status::Ok;
    }
    Status finish(uint32_t id) noexcept {
        if (!owns(id))
            return Status::AccessDenied;
        if (progress_.state == State::Verified)
            return Status::Ok;
        if (progress_.state != State::Receiving || progress_.offset != progress_.size)
            return Status::NotReady;
        auto s = backend_.finish();
        if (s != Status::Ok)
            return failure(s);
        progress_.state = State::Verified;
        return Status::Ok;
    }
    Status activate(uint32_t id) noexcept {
        if (!owns(id))
            return Status::AccessDenied;
        if (progress_.state == State::Activated)
            return Status::Ok;
        if (progress_.state != State::Verified)
            return Status::NotReady;
        auto s = backend_.activate();
        if (s == Status::Ok)
            progress_.state = State::Activated;
        return s;
    }
    Status confirm() noexcept { return owner_ ? Status::NotReady : backend_.confirm(); }
};
}
