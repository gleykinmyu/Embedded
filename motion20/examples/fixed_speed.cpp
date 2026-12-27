#include <motion20/motion20.hpp>

int main() {
    using namespace motion20;
    ResourcePool<4> resources;
    DrivePool<1> drives;
    const ResourceConfig linear{Coordinate::Linear, 100, 1450};
    Inputs<bool> supported{};
    supported.workLimits.pos = true;
    supported.emergencyChain = true;

    const auto other = resources.allocate(linear, supported);
    const auto r = resources.allocate(linear, supported);
    const auto d = drives.allocate({1500});
    if (!other || !r || !d || !setFixedSpeedTarget(resources, *r, drives, *d, {-100}))
        return 1;

    Inputs<Sample> image{};
    image.workLimits.pos = {true, true};
    image.emergencyChain = {true, false};
    if (!resources.updateInputs(*r, image) ||
        !resources.updateSpeed(*r, {-97, MeasurementQuality::Measured}) ||
        !drives.updateRpm(*d, {0, MeasurementQuality::Unavailable}))
        return 2;

    const auto& state = resources.state();
    const auto selected = resources.allocated();
    const auto limits = state.inputs.workLimits.pos.classify(selected, selected);
    const auto chain = state.inputs.emergencyChain.classify(selected, selected);
    unsigned count = 0;
    resources.forEach(
        limits.active & chain.inactive, [&](ResourceIndex i, const ResourceConfig& cfg) {
            if (i == *r && cfg.nominalSpeed == 100 && resources.target(i)->speed == -100 &&
                state.speed.quality[i.value] == MeasurementQuality::Measured &&
                state.speed.values[i.value] == -97)
                ++count;
        });
    if (count != 1 || !resources.invalidInputs()[other->value])
        return 3;

    if (!drives.updateDiagnostics(*d, true, false) || !drives.faults()[d->value])
        return 4;
    // The caller owns the association and cancels both targets.
    if (!resources.cancel(*r) || !drives.cancel(*d))
        return 5;
    if (!resources.release(*r) || !drives.release(*d))
        return 6;
    const auto next = resources.allocate(linear);
    if (!next || *next != *r || resources.target(*next)->speed != 0 ||
        state.speed.quality[next->value] != MeasurementQuality::Unavailable)
        return 7;
    return 0;
}
