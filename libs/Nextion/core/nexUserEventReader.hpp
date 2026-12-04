#pragma once

#include "nexMessages.hpp"

namespace nex {

/** Курсор по payload, заимствованному у msg::evUser или msg::evUserComp. */
class UserEventReader {
public:
    explicit UserEventReader(const msg::UserPayload& event) noexcept
        : data_(event.data)
        , remaining_(event.length <= event.Capacity ? event.length : event.Capacity)
    {}

    [[nodiscard]] std::size_t remaining() const noexcept { return remaining_; }

    /** При нехватке данных состояние курсора и значение out сохраняются. */
    [[nodiscard]] bool readBytes(const uint8_t*& out, std::size_t count) noexcept {
        if (count > remaining_)
            return false;
        out = data_;
        data_ += count;
        remaining_ -= count;
        return true;
    }

    [[nodiscard]] bool readU8(uint8_t& out) noexcept {
        const uint8_t* bytes;
        if (!readBytes(bytes, 1))
            return false;
        out = bytes[0];
        return true;
    }

    [[nodiscard]] bool readU16(uint16_t& out) noexcept {
        const uint8_t* bytes;
        if (!readBytes(bytes, 2))
            return false;
        out = uint16_t(bytes[0]) | (uint16_t(bytes[1]) << 8);
        return true;
    }

    [[nodiscard]] bool readU32(uint32_t& out) noexcept {
        const uint8_t* bytes;
        if (!readBytes(bytes, 4))
            return false;
        out = uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8)
            | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
        return true;
    }

    [[nodiscard]] bool readI32(int32_t& out) noexcept {
        uint32_t bits;
        if (!readU32(bits))
            return false;
        out = bits <= 0x7fffffffu ? static_cast<int32_t>(bits) : -1 - static_cast<int32_t>(~bits);
        return true;
    }

private:
    const uint8_t* data_;
    std::size_t remaining_;
};

} // namespace nex
