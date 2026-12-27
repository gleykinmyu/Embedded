#pragma once
#include "bytes.hpp"
#include "status.hpp"
#include <initializer_list>
#include <misc/time.hpp>
#include <timing/timeout.hpp>

namespace io {

// A borrowed byte segment. The buffers must remain valid through transfer().
class Transfer {
    const std::uint8_t* tx_;
    std::uint8_t* rx_;
    std::size_t size_;

    constexpr Transfer(const std::uint8_t* tx, std::uint8_t* rx, std::size_t size) noexcept
        : tx_(tx), rx_(rx), size_(size) {}

public:
    [[nodiscard]] static constexpr Transfer write(ConstBytes src) noexcept {
        return {src.data(), nullptr, src.size()};
    }
    [[nodiscard]] static constexpr Transfer read(Bytes dst) noexcept {
        return {nullptr, dst.data(), dst.size()};
    }
    [[nodiscard]] static constexpr Transfer exchange(ConstBytes src, Bytes dst) noexcept {
        if (src.size() != dst.size())
            return {nullptr, nullptr, 0};
        return {src.data(), dst.data(), dst.size()};
    }

    [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }
    [[nodiscard]] constexpr bool isWrite() const noexcept { return size_ && tx_ && !rx_; }
    [[nodiscard]] constexpr bool isRead() const noexcept { return size_ && !tx_ && rx_; }
    [[nodiscard]] constexpr bool isExchange() const noexcept { return size_ && tx_ && rx_; }
    [[nodiscard]] constexpr ConstBytes tx() const noexcept {
        return tx_ ? ConstBytes{tx_, size_} : ConstBytes{};
    }
    [[nodiscard]] constexpr Bytes rx() const noexcept { return rx_ ? Bytes{rx_, size_} : Bytes{}; }

    [[nodiscard]] constexpr bool valid() const noexcept {
        if (!size_ || (!tx_ && !rx_))
            return false;
        if (!isExchange() || tx_ == rx_)
            return true;
        // Separate buffers or exact in-place exchange. Avoid end-address overflow.
        const auto a = reinterpret_cast<std::uintptr_t>(tx_);
        const auto b = reinterpret_cast<std::uintptr_t>(rx_);
        return (a < b ? b - a : a - b) >= size_;
    }
};

// One synchronous transaction on an already configured device. Drivers must
// release all buffer references, including DMA, before returning any status.
class ITransfer {
public:
    using Segments = std::span<const Transfer>;
    static constexpr misc::Millis kMaxTimeout = timing::Timeout::kMaxDuration;
    virtual ~ITransfer() = default;

    [[nodiscard]] Status transfer(Segments segments, misc::Millis timeoutMs) noexcept {
        if (segments.empty() || timeoutMs > kMaxTimeout)
            return Status::InvalidArgument;
        for (const auto& segment : segments)
            if (!segment.valid())
                return Status::InvalidArgument;
        return doTransfer(segments, timeoutMs);
    }
    [[nodiscard]] Status transfer(std::initializer_list<Transfer> segments,
                                  misc::Millis timeoutMs) noexcept {
        return transfer(Segments{segments.begin(), segments.size()}, timeoutMs);
    }
    [[nodiscard]] Status write(ConstBytes src, misc::Millis timeoutMs) noexcept {
        return transfer({Transfer::write(src)}, timeoutMs);
    }
    [[nodiscard]] Status read(Bytes dst, misc::Millis timeoutMs) noexcept {
        return transfer({Transfer::read(dst)}, timeoutMs);
    }
    [[nodiscard]] Status writeRead(ConstBytes src, Bytes dst, misc::Millis timeoutMs) noexcept {
        return transfer({Transfer::write(src), Transfer::read(dst)}, timeoutMs);
    }

private:
    // Preflight device limits before taking action. One finite budget covers
    // arbitration and all segments. Zero permits only immediate completion.
    virtual Status doTransfer(Segments segments, misc::Millis timeoutMs) noexcept = 0;
};

} // namespace io
