#pragma once
#include "update.hpp"
#include <io/stream.hpp>
#include <array>
#include <algorithm>

namespace boot {
enum class Command : uint8_t { Info = 1, Begin, Write, Progress, Finish, Activate, Abort, Close, BeginTagged, Resume };
namespace compact {
constexpr std::uint16_t crc(io::ConstBytes bytes) noexcept {
    std::uint16_t c = 0xffff;
    for (auto b : bytes) {
        c ^= std::uint16_t(b) << 8;
        for (int i = 0; i < 8; ++i)
            c = (c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1;
    }
    return c;
}
inline uint32_t get(const uint8_t* p) noexcept {
    uint32_t n = 0;
    for (unsigned i = 0; i < 4; i++)
        n |= uint32_t(p[i]) << (8 * i);
    return n;
}
inline void put(uint8_t* p, uint32_t n) noexcept {
    for (unsigned i = 0; i < 4; i++)
        p[i] = uint8_t(n >> (8 * i));
}
constexpr uint8_t code(Status s) noexcept {
    switch (s) {
    case Status::Ok:
        return 0;
    case Status::WouldBlock:
        return 1;
    case Status::NotReady:
        return 2;
    case Status::InvalidArgument:
        return 3;
    case Status::OutOfRange:
        return 4;
    case Status::AccessDenied:
        return 5;
    case Status::DataError:
        return 6;
    case Status::Unsupported:
        return 7;
    default:
        return 8;
    }
}
}

// Stop and wait. One bounded read or write per poll, no reads while replying.
template<std::size_t Block = 128, bool Resume = false>
class Compact {
    static_assert(Block <= 255);
    UpdateManager<Block, Resume>& manager_;
    uint32_t id_;
    std::array<uint8_t, 9 + std::max<std::size_t>(116, Block)> frame_{};
    std::array<uint8_t, 22> reply_{};
    std::size_t used_{}, sent_{}, size_{};
    Status dispatch(Command cmd, uint32_t off, io::ConstBytes body) noexcept {
        if constexpr (Resume) {
            if (cmd == Command::BeginTagged) {
                if (body.size() < 12)
                    return Status::InvalidArgument;
                return manager_.begin(id_, {off, body.subspan(12)}, body.first(12));
            }
            if (cmd == Command::Resume)
                return manager_.resume(id_, off, body);
        }
        if (cmd == Command::Begin)
            return manager_.begin(id_, {off, body});
        if (cmd == Command::Write)
            return manager_.write(id_, off, body);
        if (off || !body.empty())
            return Status::InvalidArgument;
        switch (cmd) {
        case Command::Info:
        case Command::Progress:
            return Status::Ok;
        case Command::Finish:
            return manager_.finish(id_);
        case Command::Activate:
            return manager_.activate(id_);
        case Command::Abort:
            return manager_.cancel(id_);
        case Command::Close:
            return manager_.close(id_);
        default:
            return Status::Unsupported;
        }
    }
    void respond(Status s) noexcept {
        auto p = manager_.progress();
        reply_[0] = 0xa5;
        reply_[1] = frame_[1] | 0x80;
        compact::put(reply_.data() + 2, p.offset);
        reply_[6] = 2;
        reply_[7] = compact::code(s);
        reply_[8] = uint8_t(p.state);
        if (frame_[1] == uint8_t(Command::Info)) {
            auto a = manager_.capabilities();
            reply_[6] = 13;
            reply_[9] = 1;
            reply_[10] = Block;
            compact::put(reply_.data() + 11, a.board);
            compact::put(reply_.data() + 15, a.capacity);
            reply_[19] = a.confirmation | (a.rollback << 1) | (a.commitsOnFinish << 2) |
                         (a.zlib << 3) | (a.heatshrink << 4) | (Resume ? 64 : 0);
        }
        size_ = 9 + reply_[6];
        sent_ = used_ = 0;
        auto c = compact::crc(io::ConstBytes(reply_).first(size_ - 2));
        reply_[size_ - 2] = uint8_t(c);
        reply_[size_ - 1] = uint8_t(c >> 8);
    }

public:
    Compact(UpdateManager<Block, Resume>& m, uint32_t id) noexcept : manager_(m), id_(id) {}
    Compact(const Compact&) = delete;
    Compact& operator=(const Compact&) = delete;
    void reset() noexcept {
        manager_.disconnect(id_);
        used_ = sent_ = size_ = 0;
    }
    bool pending() const noexcept { return sent_ < size_; }
    void discardPartial() noexcept { used_ = 0; }
    bool partial() const noexcept { return used_ != 0; }
    Status poll(io::IByteStream& port) noexcept {
        const bool tx = pending();
        auto count = tx ? size_ - sent_ : (used_ < 7 ? 7u : 9u + frame_[6]) - used_;
        auto r = tx ? port.write({reply_.data() + sent_, count})
                    : port.read({frame_.data() + used_, count});
        if (r.value > count || (r.status != Status::Ok && r.status != Status::WouldBlock)) {
            reset();
            return r.value > count ? Status::Overflow : r.status;
        }
        if (!r.value)
            return Status::WouldBlock;
        if (tx) {
            sent_ += r.value;
            return Status::Ok;
        }
        used_ += r.value;
        // Only search within an incomplete or invalid header. The payload
        // can contain arbitrary bytes, including valid nested frames.
        if (used_ <= 7 && (frame_[0] != 0xa5 ||
                           (used_ == 7 && frame_[6] > frame_.size() - 9))) {
            auto end = frame_.begin() + used_;
            auto next = std::find(frame_.begin() + 1, end, 0xa5);
            used_ = std::size_t(end - next);
            std::move(next, end, frame_.begin());
        }
        if (used_ < 7)
            return Status::Ok;
        if (used_ == 9u + frame_[6]) {
            auto c = compact::crc(io::ConstBytes(frame_).first(used_ - 2));
            if (frame_[used_ - 2] != uint8_t(c) || frame_[used_ - 1] != uint8_t(c >> 8))
                respond(Status::DataError);
            else
                respond(dispatch(Command(frame_[1]), compact::get(frame_.data() + 2),
                                 {frame_.data() + 7, frame_[6]}));
        }
        return Status::Ok;
    }
};
} // namespace boot
