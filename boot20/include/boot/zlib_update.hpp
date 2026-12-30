#pragma once
#include "update.hpp"
#include <miniz.h>
#include <new>

namespace boot {
// Optional receiver for an RFC 1950 stream. UpdateManager stays outside this
// decorator, so a retried frame never advances the dictionary twice.
// Memory owns the allocation policy. Only include this header on miniz targets.
template<class Memory>
class ZlibUpdate final : public IFirmwareUpdate {
    struct Workspace {
        tinfl_decompressor decoder;
        uint8_t dictionary[TINFL_LZ_DICT_SIZE];
    };
    IFirmwareUpdate& target_;
    Workspace* work_{};
    uint32_t wire_{}, received_{}, original_{}, produced_{};
    bool done_{};

    void release() noexcept {
        if (work_) {
            work_->~Workspace();
            Memory::release(work_);
            work_ = nullptr;
        }
    }

public:
    static constexpr uint32_t tag = 0x31304c5a; // ZL01
    explicit ZlibUpdate(IFirmwareUpdate& target) : target_(target) {}
    ZlibUpdate(const ZlibUpdate&) = delete;
    ZlibUpdate& operator=(const ZlibUpdate&) = delete;
    ~ZlibUpdate() override { abort(); }
    Capabilities capabilities() const noexcept override {
        auto caps = target_.capabilities();
        caps.zlib = true;
        return caps;
    }
    Status begin(ImageInfo image) noexcept override {
        if (work_)
            return Status::NotReady;
        const auto m = image.metadata;
        if (m.size() < 8 || memcmp(m.data(), "ZL01", 4))
            return Status::InvalidArgument;
        original_ = 0;
        for (unsigned i = 0; i < 4; i++)
            original_ |= uint32_t(m[4 + i]) << (8 * i);
        if (!image.size || image.size >= original_ || original_ > target_.capabilities().capacity)
            return Status::OutOfRange;
        void* mem = Memory::reserve(sizeof(Workspace));
        if (!mem)
            return Status::NoSpace;
        work_ = new (mem) Workspace{};
        tinfl_init(&work_->decoder);
        wire_ = image.size;
        received_ = produced_ = 0;
        done_ = false;
        auto rc = target_.begin({original_, m.subspan(8)});
        if (rc != Status::Ok)
            release();
        return rc;
    }
    Status write(uint32_t off, io::ConstBytes data) noexcept override {
        if (!work_ || done_ || off != received_ || data.empty() || data.size() > wire_ - received_)
            return Status::OutOfRange;
        const bool last = data.size() == wire_ - received_;
        auto* dict = work_->dictionary;
        while (true) {
            size_t in = data.size(), pos = produced_ % sizeof(work_->dictionary);
            size_t out = sizeof(work_->dictionary) - pos;
            // Keep the decoder in streaming mode even on the last block.
            // Otherwise ROM tinfl pads truncated input with zeros. A complete
            // RFC 1950 stream ends explicitly with its Adler-32 trailer.
            auto rc = tinfl_decompress(&work_->decoder, data.data(), &in, dict, dict + pos, &out,
                                       TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_HAS_MORE_INPUT);
            if (rc < 0 || in > data.size() || out > original_ - produced_ ||
                out > sizeof(work_->dictionary) - pos)
                return Status::DataError;
            if (out) {
                auto s = target_.write(produced_, {dict + pos, out});
                // The decoder has consumed input. A nonblocking sink cannot retry it.
                if (s != Status::Ok)
                    return s == Status::WouldBlock ? Status::IoError : s;
                produced_ += out;
            }
            received_ += in;
            data = data.subspan(in);
            if (rc == TINFL_STATUS_DONE) {
                done_ = received_ == wire_ && produced_ == original_;
                return done_ ? Status::Ok : Status::DataError;
            }
            if (rc == TINFL_STATUS_NEEDS_MORE_INPUT)
                return data.empty() && !last ? Status::Ok : Status::DataError;
            if (rc != TINFL_STATUS_HAS_MORE_OUTPUT || (!in && !out))
                return Status::DataError;
        }
    }
    Status finish() noexcept override {
        if (!work_ || !done_)
            return Status::DataError;
        auto s = target_.finish();
        if (s == Status::Ok)
            release();
        return s;
    }
    Status activate() noexcept override { return target_.activate(); }
    void abort() noexcept override {
        if (work_)
            target_.abort();
        release();
    }
    Status confirm() noexcept override { return target_.confirm(); }
};
}
