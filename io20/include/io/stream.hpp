#pragma once
#include "bytes.hpp"
#include "status.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <type_traits>
#include <string.h>
// Retain the hosted std::mem* declarations for existing stream clients.
// The freestanding AVR toolchain provides only the C header.
#if __has_include(<cstring>)
#include <cstring>
#endif
namespace io {
#ifndef IO_OFFSET_BITS
#define IO_OFFSET_BITS 32
#endif
static_assert(IO_OFFSET_BITS == 16 || IO_OFFSET_BITS == 32 || IO_OFFSET_BITS == 64);
using StreamOffset =
    std::conditional_t<IO_OFFSET_BITS == 16, std::uint16_t,
                       std::conditional_t<IO_OFFSET_BITS == 32, std::uint32_t, std::uint64_t>>;
inline constexpr auto kMaxOffset = std::numeric_limits<StreamOffset>::max();
// For reads and writes, value counts bytes already transferred even when
// status is not Ok. Consume that prefix before handling WouldBlock or EOF.
struct IByteReader {
    virtual ~IByteReader() = default;
    virtual Result<std::size_t> read(Bytes) noexcept = 0;
};
struct IByteWriter {
    virtual ~IByteWriter() = default;
    virtual Result<std::size_t> write(ConstBytes) noexcept = 0;
    [[nodiscard]] virtual Status sync() noexcept = 0;
};
struct IByteStream : IByteReader, IByteWriter {};
struct ISeekableStream : IByteStream {
    [[nodiscard]] virtual Status seek(StreamOffset) noexcept = 0;
    virtual Result<StreamOffset> tell() const noexcept = 0;
    virtual Result<StreamOffset> size() const noexcept = 0;
};
namespace detail {
struct Fixed {
    Fixed() = default;
    Fixed(const Fixed&) = delete;
    Fixed& operator=(const Fixed&) = delete;
};
template<class T, std::size_t N>
struct Storage {
    std::array<T, N> data{};
};
} // namespace detail
class MemoryStream final : public ISeekableStream {
    ConstBytes _data;
    Bytes _write;
    std::size_t _pos{}, _size;
    bool _readonly;
    Status status() const noexcept {
        return _size > _data.size()        ? Status::InvalidArgument
               : _data.size() > kMaxOffset ? Status::Overflow
                                           : Status::Ok;
    }

public:
    explicit MemoryStream(ConstBytes b) noexcept : _data(b), _size(b.size()), _readonly(true) {}
    MemoryStream(Bytes b, std::size_t n) noexcept
        : _data(b), _write(b), _size(n), _readonly(false) {}
    Result<std::size_t> read(Bytes b) noexcept override {
        if (status() != Status::Ok)
            return {status(), 0};
        auto n = std::min(b.size(), _size - _pos);
        if (n)
            ::memmove(b.data(), _data.data() + _pos, n);
        _pos += n;
        return {n == b.size() ? Status::Ok : Status::EndOfStream, n};
    }
    Result<std::size_t> write(ConstBytes b) noexcept override {
        if (status() != Status::Ok)
            return {status(), 0};
        if (_readonly)
            return {Status::AccessDenied, 0};
        auto n = std::min(b.size(), _write.size() - _pos);
        if (n)
            ::memmove(_write.data() + _pos, b.data(), n);
        _pos += n;
        _size = std::max(_pos, _size);
        return {n == b.size() ? Status::Ok : Status::NoSpace, n};
    }
    [[nodiscard]] Status sync() noexcept override { return status(); }
    [[nodiscard]] Status seek(StreamOffset p) noexcept override {
        if (status() != Status::Ok)
            return status();
        if (p > _size)
            return Status::OutOfRange;
        _pos = p;
        return Status::Ok;
    }
    Result<StreamOffset> tell() const noexcept override { return {status(), StreamOffset(_pos)}; }
    Result<StreamOffset> size() const noexcept override {
        return {status(), status() == Status::Ok ? StreamOffset(_size) : StreamOffset{}};
    }
};
} // namespace io
