#pragma once
#include "update.hpp"

namespace boot {
// MSB-first Heatshrink stream. The circular history also stages sequential
// writes. UpdateManager filters repeated wire blocks before decoding.
template<unsigned W>
class HeatshrinkUpdate final : public IFirmwareUpdate {
    static_assert(W >= 8 && W <= 10, "Supported history sizes are 256, 512 and 1024");
    static constexpr unsigned L = W == 10 ? 4 : 3;
    static constexpr uint16_t window = 1u << W;
    IFirmwareUpdate& target_;
    uint8_t history_[window];
    uint32_t wire_{}, received_{}, original_{}, produced_{};
    uint16_t token_{};
    uint8_t bits_{}, need_{};
    bool active_{};

    Status flush(uint16_t n) noexcept {
        auto rc = target_.write(produced_ - n, {history_, n});
        return rc == Status::WouldBlock ? Status::IoError : rc;
    }
    Status emit(uint8_t value) noexcept {
        history_[produced_ & (window - 1)] = value;
        ++produced_;
        if (!(produced_ & (window - 1)))
            return flush(window);
        return Status::Ok;
    }
    Status decode() noexcept {
        if (need_ == 9)
            return emit(uint8_t(token_));
        const uint16_t distance = (token_ >> L) + 1;
        uint8_t count = (token_ & ((1u << L) - 1)) + 1;
        if (count > original_ - produced_)
            return Status::DataError;
        while (count--) {
            auto rc = emit(history_[(produced_ - distance) & (window - 1)]);
            if (rc != Status::Ok)
                return rc;
        }
        return Status::Ok;
    }

public:
    static constexpr uint32_t tag = 0x31305348; // HS01
    explicit HeatshrinkUpdate(IFirmwareUpdate& target) : target_(target) {}
    HeatshrinkUpdate(const HeatshrinkUpdate&) = delete;
    HeatshrinkUpdate& operator=(const HeatshrinkUpdate&) = delete;
    ~HeatshrinkUpdate() override { abort(); }
    Capabilities capabilities() const noexcept override {
        auto caps = target_.capabilities();
        caps.heatshrink = W - 7;
        return caps;
    }
    Status begin(ImageInfo image) noexcept override {
        if (active_)
            return Status::NotReady;
        auto m = image.metadata;
        if (m.size() < 10 || memcmp(m.data(), "HS01", 4) || m.data()[8] != W || m.data()[9] != L)
            return Status::InvalidArgument;
        original_ = 0;
        for (unsigned i = 0; i < 4; ++i)
            original_ |= uint32_t(m.data()[4 + i]) << (8 * i);
        if (!image.size || image.size >= original_ || original_ > target_.capabilities().capacity)
            return Status::OutOfRange;
        auto rc = target_.begin({original_, {m.data() + 10, m.size() - 10}});
        if (rc != Status::Ok)
            return rc;
        memset(history_, 0, window);
        wire_ = image.size;
        produced_ = received_ = token_ = bits_ = need_ = 0;
        active_ = true;
        return Status::Ok;
    }
    Status write(uint32_t off, io::ConstBytes data) noexcept override {
        if (!active_ || off != received_ || data.empty() || data.size() > wire_ - received_)
            return Status::OutOfRange;
        for (size_t i = 0; i < data.size(); ++i) {
            uint8_t b = data.data()[i];
            ++received_;
            for (uint8_t left = 8; left; --left) {
                if (!bits_)
                    need_ = (b & 128) ? 9 : 1 + W + L;
                token_ = uint16_t((token_ << 1) | (b >> 7));
                b = uint8_t(b << 1);
                if (++bits_ != need_)
                    continue;
                auto rc = decode();
                if (rc != Status::Ok)
                    return rc;
                if (produced_ == original_) {
                    // Keep the token pending until padding and the final write succeed.
                    if (b || received_ != wire_)
                        return Status::DataError;
                    const uint16_t tail = produced_ & (window - 1);
                    if (tail && (rc = flush(tail)) != Status::Ok)
                        return rc;
                    bits_ = 0;
                    return Status::Ok;
                }
                bits_ = 0;
                token_ = 0;
            }
        }
        return received_ == wire_ ? Status::DataError : Status::Ok;
    }
    Status finish() noexcept override {
        if (!active_ || produced_ != original_ || received_ != wire_ || bits_)
            return Status::DataError;
        auto rc = target_.finish();
        if (rc == Status::Ok)
            active_ = false;
        return rc;
    }
    Status activate() noexcept override { return target_.activate(); }
    void abort() noexcept override {
        if (active_)
            target_.abort();
        active_ = false;
    }
    Status confirm() noexcept override { return target_.confirm(); }
};
}
