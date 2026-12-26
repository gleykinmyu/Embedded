#include <motion20/motion20.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace motion20;

namespace {
constexpr ResourceConfig config{Coordinate::Linear, 50, 1500};

template<class F>
void measure(F operation)
{
    using Clock = std::chrono::steady_clock;
    constexpr unsigned iterations = 100000;
    std::array<double, 9> times{};
    for (auto& elapsed : times) {
        const auto start = Clock::now();
        for (unsigned i = 0; i < iterations; ++i) {
            // Prevent caching of the input or discarding output between iterations.
            asm volatile("" ::: "memory");
            const auto value = operation(i);
            asm volatile("" : : "g"(value) : "memory");
        }
        elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count()
                  / iterations;
    }
    std::sort(times.begin(), times.end());
    std::printf(" %.2f", times[times.size() / 2]);
}

template<std::size_t R, std::size_t D>
void profile()
{
    ResourcePool<R> resources;
    DrivePool<D> drives;
    ResourceSet<R> group{};
    Inputs<bool> support{};
    support.workLimits.pos = true;
    for (std::size_t i = 0; i < R; ++i) {
        if (!resources.allocate(config, support))
            std::abort();
        group[i] = (i % 2 == 0);
    }
    for (std::size_t i = 0; i < D; ++i)
        if (!drives.allocate({1800}))
            std::abort();

    // Escape both addresses so compiler barriers also cover local pool storage.
    asm volatile("" : : "r"(&resources), "r"(&drives), "r"(&group) : "memory");
    std::printf("%zu %zu", R, D);
    measure([](unsigned i) { return i; });
    measure([&](unsigned i) {
        const auto* c = resources.config(ResourceIndex{i % R});
        return c ? c->nominalSpeed : 0;
    });
    measure([&](unsigned) {
        std::size_t sum = 0;
        (void)resources.forEach(group, [&](ResourceIndex, const ResourceConfig& c) {
            sum += static_cast<std::size_t>(c.nominalSpeed);
        });
        return sum;
    });
    measure([&](unsigned i) {
        Inputs<Sample> data{};
        data.workLimits.pos = {true, (i & 1U) != 0};
        return resources.updateInputs(ResourceIndex{i % R}, data);
    });
    measure([&](unsigned) {
        const auto result = resources.state().inputs.workLimits.pos.classify(
            group, resources.allocated());
        asm volatile("" : : "m"(result) : "memory");
        return result.active.any();
    });
    measure([&](unsigned i) {
        return resources.updateSpeed(ResourceIndex{i % R},
                                     {static_cast<std::int32_t>(i), MeasurementQuality::Measured});
    });
    measure([&](unsigned) {
        const auto a = resources.faults();
        const auto b = drives.faults();
        asm volatile("" : : "m"(a), "m"(b) : "memory");
        return a.any() || b.any();
    });
    if (!resources.release(ResourceIndex{R - 1}))
        std::abort();
    measure([&](unsigned) {
        const auto index = resources.allocate(config, support);
        asm volatile("" ::: "memory");
        return index && resources.release(*index);
    });
    std::puts("");
}
} // namespace

int main()
{
    std::puts("R D empty config group inputs classify speed faults allocate+release (ns)");
    profile<1, 1>();
    profile<3, 1>();
    profile<4, 4>();
    profile<24, 3>();
    profile<24, 24>();
    profile<129, 65>();
}
