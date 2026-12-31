#ifdef NDEBUG
#undef NDEBUG
#endif
#include <lighting/LightingEngine.hpp>
#include <cassert>
using namespace lighting;
using Engine = LightingEngine<3, 2, 2>;
static Frame frame(uint64_t t, std::initializer_list<uint8_t> values) {
    Frame f;
    f.timestampUs = t;
    assert(f.buffer.assign(values) == Status::Ok);
    return f;
}
int main() {
    Engine e;
    auto a = e.registerSource({100, 1}).value, b = e.registerSource({200, 2}).value,
         c = e.registerSource().value;
    assert(e.registerSource().status == Status::ResourceExhausted);
    auto x = e.registerSink().value, y = e.registerSink({1}).value;
    auto u = e.createUniverse().value, v = e.createUniverse().value;
    assert(!e.createUniverse() && !e.registerSink());
    assert(e.patch(a, u) == Status::Ok && e.patch(u, x) == Status::Ok);
    assert(e.patch(u, y) == Status::Conflict && !e.output(y));
    assert(e.publish(a, frame(10, {90, 0, 8})) == Status::Ok);
    assert(e.publish(b, frame(11, {1, 80})) == Status::Ok);
    assert(e.output(x) == e.source(a));
    assert(e.patch(b, v) == Status::Ok && e.patch(v, y) == Status::Ok);
    const auto revision = e.revision();
    Engine::Route r{u, MergePolicy::Htp, {{{a, 10}, {b, 50}}}};
    Engine::Output loop{y, u};
    assert(e.apply({&r, 1}, {&loop, 1}, revision) == Status::Conflict);
    assert(e.revision() == revision && e.output(x) == e.source(a) && e.output(y) == e.source(b));
    assert(e.apply({&r, 1}, {}, revision - 1) == Status::Conflict);
    assert(e.patch(r) == Status::Ok);
    auto check = [&](std::initializer_list<uint8_t> levels) {
        assert(e.output(x) && std::ranges::equal(e.output(x)->buffer.values(), levels));
    };
    check({90, 80, 8});
    assert(e.publish(a, frame(12, {5})) == Status::Ok);
    check({5, 80});
    r.policy = MergePolicy::Ltp;
    assert(e.patch(r) == Status::Ok);
    check({5});
    assert(e.publish(b, frame(12, {7, 0})) == Status::Ok);
    check({7, 0});
    auto event = e.snapshot(u).event;
    assert(e.publish(b, frame(12, {7, 0})) == Status::Ok && e.snapshot(u).event == event + 1);
    assert(e.publish(b, frame(11, {100})) == Status::InvalidArgument);
    r.policy = MergePolicy::Priority;
    assert(e.patch(r) == Status::Ok);
    event = e.snapshot(u).event;
    assert(e.publish(a, frame(13, {8, 2, 4})) == Status::Ok && e.snapshot(u).event == event);
    check({7, 0});
    r.inputs[0].priority = 50;
    assert(e.patch(r) == Status::Ok);
    check({8, 2, 4});
    r.policy = MergePolicy::Override;
    r.inputs[1].first = 2;
    assert(e.patch(r) == Status::Ok);
    check({8, 0, 4});
    assert(e.invalidate(a) == Status::Ok && !e.output(x));
    r.policy = MergePolicy::Backup;
    assert(e.patch(r) == Status::Ok);
    check({7, 0});
    assert(e.publish(a, frame(20, {4})) == Status::Ok);
    check({4});
    e.tick(120);
    check({7, 0});
    assert(e.snapshot(u).timeUs == 120 && e.snapshot(u).winner == b);
    e.tick(212);
    assert(!e.output(x) && !e.output(y));
    assert(e.publish(a, frame(30, {99})) == Status::Timeout);
    assert(e.unregisterSource(b) == Status::Conflict);
    assert(e.removeUniverse(u) == Status::Conflict);
    assert(e.patch(UniverseId{}, x) == Status::Ok && e.removeUniverse(u) == Status::Ok);
    assert(e.unregisterSource(a) == Status::Ok);
    auto fresh = e.registerSource().value;
    assert(fresh != a && e.publish(a, frame(213, {1})) == Status::NotFound);
    assert(e.patch(c, u) == Status::NotFound && e.createUniverse().value != u);
    assert(e.unregisterSink(y) == Status::Ok && e.registerSink().value != y);
    assert(e.patch(v, y) == Status::NotFound);
    r.universe = v;
    r.inputs[0].source = b;
    assert(e.patch(r) == Status::AlreadyExists);
    r.inputs[0].source = c;
    r.inputs[1].last = 0;
    assert(e.patch(r) == Status::InvalidArgument);
    assert(e.publish(fresh, Frame{}) == Status::InvalidArgument);
}
