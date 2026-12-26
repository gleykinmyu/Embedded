#pragma once

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>

namespace motion20 {

struct ResourceIndex {
    std::size_t value{};
    constexpr bool operator==(const ResourceIndex&) const noexcept = default;
};

struct DriveIndex {
    std::size_t value{};
    constexpr bool operator==(const DriveIndex&) const noexcept = default;
};

template<std::size_t N>
using ResourceSet = std::bitset<N>;

template<std::size_t N>
using DriveSet = std::bitset<N>;

template<class T>
struct Directional {
    T pos{};
    T neg{};
};

template<class T>
struct Inputs {
    Directional<T> workLimits{};
    Directional<T> emergencyLimits{};
    T emergencyChain{};
};

struct Sample {
    bool valid{};
    bool values{};
};

template<std::size_t N>
struct Classification {
    ResourceSet<N> active{};
    ResourceSet<N> inactive{};
    ResourceSet<N> unknown{};
    ResourceSet<N> unsupported{};
};

template<std::size_t N>
struct Signal {
    static_assert(N > 0);
    ResourceSet<N> supported{}; // Configuration, unchanged by incoming samples.
    ResourceSet<N> valid{};
    ResourceSet<N> values{};

    void configure(std::size_t i, bool supportedFlag) noexcept
    {
        if (i >= N)
            return;
        supported[i] = supportedFlag;
        valid[i] = false;
        values[i] = false;
    }

    void update(std::size_t i, Sample sample) noexcept
    {
        if (i >= N)
            return;
        valid[i] = supported[i] && sample.valid;
        values[i] = supported[i] && sample.values;
    }

    [[nodiscard]] ResourceSet<N> unknown() const noexcept
    {
        return supported & ~valid;
    }

    [[nodiscard]] Classification<N> classify(const ResourceSet<N>& requested,
                                              const ResourceSet<N>& allocated) const noexcept
    {
        const auto selected = requested & allocated;
        const auto check = selected & supported;
        const auto known = check & valid;
        return {known & values, known & ~values, check & ~valid, selected & ~supported};
    }
};

enum class MeasurementQuality : std::uint8_t {
    Unavailable,
    Invalid,
    Estimated,
    Measured
};

struct Measurement {
    std::int32_t value{};
    MeasurementQuality quality{};
};

template<std::size_t N>
struct Measurements {
    static_assert(N > 0);
    std::array<std::int32_t, N> values{};
    std::array<MeasurementQuality, N> quality{};

    constexpr bool update(std::size_t i, Measurement sample) noexcept
    {
        if (i >= N || sample.quality > MeasurementQuality::Measured)
            return false;
        values[i] = sample.value;
        quality[i] = sample.quality;
        return true;
    }
};

template<std::size_t N>
struct ResourceState {
    Inputs<Signal<N>> inputs{};
    Measurements<N> speed{};
    Measurements<N> position{};
};

template<std::size_t N>
struct DriveState {
    Measurements<N> rpm{};
    DriveSet<N> driveOffline{};
    DriveSet<N> driveFault{};
};

} // namespace motion20
