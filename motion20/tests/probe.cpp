#include <motion20/motion20.hpp>

#include <cstdint>
#include <optional>

#ifndef MOTION_RESOURCES
#define MOTION_RESOURCES 24
#endif
#ifndef MOTION_DRIVES
#define MOTION_DRIVES 3
#endif

using namespace motion20;
constexpr std::size_t R = MOTION_RESOURCES;
constexpr std::size_t D = MOTION_DRIVES;

#ifdef MOTION_LAYOUT
// Export size/alignment pairs separately, without affecting the code probe.
#define PAIR(T) sizeof(T), alignof(T)
#ifdef MOTION_PRINT
#include <cstdio>
#else
[[gnu::section(".layout"), gnu::used]]
#endif
static constexpr std::uint32_t layout[] = {
    PAIR(ResourceConfig),
    PAIR(decltype(ResourceConfig::nominalMotorRpm)),
    PAIR(DriveConfig),
    PAIR(ResourceTarget),
    PAIR(DriveTarget),
    PAIR(ResourceIndex),
    PAIR(DriveIndex),
    PAIR(ResourceSet<R>),
    PAIR(DriveSet<D>),
    PAIR(Signal<R>),
    PAIR(decltype(Measurements<R>::values)),
    PAIR(decltype(Measurements<R>::quality)),
    PAIR(Measurements<R>),
    PAIR(Measurements<D>),
    PAIR(ResourceState<R>),
    PAIR(DriveState<D>),
    PAIR(ResourcePool<R>),
    PAIR(DrivePool<D>),
    PAIR(Inputs<Sample>),
    PAIR(Inputs<bool>),
    PAIR(Measurement),
    PAIR(Classification<R>),
    PAIR(std::optional<ResourceIndex>),
    PAIR(std::optional<DriveIndex>),
};
#undef PAIR
#ifdef MOTION_PRINT
int main() {
    for (auto n : layout)
        std::printf("%u\n", static_cast<unsigned>(n));
}
#endif
#else
// Synthetic lifecycle of one pair in caller-owned pools. Keep results observable.
extern "C" std::size_t motion20_probe(ResourcePool<R>& resources, DrivePool<D>& drives,
                                      ResourceConfig config, DriveConfig drive,
                                      Inputs<bool> support, Inputs<Sample> inputs,
                                      ResourceTarget target, Measurement speed, Measurement rpm,
                                      bool offline, bool fault, ResourceSet<R> requested,
                                      Classification<R>& result) {
    const auto ri = resources.allocate(config, support);
    if (!ri)
        return 0;
    const auto di = drives.allocate(drive);
    if (!di) {
        (void)resources.release(*ri);
        return 0;
    }

    std::size_t score = setFixedSpeedTarget(resources, *ri, drives, *di, target);
    score += resources.updateInputs(*ri, inputs);
    score += resources.updateSpeed(*ri, speed);
    score += resources.updatePosition(*ri, {});
    score += drives.updateRpm(*di, rpm);
    score += drives.updateDiagnostics(*di, offline, fault);
    result = resources.state().inputs.workLimits.pos.classify(requested, resources.allocated());
    score += drives.faults().any();
    score += resources.faults().any();
    score += drives.target(*di)->rpm != 0;
    (void)resources.forEach(requested, [&](ResourceIndex i, const ResourceConfig& c) {
        score += c.nominalSpeed == resources.state().speed.values[i.value];
    });
    score += resources.cancel(*ri);
    score += drives.cancel(*di);
    score += resources.release(*ri);
    score += drives.release(*di);
    return score;
}
#endif
