# lighting20

Header-only C++20 lighting data plane. Link Embedded20::lighting20 after adding
Embedded20 or this directory. No sockets, RPC, OS, heap, exceptions or RTTI required.

```cpp
#include <lighting/LightingEngine.hpp>
using Engine = lighting::LightingEngine<8, 3, 4, 4>; // sources, sinks, universes, inputs per route
static Engine engine;
bool setup() {
    auto a = engine.registerSource({1'000'000, 1});
    auto b = engine.registerSource();
    auto out = engine.registerSink({2});
    auto bus = engine.createUniverse();
    if (!a || !b || !out || !bus) return false;
    Engine::Route route{bus.value, lighting::MergePolicy::Htp};
    route.inputs[0].source = a.value;
    route.inputs[1].source = b.value;
    Engine::Output to{out.value, bus.value};
    return engine.apply({&route,1}, {&to,1}, engine.revision()) == lighting::Status::Ok;
}
```

Retain the returned handles in your adapters. Publish a normalized Frame via
publish(source, frame), call tick(monotonicUs) during silence, pull output(sink)
at the adapter's cadence. A null pointer means no live output. Capture raw input
at publication, or read snapshot(bus) after each mutation to observe the resolved
event number, winner and resolution time. All calls run on one owner. All views
are borrowed until the next mutation. Do not feed borrowed storage back into
publish. Use local 64-bit microseconds. Set timeoutUs to zero for manual expiry.
A nonzero endpoint labels a shared physical line or protocol address, so the
same endpoint cannot be patched back onto itself.

Simple patch(source, bus) replaces a route with SELECT. patch(bus, sink) attaches
a destination. An empty UniverseId disconnects a sink. patch(Route{bus}) clears
all inputs. apply validates a batch against the revision and all affected paths
before committing it. Unpatch before unregisterSource or removeUniverse.
Unregistering a sink removes its binding. Handles belong to one engine lifetime,
with checked generations on slot reuse. Capacity is fixed at compile time.
Static storage includes one frame per source and one scratch frame per universe.
SELECT, LTP, PRIORITY and BACKUP borrow the winning source.

- Select requires one input and never falls back.
- Htp takes maxima over valid prefixes, using the longest live length.
- Ltp takes the entire newest live frame by capture time, then publication order.
- Priority selects highest binding priority, with ties going to the earlier binding.
- Backup takes the first available input and returns to primary on recovery.
- Override requires the first input as base. Later inputs replace their inclusive
  1-based first..last range, clipped to both valid lengths. A zero overrides too.

Inputs are dense and unique. An empty route is silent. Explicit invalidate and
expiry re-evaluate the route. Only zero-start-code frames with 1..512 levels
enter the engine. Adapters own protocol sequence checks, line authorization,
actual transmit results, network addressing and transport pacing.

Build standalone with CMake and run ctest, or enable EMBEDDED_HOST_TESTS
in the parent project. The test exercises all policies, timeouts, stale IDs,
capacity, short frames, fan-out and rejection of feedback transactions.
