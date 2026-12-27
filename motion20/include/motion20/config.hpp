#pragma once

#include <cstdint>

namespace motion20 {

enum class Coordinate : std::uint8_t { Linear, Angular };

struct ResourceConfig {
    Coordinate coordinate{};
    std::int32_t nominalSpeed{};    // Linear: mm/s. Angular: degrees/s.
    std::int32_t nominalMotorRpm{}; // Motor shaft speed in revolutions per minute.
};

struct DriveConfig {
    std::int32_t maxRpm{};
};

struct ResourceTarget {
    std::int32_t speed{};
};

struct DriveTarget {
    std::int32_t rpm{};
};

[[nodiscard]] constexpr bool valid(const ResourceConfig& resource) noexcept {
    return (resource.coordinate == Coordinate::Linear ||
            resource.coordinate == Coordinate::Angular) &&
           resource.nominalSpeed > 0 && resource.nominalMotorRpm > 0;
}

[[nodiscard]] constexpr bool valid(const DriveConfig& drive) noexcept {
    return drive.maxRpm > 0;
}

// Negate only a validated positive magnitude. The target can be INT32_MIN.
[[nodiscard]] constexpr bool accepts(const ResourceConfig& resource,
                                     ResourceTarget target) noexcept {
    return valid(resource) && (target.speed == 0 || target.speed == resource.nominalSpeed ||
                               target.speed == -resource.nominalSpeed);
}

// This only checks the drive rating. Fixed speed is a property of the resource.
[[nodiscard]] constexpr bool accepts(const DriveConfig& drive, DriveTarget target) noexcept {
    return valid(drive) && target.rpm >= -drive.maxRpm && target.rpm <= drive.maxRpm;
}

} // namespace motion20
