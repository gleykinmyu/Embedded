#pragma once
#include <io/block.hpp>

namespace io::block {
// Storage task only. Probe returns 0 for absent, otherwise a nonzero insertion
// generation. The board latches removal even across a rapid swap.
class RemovableDevice final : public IBlockDevice {
    using S = io::Status;
    using Millis = misc::Millis;
    IBlockDevice& device;
    std::uint32_t (*generation)() noexcept;
    mutable std::uint32_t mounted{};

    S checked(S result) const noexcept { return changed() ? S::NotReady : result; }

public:
    RemovableDevice(IBlockDevice& disk, std::uint32_t (&probe)() noexcept)
        : device(disk), generation(probe) {}
    RemovableDevice(const RemovableDevice&) = delete;
    RemovableDevice& operator=(const RemovableDevice&) = delete;
    bool changed() const noexcept {
        if (mounted && generation() != mounted)
            mounted = 0;
        return !mounted;
    }
    State state() const noexcept override {
        return changed() ? State::Uninitialized : device.state();
    }
    io::Result<io::block::Layout> layout() const noexcept override {
        if (changed())
            return {S::NotReady, {}};
        auto result = device.layout();
        result.status = checked(result.status);
        return result;
    }
    S initialize(Millis timeout) noexcept override {
        if (!changed())
            return checked(device.initialize(timeout));
        if (device.state() != State::Uninitialized)
            device.deinitialize();
        mounted = generation();
        if (!mounted)
            return S::NotReady;
        auto result = checked(device.initialize(timeout));
        if (result != S::Ok)
            mounted = 0;
        return result;
    }
    void deinitialize() noexcept override {
        mounted = 0;
        device.deinitialize();
    }
    S read(Address first, io::Bytes bytes, Millis timeout) noexcept override {
        return changed() ? S::NotReady : checked(device.read(first, bytes, timeout));
    }
    S write(Address first, io::ConstBytes bytes, Millis timeout) noexcept override {
        return changed() ? S::NotReady : checked(device.write(first, bytes, timeout));
    }
    S sync(Millis timeout) noexcept override {
        return changed() ? S::NotReady : checked(device.sync(timeout));
    }
};
} // namespace io::block
