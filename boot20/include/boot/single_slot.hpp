#pragma once
#include "update.hpp"
#include <io/bytes.hpp>
#include <io/status.hpp>
#include <algorithm>
#include <array>
#include <cstring>

namespace boot {
// Little-endian magic, board ID, load address, byte count, version,
// SHA-256 of the payload and a signature over the preceding 52 bytes.
using Manifest = std::array<std::uint8_t, 116>;
constexpr std::uint32_t word(io::ConstBytes bytes, std::size_t offset) noexcept {
    return std::uint32_t(bytes[offset]) | (std::uint32_t(bytes[offset + 1]) << 8) |
           (std::uint32_t(bytes[offset + 2]) << 16) | (std::uint32_t(bytes[offset + 3]) << 24);
}

// Flash exposes only the metadata and application partitions. Its writes
// are synchronous. Auth verifies both the signed description and stored bytes.
template<class Flash, class Auth>
class SingleSlot final : public IFirmwareUpdate {
    using Status = io::Status;
    Flash& flash_;
    Auth& auth_;
    Manifest pending_{};
    std::size_t written_{};
    bool active_{};

    bool accepts(const Manifest& m) const noexcept {
        auto n = word(m, 12);
        return word(m, 0) == 0x31544f42 && word(m, 4) == Flash::board &&
               word(m, 8) == Flash::base && n >= 8 && n <= Flash::capacity && word(m, 16) != 0 &&
               auth_.signature(io::ConstBytes(m).first(52), io::ConstBytes(m).subspan(52));
    }
    bool valid(const Manifest& m) const noexcept {
        const auto image = flash_.image(word(m, 12));
        return image.size() == word(m, 12) && flash_.executable(image) &&
               auth_.digest(image, io::ConstBytes(m).subspan(20, 32));
    }

public:
    SingleSlot(Flash& flash, Auth& auth) noexcept : flash_(flash), auth_(auth) {}
    SingleSlot(const SingleSlot&) = delete;
    SingleSlot& operator=(const SingleSlot&) = delete;

    [[nodiscard]] bool bootable() const noexcept {
        Manifest stored{};
        return !active_ && flash_.metadata(stored) && accepts(stored) && valid(stored);
    }
    Capabilities capabilities() const noexcept override {
        return {Flash::capacity, Flash::board, false, false, true};
    }
    Status begin(ImageInfo info) noexcept override {
        Manifest m{};
        if (info.metadata.size() != m.size())
            return Status::InvalidArgument;
        std::copy(info.metadata.begin(), info.metadata.end(), m.begin());
        if (info.size != word(m, 12))
            return Status::InvalidArgument;
        return begin(m);
    }
    Status write(uint32_t offset, io::ConstBytes data) noexcept override {
        if (offset != written_)
            return Status::OutOfRange;
        return append(data);
    }
    Status activate() noexcept override { return bootable() ? Status::Ok : Status::DataError; }
    void abort() noexcept override { active_ = false; }
    [[nodiscard]] Status begin(const Manifest& m) noexcept {
        if (active_)
            return Status::NotReady;
        pending_ = m;
        if (!accepts(pending_))
            return Status::AccessDenied;
        if (!flash_.eraseMetadata())
            return Status::IoError;
        Manifest erased{};
        if (!flash_.metadata(erased) ||
            !std::all_of(erased.begin(), erased.end(), [](auto b) { return b == 0xff; }))
            return Status::IoError;
        if (!flash_.eraseImage(word(pending_, 12)))
            return Status::IoError;
        written_ = 0;
        active_ = true;
        return Status::Ok;
    }
    [[nodiscard]] std::size_t remaining() const noexcept {
        return active_ ? word(pending_, 12) - written_ : 0;
    }
    [[nodiscard]] Status append(io::ConstBytes data) noexcept {
        if (!active_)
            return Status::NotReady;
        if (data.size() > remaining()) {
            abort();
            return Status::OutOfRange;
        }
        if (!data.empty() && !flash_.writeImage(written_, data)) {
            abort();
            return Status::IoError;
        }
        written_ += data.size();
        return Status::Ok;
    }
    [[nodiscard]] Status finish() noexcept override {
        if (!active_ || remaining())
            return Status::NotReady;
        abort();
        if (!valid(pending_))
            return Status::DataError;
        // The magic is the commit record. Program it last, after readback.
        const io::ConstBytes m(pending_);
        Manifest copy{};
        if (!flash_.writeMetadata(4, m.subspan(4)) || !flash_.metadata(copy) ||
            !std::equal(copy.begin() + 4, copy.end(), pending_.begin() + 4) ||
            !flash_.writeMetadata(0, m.first(4)) || !flash_.metadata(copy) || copy != pending_)
            return Status::IoError;
        return Status::Ok;
    }
};
} // namespace boot
