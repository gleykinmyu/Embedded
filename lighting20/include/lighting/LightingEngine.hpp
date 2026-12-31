#pragma once
#include "Frame.hpp"
#include <mem/id_registry.hpp>
#include <limits>

namespace lighting {
using dmx::MergePolicy;
using dmx::SourceId;
using dmx::SinkId;
using dmx::UniverseId;

namespace detail {
// The low byte is a mem20 slot. Zero generation is never issued.
// Retire a slot instead of letting a generation wrap revive an old handle.
template<class Id, class Data, size_t N>
class Pool {
    static_assert(N > 0 && N <= 255);
    struct Slot : Data {
        uint32_t generation{};
        void setId(uint8_t) noexcept {}
    };
    std::array<Slot, N> storage_{};
    mem::StaticIdRegistry<Slot, N> registry_;

public:
    Result<Id> add() {
        for (unsigned i = 0; i < N; ++i) {
            auto& slot = storage_[i];
            if (registry_.get(i) || slot.generation == 0xffffff)
                continue;
            if (registry_.registerAt(i, slot) != mem::RegStatus::Ok)
                return {Status::Conflict, {}};
            return {Status::Ok, Id{(++slot.generation << 8) | i}};
        }
        return {Status::ResourceExhausted, {}};
    }
    const Data* get(Id id) const {
        const auto* s = registry_.get(id.value() & 255);
        return s && s->generation == (id.value() >> 8) ? s : nullptr;
    }
    Data* get(Id id) { return const_cast<Data*>(std::as_const(*this).get(id)); }
    bool erase(Id id) {
        if (!get(id))
            return false;
        const unsigned i = id.value() & 255;
        registry_.unregisterAt(i);
        auto* slot = &storage_[i];
        std::destroy_at(slot);
        std::construct_at(slot);
        slot->generation = id.value() >> 8;
        return true;
    }
    template<class Fn>
    void each(Fn fn) {
        registry_.forEachId(
            [&](Slot& s, uint8_t i) { fn(Id{(s.generation << 8) | i}, static_cast<Data&>(s)); });
    }
};
}

struct Binding {
    SourceId source{};
    uint8_t priority{100};
    uint16_t first{1}, last{512}; // Inclusive, only used by Override overlays
    bool operator==(const Binding&) const = default;
};
struct SourceConfig {
    uint64_t timeoutUs{1'000'000}; // zero means explicit invalidation only
    uint32_t endpoint{};           // matching nonzero endpoint on a sink forbids local reflection
};
struct SinkConfig {
    uint32_t endpoint{};
};
struct Snapshot {
    const Frame* frame{}; // borrowed through the next mutation
    SourceId winner{};    // empty for synthesized data or no data
    uint64_t event{};     // changes on repeat frames and invalidation
    uint64_t timeUs{};    // resolution time, including fallback on timeout
};

template<size_t Sources, size_t Sinks, size_t Universes, size_t Inputs = Sources>
class LightingEngine {
    static_assert(Inputs > 0 && Inputs <= Sources);

public:
    struct Route {
        UniverseId universe{};
        MergePolicy policy{};
        std::array<Binding, Inputs> inputs{}; // dense in precedence order
        bool operator==(const Route&) const = default;
    };
    struct Output {
        SinkId sink{};
        UniverseId universe{};
    };

private:
    struct Source {
        SourceConfig config{};
        Frame frame{};
        uint64_t order{};
        bool valid{};
    };
    struct Sink {
        SinkConfig config{};
        UniverseId bus{};
    };
    struct Universe {
        Route route{};
        Frame mixed{};
        Snapshot state{};
    };
    detail::Pool<SourceId, Source, Sources> sources_;
    detail::Pool<SinkId, Sink, Sinks> sinks_;
    detail::Pool<UniverseId, Universe, Universes> buses_;
    uint64_t order_{}, now_{};
    uint32_t revision_{};

