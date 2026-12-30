#pragma once
#include "block.hpp"
#include <cstring>

namespace io::block {
// Caller owns the storage. Initialization never changes its contents.
class RamDisk final : public IBlockDevice {
    Bytes storage_;
    State state_ = State::Uninitialized;
    Status check(Address first, size_t n, misc::Millis ms) const noexcept {
        if (ms > kMaxTimeout || !n || n % 512)
            return Status::InvalidArgument;
        if (state_ != State::Ready)
            return Status::NotReady;
        auto count = storage_.size() / 512;
        return first < count && n / 512 <= count - first ? Status::Ok : Status::OutOfRange;
    }

public:
    explicit RamDisk(Bytes storage) : storage_(storage) {}
    State state() const noexcept override { return state_; }
    Result<Layout> layout() const noexcept override {
        if (state_ != State::Ready)
            return {Status::NotReady, {}};
        return {Status::Ok, {512, static_cast<uint32_t>(storage_.size() / 512)}};
    }
    Status initialize(misc::Millis ms) noexcept override {
        if (ms > kMaxTimeout || storage_.empty() || storage_.size() % 512 ||
            storage_.size() / 512 > UINT32_MAX)
            return Status::InvalidArgument;
        state_ = State::Ready;
        return Status::Ok;
    }
    void deinitialize() noexcept override { state_ = State::Uninitialized; }
    Status sync(misc::Millis ms) noexcept override { return check(0, 512, ms); }
    Status read(Address first, Bytes data, misc::Millis ms) noexcept override {
        auto s = check(first, data.size(), ms);
        if (s == Status::Ok)
            std::memmove(data.data(), storage_.data() + size_t(first) * 512, data.size());
        return s;
    }
    Status write(Address first, ConstBytes data, misc::Millis ms) noexcept override {
        auto s = check(first, data.size(), ms);
        if (s == Status::Ok)
            std::memmove(storage_.data() + size_t(first) * 512, data.data(), data.size());
        return s;
    }
};
}
