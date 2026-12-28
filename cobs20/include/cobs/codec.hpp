#pragma once
#include <misc/result.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace cobs {
using Input = std::span<const std::uint8_t>;
using Output = std::span<std::uint8_t>;
enum class Status : std::uint8_t {
    Ok,
    NoSpace,
    Malformed,
    Overflow,
    NeedMore,
    Frame,
    TooLarge,
    Finished
};
using Result = misc::Result<std::size_t, Status>;

namespace detail {
constexpr std::size_t runLimit = 254;
constexpr Result bound(std::size_t n, std::size_t overhead) noexcept {
    const auto extra = n / runLimit + overhead;
    if (n > (std::numeric_limits<std::size_t>::max)() - extra)
        return {Status::Overflow, 0};
    return {Status::Ok, n + extra};
}
} // namespace detail

constexpr Result maxEncodedSize(std::size_t n) noexcept {
    return detail::bound(n, 1);
}
constexpr Result maxFrameSize(std::size_t n) noexcept {
    return detail::bound(n, 2);
}

namespace detail {
constexpr Result pack(Input input, Output out, bool framed) noexcept {
    const auto limit = bound(input.size(), framed ? 2 : 1);
    if (!limit)
        return limit;
    // A tight destination may fit despite being smaller than the upper bound.
    if (out.size() < limit.value) {
        std::size_t needed = input.size() + (framed ? 2 : 1);
        unsigned run = 0;
        for (auto b : input) {
            if (b == 0)
                run = 0;
            else if (++run == runLimit) {
                ++needed;
                run = 0;
            }
        }
        if (out.size() < needed)
            return {Status::NoSpace, 0};
    }
    std::size_t code = 0, next = 1;
    for (auto b : input) {
        if (b != 0) {
            out[next++] = b;
            if (next - code <= runLimit)
                continue;
        }
        out[code] = static_cast<std::uint8_t>(next - code);
        code = next++;
    }
    out[code] = static_cast<std::uint8_t>(next - code);
    if (framed)
        out[next++] = 0;
    return {Status::Ok, next};
}
} // namespace detail

// All buffer operations require disjoint input and output. Failure leaves output intact.
constexpr Result encode(Input input, Output out) noexcept {
    return detail::pack(input, out, false);
}
constexpr Result encodeFrame(Input input, Output out) noexcept {
    return detail::pack(input, out, true);
}

constexpr Result decode(Input body, Output out) noexcept {
    if (body.empty())
        return {Status::Malformed, 0};
    std::size_t needed = 0;
    for (std::size_t i = 0; i < body.size();) {
        const unsigned code = body[i++];
        if (!code || code - 1 > body.size() - i)
            return {Status::Malformed, 0};
        for (unsigned j = 1; j < code; ++j)
            if (body[i++] == 0)
                return {Status::Malformed, 0};
        needed += code - 1;
        if (code != 255 && i < body.size())
            ++needed;
    }
    if (needed > out.size())
        return {Status::NoSpace, 0};
    std::size_t n = 0;
    for (std::size_t i = 0; i < body.size();) {
        const unsigned code = body[i++];
        for (unsigned j = 1; j < code; ++j)
            out[n++] = body[i++];
        if (code != 255 && i < body.size())
            out[n++] = 0;
    }
    return {Status::Ok, n};
}

// Builds one wire frame in caller-owned storage. Only finish publishes it.
using FrameResult = misc::Result<Input, Status>;
class Encoder {
    Output out_;
    std::size_t code_{}, next_{1};
    Status state_;

public:
    constexpr explicit Encoder(Output out) noexcept
        : out_(out), state_(out.size() < 2 ? Status::NoSpace : Status::Ok) {}
    Encoder(const Encoder&) = delete;
    Encoder& operator=(const Encoder&) = delete;

    constexpr void reset() noexcept {
        code_ = 0;
        next_ = 1;
        state_ = out_.size() < 2 ? Status::NoSpace : Status::Ok;
    }

    [[nodiscard]] constexpr Status write(std::uint8_t b) noexcept {
        if (state_ != Status::Ok)
            return state_;
        const bool full = b != 0 && next_ - code_ == detail::runLimit;
        // Keep room for the delimiter and, after a full run, another code.
        if (out_.size() - next_ < (full ? 3u : 2u))
            return state_ = Status::NoSpace;
        if (b)
            out_[next_++] = b;
        if (!b || full) {
            out_[code_] = static_cast<std::uint8_t>(next_ - code_);
            code_ = next_++;
        }
        return Status::Ok;
    }
    [[nodiscard]] constexpr Status write(Input bytes) noexcept {
        for (auto b : bytes)
            if (write(b) != Status::Ok)
                break;
        return state_;
    }
    constexpr FrameResult finish() noexcept {
        if (state_ == Status::NoSpace)
            return {state_, {}};
        if (state_ == Status::Ok) {
            out_[code_] = static_cast<std::uint8_t>(next_ - code_);
            out_[next_++] = 0;
            state_ = Status::Finished;
        }
        return {Status::Ok, Input(out_).first(next_)};
    }
};

struct [[nodiscard]] Event {
    std::size_t consumed;
    Status status;
    Input payload;
};

namespace detail {
class DecodeState {
    std::size_t size_{};
    std::uint8_t remaining_{};
    bool started_{}, zero_{}, dropping_{};

public:
    constexpr void reset() noexcept {
        size_ = remaining_ = 0;
        started_ = zero_ = dropping_ = false;
    }
    constexpr void discardUntilDelimiter() noexcept {
        reset();
        dropping_ = true;
    }

    // Frame borrows data_ until the next feed, reset or discard on this receiver.
    constexpr Event feed(Input chunk, Output data_) noexcept {
        std::size_t used = 0;
        for (auto b : chunk) {
            ++used;
            if (b == 0) {
                if (!started_) {
                    reset();
                    continue;
                }
                const auto status = remaining_ ? Status::Malformed : Status::Frame;
                const auto length = remaining_ ? 0 : size_;
                reset();
                return {used, status, Input{data_}.first(length)};
            }
            if (dropping_)
                continue;
            if (remaining_ || zero_) {
                if (size_ == data_.size()) {
                    discardUntilDelimiter();
                    return {used, Status::TooLarge, {}};
                }
                if (remaining_) {
                    data_[size_++] = b;
                    --remaining_;
                    continue;
                }
                // Only a following code confirms the preceding implicit zero.
                data_[size_++] = 0;
            }
            started_ = true;
            remaining_ = b - 1;
            zero_ = b != 0xff;
        }
        return {used, Status::NeedMore, {}};
    }
};
} // namespace detail

// Input chunks must not overlap the destination.
class Decoder {
    Output data_;
    detail::DecodeState state_;

public:
    constexpr explicit Decoder(Output data) noexcept : data_(data) {}
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;
    constexpr void reset() noexcept { state_.reset(); }
    constexpr void discardUntilDelimiter() noexcept { state_.discardUntilDelimiter(); }
    constexpr Event feed(Input chunk) noexcept { return state_.feed(chunk, data_); }
};

template<std::size_t MaxPayload>
class Receiver {
    std::array<std::uint8_t, MaxPayload> data_{};
    detail::DecodeState state_;

public:
    constexpr void reset() noexcept { state_.reset(); }
    constexpr void discardUntilDelimiter() noexcept { state_.discardUntilDelimiter(); }
    constexpr Event feed(Input chunk) noexcept { return state_.feed(chunk, data_); }
};
} // namespace cobs
