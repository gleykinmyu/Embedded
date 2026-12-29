#pragma once
#include "channel.hpp"
#include <modbus/register_access.hpp>

namespace boot {
// A complete Compact v1 request per FC16, followed by FC04 of the reply.
// Words carry the first byte in the high octet. Odd frames end in a zero pad.
// The caller serializes register dispatch and poll() in the same task.
template<std::size_t Block = 128, bool Resume = false>
class ModbusAdapter final : private io::IByteStream {
    static_assert(Block <= 237); // 123 registers less the 9-byte envelope
    using Word = std::uint16_t;
    using Result = modbus::Result;
    static constexpr unsigned words = (10 + std::max<std::size_t>(116, Block)) / 2;
    CompactChannel<Block, Resume> channel_;
    Word input_[words]{};
    uint8_t reply_[22]{};
    unsigned size_{}, pos_{}, length_{};
    bool readAck_{}, drained_{};

    static Result submit(void* ctx, Word off, Word n, const Word* src) {
        auto& self = *static_cast<ModbusAdapter*>(ctx);
        if (off || n < 5 || n > words || self.size_ || self.channel_.activating() ||
            (src[0] >> 8) != 0xa5)
            return Result::IllegalValue;
        unsigned bytes = 9 + (src[3] >> 8);
        if (bytes > 9 + std::max<std::size_t>(116, Block) || (bytes + 1) / 2 != n ||
            ((bytes & 1) && (src[n - 1] & 255)))
            return Result::IllegalValue;
        std::copy_n(src, n, self.input_);
        self.size_ = bytes;
        self.pos_ = self.length_ = 0;
        self.readAck_ = self.drained_ = false;
        return Result::Ok;
    }
    static Result response(void* ctx, Word off, Word n, Word* dst) {
        auto& self = *static_cast<ModbusAdapter*>(ctx);
        if (off || !self.length_ || n != (self.length_ + 1) / 2)
            return Result::IllegalAddress;
        for (unsigned i = 0; i < n; ++i) {
            dst[i] = Word(self.reply_[2 * i]) << 8;
            if (2 * i + 1 < self.length_)
                dst[i] |= self.reply_[2 * i + 1];
        }
        self.readAck_ = true;
        return Result::Ok;
    }
    io::Result<std::size_t> read(io::Bytes dst) noexcept override {
        auto n = std::min<std::size_t>(size_ - pos_, dst.size());
        for (std::size_t i = 0; i < n; ++i, ++pos_)
            dst[i] = uint8_t(input_[pos_ / 2] >> ((pos_ & 1) ? 0 : 8));
        return {n ? Status::Ok : Status::WouldBlock, n};
    }
    io::Result<std::size_t> write(io::ConstBytes src) noexcept override {
        if (src.size() > sizeof(reply_))
            return {Status::Overflow, 0};
        std::copy(src.begin(), src.end(), reply_);
        length_ = unsigned(src.size());
        return {Status::Ok, src.size()};
    }
    Status sync() noexcept override { return drained_ ? Status::Ok : Status::WouldBlock; }

public:
    ModbusAdapter(UpdateManager<Block, Resume>& manager, uint32_t id) : channel_(manager, id, *this) {}
    bool bind(modbus::RegisterAccess& regs, Word request, Word reply) {
        using T = modbus::AreaType;
        const modbus::AreaSpec areas[] = {
            {T::Holding, request, words, input_, nullptr, this, submit},
            {T::Input, reply, 11, nullptr, nullptr, this, nullptr, response}};
        return regs.add_areas(areas, 2);
    }
    // Call after each completed ADU and on idle ticks. No flash work under
    // the register lock. Return true only after Activate ACK or drain timeout.
    template<class Clock>
    bool poll(Clock clock, bool txOk = true) noexcept {
        if (readAck_) {
            drained_ = txOk;
            readAck_ = false;
        }
        // Header, remainder, response. No unbounded loop on a busy link.
        for (int i = 0; i < 3 && channel_.step(clock); ++i) {
        }
        if (pos_ == size_)
            pos_ = size_ = 0;
        return channel_.handoffReady() || channel_.handoffExpired(clock());
    }
    void reset() noexcept {
        channel_.reset();
        size_ = pos_ = length_ = 0;
        readAck_ = drained_ = false;
    }
};
}
