#pragma once
#include <io/status_code.hpp>
#include <io/bytes.hpp>
#include "owner.hpp"
#include <stddef.h>
#include <string.h>

namespace boot {
using io::Status;

struct Capabilities {
    uint32_t capacity;
    uint32_t board;
    bool confirmation{};
    bool rollback{};
    bool commitsOnFinish{};
    bool zlib{};
    uint8_t heatshrink{}; // 0 disabled, 1..3 encode window bits 8..10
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

// No storage in the disabled profile. The tag identifies a stream, not an owner.
template<bool Enabled> struct ResumeTag {
    void remember(io::ConstBytes) {}
    bool matches(io::ConstBytes) const { return false; }
    bool retained() const { return false; }
};
template<> struct ResumeTag<true> {
    uint8_t bytes[12]{};
    bool valid{};
    void remember(io::ConstBytes tag) {
        valid = tag.size() == sizeof bytes;
        if (valid)
            memcpy(bytes, tag.data(), sizeof bytes);
    }
    bool matches(io::ConstBytes tag) const {
        return valid && tag.size() == sizeof bytes && !memcmp(bytes, tag.data(), sizeof bytes);
    }
    bool retained() const { return valid; }
};

// A nonzero owner identifies an adapter/session, never an ID from the wire.
template<size_t Block = 128, bool Resume = false>
class UpdateManager : private ResumeTag<Resume> {
    static_assert(Block > 0 && Block <= 65535, "Invalid update block size");
    IFirmwareUpdate& backend_;
    UpdateOwner owner_;
    Progress progress_{};
    uint8_t last_[Block]; // Only length_ initialized bytes are compared.
    size_t length_{};
    Status failure(Status s) noexcept {
        if (s != Status::WouldBlock)
            disconnect(activeOwner());
        return s;
    }

public:
    static constexpr auto maxBlock = Block;
    explicit UpdateManager(IFirmwareUpdate& backend) noexcept : backend_(backend) {}
    UpdateManager(const UpdateManager&) = delete;
    UpdateManager& operator=(const UpdateManager&) = delete;
    Capabilities capabilities() const noexcept { return backend_.capabilities(); }
    Progress progress() const noexcept { return progress_; }
    // Only these advisory reads are concurrent. Serialize protocol calls as before.
    uint32_t activeOwner() const noexcept { return owner_.load(); }
    bool busy() const noexcept { return activeOwner() != 0; }
    bool owns(uint32_t id) const noexcept { return id && id == activeOwner(); }
    // Activation is terminal until handoff. Losing the transport cannot
    // revoke the selection or allow a second erase while draining the ACK.
    void disconnect(uint32_t id) noexcept {
        if (!owns(id) || progress_.state == State::Activated)
            return;
        if (progress_.state == State::Receiving)
            backend_.abort();
        progress_ = {};
        length_ = 0;
        owner_.store(0);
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
    bool resumable() const noexcept {
        return progress_.state == State::Receiving && this->retained();
    }
    Status resume(uint32_t id, uint32_t size, io::ConstBytes tag) const noexcept {
        return owns(id) && resumable() && progress_.size == size && this->matches(tag)
                   ? Status::Ok : Status::AccessDenied;
    }
    Status begin(uint32_t id, ImageInfo image, io::ConstBytes tag = {}) noexcept {
        if (!tag.empty() && (!Resume || tag.size() != 12))
            return Status::InvalidArgument;
        if (!id || busy())
            return Status::AccessDenied;
        if (!image.size || image.size > capabilities().capacity)
            return Status::OutOfRange;
        this->remember(tag);
        owner_.store(id); // Quiesce other tasks before the first flash operation.
        auto s = backend_.begin(image);
        if (s == Status::Ok)
            progress_ = {State::Receiving, 0, image.size};
        else
            owner_.store(0);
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
                memcmp(data.data(), last_, length_) == 0)
                return Status::Ok;
            return Status::OutOfRange;
        }
        if (data.size() > progress_.size - offset)
            return Status::OutOfRange;
        auto s = backend_.write(offset, data);
        if (s != Status::Ok)
            return failure(s);
        memcpy(last_, data.data(), data.size());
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
    Status confirm() noexcept { return busy() ? Status::NotReady : backend_.confirm(); }
};
}
