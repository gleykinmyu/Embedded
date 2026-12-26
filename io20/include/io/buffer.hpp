#pragma once
#include "stream.hpp"
namespace io {
class BufferedReader : private detail::Fixed, public IByteReader {
    IByteReader &_source;
    Bytes _buffer, _rest;
    SResult _pending{};

    // Constant-size memcpy lets Cortex-M4 GCC inline unaligned-safe C++ copies
    // even at -Os. No typed pointer casts or reads beyond the valid prefix.
    static void copy(std::uint8_t *dst, const std::uint8_t *src, std::size_t n) noexcept {
        while (n >= 4) {
            std::memcpy(dst, src, 4);
            dst += 4;
            src += 4;
            n -= 4;
        }
        if (n >= 2) {
            std::memcpy(dst, src, 2);
            dst += 2;
            src += 2;
        }
        if (n & 1)
            *dst = *src;
    }

  public:
    BufferedReader(IByteReader &s, Bytes b) noexcept : _source(s), _buffer(b) {}
    [[nodiscard]] std::size_t available() const noexcept { return _rest.size(); }
    void discard() noexcept {
        _rest = {};
        _pending = SResult::Ok;
    }
    TResult read(Bytes b) noexcept override {
        auto *dst = b.data();
        auto left = b.size();
        // Frequent small requests from a decoder can stay entirely in the cache.
        if (left <= available() && left <= 4) {
            for (std::size_t i = 0; i < left; ++i)
                dst[i] = _rest[i];
            _rest = _rest.subspan(left);
            return {SResult::Ok, left};
        }
        while (left) {
            if (_rest.empty()) {
                if (_pending != SResult::Ok) {
                    auto e = _pending;
                    _pending = SResult::Ok;
                    return {e, b.size() - left};
                }
                const auto size = _buffer.size();
                if (!size)
                    return {SResult::InvalidArgument, 0};
                // Preserve the source request size and its short-read boundaries.
                // Only bypass the cache if the entire refill fits in the output.
                const bool direct = left >= size;
                const auto r = direct ? _source.read({dst, size}) : _source.read(_buffer);
                if (r.count > size)
                    return {SResult::DataError, b.size() - left};
                if (!r.count)
                    return {r.result == SResult::Ok ? SResult::WouldBlock : r.result, b.size() - left};
                // Deliver a status with data only when reading past the last byte.
                _pending = r.result;
                if (direct) {
                    dst += r.count;
                    left -= r.count;
                    continue;
                }
                if (r.count == 1) {
                    *dst++ = _buffer.front();
                    --left;
                    continue;
                }
                _rest = _buffer.first(r.count);
            }
            const auto m = std::min(left, available());
            copy(dst, _rest.data(), m);
            _rest = _rest.subspan(m);
            left -= m;
            dst += m;
        }
        return {SResult::Ok, b.size()};
    }
};
class BufferedWriter : private detail::Fixed, public IByteWriter {
    IByteWriter &_sink;
    Bytes _buffer;
    // Pending bytes form a ring. An empty ring always starts at offset zero.
    std::size_t _begin{}, _used{};

    // Drain one contiguous run at a time, advancing even on a short write with an error.
    SResult drain(const std::uint8_t *data) noexcept {
        while (_used) {
            const auto end = _begin + std::min(_used, _buffer.size() - _begin);
            auto pos = _begin;
            SResult status;
            do {
                auto r = _sink.write({data + pos, end - pos});
                if (r.count > end - pos) {
                    status = SResult::DataError;
                    break;
                }
                pos += r.count;
                status = r.result;
                if (!r.count && status == SResult::Ok)
                    status = SResult::WouldBlock;
            } while (status == SResult::Ok && pos < end);
            _used -= pos - _begin;
            _begin = _used && pos < _buffer.size() ? pos : 0;
            if (status != SResult::Ok)
                return status;
        }
        return SResult::Ok;
    }

  public:
    BufferedWriter(IByteWriter &s, Bytes b) noexcept : _sink(s), _buffer(b) {}
    [[nodiscard]] std::size_t pending() const noexcept { return _used; }
    void discard() noexcept { _begin = _used = 0; }
    [[nodiscard]] SResult flush() noexcept { return drain(_buffer.data()); }
    TResult write(ConstBytes b) noexcept override {
        // Common encoder path: append one byte without entering the block loop.
        if (!_begin && b.size() == 1 && _used < _buffer.size()) {
            _buffer[_used++] = b.front();
            return {SResult::Ok, 1};
        }
        if (_buffer.empty() && !b.empty())
            return {SResult::InvalidArgument, 0};
        std::size_t n = 0;
        while (n < b.size()) {
            if (pending() == _buffer.size()) {
                auto e = flush();
                if (e != SResult::Ok)
                    return {e, n};
            }
            // Only bypass blocks that would have been flushed in this call.
            // An exact fit stays buffered until flush() or the next write.
            if (!_used && b.size() - n > _buffer.size()) {
                const auto *data = b.data() + n;
                _used = _buffer.size();
                n += _used;
                auto e = drain(data);
                if (e != SResult::Ok) {
                    // Own the unsent suffix before returning the accepted count.
                    if (_used)
                        std::memcpy(_buffer.data() + _begin, data + _begin, _used);
                    return {e, n};
                }
                continue;
            }
            const auto tail = _buffer.size() - _begin;
            const auto pos = _used < tail ? _begin + _used : _used - tail;
            const auto space = std::min(_buffer.size() - _used, _buffer.size() - pos);
            const auto m = std::min(b.size() - n, space);
            std::memcpy(_buffer.data() + pos, b.data() + n, m);
            _used += m;
            n += m;
        }
        return {SResult::Ok, n};
    }
    [[nodiscard]] SResult sync() noexcept override {
        auto e = flush();
        return e == SResult::Ok ? _sink.sync() : e;
    }
};
template <std::size_t N>
class StaticBufferedReader final : private detail::Storage<std::uint8_t, N>, public BufferedReader {
  public:
    explicit StaticBufferedReader(IByteReader &s) noexcept : BufferedReader(s, this->data) {
        static_assert(N > 0);
    }
};
template <std::size_t N>
class StaticBufferedWriter final : private detail::Storage<std::uint8_t, N>, public BufferedWriter {
  public:
    explicit StaticBufferedWriter(IByteWriter &s) noexcept : BufferedWriter(s, this->data) {
        static_assert(N > 0);
    }
};
} // namespace io
