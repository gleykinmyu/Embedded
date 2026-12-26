#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>
namespace io {
#ifndef IO_OFFSET_BITS
#define IO_OFFSET_BITS 32
#endif
static_assert(IO_OFFSET_BITS == 16 || IO_OFFSET_BITS == 32 || IO_OFFSET_BITS == 64);
using StreamOffset =
    std::conditional_t<IO_OFFSET_BITS == 16, std::uint16_t,
                       std::conditional_t<IO_OFFSET_BITS == 32, std::uint32_t, std::uint64_t>>;
inline constexpr auto kMaxOffset = std::numeric_limits<StreamOffset>::max();
enum class SResult : std::uint8_t {
    Ok,
    EndOfStream,
    WouldBlock,
    Timeout,
    NotOpen,
    NotReady,
    InvalidArgument,
    OutOfRange,
    AccessDenied,
    NoSpace,
    IoError,
    DataError,
    Overflow,
    Unsupported
};
struct [[nodiscard]] TResult {
    SResult result;
    std::size_t count;
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return result == SResult::Ok; }
};
struct [[nodiscard]] SvResult {
    SResult result;
    StreamOffset value;
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return result == SResult::Ok; }
};
using Bytes = std::span<std::uint8_t>;
using ConstBytes = std::span<const std::uint8_t>;
struct IByteReader {
    virtual ~IByteReader() = default;
    virtual TResult read(Bytes) noexcept = 0;
};
struct IByteWriter {
    virtual ~IByteWriter() = default;
    virtual TResult write(ConstBytes) noexcept = 0;
    [[nodiscard]] virtual SResult sync() noexcept = 0;
};
struct IByteStream : IByteReader, IByteWriter {};
struct ISeekableStream : IByteStream {
    [[nodiscard]] virtual SResult seek(StreamOffset) noexcept = 0;
    virtual SvResult tell() const noexcept = 0;
    virtual SvResult size() const noexcept = 0;
};
namespace detail {
struct Fixed {
    Fixed() = default;
    Fixed(const Fixed &) = delete;
    Fixed &operator=(const Fixed &) = delete;
};
template <class T, std::size_t N> struct Storage {
    std::array<T, N> data{};
};
} // namespace detail
class MemoryStream final : public ISeekableStream {
    ConstBytes _data;
    Bytes _write;
    std::size_t _pos{}, _size;
    bool _readonly;
    SResult status() const noexcept {
        return _size > _data.size()        ? SResult::InvalidArgument
               : _data.size() > kMaxOffset ? SResult::Overflow
                                           : SResult::Ok;
    }

  public:
    explicit MemoryStream(ConstBytes b) noexcept : _data(b), _size(b.size()), _readonly(true) {}
    MemoryStream(Bytes b, std::size_t n) noexcept
        : _data(b), _write(b), _size(n), _readonly(false) {}
    TResult read(Bytes b) noexcept override {
        if (status() != SResult::Ok)
            return {status(), 0};
        auto n = std::min(b.size(), _size - _pos);
        if (n)
            std::memmove(b.data(), _data.data() + _pos, n);
        _pos += n;
        return {n == b.size() ? SResult::Ok : SResult::EndOfStream, n};
    }
    TResult write(ConstBytes b) noexcept override {
        if (status() != SResult::Ok)
            return {status(), 0};
        if (_readonly)
            return {SResult::AccessDenied, 0};
        auto n = std::min(b.size(), _write.size() - _pos);
        if (n)
            std::memmove(_write.data() + _pos, b.data(), n);
        _pos += n;
        _size = std::max(_pos, _size);
        return {n == b.size() ? SResult::Ok : SResult::NoSpace, n};
    }
    [[nodiscard]] SResult sync() noexcept override { return status(); }
    [[nodiscard]] SResult seek(StreamOffset p) noexcept override {
        if (status() != SResult::Ok)
            return status();
        if (p > _size)
            return SResult::OutOfRange;
        _pos = p;
        return SResult::Ok;
    }
    SvResult tell() const noexcept override { return {status(), StreamOffset(_pos)}; }
    SvResult size() const noexcept override {
        return {status(), status() == SResult::Ok ? StreamOffset(_size) : StreamOffset{}};
    }
};
} // namespace io
