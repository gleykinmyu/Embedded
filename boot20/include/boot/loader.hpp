#pragma once
#include "single_slot.hpp"
#include <io/stream.hpp>
#include <concepts>

namespace boot {
enum class Phase { Header, Payload, Complete, Failed };

template<class T>
concept Strategy = requires(T& s, const Manifest& m, io::ConstBytes bytes) {
    { s.begin(m) } noexcept -> std::same_as<io::Status>;
    { s.append(bytes) } noexcept -> std::same_as<io::Status>;
    { s.finish() } noexcept -> std::same_as<io::Status>;
    { s.remaining() } noexcept -> std::same_as<std::size_t>;
    { s.bootable() } noexcept -> std::same_as<bool>;
    { s.abort() } noexcept -> std::same_as<void>;
};

// One reader and one session at a time. The caller handles transport
// acknowledgements and must reset on a session change or timeout.
template<Strategy Policy>
class Loader {
    Policy& policy_;
    Manifest header_{};
    std::size_t used_{};
    Phase phase_{Phase::Header};
    using Status = io::Status;
    Status fail(Status status) noexcept {
        policy_.abort();
        phase_ = Phase::Failed;
        return status;
    }

public:
    explicit Loader(Policy& policy) noexcept : policy_(policy) {}
    Loader(const Loader&) = delete;
    Loader& operator=(const Loader&) = delete;
    void reset() noexcept {
        policy_.abort();
        phase_ = Phase::Header;
        used_ = 0;
    }
    [[nodiscard]] Phase phase() const noexcept { return phase_; }
    [[nodiscard]] bool bootable() const noexcept { return policy_.bootable(); }
    [[nodiscard]] Status poll(io::IByteReader& link) noexcept {
        if (phase_ == Phase::Complete || phase_ == Phase::Failed)
            return Status::NotReady;
        std::array<std::uint8_t, 64> block;
        auto limit = phase_ == Phase::Header ? header_.size() - used_ : policy_.remaining();
        auto dst = io::Bytes(block).first(std::min(limit, block.size()));
        auto r = link.read(dst);
        if (r.status != Status::Ok && r.status != Status::WouldBlock)
            return fail(r.status);
        if (r.value > dst.size())
            return fail(Status::Overflow);
        if (!r.value)
            return Status::WouldBlock;
        if (phase_ == Phase::Header) {
            std::copy_n(block.begin(), r.value, header_.begin() + used_);
            used_ += r.value;
            if (used_ == header_.size()) {
                auto result = policy_.begin(header_);
                if (result != Status::Ok)
                    return fail(result);
                phase_ = Phase::Payload;
            }
        } else {
            auto result = policy_.append(dst.first(r.value));
            if (result != Status::Ok)
                return fail(result);
            if (!policy_.remaining()) {
                result = policy_.finish();
                if (result != Status::Ok)
                    return fail(result);
                phase_ = Phase::Complete;
            }
        }
        return Status::Ok;
    }
};
} // namespace boot
