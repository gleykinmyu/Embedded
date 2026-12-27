#include <motion20/motion20.hpp>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <type_traits>

namespace {
using namespace motion20;
using Q = MeasurementQuality;

[[noreturn]] void fail(const char* test, int line) {
    std::fprintf(stderr, "model_test.cpp:%d: %s\n", line, test);
    std::abort();
}

#define CHECK(...)                                                                                 \
    do {                                                                                           \
        if (!(__VA_ARGS__))                                                                        \
            fail(#__VA_ARGS__, __LINE__);                                                          \
    } while (false)

static_assert(!std::is_convertible_v<ResourceIndex, DriveIndex>);
static_assert(!std::is_convertible_v<DriveIndex, ResourceIndex>);
constexpr ResourceConfig linear{Coordinate::Linear, 100, 1450};
constexpr ResourceConfig rotary{Coordinate::Angular, 30, 750};
constexpr DriveConfig driveConfig{1450};
constexpr Sample on{true, true};
constexpr Sample off{true, false};
constexpr Sample stale{false, true};
constexpr Inputs<bool> allInputs{{true, true}, {true, true}, true};

template<std::size_t N, class Pool, class Config, class Index>
void capacity(Pool& pool, Config config, Index last) {
    using Mask = std::bitset<N>;
    CHECK(pool.allocated().none());
    Mask seen;
    auto visit = [&](Index i, const Config& item) {
        CHECK(i.value < N && !seen[i.value]);
        CHECK(&item == pool.config(i));
        seen[i.value] = true;
    };
    Mask full;
    full.set();
    pool.forEach(full, visit);
    CHECK(seen.none());
    for (std::size_t n = 0; n < N; ++n) {
        const auto slot = pool.allocate(config);
        CHECK(slot && slot->value < N && pool.isAllocated(*slot));
        CHECK(pool.allocated().count() == n + 1);
    }
    CHECK(!pool.allocate(config));
    CHECK(pool.allocated().all());
    pool.forEach({}, visit);
    CHECK(seen.none());
    pool.forEach(full, visit);
    CHECK(seen.all());
    unsigned calls = 0;
    pool.forEach(pool.allocated(), [&](Index, const Config&) {
        ++calls;
        return true;
    });
    CHECK(calls == 1);
    const auto* fixed = pool.config(last);
    const auto* target = pool.target(last);
    CHECK(fixed && target);
    const Index hole{N / 2};
    CHECK(pool.release(hole));
    CHECK(!pool.release(hole) && !pool.isAllocated(hole));
    CHECK(!pool.config(hole) && !pool.target(hole) && !pool.cancel(hole));
    seen.reset();
    Mask sparse;
    sparse[0] = sparse[N - 1] = sparse[hole.value] = true;
    pool.forEach(sparse, visit);
    sparse[hole.value] = false;
    CHECK(seen == sparse);
    CHECK(pool.allocate(config) == hole);
    if (last != hole) {
        CHECK(fixed == pool.config(last) && target == pool.target(last));
    }
    for (Index bad : {Index{N}, Index{std::numeric_limits<std::size_t>::max()}}) {
        CHECK(!pool.isAllocated(bad) && !pool.release(bad));
        CHECK(!pool.config(bad) && !pool.target(bad) && !pool.cancel(bad));
    }
    CHECK(pool.allocated().all());
}

template<std::size_t R, std::size_t D>
void profile() {
    ResourcePool<R> resources;
    DrivePool<D> drives;
    capacity<R>(resources, linear, ResourceIndex{R - 1});
    capacity<D>(drives, driveConfig, DriveIndex{D - 1});
    CHECK(!resources.updateInputs({R}, {}));
    CHECK(!resources.updateSpeed({R}, {}));
    CHECK(!resources.updatePosition({R}, {}));
    CHECK(!drives.updateRpm({D}, {}));
    CHECK(!drives.updateDiagnostics({D}, true, true));
    CHECK(!setFixedSpeedTarget(resources, {R}, drives, {0}, {100}));
    CHECK(!setFixedSpeedTarget(resources, {0}, drives, {D}, {100}));
    CHECK(!resources.target({0})->speed && !drives.target({0})->rpm);
    CHECK(resources.release({0}) && drives.allocated().all());
    CHECK(!resources.updateSpeed({0}, {1, Q::Measured}));
    CHECK(!setFixedSpeedTarget(resources, {0}, drives, {0}, {100}));
    CHECK(drives.release({0}) && !drives.updateDiagnostics({0}, true, true));
    CHECK(!drives.updateRpm({0}, {1, Q::Measured}));
}

void classification() {
    Signal<1> bounded{};
    bounded.configure(1, true);
    bounded.update(1, on);
    CHECK(bounded.supported.none() && bounded.valid.none() && bounded.values.none());
    Measurements<1> column{};
    CHECK(!column.update(1, {42, Q::Measured}));
    CHECK(column.quality[0] == Q::Unavailable);
    // Raw input may carry stale bits even for unsupported sensors.
    // Bit number = 4 * supported + 2 * valid + value.
    const Signal<8> signal{ResourceSet<8>{0xf0}, ResourceSet<8>{0xcc}, ResourceSet<8>{0xaa}};
    const ResourceSet<8> full{0xff};
    const auto all = signal.classify(full, full);
    CHECK(all.active == ResourceSet<8>{0x80});
    CHECK(all.inactive == ResourceSet<8>{0x40});
    CHECK(all.unknown == ResourceSet<8>{0x30});
    CHECK(all.unsupported == ResourceSet<8>{0x0f});
    const auto empty = signal.classify({}, full);
    CHECK((empty.active | empty.inactive | empty.unknown | empty.unsupported).none());
}

void signalGroups() {
    ResourcePool<129> pool;
    for (unsigned n = 0; n < 129; ++n)
        CHECK(pool.allocate(linear, allInputs));
    // Один неподдерживаемый вход и одна дыра между действующими слотами.
    CHECK(pool.release({64}));
    CHECK(pool.allocate(linear) == ResourceIndex{64});
    CHECK(pool.release({32}));
    const auto& pos = pool.state().inputs.workLimits.pos;
    CHECK(pool.updateInputs({0}, {{on, off}, {off, off}, off}));
    CHECK(pool.updateInputs({31}, {{off, on}, {off, off}, off}));
    CHECK(pool.updateInputs({63}, {{stale, off}, {off, off}, off}));
    CHECK(pool.updateInputs({64}, {{on, on}, {on, on}, on}));
    CHECK(!pos.valid[64]);
    CHECK(pool.updateInputs({128}, {{on, off}, {off, on}, on}));
    ResourceSet<129> requested;
    for (unsigned i : {0u, 31u, 32u, 63u, 64u, 128u})
        requested[i] = true;
    const auto group = pos.classify(requested, pool.allocated());
    CHECK(group.active.count() == 2 && group.active[0] && group.active[128]);
    CHECK(group.inactive.count() == 1 && group.inactive[31]);
    CHECK(group.unknown.count() == 1 && group.unknown[63]);
    CHECK(group.unsupported.count() == 1 && group.unsupported[64]);
    CHECK((pool.faults() & requested) == group.unknown);
    const auto& inputs = pool.state().inputs;
    const auto both =
        group.active & inputs.emergencyLimits.neg.classify(requested, pool.allocated()).active;
    CHECK(both.count() == 1 && both[128]);
    CHECK(pool.updateInputs({128}, {{stale, off}, {off, on}, on}));
    CHECK(pool.invalidInputs()[128] && pos.classify(requested, pool.allocated()).unknown[128]);
    CHECK(pool.updateInputs({128}, {{off, on}, {on, off}, off}));
    CHECK(!pool.faults()[128] && pos.classify(requested, pool.allocated()).inactive[128]);
    CHECK(inputs.workLimits.neg.values[128] && inputs.emergencyLimits.pos.values[128]);
    CHECK(!inputs.emergencyLimits.neg.values[128] && !inputs.emergencyChain.values[128]);
    CHECK(!pool.updateInputs({32}, {{on, on}, {on, on}, on}));
}

void chainOnly() {
    ResourcePool<1> pool;
    CHECK(pool.allocate(rotary, {{}, {}, true}));
    CHECK(pool.invalidInputs().all());
    CHECK(pool.updateInputs({0}, {{}, {on, on}, on}));
    const auto& io = pool.state().inputs;
    const auto& all = pool.allocated();
    CHECK(io.emergencyChain.classify(all, all).active.all());
    CHECK(io.emergencyLimits.pos.classify(all, all).unsupported.all());
    CHECK(io.emergencyLimits.neg.classify(all, all).unsupported.all());
    CHECK(!io.emergencyLimits.pos.valid.any() && !io.emergencyLimits.neg.valid.any());
    CHECK(pool.invalidInputs().none());
    CHECK(pool.updateInputs({0}, {}));
    CHECK(io.emergencyChain.classify(all, all).unknown.all());
}

void diagnostics() {
    DrivePool<3> drives;
    CHECK(drives.allocate(driveConfig) && drives.allocate(driveConfig) &&
          drives.allocate(driveConfig));
    CHECK(drives.updateDiagnostics({0}, true, true));
    CHECK(drives.updateDiagnostics({2}, false, true));
    CHECK(drives.state().driveOffline == DriveSet<3>{1});
    CHECK(drives.state().driveFault == DriveSet<3>{5});
    CHECK(drives.faults() == DriveSet<3>{5});
    CHECK(drives.updateDiagnostics({0}, true, false));
    CHECK(drives.state().driveFault == DriveSet<3>{4});
    CHECK(drives.faults() == DriveSet<3>{5});
    CHECK(drives.release({2}) && drives.faults() == DriveSet<3>{1});
    CHECK(drives.updateDiagnostics({0}, false, false) && drives.faults().none());
}

void fixedSpeedFeedback() {
    ResourcePool<2> resources;
    DrivePool<1> drives;
    CHECK(resources.allocate(rotary) && resources.allocate(linear, allInputs));
    CHECK(drives.allocate(driveConfig));
    constexpr ResourceIndex r{1};
    constexpr DriveIndex d{0};
    const auto& state = resources.state();
    const auto& rpm = drives.state().rpm;
    CHECK(setFixedSpeedTarget(resources, r, drives, d, {-100}));
    CHECK(resources.target(r)->speed == -100 && drives.target(d)->rpm == -1450);
    CHECK(!resources.target({0})->speed);
    CHECK(state.speed.quality[1] == Q::Unavailable && rpm.quality[0] == Q::Unavailable);
    CHECK(state.position.quality[1] == Q::Unavailable && !state.inputs.workLimits.pos.valid[1]);
    CHECK(resources.updateSpeed(r, {-87, Q::Measured}));
    CHECK(resources.updatePosition(r, {-230, Q::Estimated}));
    CHECK(drives.updateRpm(d, {-1300, Q::Measured}));
    for (std::int32_t speed :
         std::array<std::int32_t, 4>{99, -101, 1, std::numeric_limits<std::int32_t>::min()}) {
        CHECK(!setFixedSpeedTarget(resources, r, drives, d, {speed}));
        CHECK(resources.target(r)->speed == -100 && drives.target(d)->rpm == -1450);
    }
    CHECK(setFixedSpeedTarget(resources, r, drives, d, {100}));
    CHECK(resources.target(r)->speed == 100 && drives.target(d)->rpm == 1450);
    CHECK(state.speed.values[1] == -87 && state.speed.quality[1] == Q::Measured);
    CHECK(rpm.values[0] == -1300 && rpm.quality[0] == Q::Measured);
    CHECK(resources.updateSpeed(r, {-87, Q::Invalid}));
    CHECK(state.speed.quality[1] == Q::Invalid && state.speed.quality[0] == Q::Unavailable);
    CHECK(state.position.values[1] == -230 && state.position.quality[1] == Q::Estimated);
    constexpr Measurement bad{20, static_cast<Q>(255)};
    CHECK(!resources.updatePosition(r, bad) && !resources.updateSpeed(r, bad));
    CHECK(!drives.updateRpm(d, bad));
    CHECK(state.position.values[1] == -230 && state.speed.quality[1] == Q::Invalid);
    CHECK(rpm.values[0] == -1300 && rpm.quality[0] == Q::Measured);
    CHECK(drives.setDiagnostics(d, {.offline = true, .fault = false}));
    CHECK(drives.state().driveOffline[d.value] && !drives.state().driveFault[d.value]);
    CHECK(drives.setDiagnostics(d, {.offline = false, .fault = true}));
    CHECK(!drives.state().driveOffline[d.value] && drives.state().driveFault[d.value]);
    CHECK(drives.updateDiagnostics(d, true, true));
    CHECK(drives.updateRpm(d, {-1300, Q::Invalid}));
    CHECK(rpm.quality[0] == Q::Invalid && rpm.values[0] == -1300);
    CHECK(resources.target(r)->speed == 100 && drives.target(d)->rpm == 1450);
    CHECK(resources.cancel(r) && drives.cancel(d));
    CHECK(drives.updateDiagnostics(d, false, false));
    CHECK(resources.updateSpeed(r, {0, Q::Measured}));
    CHECK(resources.updateInputs(r, {{off, off}, {off, off}, off}));
    CHECK(drives.updateRpm(d, {0, Q::Measured}));
    CHECK(!resources.faults().any() && !drives.faults().any());
    CHECK(resources.target(r)->speed == 0 && drives.target(d)->rpm == 0);

    CHECK(setFixedSpeedTarget(resources, r, drives, d, {100}));
    CHECK(resources.updateInputs(r, {{on, on}, {on, on}, on}));
    CHECK(drives.updateDiagnostics(d, true, true));
    CHECK(drives.updateRpm(d, {1000, Q::Estimated}));
    CHECK(resources.release(r) && drives.release(d));
    CHECK(resources.allocate(rotary) == r && drives.allocate({750}) == d);
    CHECK(resources.config(r)->coordinate == Coordinate::Angular &&
          drives.config(d)->maxRpm == 750);
    CHECK(!resources.target(r)->speed && !drives.target(d)->rpm);
    CHECK(!state.inputs.workLimits.neg.supported.any() &&
          !state.inputs.emergencyLimits.pos.valid.any());
    CHECK(!state.inputs.emergencyChain.values.any() && resources.faults().none() &&
          drives.faults().none());
    CHECK(state.position.values[1] == 0 && state.position.quality[1] == Q::Unavailable);
    CHECK(state.speed.quality[1] == Q::Unavailable && rpm.quality[0] == Q::Unavailable &&
          !rpm.values[0]);
    CHECK(setFixedSpeedTarget(resources, r, drives, d, {30}) && drives.target(d)->rpm == 750);
    CHECK(setFixedSpeedTarget(resources, r, drives, d, {0}));
    CHECK(!resources.target(r)->speed && !drives.target(d)->rpm);
}

void configuration() {
    ResourcePool<1> resources;
    DrivePool<1> drives;
    CHECK(!resources.allocate({Coordinate::Angular, 0, 1}));
    CHECK(!resources.allocate({Coordinate::Linear, -1, 1}));
    CHECK(!resources.allocate({Coordinate::Linear, 1, 0}));
    CHECK(!resources.allocate({Coordinate::Linear, 1, -1}));
    CHECK(!resources.allocate({static_cast<Coordinate>(255), 1, 1}));
    CHECK(!drives.allocate({0}) && !drives.allocate({-1}));
    CHECK(resources.allocated().none() && drives.allocated().none());
    constexpr auto max = std::numeric_limits<std::int32_t>::max();
    CHECK(resources.allocate({Coordinate::Linear, max, max}) && drives.allocate({max - 1}));
    CHECK(!setFixedSpeedTarget(resources, {0}, drives, {0}, {-max}));
    CHECK(!resources.target({0})->speed && !drives.target({0})->rpm);
    CHECK(drives.release({0}) && drives.allocate({max}));
    CHECK(setFixedSpeedTarget(resources, {0}, drives, {0}, {-max}));
    CHECK(drives.target({0})->rpm == -max);
}

void rejectedPair() {
    ResourcePool<2> resources;
    DrivePool<2> drives;
    CHECK(resources.allocate(linear) && resources.allocate(rotary));
    CHECK(drives.allocate(driveConfig) && drives.allocate({750}));
    CHECK(setFixedSpeedTarget(resources, {0}, drives, {0}, {100}));
    CHECK(setFixedSpeedTarget(resources, {1}, drives, {1}, {-30}));

    // A zero request must still reject the incompatible cross-pair.
    CHECK(!setFixedSpeedTarget(resources, {0}, drives, {1}, {0}));
    CHECK(resources.target({0})->speed == 100 && drives.target({1})->rpm == -750);
    CHECK(resources.release({1}) && drives.release({0}));
    CHECK(!setFixedSpeedTarget(resources, {0}, drives, {0}, {0}));
    CHECK(!setFixedSpeedTarget(resources, {1}, drives, {1}, {0}));
    CHECK(resources.target({0})->speed == 100 && drives.target({1})->rpm == -750);
}
} // namespace

int main() {
    profile<1, 3>();
    profile<3, 1>();
    profile<4, 4>();
    profile<24, 3>();
    profile<65, 33>();
    profile<129, 129>();
    configuration();
    rejectedPair();
    classification();
    signalGroups();
    chainOnly();
    diagnostics();
    fixedSpeedFeedback();
}
