#pragma once

#include "data.hpp"
#include "config.hpp"
#include <mem/algorithm.hpp>
#include <optional>

namespace motion20 {

namespace detail {

// Shared AoS portion only. Each pool owns and clears its corresponding SoA columns.
template<std::size_t N, class Index, class Config, class Target>
class Slots {
    static_assert(N > 0);
    std::bitset<N> allocated_{};
    std::array<Config, N> configs_{};

protected:
    std::array<Target, N> targets_{};

    Slots() = default;
    ~Slots() = default;
    Slots(const Slots&) = delete;
    Slots& operator=(const Slots&) = delete;

    std::optional<Index> insert(Config cfg) noexcept {
        if (valid(cfg)) {
            for (std::size_t i = 0; i < N; ++i) {
                if (!allocated_[i]) {
                    configs_[i] = cfg;
                    allocated_[i] = true;
                    return Index{i};
                }
            }
        }
        return std::nullopt;
    }

    void erase(Index i) noexcept {
        targets_[i.value] = {};
        configs_[i.value] = {};
        allocated_[i.value] = false;
    }

public:
    [[nodiscard]] const std::bitset<N>& allocated() const noexcept { return allocated_; }

    [[nodiscard]] bool isAllocated(Index i) const noexcept {
        return i.value < N && allocated_[i.value];
    }

    [[nodiscard]] const Config* config(Index i) const noexcept {
        return isAllocated(i) ? &configs_[i.value] : nullptr;
    }

    [[nodiscard]] const Target* target(Index i) const noexcept {
        return isAllocated(i) ? &targets_[i.value] : nullptr;
    }

    bool cancel(Index i) noexcept {
        if (!isAllocated(i))
            return false;
        targets_[i.value] = {};
        return true;
    }

    template<class Fn>
    void forEach(const std::bitset<N>& requested, Fn&& fn) const {
        (void)mem::forEachSelected(
            configs_, allocated_ & requested,
            [&](const Config& cfg, std::size_t i) { return fn(Index{i}, cfg); });
    }
};

template<class A, class B, class Fn>
void visitInputs(Inputs<A>& dst, const Inputs<B>& src, Fn fn) noexcept {
    fn(dst.workLimits.pos, src.workLimits.pos);
    fn(dst.workLimits.neg, src.workLimits.neg);
    fn(dst.emergencyLimits.pos, src.emergencyLimits.pos);
    fn(dst.emergencyLimits.neg, src.emergencyLimits.neg);
    fn(dst.emergencyChain, src.emergencyChain);
}

} // namespace detail

template<std::size_t N>
class ResourcePool;
template<std::size_t N>
class DrivePool;

template<std::size_t N>
class ResourcePool final : public detail::Slots<N, ResourceIndex, ResourceConfig, ResourceTarget> {
    ResourceState<N> state_{};

    template<std::size_t R, std::size_t D>
    friend bool setFixedSpeedTarget(ResourcePool<R>&, ResourceIndex, DrivePool<D>&, DriveIndex,
                                    ResourceTarget) noexcept;

    void configureInputs(std::size_t i, const Inputs<bool>& supported) noexcept {
        detail::visitInputs(state_.inputs, supported,
                            [i](auto& signal, bool enabled) { signal.configure(i, enabled); });
    }

public:
    ResourcePool() = default;

    [[nodiscard]] std::optional<ResourceIndex>
    allocate(ResourceConfig cfg, const Inputs<bool>& supported = {}) noexcept {
        auto i = this->insert(cfg);
        if (i)
            configureInputs(i->value, supported);
        return i;
    }

    bool release(ResourceIndex i) noexcept {
        if (!this->isAllocated(i))
            return false;
        configureInputs(i.value, {});
        state_.speed.update(i.value, {});
        state_.position.update(i.value, {});
        this->erase(i);
        return true;
    }

    [[nodiscard]] const ResourceState<N>& state() const noexcept { return state_; }

    bool updateInputs(ResourceIndex i, const Inputs<Sample>& image) noexcept {
        if (!this->isAllocated(i))
            return false;
        detail::visitInputs(state_.inputs, image,
                            [i](auto& signal, Sample sample) { signal.update(i.value, sample); });
        return true;
    }

    bool updateSpeed(ResourceIndex i, Measurement sample) noexcept {
        return this->isAllocated(i) && state_.speed.update(i.value, sample);
    }

    bool updatePosition(ResourceIndex i, Measurement sample) noexcept {
        return this->isAllocated(i) && state_.position.update(i.value, sample);
    }

    [[nodiscard]] ResourceSet<N> invalidInputs() const noexcept {
        const auto& s = state_.inputs;
        return this->allocated() & (s.workLimits.pos.unknown() | s.workLimits.neg.unknown() |
                                    s.emergencyLimits.pos.unknown() |
                                    s.emergencyLimits.neg.unknown() | s.emergencyChain.unknown());
    }

    [[nodiscard]] ResourceSet<N> faults() const noexcept { return invalidInputs(); }
};

struct DriveDiagnostics {
    bool offline{};
    bool fault{};
};

template<std::size_t N>
class DrivePool final : public detail::Slots<N, DriveIndex, DriveConfig, DriveTarget> {
    DriveState<N> state_{};

    template<std::size_t R, std::size_t D>
    friend bool setFixedSpeedTarget(ResourcePool<R>&, ResourceIndex, DrivePool<D>&, DriveIndex,
                                    ResourceTarget) noexcept;

public:
    DrivePool() = default;

    [[nodiscard]] std::optional<DriveIndex> allocate(DriveConfig cfg) noexcept {
        return this->insert(cfg);
    }

    bool release(DriveIndex i) noexcept {
        if (!this->isAllocated(i))
            return false;
        state_.rpm.update(i.value, {});
        (void)setDiagnostics(i, {});
        this->erase(i);
        return true;
    }

    [[nodiscard]] const DriveState<N>& state() const noexcept { return state_; }

    bool updateRpm(DriveIndex i, Measurement sample) noexcept {
        return this->isAllocated(i) && state_.rpm.update(i.value, sample);
    }

    [[nodiscard]] bool setDiagnostics(DriveIndex drive, DriveDiagnostics diagnostics) noexcept {
        if (!this->isAllocated(drive))
            return false;
        state_.driveOffline[drive.value] = diagnostics.offline;
        state_.driveFault[drive.value] = diagnostics.fault;
        return true;
    }

    bool updateDiagnostics(DriveIndex drive, bool offline, bool fault) noexcept {
        return setDiagnostics(drive, {.offline = offline, .fault = fault});
    }

    [[nodiscard]] DriveSet<N> faults() const noexcept {
        return this->allocated() & (state_.driveOffline | state_.driveFault);
    }
};

// Validate both slots before publishing either target. No actuation or feedback synthesis.
template<std::size_t R, std::size_t D>
[[nodiscard]] bool setFixedSpeedTarget(ResourcePool<R>& resources, ResourceIndex ri,
                                       DrivePool<D>& drives, DriveIndex di,
                                       ResourceTarget target) noexcept {
    const auto* resource = resources.config(ri);
    const auto* drive = drives.config(di);
    if (!resource || !drive || !accepts(*resource, target))
        return false;
    const auto rpm = resource->nominalMotorRpm;
    if (!accepts(*drive, DriveTarget{rpm}))
        return false;
    resources.targets_[ri.value] = target;
    drives.targets_[di.value] = DriveTarget{target.speed == 0 ? 0 : target.speed > 0 ? rpm : -rpm};
    return true;
}

} // namespace motion20