    static bool contains(const Route& r, SourceId id) {
        return std::any_of(r.inputs.begin(), r.inputs.end(),
                           [=](auto b) { return b.source == id; });
    }
    Status validate(const Route& r) const {
        if (!buses_.get(r.universe))
            return Status::NotFound;
        if (r.policy > MergePolicy::Override)
            return Status::InvalidArgument;
        for (size_t i = 0; i < Inputs; ++i) {
            const auto& b = r.inputs[i];
            if (b.source == SourceId{})
                continue;
            if (!sources_.get(b.source))
                return Status::NotFound;
            if ((i && (r.inputs[i - 1].source == SourceId{} || r.policy == MergePolicy::Select)) ||
                !b.first || b.first > b.last || b.last > 512)
                return Status::InvalidArgument;
            for (size_t j = 0; j < i; ++j)
                if (r.inputs[j].source == b.source)
                    return Status::AlreadyExists;
        }
        return Status::Ok;
    }
    // Resolve only affected buses. Whole-frame policies borrow the winning source.
    void resolve(Universe& u, SourceId changed = {}) {
        const auto& r = u.route;
        const auto policy = r.policy;
        const bool synth = policy == MergePolicy::Htp || policy == MergePolicy::Override;
        SourceId winner{};
        const Source* best = nullptr;
        uint8_t priority{};
        if (synth)
            u.mixed.buffer.clear();
        for (size_t i = 0; i < Inputs; ++i) {
            auto b = r.inputs[i];
            const auto* s = sources_.get(b.source);
            if (!s)
                break;
            if (!s->valid) {
                if (!i && policy == MergePolicy::Override)
                    break;
                continue;
            }
            if (synth) {
                auto in = s->frame.buffer.values();
                auto& buffer = u.mixed.buffer;
                if (policy == MergePolicy::Htp) {
                    if (buffer.slotCount() < in.size())
                        (void)buffer.resize(in.size());
                    auto out = buffer.values();
                    std::transform(in.begin(), in.end(), out.begin(), out.begin(),
                                   [](uint8_t a, uint8_t v) { return std::max(a, v); });
                } else if (!i)
                    (void)buffer.assign(in);
                else {
                    const auto end = std::min({in.size(), buffer.slotCount(), size_t(b.last)});
                    if (end >= b.first)
                        std::copy(in.begin() + b.first - 1, in.begin() + end,
                                  buffer.values().begin() + b.first - 1);
                }
            } else if (!best || (policy == MergePolicy::Priority && b.priority > priority) ||
                       (policy == MergePolicy::Ltp &&
                        (s->frame.timestampUs > best->frame.timestampUs ||
                         (s->frame.timestampUs == best->frame.timestampUs &&
                          s->order > best->order)))) {
                best = s;
                winner = b.source;
                priority = b.priority;
            }
        }
        auto& v = u.state;
        if (!synth && changed != SourceId{} && winner == v.winner && winner != changed)
            return;
        const Frame* result = best ? &best->frame : nullptr;
        if (synth && u.mixed.buffer.slotCount()) {
            u.mixed.timestampUs = now_;
            ++u.mixed.sequence;
            result = &u.mixed;
        }
        if (!result && !v.frame)
            return;
        v = {result, winner, v.event + 1, now_};
    }
    void expire(SourceId except = {}) {
        sources_.each([&](SourceId id, Source& s) {
            if (id != except && s.valid && s.config.timeoutUs &&
                now_ - s.frame.timestampUs >= s.config.timeoutUs)
                invalidate(id);
        });
    }
    void update(SourceId id) {
        buses_.each([&](UniverseId, Universe& u) {
            if (contains(u.route, id))
                resolve(u, id);
        });
    }

public:
    uint32_t revision() const { return revision_; }
    Result<SourceId> registerSource(SourceConfig config = {}) {
        auto h = sources_.add();
        if (h) {
            sources_.get(h.value)->config = config;
            ++revision_;
        }
        return h;
    }
    Result<SinkId> registerSink(SinkConfig config = {}) {
        auto h = sinks_.add();
        if (h) {
            sinks_.get(h.value)->config = config;
            ++revision_;
        }
        return h;
    }
    Result<UniverseId> createUniverse() {
        auto h = buses_.add();
        if (h) {
            buses_.get(h.value)->route.universe = h.value;
            ++revision_;
        }
        return h;
    }
    // A bound instance must be explicitly unpatched before release.
    Status unregisterSource(SourceId id) {
        if (!sources_.get(id))
            return Status::NotFound;
        bool bound = false;
        buses_.each([&](UniverseId, Universe& u) { bound |= contains(u.route, id); });
        if (bound)
            return Status::Conflict;
        sources_.erase(id);
        ++revision_;
        return Status::Ok;
    }
    Status unregisterSink(SinkId id) {
        if (!sinks_.erase(id))
            return Status::NotFound;
        ++revision_;
        return Status::Ok;
    }
    Status removeUniverse(UniverseId id) {
        if (!buses_.get(id))
            return Status::NotFound;
        bool bound = false;
        sinks_.each([&](SinkId, Sink& s) { bound |= s.bus == id; });
        if (bound)
            return Status::Conflict;
        buses_.erase(id);
        ++revision_;
        return Status::Ok;
    }
    Status apply(std::span<const Route> routes, std::span<const Output> outputs,
                 uint32_t expected) {
        if (expected != revision_)
            return Status::Conflict;
        if (routes.size() > Universes || outputs.size() > Sinks)
            return Status::InvalidArgument;
        for (const auto& r : routes) {
            if (auto status = validate(r); status != Status::Ok)
                return status;
            for (const auto& other : routes)
                if (&r != &other && r.universe == other.universe)
                    return Status::AlreadyExists;
        }
        for (const auto& o : outputs) {
            if (!sinks_.get(o.sink) || (o.universe != UniverseId{} && !buses_.get(o.universe)))
                return Status::NotFound;
            for (const auto& other : outputs)
                if (&o != &other && o.sink == other.sink)
                    return Status::AlreadyExists;
        }
        bool loop = false;
        sinks_.each([&](SinkId id, Sink& s) {
            if (!s.config.endpoint)
                return;
            auto bus = s.bus;
            for (const auto& o : outputs)
                if (o.sink == id)
                    bus = o.universe;
            if (auto* u = buses_.get(bus)) {
                const Route* candidate = &u->route;
                for (const auto& r : routes)
                    if (r.universe == bus)
                        candidate = &r;
                for (auto b : candidate->inputs)
                    if (auto* src = sources_.get(b.source))
                        loop |= src->config.endpoint == s.config.endpoint;
            }
        });
        if (loop)
            return Status::Conflict;
        for (const auto& r : routes) {
            auto& u = *buses_.get(r.universe);
            if (u.route != r) {
                u.route = r;
                resolve(u);
            }
        }
        for (const auto& o : outputs)
            sinks_.get(o.sink)->bus = o.universe;
        ++revision_;
        return Status::Ok;
    }
    Status patch(const Route& r) { return apply({&r, 1}, {}, revision_); }
    Status patch(SourceId source, UniverseId universe) {
        if (source == SourceId{})
            return Status::InvalidArgument;
        Route r{universe};
        r.inputs[0].source = source;
        return patch(r);
    }
    Status patch(UniverseId bus, SinkId sink) {
        Output o{sink, bus};
        return apply({}, {&o, 1}, revision_);
    }
    Status publish(SourceId id, const Frame& f) {
        auto* s = sources_.get(id);
        if (!s)
            return Status::NotFound;
        if (f.startCode || !f.buffer.slotCount() ||
            (s->order && f.timestampUs < s->frame.timestampUs))
            return Status::InvalidArgument;
        if (s->config.timeoutUs && now_ >= f.timestampUs &&
            now_ - f.timestampUs >= s->config.timeoutUs)
            return Status::Timeout;
        now_ = std::max(now_, f.timestampUs);
        expire(id);
        s->frame = f;
        s->order = ++order_;
        s->valid = true;
        update(id);
        return Status::Ok;
    }
    Status invalidate(SourceId id) {
        auto* s = sources_.get(id);
        if (!s)
            return Status::NotFound;
        if (s->valid) {
            s->valid = false;
            update(id);
        }
        return Status::Ok;
    }
    void tick(uint64_t us) {
        now_ = std::max(now_, us);
        expire();
    }
    const Frame* source(SourceId id) const {
        const auto* s = sources_.get(id);
        return s && s->valid ? &s->frame : nullptr;
    }
    Snapshot snapshot(UniverseId id) const {
        auto* u = buses_.get(id);
        return u ? u->state : Snapshot{};
    }
    const Frame* output(SinkId id) const {
        auto* s = sinks_.get(id);
        return s ? snapshot(s->bus).frame : nullptr;
    }
};
}
